static void
replace_playlist(GPtrArray *paths)
{
    if (paths == NULL)
        return;
    if (paths->len == 0) {
        g_ptr_array_unref(paths);
        return;
    }
    if (video_startup_pending) {
        g_clear_pointer(&video_startup_paths, g_ptr_array_unref);
        video_startup_paths = paths;
        set_status(NULL, NULL, FALSE);
        return;
    }
    if (player.trim_saving) {
        g_clear_pointer(&player.pending_playlist, g_ptr_array_unref);
        player.pending_playlist = paths;
        trim_cancel();
        return;
    }
    if (player.trim_active)
        trim_cancel();
    if (player.crop_active)
        crop_cancel();
    player.playlist_serial++;
    if (player.playlist != NULL)
        g_ptr_array_unref(player.playlist);
    player.playlist = paths;
    player.current_index = 0;
    load_current();
    if (paths->len == 1)
        scan_video_directory(g_ptr_array_index(paths, 0));
}

static gboolean
is_audio_path(const char *path)
{
    const char *dot = strrchr(path, '.');
    static const char *extensions[] = {".mp3", ".flac", ".m4a", ".m4b", ".aac", ".wav", ".wave",
        ".ogg", ".oga", ".opus", ".aif", ".aiff", ".wma", ".mka", ".ape", ".wv", ".ac3", ".amr", NULL};
    for (guint i = 0; dot != NULL && extensions[i] != NULL; i++)
        if (g_ascii_strcasecmp(dot, extensions[i]) == 0) return TRUE;
    char *type = g_content_type_guess(path, NULL, 0, NULL);
    char *mime = type ? g_content_type_get_mime_type(type) : NULL;
    gboolean audio = mime && g_str_has_prefix(mime, "audio/");
    g_free(mime); g_free(type);
    return audio;
}

static gboolean
is_media_path(const char *path)
{
    if (is_audio_path(path)) return TRUE;
    const char *dot = strrchr(path, '.');
    static const char *extensions[] = {
        ".mp4", ".mkv", ".webm", ".mov", ".avi", ".m4v", ".mpg",
        ".mpeg", ".ts", ".mts", ".m2ts", ".ogv", ".ogg", ".flv", ".wmv",
        ".asf", ".vob", ".3gp", ".3g2", ".mxf", ".f4v", ".m2v", ".divx", NULL};
    for (guint i = 0; dot != NULL && extensions[i] != NULL; i++) {
        if (g_ascii_strcasecmp(dot, extensions[i]) == 0)
            return TRUE;
    }
    gboolean uncertain = FALSE;
    char *content_type = g_content_type_guess(path, NULL, 0, &uncertain);
    /* Telegram cache files may have no extension or end in .partial.
     * Ask GIO to inspect their contents, as the file manager does. Keep
     * the filename-only fast path for known formats during directory scans. */
    if (uncertain) {
        GFile *file = g_file_new_for_path(path);
        GFileInfo *info = g_file_query_info(file, G_FILE_ATTRIBUTE_STANDARD_CONTENT_TYPE,
                                          G_FILE_QUERY_INFO_NONE, NULL, NULL);
        if (info != NULL) {
            const char *detected = g_file_info_get_content_type(info);
            if (detected != NULL) {
                g_free(content_type);
                content_type = g_strdup(detected);
            }
            g_object_unref(info);
        }
        g_object_unref(file);
    }
    char *mime = content_type != NULL ? g_content_type_get_mime_type(content_type) : NULL;
    gboolean video = mime != NULL && g_str_has_prefix(mime, "video/");
    g_free(mime);
    g_free(content_type);
    return video;
}

typedef struct {
    char *path;
    guint serial;
} DirectoryScan;

static void
directory_scan_free(gpointer data)
{
    DirectoryScan *scan = data;
    g_free(scan->path);
    g_free(scan);
}

static void
directory_scan_worker(GTask *task, gpointer object, gpointer data, GCancellable *cancel)
{
    (void)object;
    (void)cancel;
    DirectoryScan *scan = data;
    GPtrArray *paths = g_ptr_array_new_with_free_func(g_free);
    char *directory = g_path_get_dirname(scan->path);
    DIR *d = opendir(directory);
    if (d != NULL) {
        struct dirent *ent;
        while ((ent = readdir(d)) != NULL) {
            if (ent->d_name[0] == '.') continue;
            if (ent->d_type != DT_REG && ent->d_type != DT_UNKNOWN && ent->d_type != DT_LNK) continue;
            char *path = g_build_filename(directory, ent->d_name, NULL);
            gboolean ok = FALSE;
            if (ent->d_type == DT_REG)
                ok = is_media_path(path);
            else if (is_media_path(path) && g_file_test(path, G_FILE_TEST_IS_REGULAR))
                ok = TRUE;
            /* Automatically discovered neighbours stay in the same media kind.
             * Explicitly opening several files may still create a mixed queue. */
            if (ok && is_audio_path(path) != is_audio_path(scan->path)) ok = FALSE;
            if (ok)
                g_ptr_array_add(paths, path);
            else
                g_free(path);
        }
        closedir(d);
    }
    gboolean found = FALSE;
    for (guint i = 0; i < paths->len; i++)
        found |= g_str_equal(scan->path, g_ptr_array_index(paths, i));
    if (!found) g_ptr_array_add(paths, g_strdup(scan->path));
    viewer_ui_sort_paths(paths);
    g_free(directory);
    video_trim_heap();
    g_task_return_pointer(task, paths, (GDestroyNotify)g_ptr_array_unref);
}

static void
directory_scan_done(GObject *object, GAsyncResult *result, gpointer data)
{
    (void)object;
    (void)data;
    DirectoryScan *scan = g_task_get_task_data(G_TASK(result));
    GPtrArray *paths = g_task_propagate_pointer(G_TASK(result), NULL);
    if (player.playbin == NULL || player.playlist_serial != scan->serial) {
        g_ptr_array_unref(paths);
        return;
    }
    for (guint i = 0; i < paths->len; i++) {
        if (g_str_equal(scan->path, g_ptr_array_index(paths, i))) {
            player.current_index = i;
            break;
        }
    }
    g_ptr_array_unref(player.playlist);
    player.playlist = paths;
    gtk_widget_set_sensitive(player.header.previous_button, !player.trim_active && player.current_index > 0);
    gtk_widget_set_sensitive(player.header.next_button, !player.trim_active && player.current_index + 1 < paths->len);
    audio_prefetch_neighbors();
}

static void
scan_video_directory(const char *path)
{
    DirectoryScan *scan = g_new0(DirectoryScan, 1);
    scan->path = g_strdup(path);
    scan->serial = player.playlist_serial;
    GTask *task = g_task_new(player.window, NULL, directory_scan_done, NULL);
    g_task_set_task_data(task, scan, directory_scan_free);
    g_task_run_in_thread(task, directory_scan_worker);
    g_object_unref(task);
}

static void
file_dialog_finished(GObject *source_object,
                     GAsyncResult *result,
                     gpointer user_data)
{
    (void)user_data;
    GError *error = NULL;
    GListModel *files =
        gtk_file_dialog_open_multiple_finish(GTK_FILE_DIALOG(source_object), result, &error);
    player.picker_open = FALSE;
    if (files != NULL) {
        GPtrArray *paths = g_ptr_array_new_with_free_func(g_free);
        guint count = g_list_model_get_n_items(files);
        for (guint i = 0; i < count; i++) {
            GFile *file = g_list_model_get_item(files, i);
            char *path = g_file_get_path(file);
            if (path != NULL && is_media_path(path))
                g_ptr_array_add(paths, path);
            else
                g_free(path);
            g_object_unref(file);
        }
        g_object_unref(files);
        replace_playlist(paths);
    } else if (error != NULL &&
               !g_error_matches(error, GTK_DIALOG_ERROR, GTK_DIALOG_ERROR_DISMISSED) &&
               !g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED)) {
        set_status("Failed to play video", error->message, TRUE);
    }
    g_clear_error(&error);
}

static void
open_dialog(void)
{
    if (player.picker_open)
        return;
    player.picker_open = TRUE;
    if (popover_is_open(player.settings_popover))
        gtk_popover_popdown(GTK_POPOVER(player.settings_popover));
    GtkFileDialog *dialog = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dialog, "Open Video or Track");
    GtkFileFilter *filter = gtk_file_filter_new();
    gtk_file_filter_set_name(filter, "Video and Audio");
    gtk_file_filter_add_mime_type(filter, "video/*");
    gtk_file_filter_add_mime_type(filter, "audio/*");
    GListStore *filters = g_list_store_new(GTK_TYPE_FILE_FILTER);
    g_list_store_append(filters, filter);
    gtk_file_dialog_set_filters(dialog, G_LIST_MODEL(filters));
    gtk_file_dialog_set_default_filter(dialog, filter);
    g_object_unref(filters);
    g_object_unref(filter);
    gtk_file_dialog_open_multiple(dialog,
                                  GTK_WINDOW(player.window),
                                  NULL,
                                  file_dialog_finished,
                                  NULL);
    g_object_unref(dialog);
}
