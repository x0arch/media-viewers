static void
cancel_early_load(void)
{
    if (early_request == NULL) return;
    LoadRequest *request = early_request;
    early_request = NULL;
    g_mutex_lock(&request->target_lock);
    request->cancelled = TRUE;
    request->target_ready = TRUE;
    g_cond_signal(&request->target_cond);
    g_mutex_unlock(&request->target_lock);
}

static gboolean
early_release_unused_memory(gpointer data)
{
    (void)data;
    /* Release free startup allocations once, after the image is installed. */
    viewer_trim_heap();
    return G_SOURCE_REMOVE;
}

static void
early_load_finished(GObject *source, GAsyncResult *result, gpointer data)
{
    (void)data;
    LoadRequest *request = g_task_get_task_data(G_TASK(result));
    if (request->early_viewer != NULL) {
        load_image_finished(source, result, request->early_viewer);
        g_idle_add_full(G_PRIORITY_LOW, early_release_unused_memory, NULL, NULL);
    } else {
        gpointer loaded = g_task_propagate_pointer(G_TASK(result), NULL);
        if (loaded != NULL) g_object_unref(loaded);
    }
}

static void
prepare_initial_load(int argc, char **argv)
{
    if (argc != 2 || argv[1][0] == '-') return;
    GFile *file = g_file_new_for_commandline_arg(argv[1]);
    char *path = g_file_get_path(file);
    g_object_unref(file);
    if (path == NULL) return;
    const char *extension = strrchr(path, '.');
    if (extension == NULL ||
        (g_ascii_strcasecmp(extension, ".png") != 0 &&
         g_ascii_strcasecmp(extension, ".webp") != 0 &&
         g_ascii_strcasecmp(extension, ".jpg") != 0 &&
         g_ascii_strcasecmp(extension, ".jpeg") != 0 &&
         g_ascii_strcasecmp(extension, ".jpe") != 0)) {
        g_free(path);
        return;
    }
    LoadRequest *request = g_new0(LoadRequest, 1);
    request->path = path;
    request->early = TRUE;
    g_mutex_init(&request->target_lock);
    g_cond_init(&request->target_cond);
    early_request = request;
    GTask *task = g_task_new(NULL, NULL, early_load_finished, NULL);
    g_task_set_task_data(task, request, load_request_free);
    g_task_run_in_thread(task, load_image_worker);
    g_object_unref(task);
}

static void
viewer_start_load(Viewer *viewer, LoadRequest *request)
{
    int width, height;
    image_viewport_pixels(viewer, &width, &height);
    if (early_request != NULL) {
        if (!request->prefetch && !request->preserve_view &&
            g_str_equal(request->path, early_request->path)) {
            LoadRequest *prepared = early_request;
            early_request = NULL;
            g_mutex_lock(&prepared->target_lock);
            prepared->serial = request->serial;
            prepared->target_width = width;
            prepared->target_height = height;
            prepared->early_viewer = viewer;
            prepared->target_ready = TRUE;
            viewer->load_running = TRUE;
            g_cond_signal(&prepared->target_cond);
            g_mutex_unlock(&prepared->target_lock);
            load_request_free(request);
            return;
        }
        cancel_early_load();
    }
    request->target_width = width;
    request->target_height = height;
    viewer->load_running = TRUE;
    GTask *task = g_task_new(NULL, NULL, load_image_finished, viewer);
    g_task_set_task_data(task, request, load_request_free);
    g_task_run_in_thread(task, load_image_worker);
    g_object_unref(task);
}

static void
viewer_prefetch_neighbor(Viewer *viewer)
{
    if (viewer->load_running || viewer->files == NULL || viewer->files->len < 2)
        return;
    int first_dir = viewer->last_nav_direction < 0 ? -1 : 1;
    int dirs[2] = { first_dir, -first_dir };
    for (int i = 0; i < 2; i++) {
        int index = (int)viewer->file_index + dirs[i];
        if (index < 0 || index >= (int)viewer->files->len)
            continue;
        const char *path = g_ptr_array_index(viewer->files, index);
        if (viewer->prefetch_skipped != NULL && g_hash_table_contains(viewer->prefetch_skipped, path))
            continue;
        const char *extension = strrchr(path, '.');
        if (extension == NULL ||
            (g_ascii_strcasecmp(extension, ".jpg") != 0 &&
             g_ascii_strcasecmp(extension, ".jpeg") != 0 &&
             g_ascii_strcasecmp(extension, ".png") != 0 &&
             g_ascii_strcasecmp(extension, ".webp") != 0))
            continue;
        if (image_cache_lookup(viewer, path) != NULL)
            continue;
        LoadRequest *request = g_new0(LoadRequest, 1);
        request->path = g_strdup(path);
        request->serial = viewer->load_serial;
        request->prefetch = TRUE;
        viewer_start_load(viewer, request);
        return;
    }
    viewer_trim_heap();
}

static gboolean
viewer_render_svg(gpointer data)
{
    Viewer *viewer = data;
    viewer->svg_timeout = 0;
    if (!viewer_has_image(viewer) || viewer->current_path == NULL || viewer->crop_active ||
        viewer->displayed_serial != viewer->load_serial)
        return G_SOURCE_REMOVE;
    ImageSvg *svg = g_object_get_data(G_OBJECT(viewer->canvas->texture), IMAGE_SVG_DATA);
    if (svg == NULL) return G_SOURCE_REMOVE;
    ImageTextureFile *file = g_object_get_data(G_OBJECT(viewer->canvas->texture), "image-source-file");
    GStatBuf latest_stat;
    if (file != NULL && (g_stat(viewer->current_path, &latest_stat) != 0 ||
                        !image_file_stat_equal(&file->stat, &latest_stat))) {
        viewer_load_current(viewer);
        return G_SOURCE_REMOVE;
    }
    LoadRequest *request = g_new0(LoadRequest, 1);
    request->path = g_strdup(viewer->current_path);
    request->serial = viewer->load_serial;
    request->preserve_view = TRUE;
    request->svg = image_svg_ref(svg);
    request->svg_scale = viewer->svg_desired_scale;
    viewer->svg_render_scale = request->svg_scale;
    viewer->svg_render_serial = viewer->load_serial;
    if (viewer->load_running) {
        g_clear_pointer(&viewer->pending_load, load_request_free);
        viewer->pending_load = request;
    } else {
        viewer_start_load(viewer, request);
    }
    return G_SOURCE_REMOVE;
}

static void
viewer_request_svg_resolution(Viewer *viewer, double scale)
{
    ImageSvg *svg = g_object_get_data(G_OBJECT(viewer->canvas->texture), IMAGE_SVG_DATA);
    if (viewer->svg_render_serial != viewer->load_serial)
        viewer->svg_render_scale = 0;
    int factor = gtk_widget_get_scale_factor(GTK_WIDGET(viewer->canvas));
    double max_scale = image_svg_max_scale(svg);
    double display_scale = scale * factor;
    double wanted;
    if (viewer->fit_mode) {
        int viewport_w, viewport_h;
        image_viewport_pixels(viewer, &viewport_w, &viewport_h);
        wanted = MIN(MAX(display_scale, image_svg_initial_scale(svg, viewport_w, viewport_h)),
                     max_scale);
    } else {
        wanted = MIN(display_scale * 2.0, max_scale);
    }
    int width, height;
    image_svg_dimensions(svg, wanted, &width, &height);
    if (viewer->svg_timeout != 0) {
        g_source_remove(viewer->svg_timeout);
        viewer->svg_timeout = 0;
    }
    if ((gdk_texture_get_width(viewer->canvas->texture) >= width &&
         gdk_texture_get_height(viewer->canvas->texture) >= height) ||
        viewer->svg_render_scale >= wanted)
        return;
    /* Keep a little resolution ahead; coalesce wheel/pinch events, with
     * one running worker and at most one latest pending request. */
    viewer->svg_desired_scale = MIN(wanted * 1.15, image_svg_max_scale(svg));
    viewer->svg_timeout = g_timeout_add(90, viewer_render_svg, viewer);
}

static void
viewer_request_full_resolution(Viewer *viewer, double scale)
{
    if (viewer_has_image(viewer) && viewer->displayed_serial == viewer->load_serial &&
        !viewer->crop_active && g_object_get_data(G_OBJECT(viewer->canvas->texture), IMAGE_SVG_DATA) != NULL) {
        viewer_request_svg_resolution(viewer, scale);
        return;
    }
    if (!viewer_has_image(viewer) || viewer->current_path == NULL ||
        viewer->full_load_serial == viewer->load_serial ||
        viewer->displayed_serial != viewer->load_serial)
        return;
    if (gdk_texture_get_width(viewer->canvas->texture) >= viewer->canvas->source_width &&
        gdk_texture_get_height(viewer->canvas->texture) >= viewer->canvas->source_height)
        return;
    double available_scale = (double)gdk_texture_get_width(viewer->canvas->texture) /
                              viewer->canvas->source_width;
    if (scale * gtk_widget_get_scale_factor(GTK_WIDGET(viewer->canvas)) <= available_scale + .001)
        return;
    viewer->full_load_serial = viewer->load_serial;
    LoadRequest *request = g_new0(LoadRequest, 1);
    request->path = g_strdup(viewer->current_path);
    request->serial = viewer->load_serial;
    request->preserve_view = TRUE;
    if (viewer->load_running) {
        g_clear_pointer(&viewer->pending_load, load_request_free);
        viewer->pending_load = request;
    } else {
        viewer_start_load(viewer, request);
    }
}
