static void
viewer_show_controls(Viewer *viewer)
{
    gboolean have_image = viewer_has_image(viewer);
    viewer_ui_header_set_revealed(&viewer->header, have_image && !viewer->crop_active);
    gtk_widget_set_sensitive(viewer->header.root, have_image);
    if (viewer->controls_hide_timeout != 0) {
        g_source_remove(viewer->controls_hide_timeout);
        viewer->controls_hide_timeout = 0;
    }
    if (have_image && !viewer->crop_active)
        viewer->controls_hide_timeout =
            g_timeout_add(5000, viewer_hide_controls, viewer);
}

static gboolean
viewer_hide_controls(gpointer user_data)
{
    Viewer *viewer = user_data;
    viewer->controls_hide_timeout = 0;
    if (viewer->crop_active)
        return G_SOURCE_REMOVE;
    if (!viewer_has_image(viewer))
        return G_SOURCE_REMOVE;
    if (gtk_widget_get_mapped(viewer->info.popover) ||
        (viewer->actions_popover != NULL &&
         gtk_widget_get_mapped(viewer->actions_popover))) {
        viewer->controls_hide_timeout =
            g_timeout_add(5000, viewer_hide_controls, viewer);
        return G_SOURCE_REMOVE;
    }
    viewer_ui_header_set_revealed(&viewer->header, FALSE);
    gtk_widget_set_sensitive(viewer->header.root, FALSE);
    return G_SOURCE_REMOVE;
}

static gboolean
hide_toast_cb(gpointer user_data)
{
    Viewer *viewer = user_data;
    viewer->toast_timeout = 0;
    gtk_revealer_set_reveal_child(GTK_REVEALER(viewer->toast_revealer), FALSE);
    return G_SOURCE_REMOVE;
}

static void
viewer_toast(Viewer *viewer, const char *message)
{
    gtk_label_set_text(GTK_LABEL(viewer->toast_label), message);
    gtk_revealer_set_reveal_child(GTK_REVEALER(viewer->toast_revealer), TRUE);
    if (viewer->toast_timeout != 0)
        g_source_remove(viewer->toast_timeout);
    viewer->toast_timeout = g_timeout_add(1800, hide_toast_cb, viewer);
}

static void
on_path_copied(gpointer data)
{
    viewer_toast(data, "Path copied");
}

static void
on_empty_label_clicked(GtkGestureClick *gesture, int n_press, double x, double y, gpointer user_data)
{
    (void)gesture;
    (void)n_press;
    (void)x;
    (void)y;
    Viewer *viewer = user_data;
    if (viewer->last_error_message != NULL && *viewer->last_error_message != '\0') {
        GdkClipboard *clipboard = gtk_widget_get_clipboard(viewer->empty_label);
        gdk_clipboard_set_text(clipboard, viewer->last_error_message);
        viewer_toast(viewer, "Error copied to clipboard");
    }
}

static GdkRGBA
viewer_guess_background(GdkPixbuf *pixbuf)
{
    (void)pixbuf;
    GdkRGBA background = {0};
    gdk_rgba_parse(&background, APP_BACKGROUND);
    return background;
}

static void
viewer_apply_background(Viewer *viewer)
{
    switch (viewer->background_mode) {
    case BACKGROUND_DARK:
        gtk_widget_remove_css_class(viewer->window, "transparent-bg");
        gdk_rgba_parse(&viewer->canvas->background, "#2c2c2c");
        break;
    case BACKGROUND_LIGHT:
        gtk_widget_remove_css_class(viewer->window, "transparent-bg");
        gdk_rgba_parse(&viewer->canvas->background, "#e9e9e9");
        break;
    case BACKGROUND_TRANSPARENT:
        gtk_widget_add_css_class(viewer->window, "transparent-bg");
        gdk_rgba_parse(&viewer->canvas->background, "rgba(0,0,0,0)");
        break;
    case BACKGROUND_AUTO:
    default:
        gtk_widget_remove_css_class(viewer->window, "transparent-bg");
        viewer->canvas->background = viewer->automatic_background;
        break;
    }
    gtk_widget_queue_draw(GTK_WIDGET(viewer->canvas));
}

static void
viewer_cycle_background(Viewer *viewer)
{
    viewer->background_mode = (viewer->background_mode + 1) % 4;
    viewer_apply_background(viewer);
    static const char *names[] = {
        "Background: Automatic",
        "Background: Dark",
        "Background: Light",
        "Background: Transparent",
    };
    viewer_toast(viewer, names[viewer->background_mode]);
}

static void
viewer_cancel_frame_animation(Viewer *viewer)
{
    if (viewer->frame_timeout != 0) {
        g_source_remove(viewer->frame_timeout);
        viewer->frame_timeout = 0;
    }
    g_clear_object(&viewer->animation_iter);
    g_clear_object(&viewer->pixbuf_animation);
}

static gboolean viewer_advance_frame(gpointer user_data);

static void
viewer_schedule_frame(Viewer *viewer)
{
    if (viewer->animation_iter == NULL)
        return;
    int delay = gdk_pixbuf_animation_iter_get_delay_time(viewer->animation_iter);
    if (delay < 0)
        return;
    viewer->frame_timeout = g_timeout_add(MAX(delay, 10), viewer_advance_frame, viewer);
}

static void
viewer_set_frame_texture(Viewer *viewer, GdkPixbuf *pixbuf)
{
    G_GNUC_BEGIN_IGNORE_DEPRECATIONS
    GdkTexture *texture = image_texture_from_pixbuf(pixbuf,
        viewer->animation_iter == NULL || viewer->crop_active);
    G_GNUC_END_IGNORE_DEPRECATIONS
    image_canvas_set_texture(viewer->canvas, texture,
                             gdk_pixbuf_get_width(pixbuf), gdk_pixbuf_get_height(pixbuf));
    g_object_unref(texture);
}

static gboolean
viewer_advance_frame(gpointer user_data)
{
    Viewer *viewer = user_data;
    viewer->frame_timeout = 0;
    if (viewer->animation_iter == NULL)
        return G_SOURCE_REMOVE;

    if (gdk_pixbuf_animation_iter_advance(viewer->animation_iter, NULL)) {
        GdkPixbuf *frame = gdk_pixbuf_animation_iter_get_pixbuf(viewer->animation_iter);
        viewer_set_frame_texture(viewer, frame);
    }
    viewer_schedule_frame(viewer);
    return G_SOURCE_REMOVE;
}

static char *
format_file_time(GFileInfo *info, const char *attribute)
{
    if (info == NULL || !g_file_info_has_attribute(info, attribute))
        return g_strdup("Unavailable");

    guint64 seconds = g_file_info_get_attribute_uint64(info, attribute);
    GDateTime *date_time = g_date_time_new_from_unix_local((gint64)seconds);
    if (date_time == NULL)
        return g_strdup("Unavailable");

    char *formatted = g_date_time_format(date_time, "%Y-%m-%d %H:%M");
    g_date_time_unref(date_time);
    return formatted;
}

static void
viewer_update_info(Viewer *viewer, int width, int height)
{
    GFileInfo *info = NULL;
    if (viewer->current_path != NULL) {
        GFile *file = g_file_new_for_path(viewer->current_path);
        info = g_file_query_info(file,
                                 G_FILE_ATTRIBUTE_STANDARD_SIZE ","
                                 G_FILE_ATTRIBUTE_TIME_CREATED,
                                 G_FILE_QUERY_INFO_NONE,
                                 NULL,
                                 NULL);
        g_object_unref(file);
    }

    char *size_text = info != NULL
                          ? g_format_size_full(g_file_info_get_size(info),
                                               G_FORMAT_SIZE_IEC_UNITS)
                          : g_strdup("Unknown size");

    const char *extension = viewer->current_path != NULL
                                ? strrchr(viewer->current_path, '.')
                                : NULL;
    char *format = extension != NULL ? g_ascii_strup(extension + 1, -1) : g_strdup("IMAGE");
    char *basename = viewer->current_path != NULL
                         ? g_path_get_basename(viewer->current_path)
                         : g_strdup("No file opened");
    char *created = format_file_time(info, G_FILE_ATTRIBUTE_TIME_CREATED);
    char *summary =
        g_strdup_printf("Resolution: %d × %d\nFormat: %s\nSize: %s\nCreated: %s",
                        width,
                        height,
                        format,
                        size_text,
                        created);
    viewer_ui_info_set(&viewer->info,
                       basename,
                       summary,
                       viewer->current_path);

    g_clear_object(&info);
    g_free(created);
    g_free(basename);
    g_free(summary);
    g_free(format);
    g_free(size_text);
}

static void
viewer_reset_view_for_image(Viewer *viewer)
{
    viewer_stop_zoom_animation(viewer);
    viewer->canvas->rotation = 0.0;
    viewer->canvas->flip_horizontal = FALSE;
    viewer->fit_mode = TRUE;
    viewer->canvas->scale = viewer_fit_scale(viewer);
    viewer->zoom_target = viewer->canvas->scale;
    viewer->canvas->pan_x = 0.0;
    viewer->canvas->pan_y = 0.0;
    viewer_update_zoom_label(viewer);
    gtk_widget_queue_draw(GTK_WIDGET(viewer->canvas));
}
