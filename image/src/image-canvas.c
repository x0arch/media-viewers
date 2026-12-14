static void
image_canvas_finalize(GObject *object)
{
    ImageCanvas *canvas = (ImageCanvas *)object;
    g_clear_pointer(&canvas->surface, cairo_surface_destroy);
    g_clear_object(&canvas->texture);
    G_OBJECT_CLASS(image_canvas_parent_class)->finalize(object);
}

static void
image_canvas_snapshot(GtkWidget *widget, GtkSnapshot *snapshot)
{
    ImageCanvas *canvas = (ImageCanvas *)widget;
    int width = gtk_widget_get_width(widget);
    int height = gtk_widget_get_height(widget);
    graphene_rect_t bounds = GRAPHENE_RECT_INIT(0, 0, width, height);

    if (canvas->background.alpha > 0.0001f)
        gtk_snapshot_append_color(snapshot, &canvas->background, &bounds);

    if (canvas->texture == NULL)
        return;

    GdkTexture *texture = canvas->texture;
    cairo_surface_t *surface = canvas->surface;

    int image_width = canvas->source_width;
    int image_height = canvas->source_height;
    double tx = width / 2.0 + canvas->pan_x;
    double ty = height / 2.0 + canvas->pan_y;
    double device_scale = gtk_widget_get_scale_factor(widget);
    double sampling_x = image_width * canvas->scale * device_scale /
                        gdk_texture_get_width(texture);
    double sampling_y = image_height * canvas->scale * device_scale /
                        gdk_texture_get_height(texture);
    /* Enlarge original pixels without interpolation, including fractional
     * zoom. Keep a reduced preview smooth until its full texture is ready. */
    gboolean nearest = g_object_get_data(G_OBJECT(texture), IMAGE_SVG_DATA) == NULL &&
        sampling_x >= 1.0 && sampling_y >= 1.0 &&
        ((sampling_x < 1.00001 && sampling_y < 1.00001) ||
         (gdk_texture_get_width(texture) == image_width &&
          gdk_texture_get_height(texture) == image_height));
    gboolean pixel_scale = nearest &&
        fabs(sampling_x - round(sampling_x)) < .00001 &&
        fabs(sampling_y - round(sampling_y)) < .00001;
    if (pixel_scale && fabs(canvas->rotation / 90.0 - round(canvas->rotation / 90.0)) < .00001) {
        gboolean sideways = ((int)lround(canvas->rotation / 90.0) % 2) != 0;
        double physical_width = (sideways ? image_height : image_width) * canvas->scale * device_scale;
        double physical_height = (sideways ? image_width : image_height) * canvas->scale * device_scale;
        tx = (round(tx * device_scale - physical_width / 2) + physical_width / 2) / device_scale;
        ty = (round(ty * device_scale - physical_height / 2) + physical_height / 2) / device_scale;
    }
    graphene_point_t point;

    gboolean cropping = canvas->viewer != NULL && canvas->viewer->crop_active;
    GtkSnapshot *destination = snapshot;
    if (cropping) snapshot = gtk_snapshot_new();

    if (surface != NULL) {
        /* Keep the converted pixels with the texture. Converting the whole
         * original again on every pan/zoom frame costs more than painting
         * the visible part of the image. */
        cairo_t *cr = gtk_snapshot_append_cairo(snapshot, &bounds);
        cairo_translate(cr, tx, ty);
        cairo_rotate(cr, canvas->rotation * G_PI / 180.0);
        if (canvas->flip_horizontal) cairo_scale(cr, -1, 1);
        cairo_scale(cr, image_width * canvas->scale / gdk_texture_get_width(texture),
                        image_height * canvas->scale / gdk_texture_get_height(texture));
        cairo_translate(cr, -gdk_texture_get_width(texture) / 2.0,
                            -gdk_texture_get_height(texture) / 2.0);
        cairo_set_source_surface(cr, surface, 0, 0);
        cairo_filter_t cairo_filter = nearest ? CAIRO_FILTER_NEAREST :
            (sampling_x < 1.0 || sampling_y < 1.0 ? CAIRO_FILTER_GOOD : CAIRO_FILTER_BILINEAR);
        cairo_pattern_set_filter(cairo_get_source(cr), cairo_filter);
        cairo_paint(cr);
        cairo_destroy(cr);
        if (cropping) {
            crop_append_image(canvas->viewer, destination, snapshot);
            crop_snapshot(canvas->viewer, destination);
        }
        return;
    }

    gtk_snapshot_save(snapshot);

    point = GRAPHENE_POINT_INIT((float)tx, (float)ty);
    gtk_snapshot_translate(snapshot, &point);
    gtk_snapshot_rotate(snapshot, (float)canvas->rotation);
    if (canvas->flip_horizontal)
        gtk_snapshot_scale(snapshot, -1.0f, 1.0f);
    bounds = GRAPHENE_RECT_INIT(
        (float)(-image_width * canvas->scale / 2.0),
        (float)(-image_height * canvas->scale / 2.0),
        (float)(image_width * canvas->scale),
        (float)(image_height * canvas->scale));
    GskScalingFilter filter = nearest ? GSK_SCALING_FILTER_NEAREST :
        (sampling_x < 1.0 || sampling_y < 1.0 ? GSK_SCALING_FILTER_TRILINEAR : GSK_SCALING_FILTER_LINEAR);
    gtk_snapshot_append_scaled_texture(snapshot, texture, filter, &bounds);

    gtk_snapshot_restore(snapshot);
    if (cropping) {
        crop_append_image(canvas->viewer, destination, snapshot);
        crop_snapshot(canvas->viewer, destination);
    }
}

static void
image_canvas_measure(GtkWidget *widget,
                     GtkOrientation orientation,
                     int for_size,
                     int *minimum,
                     int *natural,
                     int *minimum_baseline,
                     int *natural_baseline)
{
    (void)widget;
    (void)for_size;
    *minimum = 1;
    *natural = orientation == GTK_ORIENTATION_HORIZONTAL ? 960 : 640;
    *minimum_baseline = -1;
    *natural_baseline = -1;
}

static void
image_canvas_size_allocate(GtkWidget *widget, int width, int height, int baseline)
{
    GTK_WIDGET_CLASS(image_canvas_parent_class)->size_allocate(widget, width, height, baseline);
    ImageCanvas *canvas = (ImageCanvas *)widget;
    int factor = gtk_widget_get_scale_factor(widget);
    gboolean changed = width != canvas->allocated_width || height != canvas->allocated_height ||
        factor != canvas->allocated_scale;
    canvas->allocated_width = width;
    canvas->allocated_height = height;
    canvas->allocated_scale = factor;
    if (canvas->viewer != NULL && changed)
        viewer_canvas_resized(canvas->viewer);
}

static void
image_canvas_class_init(ImageCanvasClass *klass)
{
    GObjectClass *object_class = G_OBJECT_CLASS(klass);
    GtkWidgetClass *widget_class = GTK_WIDGET_CLASS(klass);

    object_class->finalize = image_canvas_finalize;
    widget_class->snapshot = image_canvas_snapshot;
    widget_class->measure = image_canvas_measure;
    widget_class->size_allocate = image_canvas_size_allocate;
}

static void
image_canvas_init(ImageCanvas *canvas)
{
    canvas->scale = 1.0;
    gdk_rgba_parse(&canvas->background, APP_BACKGROUND);
    gtk_widget_set_overflow(GTK_WIDGET(canvas), GTK_OVERFLOW_HIDDEN);
    gtk_widget_set_focusable(GTK_WIDGET(canvas), TRUE);
    gtk_widget_set_hexpand(GTK_WIDGET(canvas), TRUE);
    gtk_widget_set_vexpand(GTK_WIDGET(canvas), TRUE);
}

static void
image_surface_free_bytes(void *data)
{
    g_bytes_unref(data);
}

static GdkTexture *
image_texture_prepare(GdkTexture *texture)
{
    if (g_strcmp0(g_getenv("GSK_RENDERER"), "cairo") != 0 ||
        g_object_get_data(G_OBJECT(texture), "image-cairo-surface") != NULL)
        return g_object_ref(texture);
    int width = gdk_texture_get_width(texture), height = gdk_texture_get_height(texture);
    int stride = cairo_format_stride_for_width(CAIRO_FORMAT_ARGB32, width);
    guint8 *pixels = g_malloc_n(height, stride);
    gdk_texture_download(texture, pixels, stride);
    GBytes *bytes = g_bytes_new_take(pixels, (gsize)height * stride);
    GdkTexture *converted = gdk_memory_texture_new(width, height, GDK_MEMORY_DEFAULT, bytes, stride);
    cairo_surface_t *surface = cairo_image_surface_create_for_data(pixels, CAIRO_FORMAT_ARGB32,
                                                                   width, height, stride);
    static cairo_user_data_key_t pixel_owner;
    cairo_surface_set_user_data(surface, &pixel_owner, g_bytes_ref(bytes), image_surface_free_bytes);
    g_object_set_data_full(G_OBJECT(converted), "image-cairo-surface", surface,
                           (GDestroyNotify)cairo_surface_destroy);
    g_bytes_unref(bytes);
    return converted;
}

static GdkPixbuf *
fast_apply_orientation(GdkPixbuf *pixbuf)
{
    const char *opt = gdk_pixbuf_get_option(pixbuf, "orientation");
    if (opt == NULL || (opt[0] == '1' && opt[1] == '\0'))
        return g_object_ref(pixbuf);
    GdkPixbuf *oriented = gdk_pixbuf_apply_embedded_orientation(pixbuf);
    return oriented != NULL ? oriented : g_object_ref(pixbuf);
}

typedef struct {
    GBytes *bytes;
    GdkMemoryFormat format;
    int width;
    int height;
    gsize stride;
} ImageMemoryBacking;

static void
image_memory_backing_free(gpointer data)
{
    ImageMemoryBacking *backing = data;
    g_bytes_unref(backing->bytes);
    g_free(backing);
}

static void
image_texture_attach_backing(GdkTexture *texture, GBytes *bytes,
                             GdkMemoryFormat format, int width, int height,
                             gsize stride)
{
    ImageMemoryBacking *backing = g_new(ImageMemoryBacking, 1);
    backing->bytes = g_bytes_ref(bytes);
    backing->format = format;
    backing->width = width;
    backing->height = height;
    backing->stride = stride;
    g_object_set_data_full(G_OBJECT(texture), "image-memory-backing",
                           backing, image_memory_backing_free);
}

static GdkTexture *
image_texture_from_pixbuf(GdkPixbuf *pixbuf, gboolean immutable)
{
    int width = gdk_pixbuf_get_width(pixbuf);
    int height = gdk_pixbuf_get_height(pixbuf);
    int stride = gdk_pixbuf_get_rowstride(pixbuf);
    gboolean has_alpha = gdk_pixbuf_get_has_alpha(pixbuf);
    /* Static pixels stay immutable for their entire lifetime. Keep their
     * owner alive instead of copying mutable pixbuf storage into GBytes.
     * Animation iterators can overwrite their pixels: snapshot those. */
    GBytes *bytes = immutable ?
        g_bytes_new_with_free_func(gdk_pixbuf_read_pixels(pixbuf),
            gdk_pixbuf_get_byte_length(pixbuf), g_object_unref, g_object_ref(pixbuf)) :
        gdk_pixbuf_read_pixel_bytes(pixbuf);
    GdkMemoryFormat fmt = has_alpha ? GDK_MEMORY_R8G8B8A8 : GDK_MEMORY_R8G8B8;
    GdkTexture *source = gdk_memory_texture_new(width, height, fmt, bytes, stride);
    image_texture_attach_backing(source, bytes, fmt, width, height, (gsize)stride);
    if (immutable)
        g_object_set_data(G_OBJECT(source), "image-source-pixbuf", pixbuf);
    g_bytes_unref(bytes);
    GdkTexture *prepared = image_texture_prepare(source);
    ImageSvg *svg = g_object_get_data(G_OBJECT(pixbuf), IMAGE_SVG_DATA);
    if (svg != NULL)
        g_object_set_data_full(G_OBJECT(prepared), IMAGE_SVG_DATA, image_svg_ref(svg), image_svg_unref);
    g_object_unref(source);
    return prepared;
}

typedef struct {
    char *path;
    GStatBuf stat;
} ImageTextureFile;

static gboolean
image_file_stat_equal(const GStatBuf *a, const GStatBuf *b)
{
    return a->st_dev == b->st_dev && a->st_ino == b->st_ino &&
        a->st_size == b->st_size &&
        a->st_mtim.tv_sec == b->st_mtim.tv_sec &&
        a->st_mtim.tv_nsec == b->st_mtim.tv_nsec &&
        a->st_ctim.tv_sec == b->st_ctim.tv_sec &&
        a->st_ctim.tv_nsec == b->st_ctim.tv_nsec;
}

static void
image_texture_file_free(gpointer data)
{
    ImageTextureFile *file = data;
    g_free(file->path);
    g_free(file);
}

static void
image_texture_mark_file(GdkTexture *texture, const char *path, const GStatBuf *stat)
{
    if (stat == NULL) return;
    ImageTextureFile *file = g_new(ImageTextureFile, 1);
    file->path = g_strdup(path);
    file->stat = *stat;
    g_object_set_data_full(G_OBJECT(texture), "image-source-file", file, image_texture_file_free);
}

static GdkPixbuf *
image_texture_reuse_pixels(GdkTexture *texture, const char *path)
{
    ImageTextureFile *file = g_object_get_data(G_OBJECT(texture), "image-source-file");
    GdkPixbuf *pixbuf = g_object_get_data(G_OBJECT(texture), "image-source-pixbuf");
    GStatBuf st;
    if (file == NULL || pixbuf == NULL || g_strcmp0(file->path, path) != 0 ||
        g_stat(path, &st) != 0 || !image_file_stat_equal(&st, &file->stat))
        return NULL;
    return g_object_ref(pixbuf);
}

static GdkTexture *
image_texture_rewrap(GdkTexture *texture)
{
    if (texture == NULL)
        return NULL;
    GdkTexture *fresh = NULL;
    ImageMemoryBacking *backing = g_object_get_data(G_OBJECT(texture), "image-memory-backing");
    if (backing != NULL) {
        fresh = gdk_memory_texture_new(backing->width, backing->height,
                                       backing->format, backing->bytes, backing->stride);
        image_texture_attach_backing(fresh, backing->bytes, backing->format,
                                     backing->width, backing->height, backing->stride);
    } else {
        int width = gdk_texture_get_width(texture);
        int height = gdk_texture_get_height(texture);
        gsize stride = (gsize)width * 4;
        guint8 *pixels = g_malloc_n((gsize)height, stride);
        gdk_texture_download(texture, pixels, stride);
        GBytes *bytes = g_bytes_new_take(pixels, (gsize)height * stride);
        fresh = gdk_memory_texture_new(width, height, GDK_MEMORY_DEFAULT, bytes, stride);
        image_texture_attach_backing(fresh, bytes, GDK_MEMORY_DEFAULT, width, height, stride);
        g_bytes_unref(bytes);
    }
    ImageSvg *svg = g_object_get_data(G_OBJECT(texture), IMAGE_SVG_DATA);
    if (svg != NULL)
        g_object_set_data_full(G_OBJECT(fresh), IMAGE_SVG_DATA,
                               image_svg_ref(svg), image_svg_unref);
    GdkPixbuf *pixbuf = g_object_get_data(G_OBJECT(texture), "image-source-pixbuf");
    if (pixbuf != NULL && backing != NULL)
        g_object_set_data(G_OBJECT(fresh), "image-source-pixbuf", pixbuf);
    ImageTextureFile *file = g_object_get_data(G_OBJECT(texture), "image-source-file");
    if (file != NULL)
        image_texture_mark_file(fresh, file->path, &file->stat);
    return fresh;
}

static void
image_canvas_refresh_gpu_textures(ImageCanvas *canvas)
{
    if (canvas == NULL || canvas->texture == NULL)
        return;
    if (canvas->surface != NULL || g_strcmp0(g_getenv("GSK_RENDERER"), "cairo") == 0)
        return;
    GdkTexture *fresh = image_texture_rewrap(canvas->texture);
    if (fresh != NULL) {
        g_set_object(&canvas->texture, fresh);
        g_object_unref(fresh);
    }
}

static void
image_canvas_set_texture(ImageCanvas *canvas, GdkTexture *texture,
                         int source_width, int source_height)
{
    /* Cache and canvas share the same immutable pixels, including Cairo's
     * prepared surface. Revisiting an image does not convert/copy it again. */
    GdkTexture *prepared = texture != NULL ? image_texture_prepare(texture) : NULL;
    g_clear_pointer(&canvas->surface, cairo_surface_destroy);
    g_set_object(&canvas->texture, prepared);
    cairo_surface_t *surface = prepared != NULL ?
        g_object_get_data(G_OBJECT(prepared), "image-cairo-surface") : NULL;
    if (surface != NULL) canvas->surface = cairo_surface_reference(surface);
    g_clear_object(&prepared);
    canvas->source_width = source_width;
    canvas->source_height = source_height;
    gtk_widget_queue_draw(GTK_WIDGET(canvas));
}
