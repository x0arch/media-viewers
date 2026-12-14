static GstPadProbeReturn
count_video_frame(GstPad *pad, GstPadProbeInfo *info, gpointer data)
{
    (void)pad; (void)data;
    if (GST_PAD_PROBE_INFO_TYPE(info) & GST_PAD_PROBE_TYPE_EVENT_DOWNSTREAM) {
        GstEvent *event = GST_PAD_PROBE_INFO_EVENT(info);
        if (GST_EVENT_TYPE(event) == GST_EVENT_STREAM_START) {
            gst_segment_init(&player.video_segment, GST_FORMAT_UNDEFINED);
            g_atomic_int_set(&player.video_segment_ready, 0);
            atomic_store_explicit(&player.video_last_end_ns, 0, memory_order_relaxed);
        } else if (GST_EVENT_TYPE(event) == GST_EVENT_SEGMENT) {
            const GstSegment *segment = NULL;
            gst_event_parse_segment(event, &segment);
            gst_segment_copy_into(segment, &player.video_segment);
            if (segment != NULL && segment->format == GST_FORMAT_TIME)
                g_atomic_int_set(&player.video_segment_ready, 1);
        }
    } else if (GST_PAD_PROBE_INFO_TYPE(info) & GST_PAD_PROBE_TYPE_BUFFER) {
        g_atomic_int_inc(&player.rendered_frames);
        GstBuffer *buffer = GST_PAD_PROBE_INFO_BUFFER(info);
        GstClockTime timestamp = GST_BUFFER_PTS(buffer);
        if (GST_CLOCK_TIME_IS_VALID(timestamp) && player.video_segment.format == GST_FORMAT_TIME) {
            GstClockTime duration = GST_BUFFER_DURATION(buffer);
            GstClockTime end = timestamp;
            if (GST_CLOCK_TIME_IS_VALID(duration) && duration < GST_CLOCK_TIME_NONE - timestamp)
                end += duration;
            GstClockTime position = gst_segment_to_stream_time(&player.video_segment, GST_FORMAT_TIME, end);
            if (!GST_CLOCK_TIME_IS_VALID(position))
                position = gst_segment_to_stream_time(&player.video_segment, GST_FORMAT_TIME, timestamp);
            if (GST_CLOCK_TIME_IS_VALID(position) && position <= G_MAXINT64)
                atomic_store_explicit(&player.video_last_end_ns, (gint64)position, memory_order_relaxed);
        }
    }
    return GST_PAD_PROBE_OK;
}

static GskRenderNode *
snapshot_video_frame(GdkPaintable *paintable, int width, int height)
{
    GtkSnapshot *snapshot = gtk_snapshot_new();
    gdk_paintable_snapshot(paintable, GDK_SNAPSHOT(snapshot), width, height);
    return gtk_snapshot_free_to_node(snapshot);
}

static gboolean
render_node_has_texture(GskRenderNode *node)
{
    switch (gsk_render_node_get_node_type(node)) {
    case GSK_TEXTURE_NODE:
    case GSK_TEXTURE_SCALE_NODE:
        return TRUE;
    case GSK_CONTAINER_NODE:
        for (guint i = 0; i < gsk_container_node_get_n_children(node); i++)
            if (render_node_has_texture(gsk_container_node_get_child(node, i))) return TRUE;
        return FALSE;
    case GSK_TRANSFORM_NODE:
        return render_node_has_texture(gsk_transform_node_get_child(node));
    case GSK_CLIP_NODE:
        return render_node_has_texture(gsk_clip_node_get_child(node));
    case GSK_ROUNDED_CLIP_NODE:
        return render_node_has_texture(gsk_rounded_clip_node_get_child(node));
    case GSK_OPACITY_NODE:
        return render_node_has_texture(gsk_opacity_node_get_child(node));
    case GSK_COLOR_MATRIX_NODE:
        return render_node_has_texture(gsk_color_matrix_node_get_child(node));
#if GTK_CHECK_VERSION(4, 20, 0)
    case GSK_COMPONENT_TRANSFER_NODE:
        return render_node_has_texture(gsk_component_transfer_node_get_child(node));
#endif
    case GSK_BLUR_NODE:
        return render_node_has_texture(gsk_blur_node_get_child(node));
    case GSK_CROSS_FADE_NODE:
        return render_node_has_texture(gsk_cross_fade_node_get_start_child(node)) ||
               render_node_has_texture(gsk_cross_fade_node_get_end_child(node));
    case GSK_DEBUG_NODE:
        return render_node_has_texture(gsk_debug_node_get_child(node));
    default:
        return FALSE;
    }
}

static void
on_video_frame_changed(GdkPaintable *paintable, gpointer data)
{
    (void)data;
    if ((!player.video_frame_pending && !transition_frame_held()) ||
        player.reload_seek_pending ||
        g_atomic_int_get(&player.rendered_frames) == player.transition_frame_serial)
        return;
    GskRenderNode *node = snapshot_video_frame(paintable, 32, 18);
    if (node == NULL) return;
    /* gtk4paintablesink also invalidates when it clears its frame. Its solid
     * background is a render node, but it is not a replacement video frame. */
    gboolean empty = !render_node_has_texture(node);
    gsk_render_node_unref(node);
    if (empty) return;
    player.video_frame_pending = FALSE;
    gtk_widget_set_opacity(player.video_widget, 1.0);
    gtk_picture_set_paintable(GTK_PICTURE(player.transition_picture), NULL);
}

static gboolean
transition_frame_held(void)
{
    return player.transition_picture != NULL &&
        gtk_picture_get_paintable(GTK_PICTURE(player.transition_picture)) != NULL;
}

static void
hold_transition_frame(void)
{
    if (player.audio_only || player.transition_picture == NULL || !gtk_widget_get_mapped(player.video_widget) ||
        transition_frame_held())
        return;
    GdkPaintable *paintable = gtk_picture_get_paintable(GTK_PICTURE(player.video_widget));
    if (paintable == NULL) return;
    int width = gdk_paintable_get_intrinsic_width(paintable);
    int height = gdk_paintable_get_intrinsic_height(paintable);
    if (width <= 0 || height <= 0) return;
    GskRenderNode *node = snapshot_video_frame(paintable, width, height);
    if (node == NULL) return;
    if (!render_node_has_texture(node)) {
        gsk_render_node_unref(node);
        return;
    }
    /* Retain the existing frame's render node and texture. Rendering a new
     * texture here copies the image and synchronizes GTK with the GPU. */
    GtkSnapshot *snapshot = gtk_snapshot_new();
    gtk_snapshot_append_node(snapshot, node);
    graphene_size_t size = GRAPHENE_SIZE_INIT(width, height);
    GdkPaintable *image = gtk_snapshot_free_to_paintable(snapshot, &size);
    gsk_render_node_unref(node);
    player.transition_frame_serial = g_atomic_int_get(&player.rendered_frames);
    gtk_picture_set_paintable(GTK_PICTURE(player.transition_picture), image);
    /* Keep the sink mapped and receiving frames, but prevent its temporary
     * opaque black clear from showing through the transparent held margins. */
    gtk_widget_set_opacity(player.video_widget, 0.0);
    g_object_unref(image);
}

static void
ensure_video_output(void)
{
    if (player.video_sink != NULL || player.playbin == NULL) return;
    prepare_video_acceleration_async();
    GstElement *sink = gst_element_factory_make("gtk4paintablesink", "videosink");
    if (sink == NULL)
        return;
    gst_object_ref_sink(sink);
    GdkPaintable *paintable = NULL;
    g_object_get(sink, "paintable", &paintable, NULL);
    if (paintable == NULL) {
        gst_object_unref(sink);
        return;
    }
    /* The sink's empty paintable clears to opaque black before preroll.
     * Keep it mapped for GL setup, but reveal it only after a real frame. */
    player.video_frame_pending = TRUE;
    gtk_widget_set_opacity(player.video_widget, 0.0);
    gtk_picture_set_paintable(GTK_PICTURE(player.video_widget), paintable);
    g_object_set(sink, "enable-last-sample", FALSE, "sync", TRUE, NULL);
    player.video_sink = gst_object_ref(sink);
    GstPad *pad = gst_element_get_static_pad(sink, "sink");
    gst_pad_add_probe(pad, GST_PAD_PROBE_TYPE_BUFFER | GST_PAD_PROBE_TYPE_EVENT_DOWNSTREAM,
                      count_video_frame, NULL, NULL);
    gst_object_unref(pad);
    g_signal_connect(paintable, "invalidate-contents", G_CALLBACK(on_video_frame_changed), NULL);
    g_object_unref(paintable);
    connect_video_output(sink);
    gst_object_unref(sink);
    finish_video_acceleration();
    /* The window may already have received its only resize while the cold
     * registry was loading. Apply that size to the newly created sink now. */
    on_window_size_changed(NULL, NULL, NULL);
}

static void
release_video_output(void)
{
    if (player.video_sink == NULL) return;
    crop_clear_applied();
    gtk_picture_set_paintable(GTK_PICTURE(player.video_widget), NULL);
    g_object_set(player.playbin, "video-sink", NULL, NULL);
    g_clear_object(&player.video_size_filter);
    g_clear_object(&player.video_output);
    gst_element_set_state(player.video_sink, GST_STATE_NULL);
    g_clear_object(&player.video_sink);
    player.output_limit_width = player.output_limit_height = 0;
}
