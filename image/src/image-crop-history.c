/* Included by image.c. Rectangle history is tiny; encoded file history lives
 * in anonymous temporary files and disappears on close, including a crash. */
typedef struct {
    double x, y, width, height, ratio;
    int preset;
} CropSelection;

struct _CropFileUndo {
    FILE *before, *after;
    gsize before_size, after_size;
    char *path, *etag;
    gboolean undone;
};

static void
crop_file_undo_free(CropFileUndo *undo)
{
    if (undo == NULL) return;
    if (undo->before) fclose(undo->before);
    if (undo->after) fclose(undo->after);
    g_free(undo->path);
    g_free(undo->etag);
    g_free(undo);
}

static void
crop_file_history_clear(Viewer *viewer)
{
    g_clear_pointer(&viewer->crop_file_undo, crop_file_undo_free);
}

static void
crop_history_file_changed(Viewer *viewer, const char *path)
{
    if (viewer->crop_file_undo && g_strcmp0(viewer->crop_file_undo->path, path) != 0)
        crop_file_history_clear(viewer);
}

static FILE *
crop_history_snapshot(const char *bytes, gsize length, GError **error)
{
    FILE *file = tmpfile();
    if (file && fwrite(bytes, 1, length, file) == length && fflush(file) == 0)
        return file;
    int saved_errno = errno;
    if (file) fclose(file);
    g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                "Failed to prepare crop undo: %s", g_strerror(saved_errno));
    return NULL;
}

static CropFileUndo *
crop_file_undo_new(GFile *file, const char *path, const char *expected_etag,
                   const char *after, gsize after_size, GError **error)
{
    char *before = NULL, *etag = NULL;
    gsize before_size = 0;
    if (!g_file_load_contents(file, NULL, &before, &before_size, &etag, error)) return NULL;
    if (expected_etag && g_strcmp0(expected_etag, etag) != 0) {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_WRONG_ETAG,
                            "File modified by another program; crop was not saved");
        g_free(before);
        g_free(etag);
        return NULL;
    }
    g_free(etag);
    CropFileUndo *undo = g_new0(CropFileUndo, 1);
    undo->path = g_strdup(path);
    undo->before_size = before_size;
    undo->after_size = after_size;
    undo->before = crop_history_snapshot(before, before_size, error);
    g_free(before);
    if (undo->before) undo->after = crop_history_snapshot(after, after_size, error);
    if (!undo->after) {
        crop_file_undo_free(undo);
        return NULL;
    }
    return undo;
}

static void
crop_history_record(Viewer *viewer)
{
    CropSelection next = {viewer->crop_x, viewer->crop_y, viewer->crop_width,
                           viewer->crop_height, viewer->crop_ratio, 0};
    for (int i = 0; i < 4; i++)
        if (gtk_widget_has_css_class(viewer->crop_presets[i], "selected")) next.preset = i;
    if (!viewer->crop_history) {
        viewer->crop_history = g_array_new(FALSE, FALSE, sizeof(CropSelection));
        viewer->crop_history_index = 0;
    }
    GArray *history = viewer->crop_history;
    if (history->len) {
        CropSelection *prev = &g_array_index(history, CropSelection, viewer->crop_history_index);
        if (prev->x == next.x && prev->y == next.y && prev->width == next.width &&
            prev->height == next.height && prev->ratio == next.ratio && prev->preset == next.preset)
            return;
        g_array_set_size(history, viewer->crop_history_index + 1);
    }
    if (history->len == 128) g_array_remove_index(history, 0);
    g_array_append_val(history, next);
    viewer->crop_history_index = history->len - 1;
}

static void
crop_file_restore_worker(GTask *task, gpointer object, gpointer data, GCancellable *cancel)
{
    (void)object;
    Viewer *viewer = data;
    CropFileUndo *undo = viewer->crop_file_undo;
    FILE *snapshot = undo->undone ? undo->after : undo->before;
    gsize length = undo->undone ? undo->after_size : undo->before_size;
    char *buffer = g_try_malloc(MAX(length, 1));
    if (!buffer || fseeko(snapshot, 0, SEEK_SET) != 0 || fread(buffer, 1, length, snapshot) != length) {
        g_free(buffer);
        g_task_return_new_error(task, G_IO_ERROR, G_IO_ERROR_FAILED,
                                "Failed to read crop history");
        return;
    }
    GFile *file = g_file_new_for_path(undo->path);
    GError *error = NULL;
    char *etag = NULL;
    g_file_replace_contents(file, buffer, length, undo->etag, FALSE,
                             G_FILE_CREATE_NONE, &etag, cancel, &error);
    g_object_unref(file);
    g_free(buffer);
    if (error) {
        g_free(etag);
        g_task_return_error(task, error);
    } else g_task_return_pointer(task, etag, g_free);
}

static void
crop_file_restore_done(GObject *object, GAsyncResult *result, gpointer data)
{
    (void)object;
    Viewer *viewer = data;
    GError *error = NULL;
    char *etag = g_task_propagate_pointer(G_TASK(result), &error);
    viewer->crop_saving = FALSE;
    if (viewer->closing) {
        g_free(etag);
        g_clear_error(&error);
        crop_file_history_clear(viewer);
        return;
    }
    gtk_widget_set_cursor(GTK_WIDGET(viewer->canvas), NULL);
    if (error) {
        viewer_toast(viewer, error->message);
        g_clear_error(&error);
        g_free(etag);
        return;
    }
    CropFileUndo *undo = viewer->crop_file_undo;
    g_free(undo->etag);
    undo->etag = etag;
    undo->undone = !undo->undone;
    viewer_load_current(viewer);
    viewer_toast(viewer, undo->undone ? "Crop undone" : "Crop redone");
}

static void
crop_history_step(Viewer *viewer, gboolean redo)
{
    if (viewer->crop_saving || viewer->crop_drag_handle || viewer->closing) return;
    if (!viewer->crop_active) {
        CropFileUndo *undo = viewer->crop_file_undo;
        if (!undo || undo->undone != redo) return;
        if (viewer->load_running) return;
        gtk_popover_popdown(GTK_POPOVER(viewer->actions_popover));
        gtk_popover_popdown(GTK_POPOVER(viewer->info.popover));
        viewer->crop_saving = TRUE;
        gtk_widget_set_cursor_from_name(GTK_WIDGET(viewer->canvas), "wait");
        GTask *task = g_task_new(viewer->window, NULL, crop_file_restore_done, viewer);
        g_task_set_task_data(task, viewer, NULL);
        g_task_run_in_thread(task, crop_file_restore_worker);
        g_object_unref(task);
        return;
    }
    GArray *history = viewer->crop_history;
    if (!history || (redo ? viewer->crop_history_index + 1 >= history->len : viewer->crop_history_index == 0))
        return;
    crop_stop_view(viewer);
    if (redo) viewer->crop_history_index++;
    else viewer->crop_history_index--;
    CropSelection state = g_array_index(history, CropSelection, viewer->crop_history_index);
    crop_set_preset(viewer, state.preset);
    viewer->crop_x = state.x;
    viewer->crop_y = state.y;
    viewer->crop_width = state.width;
    viewer->crop_height = state.height;
    viewer->crop_ratio = state.ratio;
    crop_update(viewer);
    crop_layout(viewer);
    crop_schedule_fit(viewer);
}
