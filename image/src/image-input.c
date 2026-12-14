static gboolean
viewer_input_files(GFile **files, guint count, gpointer data)
{
    Viewer *viewer = data;
    GPtrArray *images = g_ptr_array_new();
    for (guint i = 0; i < count; i++) {
        char *path = g_file_get_path(files[i]);
        if (path != NULL && supported_filename(path) && g_file_test(path, G_FILE_TEST_IS_REGULAR))
            g_ptr_array_add(images, files[i]);
        g_free(path);
    }
    gboolean accepted = images->len > 0;
    if (accepted) viewer_set_open_files(viewer, (GFile **)images->pdata, images->len);
    g_ptr_array_unref(images);
    return accepted;
}

static void
viewer_input_message(const char *message, gpointer data)
{
    viewer_toast(data, message);
}

typedef struct {
    Viewer *viewer;
    GdkTexture *texture;
    char *path;
    guint serial;
} ClipboardImage;

static void
clipboard_path_remove(gpointer data)
{
    char *path = data;
    char *directory = g_path_get_dirname(path);
    g_unlink(path);
    g_rmdir(directory);
    g_free(directory);
    g_free(path);
}

static void
clipboard_image_free(gpointer data)
{
    ClipboardImage *image = data;
    g_object_unref(image->texture);
    if (image->path != NULL) clipboard_path_remove(image->path);
    g_free(image);
}

static void
clipboard_image_save(GTask *task, gpointer object, gpointer data, GCancellable *cancel)
{
    (void)object; (void)cancel;
    ClipboardImage *image = data;
    g_task_return_boolean(task, gdk_texture_save_to_png(image->texture, image->path));
}

static void
clipboard_image_ready(GObject *object, GAsyncResult *result, gpointer data)
{
    (void)data;
    ClipboardImage *image = g_task_get_task_data(G_TASK(result));
    Viewer *viewer = image->viewer;
    gboolean saved = g_task_propagate_boolean(G_TASK(result), NULL);
    if (gtk_widget_get_mapped(GTK_WIDGET(object)) && viewer->load_serial == image->serial) {
        if (saved && !viewer->crop_saving) {
            if (viewer->clipboard_paths == NULL)
                viewer->clipboard_paths = g_ptr_array_new_with_free_func(clipboard_path_remove);
            g_ptr_array_add(viewer->clipboard_paths, image->path);
            viewer_set_single_path(viewer, image->path);
            image->path = NULL;
        } else {
            viewer_toast(viewer, viewer->crop_saving ? "Wait for image saving to finish" :
                         "Failed to open image from clipboard");
        }
    }
    g_application_release(G_APPLICATION(viewer->app));
}

static gboolean
viewer_input_texture(GdkTexture *texture, gpointer data)
{
    Viewer *viewer = data;
    if (viewer->crop_saving) {
        viewer_toast(viewer, "Wait for image saving to finish");
        return TRUE;
    }
    char *directory = g_dir_make_tmp("image-clipboard-XXXXXX", NULL);
    if (directory == NULL) {
        viewer_toast(viewer, "Failed to create temporary image");
        return TRUE;
    }
    ClipboardImage *image = g_new0(ClipboardImage, 1);
    image->viewer = viewer;
    image->texture = g_object_ref(texture);
    image->path = g_build_filename(directory, "Clipboard image.png", NULL);
    image->serial = ++viewer->load_serial;
    g_free(directory);
    GTask *task = g_task_new(viewer->window, NULL, clipboard_image_ready, NULL);
    g_task_set_task_data(task, image, clipboard_image_free);
    g_application_hold(G_APPLICATION(viewer->app));
    g_task_run_in_thread(task, clipboard_image_save);
    g_object_unref(task);
    return TRUE;
}
