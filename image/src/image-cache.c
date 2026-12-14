static void
load_request_free(gpointer data)
{
    LoadRequest *request = data;
    if (request->early) {
        g_cond_clear(&request->target_cond);
        g_mutex_clear(&request->target_lock);
    }
    g_free(request->path);
    g_clear_pointer(&request->svg, image_svg_unref);
    g_free(request);
}

static void viewer_prefetch_neighbor(Viewer *viewer);
static void viewer_start_load(Viewer *viewer, LoadRequest *request);

static void
image_cache_entry_free(ImageCacheEntry *entry)
{
    g_free(entry->path);
    g_object_unref(entry->texture);
    g_free(entry);
}

static ImageCacheEntry *
image_cache_lookup(Viewer *viewer, const char *path)
{
    for (GList *link = viewer->texture_cache.head; link != NULL; link = link->next) {
        ImageCacheEntry *entry = link->data;
        if (!g_str_equal(entry->path, path))
            continue;
        GStatBuf file_stat;
        if (g_stat(path, &file_stat) != 0 || !image_file_stat_equal(&file_stat, &entry->stat)) {
            viewer->cache_bytes -= entry->bytes;
            g_queue_delete_link(&viewer->texture_cache, link);
            image_cache_entry_free(entry);
            return NULL;
        }
        g_queue_unlink(&viewer->texture_cache, link);
        g_queue_push_head_link(&viewer->texture_cache, link);
        return entry;
    }
    return NULL;
}

static void
image_viewport_pixels(Viewer *viewer, int *width, int *height)
{
    int factor = gtk_widget_get_scale_factor(GTK_WIDGET(viewer->canvas));
    *width = gtk_widget_get_width(GTK_WIDGET(viewer->canvas)) * factor;
    *height = gtk_widget_get_height(GTK_WIDGET(viewer->canvas)) * factor;
    if (*width > 1 && *height > 1) return;
    /* The first load can precede Wayland's initial window allocation. A
     * fixed 1280x720 guess made the preview too small for a maximized window
     * and immediately triggered a needless full-resolution decode. */
    *width = *height = 0;
    GListModel *monitors = gdk_display_get_monitors(gtk_widget_get_display(viewer->window));
    for (guint i = 0; i < g_list_model_get_n_items(monitors); i++) {
        GdkMonitor *monitor = g_list_model_get_item(monitors, i);
        GdkRectangle geometry;
        gdk_monitor_get_geometry(monitor, &geometry);
        int scale = gdk_monitor_get_scale_factor(monitor);
        *width = MAX(*width, geometry.width * scale);
        *height = MAX(*height, geometry.height * scale);
        g_object_unref(monitor);
    }
    if (*width <= 1 || *height <= 1) { *width = 1280; *height = 720; }
}

static void
image_preview_dimensions(Viewer *viewer, int width, int height,
                          int *preview_width, int *preview_height)
{
    int available_width, available_height;
    image_viewport_pixels(viewer, &available_width, &available_height);
    /* Avoid downscaling images close to viewport size (e.g. 2560x1440 screenshots
     * in a padded window) to prevent flicker and redundant decodes. */
    if (width <= available_width * 5 / 4 && height <= available_height * 5 / 4) {
        *preview_width = width;
        *preview_height = height;
        return;
    }
    double scale = MIN(1.0, MIN((double)available_width / width,
                               (double)available_height / height));
    *preview_width = MAX(1, (int)lround(width * scale));
    *preview_height = MAX(1, (int)lround(height * scale));
}

static ImageCacheEntry *
image_cache_store(Viewer *viewer, const char *path, GdkPixbuf *pixbuf,
                  const GStatBuf *decoded_stat, int source_width, int source_height)
{
    int width = gdk_pixbuf_get_width(pixbuf);
    int height = gdk_pixbuf_get_height(pixbuf);
    ImageSvg *svg = g_object_get_data(G_OBJECT(pixbuf), IMAGE_SVG_DATA);
    int preview_width, preview_height;
    if (svg != NULL) {
        preview_width = width;
        preview_height = height;
    } else {
        image_preview_dimensions(viewer, width, height, &preview_width, &preview_height);
    }
    gboolean cairo = g_strcmp0(g_getenv("GSK_RENDERER"), "cairo") == 0;
    int channels = cairo || gdk_pixbuf_get_has_alpha(pixbuf) ? 4 : 3;
    guint64 stride = width == preview_width && height == preview_height && !cairo ?
        (guint64)gdk_pixbuf_get_rowstride(pixbuf) : ((guint64)preview_width * channels + 3) & ~3ULL;
    guint64 bytes = stride * preview_height;
    if (bytes > IMAGE_CACHE_LIMIT)
        return NULL;
    GStatBuf latest_stat;
    if (decoded_stat == NULL || g_stat(path, &latest_stat) != 0 ||
        !image_file_stat_equal(&latest_stat, decoded_stat))
        return NULL;
    ImageCacheEntry *existing = image_cache_lookup(viewer, path);
    if (existing != NULL)
        return existing;
    while (viewer->texture_cache.length >= IMAGE_CACHE_COUNT ||
           viewer->cache_bytes + bytes > IMAGE_CACHE_LIMIT) {
        GList *link = viewer->texture_cache.tail;
        while (link != NULL && viewer->current_path != NULL &&
               g_str_equal(((ImageCacheEntry *)link->data)->path, viewer->current_path))
            link = link->prev;
        if (link == NULL)
            return NULL;
        ImageCacheEntry *old = link->data;
        viewer->cache_bytes -= old->bytes;
        g_queue_delete_link(&viewer->texture_cache, link);
        image_cache_entry_free(old);
        viewer_trim_heap();
    }
    ImageCacheEntry *entry = g_new0(ImageCacheEntry, 1);
    entry->path = g_strdup(path);
    GdkPixbuf *preview = width == preview_width && height == preview_height
                             ? g_object_ref(pixbuf)
                             : gdk_pixbuf_scale_simple(pixbuf, preview_width, preview_height,
                                                       GDK_INTERP_BILINEAR);
    if (preview == NULL) {
        g_free(entry->path);
        g_free(entry);
        return NULL;
    }
    if (svg != NULL && preview != pixbuf)
        g_object_set_data_full(G_OBJECT(preview), IMAGE_SVG_DATA, image_svg_ref(svg), image_svg_unref);
    entry->texture = image_texture_from_pixbuf(preview, TRUE);
    image_texture_mark_file(entry->texture, path, decoded_stat);
    g_object_unref(preview);
    entry->width = source_width > 0 ? source_width : width;
    entry->height = source_height > 0 ? source_height : height;
    entry->background = viewer_guess_background(pixbuf);
    entry->stat = *decoded_stat;
    entry->bytes = bytes;
    viewer->cache_bytes += bytes;
    g_queue_push_head(&viewer->texture_cache, entry);
    return entry;
}

static void
viewer_hide_spinner(Viewer *viewer)
{
    if (viewer->spinner_timeout != 0) {
        g_source_remove(viewer->spinner_timeout);
        viewer->spinner_timeout = 0;
    }
    gtk_widget_set_visible(viewer->spinner, FALSE);
}

static gboolean
viewer_show_spinner_delayed(gpointer user_data)
{
    Viewer *viewer = user_data;
    viewer->spinner_timeout = 0;
    if (viewer->load_running && viewer->displayed_serial != viewer->load_serial) {
        gtk_widget_set_visible(viewer->spinner, TRUE);
        gtk_spinner_start(GTK_SPINNER(viewer->spinner));
    }
    return G_SOURCE_REMOVE;
}

static void
viewer_present_cached(Viewer *viewer, ImageCacheEntry *entry)
{
    viewer_cancel_frame_animation(viewer);
    viewer_hide_spinner(viewer);
    viewer->displayed_serial = viewer->load_serial;
    viewer->automatic_background = entry->background;
    viewer_apply_background(viewer);
    image_canvas_set_texture(viewer->canvas, entry->texture, entry->width, entry->height);
    viewer_reset_view_for_image(viewer);
    viewer_show_controls(viewer);
    viewer_update_info(viewer, entry->width, entry->height);
    gtk_widget_set_visible(viewer->empty_state, FALSE);
    viewer_request_full_resolution(viewer, viewer->canvas->scale);
}



static void
viewer_cache_after_presentation(Viewer *viewer, const char *path,
                                GdkPixbuf *pixbuf, const GStatBuf *file_stat)
{
    if (image_cache_lookup(viewer, path) != NULL)
        return;
    image_cache_store(viewer, path, pixbuf, file_stat, 0, 0);
    viewer_trim_heap();
}

static void
viewer_continue_loads(Viewer *viewer)
{
    if (viewer->pending_load != NULL) {
        LoadRequest *request = viewer->pending_load;
        viewer->pending_load = NULL;
        viewer_start_load(viewer, request);
    } else {
        viewer_prefetch_neighbor(viewer);
    }
}
