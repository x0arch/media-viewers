static gboolean
supported_filename(const char *name)
{
    const char *extension = strrchr(name, '.');
    if (extension == NULL || extension[1] == '\0')
        return FALSE;

    static const char *supported[] = {
        "png", "apng", "jpg", "jpeg", "jpe", "gif", "webp", "bmp",
        "tif", "tiff", "ico", "svg", "svgz", "avif", "heic", "heif",
        "jxl", "qoi", "dds", "exr", "tga", "ppm", "pgm", "pbm", "pnm",
        "xpm", "xbm", NULL,
    };

    for (guint i = 0; supported[i] != NULL; i++) {
        if (g_ascii_strcasecmp(extension + 1, supported[i]) == 0)
            return TRUE;
    }
    return FALSE;
}

static GPtrArray *
paths_for_single_file(const char *path, guint *selected_index)
{
    GPtrArray *paths = g_ptr_array_new_with_free_func(g_free);
    char *canonical = g_canonicalize_filename(path, NULL);
    char *directory = g_path_get_dirname(canonical);
    DIR *dir = opendir(directory);

    if (dir != NULL) {
        struct dirent *entry;
        while ((entry = readdir(dir)) != NULL) {
            if (entry->d_name[0] == '.')
                continue;
            if (!supported_filename(entry->d_name))
                continue;
            if (entry->d_type == DT_REG) {
                g_ptr_array_add(paths, g_build_filename(directory, entry->d_name, NULL));
            } else if (entry->d_type == DT_UNKNOWN || entry->d_type == DT_LNK) {
                char *candidate = g_build_filename(directory, entry->d_name, NULL);
                if (g_file_test(candidate, G_FILE_TEST_IS_REGULAR))
                    g_ptr_array_add(paths, candidate);
                else
                    g_free(candidate);
            }
        }
        closedir(dir);
    }

    if (paths->len == 0)
        g_ptr_array_add(paths, g_strdup(canonical));
    else
        viewer_ui_sort_paths(paths);

    *selected_index = 0;
    for (guint i = 0; i < paths->len; i++) {
        if (g_str_equal(g_ptr_array_index(paths, i), canonical)) {
            *selected_index = i;
            break;
        }
    }

    g_free(directory);
    g_free(canonical);
    return paths;
}

static void
viewer_update_navigation(Viewer *viewer)
{
    gboolean have_files = viewer->files != NULL && viewer->files->len > 0;
    gtk_widget_set_sensitive(viewer->header.previous_button,
                             have_files && viewer->file_index > 0);
    gtk_widget_set_sensitive(viewer->header.next_button,
                             have_files && viewer->file_index + 1 < viewer->files->len);
}

static void
viewer_set_single_path(Viewer *viewer, const char *path)
{
    if (viewer->crop_saving) {
        viewer_toast(viewer, "Wait for image save to finish");
        return;
    }
    guint index = 0;
    GPtrArray *paths = paths_for_single_file(path, &index);
    if (viewer->files != NULL)
        g_ptr_array_unref(viewer->files);
    viewer->files = paths;
    viewer->file_index = index;
    viewer_update_navigation(viewer);
    viewer_load_current(viewer);
}

static void
viewer_set_open_files(Viewer *viewer, GFile **files, int n_files)
{
    if (viewer->crop_saving) {
        viewer_toast(viewer, "Wait for image saving to finish");
        return;
    }
    if (n_files == 1) {
        char *path = g_file_get_path(files[0]);
        if (path != NULL) {
            viewer_set_single_path(viewer, path);
            g_free(path);
        } else {
            viewer_toast(viewer, "Only local files are supported");
        }
        return;
    }

    GPtrArray *paths = g_ptr_array_new_with_free_func(g_free);
    for (int i = 0; i < n_files; i++) {
        char *path = g_file_get_path(files[i]);
        if (path != NULL)
            g_ptr_array_add(paths, path);
    }
    if (paths->len == 0) {
        g_ptr_array_unref(paths);
        viewer_toast(viewer, "Only local files are supported");
        return;
    }

    if (viewer->files != NULL)
        g_ptr_array_unref(viewer->files);
    viewer->files = paths;
    viewer->file_index = 0;
    viewer_update_navigation(viewer);
    viewer_load_current(viewer);
}

static void
viewer_load_current(Viewer *viewer)
{
    if (viewer->crop_saving) return;
    if (viewer->crop_active)
        crop_cancel(viewer);
    if (viewer->files == NULL || viewer->files->len == 0)
        return;

    const char *path = g_ptr_array_index(viewer->files, viewer->file_index);
    crop_history_file_changed(viewer, path);
    g_free(viewer->current_path);
    viewer->current_path = g_strdup(path);
    viewer->load_serial++;
    if (viewer->svg_timeout != 0) {
        g_source_remove(viewer->svg_timeout);
        viewer->svg_timeout = 0;
    }
    viewer->svg_render_scale = 0;
    if (viewer->prefetch_skipped != NULL)
        g_hash_table_remove_all(viewer->prefetch_skipped);
    g_clear_pointer(&viewer->pending_load, load_request_free);
    viewer_cancel_frame_animation(viewer);

    char *basename = g_path_get_basename(path);
    gtk_label_set_text(GTK_LABEL(viewer->title_label), basename);
    gtk_window_set_title(GTK_WINDOW(viewer->window), basename);
    g_free(basename);

    ImageCacheEntry *entry = image_cache_lookup(viewer, path);
    if (entry != NULL) {
        viewer_update_navigation(viewer);
        viewer_present_cached(viewer, entry);
        viewer_prefetch_neighbor(viewer);
        return;
    }

    viewer_hide_spinner(viewer);
    viewer->spinner_timeout = g_timeout_add(120, viewer_show_spinner_delayed, viewer);
    gtk_widget_set_visible(viewer->empty_state, FALSE);
    viewer_update_navigation(viewer);
    viewer_show_controls(viewer);

    LoadRequest *request = g_new0(LoadRequest, 1);
    request->path = g_strdup(path);
    request->serial = viewer->load_serial;

    if (viewer->load_running)
        viewer->pending_load = request;
    else
        viewer_start_load(viewer, request);
}

static void
viewer_navigate(Viewer *viewer, int direction)
{
    if (viewer->crop_saving) return;
    if (viewer->files == NULL || viewer->files->len < 2 || direction == 0)
        return;
    if (direction < 0 && viewer->file_index == 0)
        return;
    if (direction > 0 && viewer->file_index + 1 >= viewer->files->len)
        return;

    viewer->last_nav_direction = direction < 0 ? -1 : 1;
    viewer->file_index = (guint)((int)viewer->file_index + (direction < 0 ? -1 : 1));
    viewer_load_current(viewer);
}

static void
viewer_rotate(Viewer *viewer, double angle)
{
    if (!viewer_has_image(viewer))
        return;

    double center_x = gtk_widget_get_width(GTK_WIDGET(viewer->canvas)) / 2.0;
    double center_y = gtk_widget_get_height(GTK_WIDGET(viewer->canvas)) / 2.0;
    double image_x;
    double image_y;
    viewer_screen_to_image(viewer, center_x, center_y, &image_x, &image_y);
    viewer_stop_zoom_animation(viewer);
    viewer->canvas->rotation =
        fmod(viewer->canvas->rotation + angle + 360.0, 360.0);

    if (viewer->fit_mode) {
        viewer->canvas->scale = viewer_fit_scale(viewer);
        viewer->zoom_target = viewer->canvas->scale;
        viewer->canvas->pan_x = 0.0;
        viewer->canvas->pan_y = 0.0;
    } else {
        viewer_apply_anchor(viewer,
                            viewer->canvas->scale,
                            image_x,
                            image_y,
                            center_x,
                            center_y);
        viewer->zoom_target = viewer->canvas->scale;
    }
    viewer_update_zoom_label(viewer);
    gtk_widget_queue_draw(GTK_WIDGET(viewer->canvas));
}

static void
viewer_toggle_fullscreen(Viewer *viewer)
{
    gboolean fullscreen = gtk_window_is_fullscreen(GTK_WINDOW(viewer->window));
    if (fullscreen)
        gtk_window_unfullscreen(GTK_WINDOW(viewer->window));
    else
        gtk_window_fullscreen(GTK_WINDOW(viewer->window));
    viewer_show_controls(viewer);
}

static void
viewer_fullscreen_changed(GObject *object, GParamSpec *pspec, gpointer user_data)
{
    (void)object;
    (void)pspec;
    Viewer *viewer = user_data;
    const char *icon = gtk_window_is_fullscreen(GTK_WINDOW(viewer->window))
                           ? "view-restore-symbolic"
                           : "view-fullscreen-symbolic";
    gtk_image_set_from_icon_name(GTK_IMAGE(viewer->fullscreen_image), icon);
}

static void
viewer_toggle_info(Viewer *viewer)
{
    gtk_popover_popdown(GTK_POPOVER(viewer->actions_popover));
    if (gtk_widget_get_mapped(viewer->info.popover))
        gtk_popover_popdown(GTK_POPOVER(viewer->info.popover));
    else
        gtk_popover_popup(GTK_POPOVER(viewer->info.popover));
    viewer_show_controls(viewer);
}

static void
viewer_copy_image(Viewer *viewer)
{
    if (!viewer_has_image(viewer))
        return;
    GdkClipboard *clipboard = gtk_widget_get_clipboard(viewer->window);
    GdkTexture *texture = g_object_ref(viewer->canvas->texture);
    if (gdk_texture_get_width(texture) != viewer->canvas->source_width ||
        gdk_texture_get_height(texture) != viewer->canvas->source_height) {
        GError *error = NULL;
        GdkPixbuf *source = gdk_pixbuf_new_from_file(viewer->current_path, &error);
        if (source == NULL) {
            viewer_toast(viewer, error != NULL ? error->message : "Failed to open image");
            g_clear_error(&error);
            g_object_unref(texture);
            return;
        }
        GdkPixbuf *oriented = fast_apply_orientation(source);
        g_object_unref(texture);
        texture = image_texture_from_pixbuf(oriented, TRUE);
        g_object_unref(oriented);
        g_object_unref(source);
    }
    gdk_clipboard_set_texture(clipboard, texture);
    g_object_unref(texture);
    viewer_toast(viewer, "Image copied");
}

static void
file_dialog_finished(GObject *source_object, GAsyncResult *result, gpointer user_data)
{
    Viewer *viewer = user_data;
    GError *error = NULL;
    GFile *file = gtk_file_dialog_open_finish(GTK_FILE_DIALOG(source_object), result, &error);
    viewer->picker_open = FALSE;

    if (file != NULL) {
        char *path = g_file_get_path(file);
        if (path != NULL) {
            viewer_set_single_path(viewer, path);
            g_free(path);
        }
        g_object_unref(file);
    } else if (error != NULL && !g_error_matches(error, GTK_DIALOG_ERROR, GTK_DIALOG_ERROR_DISMISSED) &&
               !g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED)) {
        viewer_toast(viewer, error->message);
    }
    g_clear_error(&error);
}

static void
viewer_open_dialog(Viewer *viewer)
{
    if (viewer->picker_open)
        return;
    viewer->picker_open = TRUE;

    GtkFileDialog *dialog = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dialog, "Open Image");

    GtkFileFilter *filter = gtk_file_filter_new();
    gtk_file_filter_set_name(filter, "Images");
    gtk_file_filter_add_mime_type(filter, "image/*");
    GListStore *filters = g_list_store_new(GTK_TYPE_FILE_FILTER);
    g_list_store_append(filters, filter);
    gtk_file_dialog_set_filters(dialog, G_LIST_MODEL(filters));
    gtk_file_dialog_set_default_filter(dialog, filter);
    g_object_unref(filters);
    g_object_unref(filter);

    gtk_file_dialog_open(dialog,
                         GTK_WINDOW(viewer->window),
                         NULL,
                         file_dialog_finished,
                         viewer);
    g_object_unref(dialog);
}
