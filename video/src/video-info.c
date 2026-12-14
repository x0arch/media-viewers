static char *
format_file_created(const char *path)
{
    GFile *file = g_file_new_for_path(path);
    GFileInfo *info = g_file_query_info(file,
                                        G_FILE_ATTRIBUTE_TIME_CREATED,
                                        G_FILE_QUERY_INFO_NONE,
                                        NULL,
                                        NULL);
    g_object_unref(file);
    if (info == NULL ||
        !g_file_info_has_attribute(info, G_FILE_ATTRIBUTE_TIME_CREATED)) {
        g_clear_object(&info);
        return g_strdup("Unavailable");
    }
    guint64 seconds =
        g_file_info_get_attribute_uint64(info, G_FILE_ATTRIBUTE_TIME_CREATED);
    GDateTime *date_time = g_date_time_new_from_unix_local((gint64)seconds);
    g_object_unref(info);
    if (date_time == NULL)
        return g_strdup("Unavailable");
    char *text = g_date_time_format(date_time, "%Y-%m-%d %H:%M");
    g_date_time_unref(date_time);
    return text;
}

static const char *
resolution_class(int width, int height)
{
    int long_side = MAX(width, height);
    int short_side = MIN(width, height);
    if (long_side >= 3800 || short_side >= 2160)
        return "4K";
    if (long_side >= 2500 || short_side >= 1440)
        return "2K";
    if (long_side >= 1900 || short_side >= 1080)
        return "1080p";
    if (long_side >= 1200 || short_side >= 720)
        return "720p";
    if (long_side > 0 && short_side > 0)
        return "SD";
    return NULL;
}

static gboolean
update_video_dimensions(void)
{
    if (player.rate_busy || player.audio_only) return FALSE;
    if (player.video_sink == NULL)
        return FALSE;
    GstPad *pad = gst_element_get_static_pad(player.video_output != NULL ? player.video_output : player.video_sink, "sink");
    if (pad == NULL)
        return FALSE;
    GstCaps *caps = gst_pad_get_current_caps(pad);
    gint64 video_duration = 0;
    if (gst_pad_peer_query_duration(pad, GST_FORMAT_TIME, &video_duration) && video_duration > 0)
        player.video_duration_ns = video_duration;
    gst_object_unref(pad);
    if (caps == NULL)
        return FALSE;
    const GstStructure *structure = gst_caps_get_structure(caps, 0);
    int width = 0;
    int height = 0;
    gboolean valid = gst_structure_get_int(structure, "width", &width) &&
                     gst_structure_get_int(structure, "height", &height);
    if (valid) {
        player.video_width = width;
        player.video_height = height;
        int numerator = 0, denominator = 1;
        if (gst_structure_get_fraction(structure, "framerate", &numerator, &denominator) && numerator > 0)
            player.frame_duration_ns = GST_SECOND * denominator / numerator;
    }
    gst_caps_unref(caps);
    return valid;
}

static void
update_info(void)
{
    if (player.playlist == NULL || player.playlist->len == 0) {
        viewer_ui_info_set(&player.info,
                           "No file open",
                           "Open a file to inspect details",
                           "");
        return;
    }

    const char *path = g_ptr_array_index(player.playlist, player.current_index);
    gchar *base = g_path_get_basename(path);
    const char *dot = strrchr(base, '.');
    gchar *format = dot != NULL && dot[1] != '\0'
                        ? g_ascii_strup(dot + 1, -1)
                        : g_strdup("Unknown");
    GStatBuf stat_info;
    gchar *size = g_stat(path, &stat_info) == 0
                      ? g_format_size_full((guint64)stat_info.st_size,
                                           G_FORMAT_SIZE_IEC_UNITS)
                      : g_strdup("Unknown");
    char *created = format_file_created(path);
    update_video_dimensions();
    int info_w = player.crop_applied ? player.applied_crop_w : player.video_width;
    int info_h = player.crop_applied ? player.applied_crop_h : player.video_height;
    const char *quality = resolution_class(info_w, info_h);
    char *resolution = quality != NULL
                           ? g_strdup_printf("%d × %d (%s)",
                                             info_w,
                                             info_h,
                                             quality)
                           : g_strdup("Detecting…");
    gchar *summary =
        g_strdup_printf("Resolution: %s\nFormat: %s\nSize: %s\nCreated: %s",
                        resolution,
                        format,
                        size,
                        created);
    if (player.audio_only) {
        g_free(summary);
        char *sound = player.audio_sample_rate > 0
            ? g_strdup_printf("%s · %d Hz · %d ch", player.audio_codec ? player.audio_codec : format,
                              player.audio_sample_rate, player.audio_channels)
            : g_strdup("Audio Track");
        summary = g_strdup_printf("Audio: %s\nFormat: %s\nSize: %s\nCreated: %s",
                                  sound, format, size, created);
        g_free(sound);
    }
    viewer_ui_info_set(&player.info, base, summary, path);
    g_free(resolution);
    g_free(created);
    g_free(summary);
    g_free(size);
    g_free(format);
    g_free(base);
}

static void
set_status(const char *title, const char *subtitle, gboolean visible)
{
    player.status_visible = visible;
    if (visible && player.transition_picture != NULL) {
        gtk_picture_set_paintable(GTK_PICTURE(player.transition_picture), NULL);
        gtk_widget_set_opacity(player.video_widget, 1.0);
    }
    g_free(player.last_error_message);
    player.last_error_message = NULL;
    if (visible && (title != NULL || subtitle != NULL)) {
        player.last_error_message = g_strdup(subtitle != NULL && *subtitle != '\0' ? subtitle : title);
    }
    if (title != NULL && *title != '\0') {
        gtk_label_set_text(GTK_LABEL(player.status_title), title);
        gtk_widget_set_visible(player.status_title, TRUE);
    } else {
        gtk_label_set_text(GTK_LABEL(player.status_title), "");
        gtk_widget_set_visible(player.status_title, FALSE);
    }
    gtk_label_set_text(GTK_LABEL(player.status_label), subtitle != NULL ? subtitle : "");
    gtk_widget_set_visible(player.status_box, visible);
    if (player.video_widget != NULL)
        gtk_widget_set_visible(player.video_widget, !visible);
    if (player.audio_view != NULL)
        gtk_widget_set_visible(player.audio_view, !visible && player.audio_only);
    if (player.video_widget != NULL)
        gtk_widget_set_opacity(player.video_widget,
            player.audio_only || player.video_frame_pending || transition_frame_held() ? 0.0 : 1.0);
    if (player.header.root != NULL)
        gtk_widget_set_visible(player.header.root, !visible);
    if (player.bottom_wrap != NULL)
        gtk_widget_set_visible(player.bottom_wrap, !visible);
    if (visible)
        set_cursor_hidden(FALSE);
}

static void
video_trim_heap(void)
{
#ifdef __GLIBC__
    malloc_trim(0);
#endif
}

static gboolean
release_unused_memory(gpointer data)
{
    (void)data;
    /* Decoder setup and reloads leave freed buffers in allocator arenas.
     * Return those pages once playback has settled, outside active edits. */
    if (player.seeking || player.rate_busy || player.trim_saving || player.reload_seek_pending)
        return G_SOURCE_CONTINUE;
    player.memory_cleanup_id = 0;
    video_trim_heap();
    return G_SOURCE_REMOVE;
}
