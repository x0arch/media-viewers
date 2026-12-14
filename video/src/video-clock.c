static gint64
visible_duration(void)
{
    return player.trim_applied ? player.applied_end_ns - player.applied_start_ns : player.duration_ns;
}

static gint64
visible_position(gint64 position)
{
    return player.trim_applied ? CLAMP(position - player.applied_start_ns, 0, visible_duration()) : position;
}

static gint64
position_hint(void)
{
    gint64 position = player.last_position_ns;
    if (player.is_playing && player.last_position_time > 0)
        position += (gint64)(MAX((gint64)0, g_get_monotonic_time() - player.last_position_time) *
                            1000.0 * player.applied_rate);
    return MAX((gint64)0, position);
}

static GstPadProbeReturn
filter_stale_rate(GstPad *pad, GstPadProbeInfo *info, gpointer data)
{
    (void)pad; (void)data;
    GstEvent *event = GST_PAD_PROBE_INFO_EVENT(info);
    /* Rate events from the previous segment must not survive a flush. Within
     * one segment earlier requests can still be completing at another sink;
     * dropping them as soon as the next request starts can strand its clock
     * synchronization. Sequence ordering also handles the counter wrapping. */
    if (GST_EVENT_TYPE(event) == GST_EVENT_INSTANT_RATE_CHANGE &&
        gst_util_seqnum_compare(gst_event_get_seqnum(event),
            (guint32)g_atomic_int_get(&player.rate_segment_seqnum)) <= 0)
        return GST_PAD_PROBE_DROP;
    return GST_PAD_PROBE_OK;
}

typedef struct {
    GstSegment segment;
    guint length_size;
} H264Preroll;

static GstPadProbeReturn
skip_nonreference_preroll(GstPad *pad, GstPadProbeInfo *info, gpointer data)
{
    (void)pad;
    H264Preroll *preroll = data;
    if (GST_PAD_PROBE_INFO_TYPE(info) & GST_PAD_PROBE_TYPE_EVENT_DOWNSTREAM) {
        GstEvent *event = GST_PAD_PROBE_INFO_EVENT(info);
        if (GST_EVENT_TYPE(event) == GST_EVENT_SEGMENT) {
            gst_event_copy_segment(event, &preroll->segment);
        } else if (GST_EVENT_TYPE(event) == GST_EVENT_CAPS) {
            GstCaps *caps; gst_event_parse_caps(event, &caps);
            const GstStructure *structure = gst_caps_get_structure(caps, 0);
            const char *format = gst_structure_get_string(structure, "stream-format");
            const GValue *value = gst_structure_get_value(structure, "codec_data");
            preroll->length_size = 0;
            if ((g_strcmp0(format, "avc") == 0 || g_strcmp0(format, "avc3") == 0) && value && GST_VALUE_HOLDS_BUFFER(value)) {
                GstMapInfo map;
                if (gst_buffer_map(gst_value_get_buffer(value), &map, GST_MAP_READ)) {
                    if (map.size > 4 && map.data[0] == 1) preroll->length_size = (map.data[4] & 3) + 1;
                    gst_buffer_unmap(gst_value_get_buffer(value), &map);
                }
            }
        }
        return GST_PAD_PROBE_OK;
    }
    GstBuffer *buffer = GST_PAD_PROBE_INFO_BUFFER(info);
    GstClockTime pts = GST_BUFFER_PTS(buffer), duration = GST_BUFFER_DURATION(buffer);
    if (!preroll->length_size || preroll->segment.format != GST_FORMAT_TIME || preroll->segment.rate <= 0 ||
        !GST_CLOCK_TIME_IS_VALID(pts) || !GST_CLOCK_TIME_IS_VALID(duration) || duration == 0 || duration >= GST_CLOCK_TIME_NONE - pts ||
        pts >= preroll->segment.start || pts + duration > preroll->segment.start || !GST_BUFFER_FLAG_IS_SET(buffer, GST_BUFFER_FLAG_DELTA_UNIT) ||
        GST_BUFFER_FLAG_IS_SET(buffer, GST_BUFFER_FLAG_DISCONT) || GST_BUFFER_FLAG_IS_SET(buffer, GST_BUFFER_FLAG_CORRUPTED))
        return GST_PAD_PROBE_OK;
    GstMapInfo map;
    if (!gst_buffer_map(buffer, &map, GST_MAP_READ)) return GST_PAD_PROBE_OK;
    gboolean nonreference = FALSE, valid = TRUE;
    gsize offset = 0;
    while (offset < map.size) {
        if (map.size - offset < preroll->length_size) { valid = FALSE; break; }
        guint length = 0;
        for (guint i = 0; i < preroll->length_size; i++) length = (length << 8) | map.data[offset++];
        if (!length || length > map.size - offset) { valid = FALSE; break; }
        guint header = map.data[offset], type = header & 31;
        if (type == 1 && !(header & 0xe0)) nonreference = TRUE;
        else if (type != 9 || (header & 0x80)) { valid = FALSE; break; }
        offset += length;
    }
    gst_buffer_unmap(buffer, &map);
    /* Reference pictures and headers must reach NVDEC. A non-reference
     * picture wholly before the requested segment cannot affect its frames. */
    if (valid && nonreference) return GST_PAD_PROBE_DROP;
    return GST_PAD_PROBE_OK;
}

static void
watch_sink_rate_events(GstBin *bin, GstBin *sub_bin, GstElement *element, gpointer data)
{
    (void)bin; (void)sub_bin; (void)data;
    GstElementFactory *factory = gst_element_get_factory(element);
    if (factory && g_str_equal(gst_plugin_feature_get_name(GST_PLUGIN_FEATURE(factory)), "nvh264dec")) {
        GstPad *input = gst_element_get_static_pad(element, "sink");
        H264Preroll *preroll = g_new0(H264Preroll, 1);
        gst_segment_init(&preroll->segment, GST_FORMAT_UNDEFINED);
        gst_pad_add_probe(input, GST_PAD_PROBE_TYPE_BUFFER | GST_PAD_PROBE_TYPE_EVENT_DOWNSTREAM,
                          skip_nonreference_preroll, preroll, g_free);
        gst_object_unref(input);
    }
    if (!GST_OBJECT_FLAG_IS_SET(element, GST_ELEMENT_FLAG_SINK) ||
        g_object_get_data(G_OBJECT(element), "video-rate-probe") != NULL)
        return;
    GstPad *pad = gst_element_get_static_pad(element, "sink");
    if (pad != NULL) {
        gst_pad_add_probe(pad, GST_PAD_PROBE_TYPE_EVENT_DOWNSTREAM, filter_stale_rate, NULL, NULL);
        g_object_set_data(G_OBJECT(element), "video-rate-probe", GINT_TO_POINTER(1));
        gst_object_unref(pad);
    }
}
