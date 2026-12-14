static gboolean
jpeg_dimensions(const char *path, int *width, int *height)
{
    FILE *file = fopen(path, "rb");
    if (file == NULL)
        return FALSE;
    gboolean found = FALSE;
    if (fgetc(file) != 0xff || fgetc(file) != 0xd8)
        goto done;
    for (guint segments = 0; segments < 4096; segments++) {
        int prefix = fgetc(file);
        if (prefix != 0xff)
            break;
        int marker;
        do {
            marker = fgetc(file);
        } while (marker == 0xff);
        if (marker < 0 || marker == 0xda || marker == 0xd9 || marker == 0)
            break;
        if (marker == 1 || (marker >= 0xd0 && marker <= 0xd8))
            continue;
        int high = fgetc(file), low = fgetc(file);
        if (high < 0 || low < 0)
            break;
        int length = (high << 8) | low;
        if (length < 2)
            break;
        gboolean sof = marker >= 0xc0 && marker <= 0xcf &&
                        marker != 0xc4 && marker != 0xc8 && marker != 0xcc;
        if (sof && length >= 8) {
            unsigned char dimensions[5];
            if (fread(dimensions, 1, sizeof(dimensions), file) != sizeof(dimensions))
                break;
            *height = (dimensions[1] << 8) | dimensions[2];
            *width = (dimensions[3] << 8) | dimensions[4];
            found = *width > 0 && *height > 0;
            break;
        }
        if (fseek(file, length - 2, SEEK_CUR) != 0)
            break;
    }
done:
    fclose(file);
    return found;
}

static void
early_target_ready(LoadRequest *request)
{
    if (!request->early) return;
    g_mutex_lock(&request->target_lock);
    while (!request->target_ready)
        g_cond_wait(&request->target_cond, &request->target_lock);
    g_mutex_unlock(&request->target_lock);
}

static void
load_image_worker(GTask *task,
                  gpointer source_object,
                  gpointer task_data,
                  GCancellable *cancellable)
{
    (void)source_object;
    (void)cancellable;
    LoadRequest *request = task_data;
    GError *error = NULL;
    request->have_stat = g_stat(request->path, &request->file_stat) == 0;
    const char *extension = strrchr(request->path, '.');
    if (extension != NULL &&
        (g_ascii_strcasecmp(extension, ".svg") == 0 || g_ascii_strcasecmp(extension, ".svgz") == 0)) {
        request->preview_only = TRUE;
        if (request->svg == NULL)
            request->svg = image_svg_open(request->path, &error);
        GdkPixbuf *pixbuf = NULL;
        if (request->svg != NULL) {
            request->source_width = request->svg->width;
            request->source_height = request->svg->height;
            double scale = request->preserve_view ? request->svg_scale :
                image_svg_initial_scale(request->svg, request->target_width, request->target_height);
            pixbuf = image_svg_render(request->svg, scale, &error);
        }
        if (pixbuf != NULL) g_task_return_pointer(task, pixbuf, g_object_unref);
        else g_task_return_error(task, error);
        return;
    }
    /* The initial decode starts before monitor geometry exists. On the current
     * Glycin backend JPEG scaling also follows decoding, so it can use the
     * common still-image path below without waiting for GTK first. */
    if (!request->early && !request->preserve_view && extension != NULL &&
        (g_ascii_strcasecmp(extension, ".jpg") == 0 ||
         g_ascii_strcasecmp(extension, ".jpeg") == 0 ||
         g_ascii_strcasecmp(extension, ".jpe") == 0) &&
        jpeg_dimensions(request->path, &request->source_width, &request->source_height)) {
        if (request->prefetch && (guint64)request->source_width * request->source_height * 4 >
                                 IMAGE_PREFETCH_DECODE_LIMIT) {
            g_task_return_new_error(task, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED,
                                     "Image too large for preload");
            return;
        }
        request->preview_only = TRUE;
        GdkPixbuf *preview = gdk_pixbuf_new_from_file_at_scale(request->path,
                                                              MIN(request->target_width, request->source_width),
                                                              MIN(request->target_height, request->source_height),
                                                              TRUE, &error);
        if (preview == NULL)
            g_task_return_error(task, error);
        else
            g_task_return_pointer(task, preview, g_object_unref);
        return;
    }
    if (request->prefetch) {
        int width = 0, height = 0;
        if (gdk_pixbuf_get_file_info(request->path, &width, &height) == NULL ||
            (guint64)width * height * 4 > IMAGE_PREFETCH_DECODE_LIMIT) {
            g_task_return_new_error(task, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED,
                                     "Image preload skipped");
            return;
        }
    }
    GdkPixbufAnimation *animation =
        gdk_pixbuf_animation_new_from_file(request->path, &error);

    /* Decode while GTK starts, then use the actual monitor size for the same
     * compact preview as a regular load. No guessed viewport or second decode. */
    early_target_ready(request);
    if (request->cancelled) {
        g_clear_object(&animation);
        g_clear_error(&error);
        g_task_return_new_error(task, G_IO_ERROR, G_IO_ERROR_CANCELLED, "Cancelled startup load");
        return;
    }
    if (animation != NULL && !request->preserve_view &&
        gdk_pixbuf_animation_is_static_image(animation)) {
        GdkPixbuf *source = gdk_pixbuf_animation_get_static_image(animation);
        int width = gdk_pixbuf_get_width(source), height = gdk_pixbuf_get_height(source);
        if (width > request->target_width * 5 / 4 || height > request->target_height * 5 / 4) {
            /* PNG and other still formats previously uploaded the full image
             * and resized it on the GTK thread 250 ms later. Prepare the same
             * compact view in the worker and release the full decode before
             * presentation. Zoom/crop/clipboard still use original pixels. */
            GdkPixbuf *oriented = fast_apply_orientation(source);
            width = gdk_pixbuf_get_width(oriented);
            height = gdk_pixbuf_get_height(oriented);
            double scale = MIN(1.0, MIN((double)request->target_width / width,
                                       (double)request->target_height / height));
            GdkPixbuf *preview = gdk_pixbuf_scale_simple(oriented,
                MAX(1, (int)lround(width * scale)), MAX(1, (int)lround(height * scale)),
                GDK_INTERP_BILINEAR);
            if (preview != NULL) {
                gdk_pixbuf_copy_options(oriented, preview);
                gdk_pixbuf_remove_option(preview, "orientation");
                request->preview_only = TRUE;
                request->source_width = width;
                request->source_height = height;
                g_object_unref(oriented);
                g_object_unref(animation);
                g_task_return_pointer(task, preview, g_object_unref);
                return;
            }
            g_object_unref(oriented);
        }
    }
    if (animation == NULL)
        g_task_return_error(task, error);
    else
        g_task_return_pointer(task, animation, g_object_unref);
}

static void
load_image_finished(GObject *source_object, GAsyncResult *result, gpointer user_data)
{
    (void)source_object;
    Viewer *viewer = user_data;
    GTask *task = G_TASK(result);
    LoadRequest *request = g_task_get_task_data(task);
    GError *error = NULL;
    gpointer loaded = g_task_propagate_pointer(task, &error);
    GdkPixbufAnimation *animation = request->preview_only ? NULL : loaded;
    GdkPixbuf *preview = request->preview_only ? loaded : NULL;
    viewer->load_running = FALSE;
    gboolean current = !request->prefetch && request->serial == viewer->load_serial;
    gboolean preserve_view = request->preserve_view;
    if (request->svg != NULL && preserve_view && current) {
        viewer->svg_render_scale = viewer->pending_load != NULL && viewer->pending_load->svg != NULL ?
            viewer->pending_load->svg_scale : 0;
        /* A completed zoom must not replace a crop preview. */
        if (viewer->crop_active)
            current = FALSE;
        if (current && preview != NULL) {
            GdkTexture *texture = image_texture_from_pixbuf(preview, TRUE);
            image_texture_mark_file(texture, request->path,
                                    request->have_stat ? &request->file_stat : NULL);
            image_canvas_set_texture(viewer->canvas, texture, request->source_width, request->source_height);
            g_object_unref(texture);
            g_object_unref(preview);
            viewer_request_full_resolution(viewer, viewer->zoom_target);
            viewer_continue_loads(viewer);
            return;
        }
    }
    if (loaded != NULL && request->prefetch && viewer->pending_load != NULL &&
        g_str_equal(request->path, viewer->pending_load->path) &&
        (!viewer->pending_load->preserve_view || !request->preview_only)) {
        preserve_view = viewer->pending_load->preserve_view;
        g_clear_pointer(&viewer->pending_load, load_request_free);
        current = TRUE;
    }
    if (!current && !request->prefetch) {
        g_clear_object(&animation);
        g_clear_object(&preview);
        g_clear_error(&error);
        viewer_continue_loads(viewer);
        return;
    }

    /* A failed/animated/oversized neighbour is not a cache entry. Without
     * this record continue_loads immediately starts the same job forever.
     * Retry after navigation, so repairing a file remains possible. */
    if (request->prefetch && !current) {
        if (viewer->prefetch_skipped == NULL)
            viewer->prefetch_skipped = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
        g_hash_table_add(viewer->prefetch_skipped, g_strdup(request->path));
    }

    if (preview != NULL) {
        int width = request->source_width;
        int height = request->source_height;
        const char *orientation = gdk_pixbuf_get_option(preview, "orientation");
        gint64 orientation_value = orientation != NULL ? g_ascii_strtoll(orientation, NULL, 10) : 1;
        if (orientation_value >= 5 && orientation_value <= 8) {
            int temporary = width;
            width = height;
            height = temporary;
        }
        GdkPixbuf *oriented = fast_apply_orientation(preview);
        ImageCacheEntry *entry = image_cache_store(viewer, request->path, oriented,
                                                  request->have_stat ? &request->file_stat : NULL,
                                                  width, height);
        if (current) {
            if (entry != NULL) {
                viewer_present_cached(viewer, entry);
            } else {
                ImageCacheEntry temporary = {.texture = image_texture_from_pixbuf(oriented, TRUE),
                                              .width = width, .height = height,
                                              .background = viewer_guess_background(oriented)};
                image_texture_mark_file(temporary.texture, request->path,
                                        request->have_stat ? &request->file_stat : NULL);
                viewer_present_cached(viewer, &temporary);
                g_object_unref(temporary.texture);
            }
            if (!viewer->benchmark_printed && g_getenv("FIV_BENCHMARK") != NULL) {
                g_printerr("image: first image ready in %.1f ms\n",
                           (g_get_monotonic_time() - viewer->process_started) / 1000.0);
                viewer->benchmark_printed = TRUE;
            }
        }
        g_object_unref(oriented);
        g_object_unref(preview);
        viewer_continue_loads(viewer);
        return;
    }

    if (!current && animation != NULL && gdk_pixbuf_animation_is_static_image(animation)) {
        GdkPixbuf *source = gdk_pixbuf_animation_get_static_image(animation);
        GdkPixbuf *oriented = fast_apply_orientation(source);
        ImageCacheEntry *entry = image_cache_store(viewer, request->path, oriented,
                                                  request->have_stat ? &request->file_stat : NULL,
                                                  0, 0);
        g_object_unref(oriented);
        if (entry != NULL && !current) {
            g_object_unref(animation);
            viewer_continue_loads(viewer);
            return;
        }
    }
    if (!current) {
        g_clear_object(&animation);
        g_clear_error(&error);
        viewer_continue_loads(viewer);
        return;
    }

    viewer_hide_spinner(viewer);

    if (animation == NULL) {
        if (preserve_view)
            viewer->full_load_serial = 0;
        g_free(viewer->last_error_message);
        viewer->last_error_message = g_strdup(error != NULL ? error->message : "unknown error");
        gtk_label_set_text(GTK_LABEL(viewer->empty_label), "Failed to open image");
        gtk_label_set_text(GTK_LABEL(viewer->empty_subtitle),
                           "Drag another file here or choose one manually");
        gtk_widget_set_visible(viewer->empty_label, TRUE);
        gtk_widget_set_visible(viewer->empty_subtitle, TRUE);
        gtk_widget_set_visible(viewer->empty_open_button, TRUE);
        gtk_widget_set_visible(viewer->empty_state, !viewer_has_image(viewer));
        viewer_show_controls(viewer);
        g_clear_error(&error);
        viewer_continue_loads(viewer);
        return;
    }

    viewer_cancel_frame_animation(viewer);
    viewer->displayed_serial = viewer->load_serial;
    viewer->pixbuf_animation = animation;

    GdkPixbuf *source_pixbuf;
    GdkPixbuf *display_pixbuf = NULL;
    if (gdk_pixbuf_animation_is_static_image(animation)) {
        source_pixbuf = gdk_pixbuf_animation_get_static_image(animation);
        display_pixbuf = fast_apply_orientation(source_pixbuf);
    } else {
        viewer->animation_iter = gdk_pixbuf_animation_get_iter(animation, NULL);
        source_pixbuf = gdk_pixbuf_animation_iter_get_pixbuf(viewer->animation_iter);
        display_pixbuf = g_object_ref(source_pixbuf);
    }

    viewer->automatic_background = viewer_guess_background(display_pixbuf);
    viewer_apply_background(viewer);
    viewer_set_frame_texture(viewer, display_pixbuf);
    if (viewer->animation_iter == NULL && request->have_stat)
        image_texture_mark_file(viewer->canvas->texture, request->path, &request->file_stat);
    if (!preserve_view)
        viewer_reset_view_for_image(viewer);
    else
        gtk_widget_queue_draw(GTK_WIDGET(viewer->canvas));
    viewer_show_controls(viewer);
    viewer_update_info(viewer,
                       gdk_pixbuf_get_width(display_pixbuf),
                       gdk_pixbuf_get_height(display_pixbuf));
    gtk_widget_set_visible(viewer->empty_state, FALSE);
    if (request->have_stat && gdk_pixbuf_animation_is_static_image(animation))
        viewer_cache_after_presentation(viewer, request->path, display_pixbuf, &request->file_stat);
    g_object_unref(display_pixbuf);

    if (viewer->animation_iter == NULL)
        g_clear_object(&viewer->pixbuf_animation);

    if (viewer->animation_iter != NULL)
        viewer_schedule_frame(viewer);

    if (!viewer->benchmark_printed && g_getenv("FIV_BENCHMARK") != NULL) {
        double milliseconds =
            (g_get_monotonic_time() - viewer->process_started) / 1000.0;
        g_printerr("image: first image ready in %.1f ms\n", milliseconds);
        viewer->benchmark_printed = TRUE;
    }
    viewer_continue_loads(viewer);
}
