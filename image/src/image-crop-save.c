typedef struct {
    Viewer *viewer;
    GdkPixbuf *image;
    GPtrArray *operations;
    char *path, *etag;
    CropFileUndo *undo;
    int x, y, width, height;
} CropSave;

static void
crop_save_free(gpointer data)
{
    CropSave *save = data;
    g_object_unref(save->image);
    g_ptr_array_unref(save->operations);
    g_free(save->path);
    g_free(save->etag);
    crop_file_undo_free(save->undo);
    g_free(save);
}

static void
crop_pixels_unref(guchar *pixels, gpointer owner)
{
    (void)pixels;
    g_object_unref(owner);
}

static void
crop_save_worker(GTask *task, gpointer object, gpointer data, GCancellable *cancel)
{
    (void)object;
    CropSave *save = data;
    GError *error = NULL;
    char *buffer = NULL;
    gsize length = 0;
    GdkPixbufFormat *format = gdk_pixbuf_get_file_info(save->path, NULL, NULL);
    if (format != NULL && gdk_pixbuf_format_is_writable(format)) {
        char *name = gdk_pixbuf_format_get_name(format);
        if (g_str_equal(name, "jpeg"))
            gdk_pixbuf_save_to_buffer(save->image, &buffer, &length, name, &error,
                                      "quality", "95", NULL);
        else
            gdk_pixbuf_save_to_buffer(save->image, &buffer, &length, name, &error, NULL);
        if (buffer != NULL && error == NULL &&
            (g_str_equal(name, "jpeg") || g_str_equal(name, "png")))
            image_preserve_metadata(save->path, &buffer, &length,
                                    save->width, save->height, &error);
        g_free(name);
    } else {
        /* ImageMagick retains frames for GIF and handles read-only pixbuf
         * formats such as WebP, AVIF and HEIC without changing the extension. */
        char *extension = strrchr(save->path, '.');
        char *name = format != NULL ? gdk_pixbuf_format_get_name(format) :
                                     g_strdup(extension != NULL ? extension + 1 : "");
        gboolean valid = *name != '\0';
        for (const char *p = name; *p != '\0'; p++) valid &= g_ascii_isalnum(*p) != 0;
        if (!valid) {
            g_set_error_literal(&error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED,
                                 "Unable to determine output format");
        } else {
            char *safe_input = viewer_ui_safe_path(save->path);
            GPtrArray *args = g_ptr_array_new_with_free_func(g_free);
            g_ptr_array_add(args, g_strdup("magick"));
            g_ptr_array_add(args, safe_input != NULL ? safe_input : g_strdup(save->path));
            g_ptr_array_add(args, g_strdup("-coalesce"));
            g_ptr_array_add(args, g_strdup("-auto-orient"));
            for (guint i = 0; i < save->operations->len; i++)
                g_ptr_array_add(args, g_strdup(g_ptr_array_index(save->operations, i)));
            g_ptr_array_add(args, g_strdup("-crop"));
            g_ptr_array_add(args, g_strdup_printf("%dx%d+%d+%d", save->width, save->height,
                                                  save->x, save->y));
            g_ptr_array_add(args, g_strdup("+repage"));
            if (g_ascii_strcasecmp(name, "gif") == 0) {
                g_ptr_array_add(args, g_strdup("-layers"));
                g_ptr_array_add(args, g_strdup("Optimize"));
            }
            g_ptr_array_add(args, g_strdup_printf("%s:-", name));
            g_ptr_array_add(args, NULL);
            GSubprocess *process = g_subprocess_newv((const char *const *)args->pdata,
                G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_PIPE, &error);
            if (process != NULL) {
                GBytes *output = NULL, *stderr_bytes = NULL;
                if (g_subprocess_communicate(process, NULL, cancel, &output, &stderr_bytes, &error)) {
                    if (g_subprocess_get_successful(process))
                        buffer = g_bytes_unref_to_data(g_steal_pointer(&output), &length);
                    else {
                        gsize n = 0;
                        const char *message = g_bytes_get_data(stderr_bytes, &n);
                        g_set_error(&error, G_IO_ERROR, G_IO_ERROR_FAILED,
                                     "Failed to save image: %.*s", (int)n, message);
                    }
                }
                g_clear_pointer(&output, g_bytes_unref);
                g_clear_pointer(&stderr_bytes, g_bytes_unref);
                g_object_unref(process);
            }
            g_ptr_array_unref(args);
        }
        g_free(name);
    }
    if (buffer != NULL && error == NULL) {
        GFile *file = g_file_new_for_path(save->path);
        /* Replace only after encoding succeeds. GIO atomically commits the
         * complete file and checks that it was not edited during cropping. */
        save->undo = crop_file_undo_new(file, save->path, save->etag, buffer, length, &error);
        if (save->undo != NULL)
            g_file_replace_contents(file, buffer, length, save->etag, FALSE,
                                     G_FILE_CREATE_NONE, &save->undo->etag, cancel, &error);
        g_object_unref(file);
    }
    g_free(buffer);
    if (error != NULL) g_task_return_error(task, error);
    else g_task_return_boolean(task, TRUE);
}

static void
crop_save_done(GObject *object, GAsyncResult *result, gpointer data)
{
    (void)object;
    (void)data;
    GTask *task = G_TASK(result);
    CropSave *save = g_task_get_task_data(task);
    Viewer *viewer = save->viewer;
    GError *error = NULL;
    gboolean success = g_task_propagate_boolean(task, &error);
    viewer->crop_saving = FALSE;
    if (viewer->closing) {
        crop_file_history_clear(viewer);
        g_clear_error(&error);
        return;
    }
    gtk_widget_set_sensitive(viewer->crop_toolbar, TRUE);
    gtk_widget_set_cursor(GTK_WIDGET(viewer->canvas), NULL);
    if (success) {
        crop_file_history_clear(viewer);
        viewer->crop_file_undo = g_steal_pointer(&save->undo);
        crop_finish(viewer, FALSE);
        viewer_cancel_frame_animation(viewer);
        viewer_set_frame_texture(viewer, save->image);
        viewer->canvas->rotation = 0;
        viewer->canvas->flip_horizontal = FALSE;
        viewer->fit_mode = TRUE;
        viewer_canvas_resized(viewer);
        viewer_update_info(viewer, save->width, save->height);
        viewer_load_current(viewer);
        viewer_toast(viewer, "Image saved");
    } else {
        viewer_toast(viewer, error != NULL ? error->message : "Failed to save image");
    }
    g_clear_error(&error);
}

static void
crop_apply(Viewer *viewer)
{
    if (!viewer->crop_active || viewer->crop_saving)
        return;
    crop_stop_view(viewer);
    CropSave *save = g_new0(CropSave, 1);
    save->viewer = viewer;
    save->path = g_strdup(viewer->current_path);
    save->etag = g_strdup(viewer->crop_etag);
    save->operations = g_ptr_array_ref(viewer->crop_operations);
    int iw = gdk_pixbuf_get_width(viewer->crop_source), ih = gdk_pixbuf_get_height(viewer->crop_source);
    save->x = CLAMP((int)lround(viewer->crop_x), 0, iw - 1);
    save->y = CLAMP((int)lround(viewer->crop_y), 0, ih - 1);
    save->width = CLAMP((int)lround(viewer->crop_width), 1, iw - save->x);
    save->height = CLAMP((int)lround(viewer->crop_height), 1, ih - save->y);
    /* Saving only reads these pixels; editing/navigation are locked until
     * completion. Keep the source alive, including on an encoding error.
     * A mutable view also avoids get_pixels() copying a read-only parent. */
    int stride = gdk_pixbuf_get_rowstride(viewer->crop_source);
    int channels = gdk_pixbuf_get_n_channels(viewer->crop_source);
    const guchar *pixels = gdk_pixbuf_read_pixels(viewer->crop_source) +
        (gsize)save->y * stride + (gsize)save->x * channels;
    save->image = gdk_pixbuf_new_from_data((guchar *)pixels, GDK_COLORSPACE_RGB,
        gdk_pixbuf_get_has_alpha(viewer->crop_source), 8, save->width, save->height,
        stride, crop_pixels_unref, g_object_ref(viewer->crop_source));
    viewer->crop_saving = TRUE;
    gtk_widget_set_sensitive(viewer->crop_toolbar, FALSE);
    gtk_widget_set_cursor_from_name(GTK_WIDGET(viewer->canvas), "wait");
    GTask *task = g_task_new(viewer->window, NULL, crop_save_done, NULL);
    g_task_set_task_data(task, save, crop_save_free);
    g_task_run_in_thread(task, crop_save_worker);
    g_object_unref(task);
}
