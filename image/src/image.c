#define _GNU_SOURCE 1
#define _DEFAULT_SOURCE 1
#define _POSIX_C_SOURCE 200809L
#include <gtk/gtk.h>
#include <gdk-pixbuf/gdk-pixbuf.h>
#include <glib/gstdio.h>
#include "viewer-ui.h"
#include "image-metadata.h"
#include "image-svg.h"

#include <dirent.h>
#include <errno.h>
#ifdef __GLIBC__
#include <malloc.h>
#endif
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static inline void
viewer_trim_heap(void)
{
#ifdef __GLIBC__
    malloc_trim(0);
#endif
}

#define APP_ID "io.github.x0arch.Image"
#define ZOOM_DURATION_US 200000
#define ZOOM_BUTTON_FACTOR 1.5
#define ZOOM_WHEEL_FACTOR 1.3
#define ZOOM_SURFACE_FACTOR 1.005
#define MAX_ZOOM 20.0
/* The themed window paints the backdrop once; the canvas must not stack alpha. */
#define APP_BACKGROUND "rgba(0,0,0,0)"
#define IMAGE_CACHE_LIMIT ((guint64)64 * 1024 * 1024)
#define IMAGE_PREFETCH_DECODE_LIMIT ((guint64)128 * 1024 * 1024)
#define IMAGE_CACHE_COUNT 3

typedef struct _Viewer Viewer;
typedef struct _CropFileUndo CropFileUndo;

typedef struct _ImageCanvas {
    GtkWidget parent_instance;
    GdkTexture *texture;
    cairo_surface_t *surface;
    int source_width;
    int source_height;
    int allocated_width, allocated_height, allocated_scale;
    Viewer *viewer;
    double scale;
    double pan_x;
    double pan_y;
    double rotation;
    gboolean flip_horizontal;
    GdkRGBA background;
} ImageCanvas;

typedef struct _ImageCanvasClass {
    GtkWidgetClass parent_class;
} ImageCanvasClass;

G_DEFINE_TYPE(ImageCanvas, image_canvas, GTK_TYPE_WIDGET)

enum {
    BACKGROUND_AUTO,
    BACKGROUND_DARK,
    BACKGROUND_LIGHT,
    BACKGROUND_TRANSPARENT,
};

typedef struct {
    char *path;
    guint serial;
    gboolean prefetch;
    gboolean preserve_view;
    gboolean preview_only;
    int target_width;
    int target_height;
    int source_width;
    int source_height;
    GStatBuf file_stat;
    gboolean have_stat;
    ImageSvg *svg;
    double svg_scale;
    /* Only the initial CLI load waits for GTK to supply its exact viewport. */
    gboolean early, target_ready, cancelled;
    GMutex target_lock;
    GCond target_cond;
    Viewer *early_viewer;
} LoadRequest;
static LoadRequest *early_request;

typedef struct {
    char *path;
    GdkTexture *texture;
    GdkRGBA background;
    GStatBuf stat;
    guint64 bytes;
    int width;
    int height;
} ImageCacheEntry;

typedef struct {
    Viewer *viewer;
    char *path;
    GdkPixbuf *pixbuf;
    GStatBuf stat;
} CacheRequest;

struct _Viewer {
    GtkApplication *app;
    GtkWidget *window;
    ImageCanvas *canvas;
    ViewerUiHeader header;
    ViewerUiInfoPopover info;
    GtkWidget *actions_popover;
    GtkWidget *transform_revealer;
    gboolean closing;
    GtkWidget *header_revealer;
    GtkWidget *toast_revealer;
    GtkWidget *spinner;
    GtkWidget *empty_state;
    GtkWidget *empty_label;
    GtkWidget *empty_subtitle;
    GtkWidget *empty_open_button;
    char *last_error_message;
    GtkWidget *title_label;
    GtkWidget *info_button;
    GtkWidget *toast_label;
    GtkWidget *fullscreen_image;

    GPtrArray *files;
    guint file_index;
    char *current_path;
    guint load_serial;
    guint displayed_serial;
    gboolean load_running;
    LoadRequest *pending_load;
    GQueue texture_cache;
    GHashTable *prefetch_skipped;
    guint64 cache_bytes;
    guint full_load_serial;
    guint deferred_cache_id;
    guint spinner_timeout;
    int last_nav_direction;
    guint svg_timeout;
    double svg_render_scale;
    double svg_desired_scale;
    guint svg_render_serial;

    GdkPixbufAnimation *pixbuf_animation;
    GdkPixbufAnimationIter *animation_iter;
    guint frame_timeout;

    gboolean fit_mode;
    double zoom_target;
    gboolean zoom_animating;
    gint64 zoom_started;
    double zoom_from;
    double zoom_to;
    double zoom_anchor_image_x;
    double zoom_anchor_image_y;
    double zoom_anchor_screen_x;
    double zoom_anchor_screen_y;
    gboolean zoom_anchor_valid;
    guint tick_id;

    gboolean pointer_inside;
    double pointer_x;
    double pointer_y;
    double drag_pan_x;
    double drag_pan_y;
    double pinch_base_scale;
    double pinch_anchor_image_x;
    double pinch_anchor_image_y;
    double pinch_anchor_screen_x;
    double pinch_anchor_screen_y;

    guint toast_timeout;
    guint controls_hide_timeout;
    int background_mode;
    GdkRGBA automatic_background;

    gint64 process_started;
    gboolean benchmark_printed;
    gboolean picker_open;
    gboolean info_control_click;

    GtkWidget *crop_toolbar;
    GtkWidget *crop_size_label;
    GtkWidget *crop_presets[4];
    GtkWidget *crop_transform_popover;
    GdkPixbuf *crop_source;
    GdkTexture *crop_original_texture;
    GPtrArray *crop_operations;
    char *crop_etag;
    double crop_x, crop_y, crop_width, crop_height;
    double crop_ratio;
    double crop_drag_x, crop_drag_y, crop_drag_width, crop_drag_height;
    double crop_drag_dx, crop_drag_dy;
    double crop_pointer_dx, crop_pointer_dy, crop_drag_start_x, crop_drag_start_y;
    double crop_edge_dx, crop_edge_dy;
    double crop_view_from_scale, crop_view_from_x, crop_view_from_y;
    double crop_view_to_scale, crop_view_to_x, crop_view_to_y;
    gint64 crop_view_started, crop_edge_time;
    guint crop_settle_timeout, crop_view_tick, crop_edge_tick;
    gboolean crop_focused;
    gboolean crop_outside_hidden;
    double crop_original_rotation, crop_original_scale;
    double crop_original_pan_x, crop_original_pan_y;
    int crop_original_width, crop_original_height;
    int crop_drag_handle;
    gboolean crop_original_flip, crop_original_fit;
    gboolean crop_active, crop_saving;
    GArray *crop_history;
    guint crop_history_index;
    CropFileUndo *crop_file_undo;
    GPtrArray *clipboard_paths;
    GdkToplevel *toplevel;
    gulong toplevel_state_handler;
    gboolean toplevel_suspended;
    guint focus_refresh_idle;
};

static Viewer *global_viewer;

static void viewer_canvas_resized(Viewer *viewer);
static void viewer_update_zoom_label(Viewer *viewer);
static void viewer_show_controls(Viewer *viewer);
static void viewer_open_dialog(Viewer *viewer);
static void viewer_load_current(Viewer *viewer);
static void viewer_request_full_resolution(Viewer *viewer, double scale);
static gboolean viewer_hide_controls(gpointer user_data);
static void crop_snapshot(Viewer *viewer, GtkSnapshot *snapshot);
static void crop_append_image(Viewer *viewer, GtkSnapshot *snapshot, GtkSnapshot *layer);
static void crop_layout(Viewer *viewer);
static void crop_cancel(Viewer *viewer);
static void crop_apply(Viewer *viewer);
static void crop_drag_begin(Viewer *viewer, double x, double y);
static void crop_drag_update(Viewer *viewer, double dx, double dy);
static void crop_pointer(Viewer *viewer, double x, double y);
static void crop_stop_view(Viewer *viewer);
static void crop_schedule_fit(Viewer *viewer);
static void crop_screen_rect(Viewer *viewer, double *x, double *y, double *w, double *h);
static void crop_history_record(Viewer *viewer);
static void crop_history_step(Viewer *viewer, gboolean redo);
static void crop_file_history_clear(Viewer *viewer);
static void crop_history_file_changed(Viewer *viewer, const char *path);
static void button_crop(GtkButton *button, gpointer data);

static double
clamp_double(double value, double lower, double upper)
{
    return MIN(MAX(value, lower), upper);
}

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

static gboolean
viewer_has_image(Viewer *viewer)
{
    return viewer->canvas->texture != NULL;
}

static void
viewer_unscaled_extents(Viewer *viewer, double *width, double *height)
{
    if (!viewer_has_image(viewer)) {
        *width = 1.0;
        *height = 1.0;
        return;
    }

    double image_width = viewer->canvas->source_width;
    double image_height = viewer->canvas->source_height;
    double radians = viewer->canvas->rotation * G_PI / 180.0;
    double cosine = fabs(cos(radians));
    double sine = fabs(sin(radians));

    *width = image_width * cosine + image_height * sine;
    *height = image_width * sine + image_height * cosine;
}

static double
viewer_fit_scale(Viewer *viewer)
{
    if (!viewer_has_image(viewer))
        return 1.0;

    int width = gtk_widget_get_width(GTK_WIDGET(viewer->canvas));
    int height = gtk_widget_get_height(GTK_WIDGET(viewer->canvas));
    if (width <= 1 || height <= 1)
        return 1.0;

    double image_width;
    double image_height;
    viewer_unscaled_extents(viewer, &image_width, &image_height);
    return MIN(1.0, MIN(width / image_width, height / image_height));
}

static double
viewer_max_zoom(Viewer *viewer)
{
    ImageSvg *svg = viewer_has_image(viewer) ?
        g_object_get_data(G_OBJECT(viewer->canvas->texture), IMAGE_SVG_DATA) : NULL;
    if (svg == NULL || viewer->crop_active)
        return MAX_ZOOM;
    double factor = gtk_widget_get_scale_factor(GTK_WIDGET(viewer->canvas));
    return MAX(viewer_fit_scale(viewer), MIN(MAX_ZOOM, image_svg_max_scale(svg) / factor));
}

static void
viewer_clamp_pan(Viewer *viewer)
{
    if (!viewer_has_image(viewer))
        return;

    int width = gtk_widget_get_width(GTK_WIDGET(viewer->canvas));
    int height = gtk_widget_get_height(GTK_WIDGET(viewer->canvas));
    double image_width;
    double image_height;
    viewer_unscaled_extents(viewer, &image_width, &image_height);
    image_width *= viewer->canvas->scale;
    image_height *= viewer->canvas->scale;

    double limit_x = MAX(0.0, (image_width - width) / 2.0);
    double limit_y = MAX(0.0, (image_height - height) / 2.0);

    viewer->canvas->pan_x = clamp_double(viewer->canvas->pan_x, -limit_x, limit_x);
    viewer->canvas->pan_y = clamp_double(viewer->canvas->pan_y, -limit_y, limit_y);
}

static void
viewer_screen_to_image(Viewer *viewer,
                       double screen_x,
                       double screen_y,
                       double *image_x,
                       double *image_y)
{
    double center_x = gtk_widget_get_width(GTK_WIDGET(viewer->canvas)) / 2.0;
    double center_y = gtk_widget_get_height(GTK_WIDGET(viewer->canvas)) / 2.0;
    double dx = screen_x - center_x - viewer->canvas->pan_x;
    double dy = screen_y - center_y - viewer->canvas->pan_y;
    double radians = viewer->canvas->rotation * G_PI / 180.0;
    double cosine = cos(radians);
    double sine = sin(radians);
    double scale = MAX(viewer->canvas->scale, 0.000001);

    *image_x = (cosine * dx + sine * dy) / scale;
    *image_y = (-sine * dx + cosine * dy) / scale;
}

static void
viewer_apply_anchor(Viewer *viewer,
                    double scale,
                    double image_x,
                    double image_y,
                    double screen_x,
                    double screen_y)
{
    double center_x = gtk_widget_get_width(GTK_WIDGET(viewer->canvas)) / 2.0;
    double center_y = gtk_widget_get_height(GTK_WIDGET(viewer->canvas)) / 2.0;
    double radians = viewer->canvas->rotation * G_PI / 180.0;
    double cosine = cos(radians);
    double sine = sin(radians);
    double rotated_x = (cosine * image_x - sine * image_y) * scale;
    double rotated_y = (sine * image_x + cosine * image_y) * scale;

    viewer->canvas->scale = scale;
    viewer->canvas->pan_x = screen_x - center_x - rotated_x;
    viewer->canvas->pan_y = screen_y - center_y - rotated_y;
    viewer_clamp_pan(viewer);
    viewer_update_zoom_label(viewer);
    gtk_widget_queue_draw(GTK_WIDGET(viewer->canvas));
}

static void
viewer_stop_zoom_animation(Viewer *viewer)
{
    viewer->zoom_animating = FALSE;
    viewer->zoom_anchor_valid = FALSE;
    if (viewer->tick_id != 0) {
        gtk_widget_remove_tick_callback(GTK_WIDGET(viewer->canvas), viewer->tick_id);
        viewer->tick_id = 0;
    }
}

static gboolean
viewer_animation_tick(GtkWidget *widget, GdkFrameClock *clock, gpointer user_data)
{
    (void)widget;
    Viewer *viewer = user_data;
    if (!viewer->zoom_animating) {
        viewer->tick_id = 0;
        return G_SOURCE_REMOVE;
    }

    gint64 now = gdk_frame_clock_get_frame_time(clock);
    double progress = (double)(now - viewer->zoom_started) / ZOOM_DURATION_US;
    progress = clamp_double(progress, 0.0, 1.0);
    double eased = 1.0 - pow(1.0 - progress, 3.0);
    double scale = viewer->zoom_from + (viewer->zoom_to - viewer->zoom_from) * eased;

    viewer_apply_anchor(viewer,
                        scale,
                        viewer->zoom_anchor_image_x,
                        viewer->zoom_anchor_image_y,
                        viewer->zoom_anchor_screen_x,
                        viewer->zoom_anchor_screen_y);

    if (progress >= 1.0) {
        viewer->zoom_animating = FALSE;
        viewer->zoom_anchor_valid = FALSE;
        viewer->canvas->scale = viewer->zoom_to;
        viewer->zoom_target = viewer->zoom_to;
        viewer_clamp_pan(viewer);
        viewer_update_zoom_label(viewer);
        gtk_widget_queue_draw(GTK_WIDGET(viewer->canvas));
        viewer->tick_id = 0;
        return G_SOURCE_REMOVE;
    }

    return G_SOURCE_CONTINUE;
}

static void
viewer_start_zoom(Viewer *viewer,
                  double requested_scale,
                  double screen_x,
                  double screen_y,
                  gboolean force_new_anchor,
                  gboolean animated)
{
    if (!viewer_has_image(viewer))
        return;

    double fit = viewer_fit_scale(viewer);
    double target = clamp_double(requested_scale, fit, viewer_max_zoom(viewer));
    viewer->fit_mode = target <= fit + 0.000001;
    if (viewer->fit_mode)
        target = fit;
    viewer_request_full_resolution(viewer, target);

    if (!animated) {
        viewer_stop_zoom_animation(viewer);
        double image_x;
        double image_y;
        viewer_screen_to_image(viewer, screen_x, screen_y, &image_x, &image_y);
        viewer_apply_anchor(viewer, target, image_x, image_y, screen_x, screen_y);
        viewer->zoom_target = target;
        return;
    }

    if (!viewer->zoom_anchor_valid || force_new_anchor) {
        viewer_screen_to_image(viewer,
                               screen_x,
                               screen_y,
                               &viewer->zoom_anchor_image_x,
                               &viewer->zoom_anchor_image_y);
        viewer->zoom_anchor_screen_x = screen_x;
        viewer->zoom_anchor_screen_y = screen_y;
        viewer->zoom_anchor_valid = TRUE;
    }

    viewer->zoom_from = viewer->canvas->scale;
    viewer->zoom_to = target;
    viewer->zoom_target = target;
    viewer->zoom_started = g_get_monotonic_time();
    viewer->zoom_animating = TRUE;

    if (viewer->tick_id == 0) {
        viewer->tick_id =
            gtk_widget_add_tick_callback(GTK_WIDGET(viewer->canvas),
                                         viewer_animation_tick,
                                         viewer,
                                         NULL);
    }
}

static void
viewer_zoom_at_pointer(Viewer *viewer, double factor, gboolean animated)
{
    double x = viewer->pointer_inside
                   ? viewer->pointer_x
                   : gtk_widget_get_width(GTK_WIDGET(viewer->canvas)) / 2.0;
    double y = viewer->pointer_inside
                   ? viewer->pointer_y
                   : gtk_widget_get_height(GTK_WIDGET(viewer->canvas)) / 2.0;
    viewer_start_zoom(viewer, viewer->zoom_target * factor, x, y, FALSE, animated);
}

static void
viewer_zoom_center(Viewer *viewer, double target)
{
    double x = gtk_widget_get_width(GTK_WIDGET(viewer->canvas)) / 2.0;
    double y = gtk_widget_get_height(GTK_WIDGET(viewer->canvas)) / 2.0;
    viewer_start_zoom(viewer, target, x, y, TRUE, TRUE);
}

static void
viewer_zoom_fit(Viewer *viewer)
{
    viewer->fit_mode = TRUE;
    viewer_zoom_center(viewer, viewer_fit_scale(viewer));
}

static void
viewer_zoom_actual(Viewer *viewer)
{
    viewer->fit_mode = FALSE;
    viewer_zoom_center(viewer, MAX(viewer_fit_scale(viewer), 1.0));
}

static void
viewer_update_zoom_label(Viewer *viewer)
{
    (void)viewer;
}

static void
viewer_canvas_resized(Viewer *viewer)
{
    if (!viewer_has_image(viewer))
        return;
    if (viewer->crop_active) {
        crop_layout(viewer);
        return;
    }

    if (viewer->fit_mode) {
        viewer_stop_zoom_animation(viewer);
        viewer->canvas->scale = viewer_fit_scale(viewer);
        viewer->zoom_target = viewer->canvas->scale;
        viewer->canvas->pan_x = 0.0;
        viewer->canvas->pan_y = 0.0;
    } else {
        if (g_object_get_data(G_OBJECT(viewer->canvas->texture), IMAGE_SVG_DATA) != NULL &&
            viewer->canvas->scale > viewer_max_zoom(viewer)) {
            viewer_stop_zoom_animation(viewer);
            viewer->canvas->scale = viewer_max_zoom(viewer);
            viewer->zoom_target = viewer->canvas->scale;
        }
        viewer_clamp_pan(viewer);
    }
    viewer_request_full_resolution(viewer, viewer->canvas->scale);
    viewer_update_zoom_label(viewer);
    gtk_widget_queue_draw(GTK_WIDGET(viewer->canvas));
}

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

static void
show_shortcuts(GtkButton *button, gpointer data)
{
    (void)button;
    Viewer *viewer = data;
    static const ViewerUiShortcut shortcuts[] = {
        {"Ctrl + O", "Open image"},
        {"Ctrl + V", "Paste image or file"},
        {"Drag & drop", "Open file in this window"},
        {"← / →", "Previous / next image"},
        {"Home / End", "First / last image"},
        {"+ / −", "Zoom in / out"},
        {"0", "Actual size (100%)"},
        {"F", "Fit to window"},
        {"F11", "Toggle fullscreen"},
        {"R / L", "Rotate right / left"},
        {"B", "Cycle background"},
        {"I", "File details (Ctrl+Click for actions)"},
        {"Ctrl + C", "Copy image"},
        {"Ctrl + Shift + C", "Copy file path"},
        {"Ctrl + L", "Reveal file in folder"},
        {"Ctrl + S", "Enter crop mode / save crop"},
        {"Ctrl + Z", "Undo crop"},
        {"Ctrl + Shift + Z", "Redo crop"},
        {"Enter / Esc", "Apply / cancel crop"},
        {"Q / Ctrl + W", "Close window"},
        {"F1", "Keyboard shortcuts"},
    };
    gtk_popover_popdown(GTK_POPOVER(viewer->actions_popover));
    gtk_popover_popdown(GTK_POPOVER(viewer->info.popover));
    viewer_ui_show_shortcuts(GTK_WINDOW(viewer->window), "Image", shortcuts, G_N_ELEMENTS(shortcuts));
}

static gboolean
on_key_pressed(GtkEventControllerKey *controller,
               guint keyval,
               guint keycode,
               GdkModifierType state,
               gpointer user_data)
{
    (void)controller;
    (void)keycode;
    Viewer *viewer = user_data;
    keyval = viewer_ui_shortcut_keyval(keyval);
    if (viewer_ui_shortcuts_key(GTK_WINDOW(viewer->window), keyval, state))
        return TRUE;
    if (viewer->crop_saving) return TRUE;
    gboolean control = (state & GDK_CONTROL_MASK) != 0;
    gboolean shift = (state & GDK_SHIFT_MASK) != 0;

    if (keyval == GDK_KEY_Escape && gtk_widget_get_mapped(viewer->actions_popover)) {
        gtk_popover_popdown(GTK_POPOVER(viewer->actions_popover));
        return TRUE;
    }

    if (keyval == GDK_KEY_F1) {
        show_shortcuts(NULL, viewer);
        return TRUE;
    }

    if (control && (keyval == GDK_KEY_v || keyval == GDK_KEY_V)) {
        viewer_ui_paste(viewer->window);
        return TRUE;
    }

    if (control && (keyval == GDK_KEY_z || keyval == GDK_KEY_Z)) {
        crop_history_step(viewer, shift);
        return TRUE;
    }

    if (viewer->crop_active) {
        if (keyval == GDK_KEY_Return || keyval == GDK_KEY_KP_Enter ||
            (control && (keyval == GDK_KEY_s || keyval == GDK_KEY_S)))
            crop_apply(viewer);
        else if (keyval == GDK_KEY_Escape)
            crop_cancel(viewer);
        else if (keyval == GDK_KEY_F11)
            viewer_toggle_fullscreen(viewer);
        return TRUE;
    }

    if (control && (keyval == GDK_KEY_s || keyval == GDK_KEY_S)) {
        button_crop(NULL, viewer);
        return TRUE;
    }

    if (control && (keyval == GDK_KEY_o || keyval == GDK_KEY_O)) {
        viewer_open_dialog(viewer);
        return TRUE;
    }
    if (control && (keyval == GDK_KEY_l || keyval == GDK_KEY_L)) {
        viewer_ui_info_reveal_file(&viewer->info);
        return TRUE;
    }
    if (control && (keyval == GDK_KEY_w || keyval == GDK_KEY_W ||
                    keyval == GDK_KEY_q || keyval == GDK_KEY_Q)) {
        gtk_window_close(GTK_WINDOW(viewer->window));
        return TRUE;
    }
    if (control && (keyval == GDK_KEY_c || keyval == GDK_KEY_C)) {
        if (shift && viewer->current_path != NULL) {
            gdk_clipboard_set_text(gtk_widget_get_clipboard(viewer->window),
                                   viewer->current_path);
            viewer_toast(viewer, "Path copied");
        } else {
            viewer_copy_image(viewer);
        }
        return TRUE;
    }

    switch (keyval) {
    case GDK_KEY_Escape:
        if (gtk_window_is_fullscreen(GTK_WINDOW(viewer->window)))
            viewer_toggle_fullscreen(viewer);
        else
            gtk_window_close(GTK_WINDOW(viewer->window));
        return TRUE;
    case GDK_KEY_F11:
        viewer_toggle_fullscreen(viewer);
        return TRUE;
    case GDK_KEY_plus:
    case GDK_KEY_equal:
    case GDK_KEY_KP_Add:
        viewer_zoom_at_pointer(viewer, ZOOM_BUTTON_FACTOR, TRUE);
        return TRUE;
    case GDK_KEY_minus:
    case GDK_KEY_KP_Subtract:
        viewer_zoom_at_pointer(viewer, 1.0 / ZOOM_BUTTON_FACTOR, TRUE);
        return TRUE;
    case GDK_KEY_0:
    case GDK_KEY_KP_0:
        viewer_zoom_actual(viewer);
        return TRUE;
    case GDK_KEY_f:
    case GDK_KEY_F:
        viewer_zoom_fit(viewer);
        return TRUE;
    case GDK_KEY_r:
    case GDK_KEY_R:
        viewer_rotate(viewer, 90.0);
        return TRUE;
    case GDK_KEY_l:
    case GDK_KEY_L:
        viewer_rotate(viewer, -90.0);
        return TRUE;
    case GDK_KEY_i:
    case GDK_KEY_I:
        viewer_toggle_info(viewer);
        return TRUE;
    case GDK_KEY_b:
    case GDK_KEY_B:
        viewer_cycle_background(viewer);
        return TRUE;
    case GDK_KEY_Left:
    case GDK_KEY_Page_Up:
    case GDK_KEY_BackSpace:
        viewer_navigate(viewer, -1);
        return TRUE;
    case GDK_KEY_Right:
    case GDK_KEY_Page_Down:
        viewer_navigate(viewer, 1);
        return TRUE;
    case GDK_KEY_Home:
        if (viewer->files != NULL && viewer->files->len > 0) {
            viewer->file_index = 0;
            viewer_load_current(viewer);
        }
        return TRUE;
    case GDK_KEY_End:
        if (viewer->files != NULL && viewer->files->len > 0) {
            viewer->file_index = viewer->files->len - 1;
            viewer_load_current(viewer);
        }
        return TRUE;
    case GDK_KEY_q:
    case GDK_KEY_Q:
        gtk_window_close(GTK_WINDOW(viewer->window));
        return TRUE;
    default:
        return FALSE;
    }
}

static gboolean
on_scroll(GtkEventControllerScroll *controller,
          double dx,
          double dy,
          gpointer user_data)
{
    Viewer *viewer = user_data;
    if (viewer->crop_active)
        return TRUE;
    if (!viewer_has_image(viewer))
        return TRUE;

    GdkModifierType state =
        gtk_event_controller_get_current_event_state(GTK_EVENT_CONTROLLER(controller));
    GdkDevice *device =
        gtk_event_controller_get_current_event_device(GTK_EVENT_CONTROLLER(controller));
    GdkInputSource source = device != NULL ? gdk_device_get_source(device) : GDK_SOURCE_MOUSE;
    GdkScrollUnit unit = gtk_event_controller_scroll_get_unit(controller);
    gboolean control = (state & GDK_CONTROL_MASK) != 0;
    gboolean shift = (state & GDK_SHIFT_MASK) != 0;

    if (source == GDK_SOURCE_TOUCHPAD && !control) {
        viewer_stop_zoom_animation(viewer);
        viewer->canvas->pan_x -= dx;
        viewer->canvas->pan_y -= dy;
        viewer_clamp_pan(viewer);
        gtk_widget_queue_draw(GTK_WIDGET(viewer->canvas));
        return TRUE;
    }

    if (source != GDK_SOURCE_TOUCHPAD && (control || shift)) {
        viewer_stop_zoom_animation(viewer);
        if (shift)
            viewer->canvas->pan_x -= dy * 56.0;
        else
            viewer->canvas->pan_y -= dy * 56.0;
        viewer_clamp_pan(viewer);
        gtk_widget_queue_draw(GTK_WIDGET(viewer->canvas));
        return TRUE;
    }

    double factor;
    gboolean animated;
    if (unit == GDK_SCROLL_UNIT_WHEEL) {
        factor = exp(-dy * log(ZOOM_WHEEL_FACTOR));
        animated = fabs(dy) >= 1.0;
    } else {
        factor = exp(-dy * log(ZOOM_SURFACE_FACTOR));
        animated = FALSE;
    }
    viewer_zoom_at_pointer(viewer, factor, animated);
    viewer_show_controls(viewer);
    return TRUE;
}

static void
on_motion(GtkEventControllerMotion *controller,
          double x,
          double y,
          gpointer user_data)
{
    (void)controller;
    Viewer *viewer = user_data;
    gboolean moved = !viewer->pointer_inside ||
                     x != viewer->pointer_x || y != viewer->pointer_y;
    viewer->pointer_inside = TRUE;
    viewer->pointer_x = x;
    viewer->pointer_y = y;
    if (moved)
        viewer_show_controls(viewer);
    if (viewer->crop_active)
        crop_pointer(viewer, x, y);
}

static void
on_enter(GtkEventControllerMotion *controller,
         double x,
         double y,
         gpointer user_data)
{
    on_motion(controller, x, y, user_data);
}

static void
on_leave(GtkEventControllerMotion *controller, gpointer user_data)
{
    (void)controller;
    Viewer *viewer = user_data;
    viewer->pointer_inside = FALSE;
}

static void
on_drag_begin(GtkGestureDrag *gesture, double x, double y, gpointer user_data)
{
    (void)x;
    (void)y;
    Viewer *viewer = user_data;
    guint button = gtk_gesture_single_get_current_button(GTK_GESTURE_SINGLE(gesture));
    if (button != GDK_BUTTON_PRIMARY && button != GDK_BUTTON_MIDDLE) {
        gtk_gesture_set_state(GTK_GESTURE(gesture), GTK_EVENT_SEQUENCE_DENIED);
        return;
    }
    if (viewer->crop_active) {
        if (viewer->crop_saving) {
            gtk_gesture_set_state(GTK_GESTURE(gesture), GTK_EVENT_SEQUENCE_DENIED);
            return;
        }
        crop_drag_begin(viewer, x, y);
        if (viewer->crop_drag_handle == 0)
            gtk_gesture_set_state(GTK_GESTURE(gesture), GTK_EVENT_SEQUENCE_DENIED);
        return;
    }
    viewer_stop_zoom_animation(viewer);
    viewer->drag_pan_x = viewer->canvas->pan_x;
    viewer->drag_pan_y = viewer->canvas->pan_y;
    gtk_widget_set_cursor_from_name(GTK_WIDGET(viewer->canvas), "grabbing");
}

static void
on_drag_update(GtkGestureDrag *gesture, double offset_x, double offset_y, gpointer user_data)
{
    (void)gesture;
    Viewer *viewer = user_data;
    if (viewer->crop_active) {
        crop_drag_update(viewer, offset_x, offset_y);
        return;
    }
    double previous_x = viewer->canvas->pan_x, previous_y = viewer->canvas->pan_y;
    viewer->canvas->pan_x = viewer->drag_pan_x + offset_x;
    viewer->canvas->pan_y = viewer->drag_pan_y + offset_y;
    viewer_clamp_pan(viewer);
    if (viewer->canvas->pan_x != previous_x || viewer->canvas->pan_y != previous_y)
        gtk_widget_queue_draw(GTK_WIDGET(viewer->canvas));
}

static void
on_drag_end(GtkGestureDrag *gesture, double offset_x, double offset_y, gpointer user_data)
{
    (void)gesture;
    (void)offset_x;
    (void)offset_y;
    Viewer *viewer = user_data;
    viewer->crop_drag_handle = 0;
    if (viewer->crop_active && !viewer->crop_saving) {
        crop_history_record(viewer);
        crop_schedule_fit(viewer);
    }
    gtk_widget_set_cursor(GTK_WIDGET(viewer->canvas), NULL);
}

static void
on_drag_cancel(GtkGesture *gesture, GdkEventSequence *sequence, gpointer user_data)
{
    (void)gesture;
    (void)sequence;
    Viewer *viewer = user_data;
    if (viewer->crop_edge_tick) {
        gtk_widget_remove_tick_callback(GTK_WIDGET(viewer->canvas), viewer->crop_edge_tick);
        viewer->crop_edge_tick = 0;
    }
    if (viewer->crop_drag_handle != 0) {
        viewer->crop_drag_handle = 0;
        if (viewer->crop_active && !viewer->crop_saving)
            crop_schedule_fit(viewer);
    }
    gtk_widget_set_cursor(GTK_WIDGET(viewer->canvas), NULL);
}

static void
on_click_pressed(GtkGestureClick *gesture,
                 int n_press,
                 double x,
                 double y,
                 gpointer user_data)
{
    (void)gesture;
    (void)x;
    (void)y;
    Viewer *viewer = user_data;
    if (n_press == 2 && !viewer->crop_active)
        viewer_toggle_fullscreen(viewer);
}

static void
on_pinch_begin(GtkGesture *gesture, GdkEventSequence *sequence, gpointer user_data)
{
    (void)sequence;
    Viewer *viewer = user_data;
    if (viewer->crop_active) {
        gtk_gesture_set_state(gesture, GTK_EVENT_SEQUENCE_DENIED);
        return;
    }
    if (!viewer_has_image(viewer))
        return;
    viewer_stop_zoom_animation(viewer);
    viewer->pinch_base_scale = viewer->canvas->scale;
    if (!gtk_gesture_get_bounding_box_center(gesture,
                                             &viewer->pinch_anchor_screen_x,
                                             &viewer->pinch_anchor_screen_y)) {
        viewer->pinch_anchor_screen_x =
            gtk_widget_get_width(GTK_WIDGET(viewer->canvas)) / 2.0;
        viewer->pinch_anchor_screen_y =
            gtk_widget_get_height(GTK_WIDGET(viewer->canvas)) / 2.0;
    }
    viewer_screen_to_image(viewer,
                           viewer->pinch_anchor_screen_x,
                           viewer->pinch_anchor_screen_y,
                           &viewer->pinch_anchor_image_x,
                           &viewer->pinch_anchor_image_y);
}

static void
on_pinch_scale(GtkGestureZoom *gesture, double scale_delta, gpointer user_data)
{
    (void)gesture;
    Viewer *viewer = user_data;
    if (viewer->crop_active)
        return;
    if (!viewer_has_image(viewer))
        return;

    double fit = viewer_fit_scale(viewer);
    double maximum = viewer_max_zoom(viewer);
    double target = viewer->pinch_base_scale * scale_delta;
    if (target < fit)
        target = fit * pow(MAX(target / fit, 0.01), 0.3);
    if (target > maximum)
        target = maximum * pow(target / maximum, 0.3);
    target = clamp_double(target, fit / 2.0, maximum * 2.0);
    if (g_object_get_data(G_OBJECT(viewer->canvas->texture), IMAGE_SVG_DATA) != NULL)
        target = MIN(target, maximum);
    viewer_request_full_resolution(viewer, target);

    viewer_apply_anchor(viewer,
                        target,
                        viewer->pinch_anchor_image_x,
                        viewer->pinch_anchor_image_y,
                        viewer->pinch_anchor_screen_x,
                        viewer->pinch_anchor_screen_y);
    viewer->zoom_target = target;
    viewer->fit_mode = FALSE;
}

static void
on_pinch_end(GtkGesture *gesture, GdkEventSequence *sequence, gpointer user_data)
{
    (void)gesture;
    (void)sequence;
    Viewer *viewer = user_data;
    if (viewer->crop_active)
        return;
    if (!viewer_has_image(viewer))
        return;
    double fit = viewer_fit_scale(viewer);
    double target = clamp_double(viewer->canvas->scale, fit, viewer_max_zoom(viewer));
    viewer_start_zoom(viewer,
                      target,
                      viewer->pinch_anchor_screen_x,
                      viewer->pinch_anchor_screen_y,
                      TRUE,
                      TRUE);
}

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

static void button_fullscreen(GtkButton *button, gpointer data)
{
    (void)button;
    viewer_toggle_fullscreen(data);
}

enum { CROP_LEFT = 1, CROP_RIGHT = 2, CROP_TOP = 4, CROP_BOTTOM = 8, CROP_MOVE = 16 };

static void
crop_update(Viewer *viewer)
{
    char *text = g_strdup_printf("%d × %d", (int)lround(viewer->crop_width),
                                 (int)lround(viewer->crop_height));
    gtk_label_set_text(GTK_LABEL(viewer->crop_size_label), text);
    g_free(text);
    gtk_widget_queue_draw(GTK_WIDGET(viewer->canvas));
}

static void
crop_view_target(Viewer *viewer, gboolean selection, double *scale, double *px, double *py)
{
    ImageCanvas *canvas = viewer->canvas;
    int width = gtk_widget_get_width(GTK_WIDGET(canvas));
    int height = gtk_widget_get_height(GTK_WIDGET(canvas));
    double top = height < 300 ? 60 : 82;
    double bottom = height < 300 ? 34 : 60;
    double w = selection ? viewer->crop_width : canvas->source_width;
    double h = selection ? viewer->crop_height : canvas->source_height;
    *scale = MIN(MAX(1.0, width - 64.0) / MAX(1.0, w),
                 MAX(1.0, height - top - bottom) / MAX(1.0, h));
    if (!selection) *scale = MIN(1.0, *scale);
    *px = selection ? (canvas->source_width / 2.0 - viewer->crop_x - w / 2) * *scale : 0;
    *py = (top - bottom) / 2 +
        (selection ? (canvas->source_height / 2.0 - viewer->crop_y - h / 2) * *scale : 0);
}

static void
crop_stop_view(Viewer *viewer)
{
    if (viewer->crop_edge_tick) {
        gtk_widget_remove_tick_callback(GTK_WIDGET(viewer->canvas), viewer->crop_edge_tick);
        viewer->crop_edge_tick = 0;
    }
    if (viewer->crop_settle_timeout) {
        g_source_remove(viewer->crop_settle_timeout);
        viewer->crop_settle_timeout = 0;
    }
    if (viewer->crop_view_tick) {
        gtk_widget_remove_tick_callback(GTK_WIDGET(viewer->canvas), viewer->crop_view_tick);
        viewer->crop_view_tick = 0;
    }
}

static gboolean
crop_view_animate(GtkWidget *widget, GdkFrameClock *clock, gpointer data)
{
    Viewer *viewer = data;
    double t = clamp_double((gdk_frame_clock_get_frame_time(clock) - viewer->crop_view_started) / 220000.0, 0, 1);
    double eased = 1 - pow(1 - t, 3);
    viewer->canvas->scale = viewer->crop_view_from_scale +
        (viewer->crop_view_to_scale - viewer->crop_view_from_scale) * eased;
    viewer->canvas->pan_x = viewer->crop_view_from_x +
        (viewer->crop_view_to_x - viewer->crop_view_from_x) * eased;
    viewer->canvas->pan_y = viewer->crop_view_from_y +
        (viewer->crop_view_to_y - viewer->crop_view_from_y) * eased;
    viewer->zoom_target = viewer->canvas->scale;
    gtk_widget_queue_draw(widget);
    if (t < 1) return G_SOURCE_CONTINUE;
    viewer->crop_view_tick = 0;
    return G_SOURCE_REMOVE;
}

static gboolean
crop_fit_after_rest(gpointer data)
{
    Viewer *viewer = data;
    viewer->crop_settle_timeout = 0;
    if (!viewer->crop_active || viewer->crop_saving || viewer->crop_drag_handle || viewer->closing)
        return G_SOURCE_REMOVE;
    viewer->crop_focused = TRUE;
    viewer->crop_outside_hidden = TRUE;
    gtk_widget_queue_draw(GTK_WIDGET(viewer->canvas));
    viewer->crop_view_from_scale = viewer->canvas->scale;
    viewer->crop_view_from_x = viewer->canvas->pan_x;
    viewer->crop_view_from_y = viewer->canvas->pan_y;
    crop_view_target(viewer, TRUE, &viewer->crop_view_to_scale,
                     &viewer->crop_view_to_x, &viewer->crop_view_to_y);
    viewer->crop_view_started = g_get_monotonic_time();
    viewer->crop_view_tick = gtk_widget_add_tick_callback(GTK_WIDGET(viewer->canvas),
                                                         crop_view_animate, viewer, NULL);
    return G_SOURCE_REMOVE;
}

static void
crop_schedule_fit(Viewer *viewer)
{
    crop_stop_view(viewer);
    if (viewer->crop_active && !viewer->crop_saving && !viewer->closing) {
        viewer->crop_outside_hidden = FALSE;
        gtk_widget_queue_draw(GTK_WIDGET(viewer->canvas));
        viewer->crop_settle_timeout = g_timeout_add(750, crop_fit_after_rest, viewer);
    }
}

static void
crop_layout(Viewer *viewer)
{
    ImageCanvas *canvas = viewer->canvas;
    crop_stop_view(viewer);
    crop_view_target(viewer, viewer->crop_focused, &canvas->scale, &canvas->pan_x, &canvas->pan_y);
    viewer->zoom_target = canvas->scale;
    int width = gtk_widget_get_width(GTK_WIDGET(canvas));
    for (guint i = 0; i < G_N_ELEMENTS(viewer->crop_presets); i++) {
        GtkWidget *row = gtk_button_get_child(GTK_BUTTON(viewer->crop_presets[i]));
        gtk_widget_set_visible(gtk_widget_get_last_child(row), width >= 680);
    }
    gtk_widget_queue_draw(GTK_WIDGET(canvas));
}

static void
crop_screen_rect(Viewer *viewer, double *x, double *y, double *w, double *h)
{
    ImageCanvas *canvas = viewer->canvas;
    *x = gtk_widget_get_width(GTK_WIDGET(canvas)) / 2.0 + canvas->pan_x +
         (viewer->crop_x - canvas->source_width / 2.0) * canvas->scale;
    *y = gtk_widget_get_height(GTK_WIDGET(canvas)) / 2.0 + canvas->pan_y +
         (viewer->crop_y - canvas->source_height / 2.0) * canvas->scale;
    *w = viewer->crop_width * canvas->scale;
    *h = viewer->crop_height * canvas->scale;
}

static void
crop_append_image(Viewer *viewer, GtkSnapshot *snapshot, GtkSnapshot *layer)
{
    GskRenderNode *image = gtk_snapshot_free_to_node(layer);
    if (!image) return;
    double x, y, w, h;
    crop_screen_rect(viewer, &x, &y, &w, &h);
    graphene_rect_t selection = GRAPHENE_RECT_INIT(x, y, w, h);
    if (!viewer->crop_outside_hidden) {
        double width = gtk_widget_get_width(GTK_WIDGET(viewer->canvas));
        double height = gtk_widget_get_height(GTK_WIDGET(viewer->canvas));
        double left = clamp_double(x, 0, width), right = clamp_double(x + w, 0, width);
        double top = clamp_double(y, 0, height), bottom = clamp_double(y + h, 0, height);
        graphene_rect_t outside[] = {
            GRAPHENE_RECT_INIT(0, 0, width, top),
            GRAPHENE_RECT_INIT(0, bottom, width, height - bottom),
            GRAPHENE_RECT_INIT(0, top, left, bottom - top),
            GRAPHENE_RECT_INIT(right, top, width - right, bottom - top),
        };
        /* Fade only image pixels. The window's own background is untouched. */
        for (guint i = 0; i < G_N_ELEMENTS(outside); i++) {
            if (outside[i].size.width <= 0 || outside[i].size.height <= 0) continue;
            gtk_snapshot_push_clip(snapshot, &outside[i]);
            gtk_snapshot_push_opacity(snapshot, .60);
            gtk_snapshot_append_node(snapshot, image);
            gtk_snapshot_pop(snapshot);
            gtk_snapshot_pop(snapshot);
        }
    }
    gtk_snapshot_push_clip(snapshot, &selection);
    gtk_snapshot_append_node(snapshot, image);
    gtk_snapshot_pop(snapshot);
    gsk_render_node_unref(image);
}

static void
crop_snapshot(Viewer *viewer, GtkSnapshot *snapshot)
{
    int width = gtk_widget_get_width(GTK_WIDGET(viewer->canvas));
    int height = gtk_widget_get_height(GTK_WIDGET(viewer->canvas));
    graphene_rect_t bounds = GRAPHENE_RECT_INIT(0, 0, width, height);
    cairo_t *cr = gtk_snapshot_append_cairo(snapshot, &bounds);
    double x, y, w, h;
    crop_screen_rect(viewer, &x, &y, &w, &h);
    /* Only frame guides belong here; image fading/clipping is handled above. */

    cairo_set_line_width(cr, 1);
    cairo_set_source_rgba(cr, 1, 1, 1, .30);
    for (int i = 1; i < 3; i++) {
        cairo_move_to(cr, x + w * i / 3, y);
        cairo_line_to(cr, x + w * i / 3, y + h);
        cairo_move_to(cr, x, y + h * i / 3);
        cairo_line_to(cr, x + w, y + h * i / 3);
    }
    cairo_stroke(cr);
    cairo_set_source_rgba(cr, 1, 1, 1, .90);
    cairo_rectangle(cr, x, y, w, h);
    cairo_stroke(cr);

    double length = MIN(18.0, MIN(w, h) / 4);
    cairo_set_line_width(cr, 3);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_set_source_rgb(cr, 1, 1, 1);
    for (int i = 0; i < 4; i++) {
        double cx = x + (i & 1 ? w : 0);
        double cy = y + (i & 2 ? h : 0);
        double sx = i & 1 ? -1 : 1, sy = i & 2 ? -1 : 1;
        cairo_move_to(cr, cx + sx * length, cy);
        cairo_line_to(cr, cx, cy);
        cairo_line_to(cr, cx, cy + sy * length);
    }
    if (w > 80 && h > 80) {
        cairo_move_to(cr, x + w / 2 - 9, y);
        cairo_line_to(cr, x + w / 2 + 9, y);
        cairo_move_to(cr, x + w / 2 - 9, y + h);
        cairo_line_to(cr, x + w / 2 + 9, y + h);
        cairo_move_to(cr, x, y + h / 2 - 9);
        cairo_line_to(cr, x, y + h / 2 + 9);
        cairo_move_to(cr, x + w, y + h / 2 - 9);
        cairo_line_to(cr, x + w, y + h / 2 + 9);
    }
    cairo_stroke(cr);
    cairo_destroy(cr);
}

static int
crop_hit(Viewer *viewer, double px, double py)
{
    double x, y, w, h;
    crop_screen_rect(viewer, &x, &y, &w, &h);
    double hit = MIN(12.0, MIN(w, h) / 4);
    if (px < x - hit || px > x + w + hit || py < y - hit || py > y + h + hit)
        return 0;
    int handle = 0;
    if (fabs(px - x) <= hit) handle |= CROP_LEFT;
    else if (fabs(px - x - w) <= hit) handle |= CROP_RIGHT;
    if (fabs(py - y) <= hit) handle |= CROP_TOP;
    else if (fabs(py - y - h) <= hit) handle |= CROP_BOTTOM;
    return handle != 0 ? handle : CROP_MOVE;
}

static void
crop_pointer(Viewer *viewer, double x, double y)
{
    int handle = viewer->crop_drag_handle != 0 ? viewer->crop_drag_handle : crop_hit(viewer, x, y);
    const char *cursor = "default";
    if (handle == CROP_MOVE) cursor = viewer->crop_drag_handle ? "grabbing" : "grab";
    else if (handle == CROP_LEFT || handle == CROP_RIGHT) cursor = "ew-resize";
    else if (handle == CROP_TOP || handle == CROP_BOTTOM) cursor = "ns-resize";
    else if (handle == (CROP_LEFT | CROP_TOP) || handle == (CROP_RIGHT | CROP_BOTTOM))
        cursor = "nwse-resize";
    else if (handle != 0) cursor = "nesw-resize";
    gtk_widget_set_cursor_from_name(GTK_WIDGET(viewer->canvas), cursor);
}

static void
crop_drag_update(Viewer *viewer, double dx, double dy);

static gboolean
crop_expand_at_edge(GtkWidget *widget, GdkFrameClock *clock, gpointer data)
{
    Viewer *viewer = data;
    int handle = viewer->crop_drag_handle;
    gint64 now = gdk_frame_clock_get_frame_time(clock);
    double dt = clamp_double((now - viewer->crop_edge_time) / 1000000.0, 0, .05);
    viewer->crop_edge_time = now;
    if (!viewer->crop_active || !handle || viewer->crop_saving) {
        viewer->crop_edge_tick = 0;
        return G_SOURCE_REMOVE;
    }
    if (!viewer->crop_focused || handle == CROP_MOVE) return G_SOURCE_CONTINUE;
    int height = gtk_widget_get_height(widget);
    double top = height < 300 ? 60 : 82, bottom = height < 300 ? 34 : 60;
    double x = viewer->crop_drag_start_x + viewer->crop_pointer_dx;
    double y = viewer->crop_drag_start_y + viewer->crop_pointer_dy;
    double dx = 0, dy = 0;
    if ((handle & CROP_LEFT) && x < 24 && viewer->crop_x > .01) dx = -1;
    if ((handle & CROP_RIGHT) && x > gtk_widget_get_width(widget) - 24 &&
        viewer->crop_x + viewer->crop_width < viewer->canvas->source_width - .01) dx = 1;
    if ((handle & CROP_TOP) && y < top - 8 && viewer->crop_y > .01) dy = -1;
    if ((handle & CROP_BOTTOM) && y > height - bottom + 8 &&
        viewer->crop_y + viewer->crop_height < viewer->canvas->source_height - .01) dy = 1;
    if (dx || dy) {
        /* Keep revealing pixels when the pointer reaches the screen edge.
         * A tiny fitted crop can thus expand fully without a 10,000 px drag. */
        viewer->crop_edge_dx += dx * MAX(viewer->crop_width, viewer->canvas->source_width * .05) *
            viewer->canvas->scale * dt;
        viewer->crop_edge_dy += dy * MAX(viewer->crop_height, viewer->canvas->source_height * .05) *
            viewer->canvas->scale * dt;
        crop_drag_update(viewer, viewer->crop_pointer_dx, viewer->crop_pointer_dy);
    }
    return G_SOURCE_CONTINUE;
}

static void
crop_drag_begin(Viewer *viewer, double x, double y)
{
    crop_stop_view(viewer);
    viewer->crop_drag_handle = crop_hit(viewer, x, y);
    if (viewer->crop_drag_handle) {
        viewer->crop_outside_hidden = FALSE;
        gtk_widget_queue_draw(GTK_WIDGET(viewer->canvas));
    }
    viewer->crop_drag_x = viewer->crop_x;
    viewer->crop_drag_y = viewer->crop_y;
    viewer->crop_drag_width = viewer->crop_width;
    viewer->crop_drag_height = viewer->crop_height;
    viewer->crop_drag_dx = viewer->crop_drag_dy = 0;
    viewer->crop_pointer_dx = viewer->crop_pointer_dy = 0;
    viewer->crop_edge_dx = viewer->crop_edge_dy = 0;
    viewer->crop_drag_start_x = x;
    viewer->crop_drag_start_y = y;
    viewer->crop_edge_time = g_get_monotonic_time();
    if (viewer->crop_drag_handle && viewer->crop_drag_handle != CROP_MOVE)
        viewer->crop_edge_tick = gtk_widget_add_tick_callback(GTK_WIDGET(viewer->canvas),
                                                             crop_expand_at_edge, viewer, NULL);
    crop_pointer(viewer, x, y);
}

static double
crop_minimum_side(Viewer *viewer)
{
    double side = MIN(viewer->canvas->source_width, viewer->canvas->source_height);
    /* Keep handles usable on photographs without prohibiting small icons. */
    return MIN(side, MAX(16.0, ceil(side * .03)));
}

static void
crop_drag_update(Viewer *viewer, double dx, double dy)
{
    int handle = viewer->crop_drag_handle;
    if (handle == 0 || viewer->crop_saving)
        return;
    viewer->crop_pointer_dx = dx;
    viewer->crop_pointer_dy = dy;
    dx += viewer->crop_edge_dx;
    dy += viewer->crop_edge_dy;
    double total_dx = dx, total_dy = dy;
    dx = (dx - viewer->crop_drag_dx) / viewer->canvas->scale;
    dy = (dy - viewer->crop_drag_dy) / viewer->canvas->scale;
    viewer->crop_drag_dx = total_dx;
    viewer->crop_drag_dy = total_dy;
    double iw = viewer->canvas->source_width, ih = viewer->canvas->source_height;
    double x = viewer->crop_x, y = viewer->crop_y;
    double w = viewer->crop_width, h = viewer->crop_height;
    double minimum = crop_minimum_side(viewer);
    if (handle == CROP_MOVE) {
        viewer->crop_x = clamp_double(x + dx, 0, iw - w);
        viewer->crop_y = clamp_double(y + dy, 0, ih - h);
    } else if (viewer->crop_ratio > 0) {
        double ratio = viewer->crop_ratio;
        gboolean horizontal = (handle & (CROP_LEFT | CROP_RIGHT)) != 0;
        gboolean vertical = (handle & (CROP_TOP | CROP_BOTTOM)) != 0;
        double ax = horizontal ? (handle & CROP_LEFT ? x + w : x) : x + w / 2;
        double ay = vertical ? (handle & CROP_TOP ? y + h : y) : y + h / 2;
        double nw = horizontal ? w + (handle & CROP_LEFT ? -dx : dx) :
                                 (h + (handle & CROP_TOP ? -dy : dy)) * ratio;
        if (horizontal && vertical) {
            double from_y = (h + (handle & CROP_TOP ? -dy : dy)) * ratio;
            if (fabs(from_y - w) > fabs(nw - w)) nw = from_y;
        }
        double maxw = horizontal ? (handle & CROP_LEFT ? ax : iw - ax) :
                                   2 * MIN(ax, iw - ax);
        double maxh = vertical ? (handle & CROP_TOP ? ay : ih - ay) :
                                 2 * MIN(ay, ih - ay);
        double upper = MAX(1.0, MIN(maxw, maxh * ratio));
        nw = clamp_double(nw, MIN(upper, MAX(minimum, minimum * ratio)), upper);
        double nh = nw / ratio;
        viewer->crop_x = horizontal ? (handle & CROP_LEFT ? ax - nw : ax) : ax - nw / 2;
        viewer->crop_y = vertical ? (handle & CROP_TOP ? ay - nh : ay) : ay - nh / 2;
        viewer->crop_width = nw;
        viewer->crop_height = nh;
    } else {
        double right = x + w, bottom = y + h;
        if (handle & CROP_LEFT) x = clamp_double(x + dx, 0, MAX(0, right - minimum));
        if (handle & CROP_RIGHT) right = clamp_double(right + dx, MIN(iw, x + minimum), iw);
        if (handle & CROP_TOP) y = clamp_double(y + dy, 0, MAX(0, bottom - minimum));
        if (handle & CROP_BOTTOM) bottom = clamp_double(bottom + dy, MIN(ih, y + minimum), ih);
        viewer->crop_x = x;
        viewer->crop_y = y;
        viewer->crop_width = right - x;
        viewer->crop_height = bottom - y;
    }
    /* An enlarged selection remains editable. When a handle grows past the
     * available area, back the view out; never replace the original pixels. */
    if (viewer->crop_focused) {
        double scale, px, py;
        crop_view_target(viewer, TRUE, &scale, &px, &py);
        if (scale < viewer->canvas->scale) {
            viewer->canvas->scale = scale;
            viewer->canvas->pan_x = px;
            viewer->canvas->pan_y = py;
            viewer->zoom_target = scale;
        }
    }
    crop_update(viewer);
}

static void
crop_set_preset(Viewer *viewer, int preset)
{
    crop_stop_view(viewer);
    double iw = viewer->canvas->source_width, ih = viewer->canvas->source_height;
    const double ratios[] = {iw / ih, 16.0 / 9, 1, 4.0 / 3};
    viewer->crop_ratio = preset == 0 ? 0 : ratios[preset];
    double ratio = ratios[preset];
    double w = MIN(iw, ih * ratio), h = w / ratio;
    viewer->crop_x = (iw - w) / 2;
    viewer->crop_y = (ih - h) / 2;
    viewer->crop_width = w;
    viewer->crop_height = h;
    for (int i = 0; i < 4; i++) {
        if (i == preset) gtk_widget_add_css_class(viewer->crop_presets[i], "selected");
        else gtk_widget_remove_css_class(viewer->crop_presets[i], "selected");
        gtk_accessible_update_state(GTK_ACCESSIBLE(viewer->crop_presets[i]),
                                     GTK_ACCESSIBLE_STATE_PRESSED, i == preset, -1);
    }
    crop_update(viewer);
    if (viewer->crop_focused) crop_layout(viewer);
}

static void
crop_preset_clicked(GtkButton *button, gpointer data)
{
    Viewer *viewer = data;
    int preset = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "crop-preset"));
    crop_set_preset(viewer, preset);
    crop_history_record(viewer);
    crop_schedule_fit(viewer);
    gtk_widget_grab_focus(GTK_WIDGET(viewer->canvas));
}

static void
crop_finish(Viewer *viewer, gboolean restore)
{
    crop_stop_view(viewer);
    viewer->crop_focused = FALSE;
    viewer->crop_outside_hidden = FALSE;
    if (restore) {
        image_canvas_set_texture(viewer->canvas, viewer->crop_original_texture,
                                  viewer->crop_original_width, viewer->crop_original_height);
        viewer->canvas->rotation = viewer->crop_original_rotation;
        viewer->canvas->flip_horizontal = viewer->crop_original_flip;
        viewer->canvas->scale = viewer->crop_original_scale;
        viewer->canvas->pan_x = viewer->crop_original_pan_x;
        viewer->canvas->pan_y = viewer->crop_original_pan_y;
        viewer->fit_mode = viewer->crop_original_fit;
        viewer->zoom_target = viewer->canvas->scale;
    }
    gtk_popover_popdown(GTK_POPOVER(viewer->crop_transform_popover));
    viewer->crop_active = FALSE;
    viewer->crop_drag_handle = 0;
    gtk_widget_set_visible(viewer->crop_toolbar, FALSE);
    gtk_widget_set_visible(viewer->crop_size_label, FALSE);
    g_clear_object(&viewer->crop_source);
    g_clear_object(&viewer->crop_original_texture);
    g_clear_pointer(&viewer->crop_operations, g_ptr_array_unref);
    g_clear_pointer(&viewer->crop_etag, g_free);
    g_clear_pointer(&viewer->crop_history, g_array_unref);
    gtk_widget_set_cursor(GTK_WIDGET(viewer->canvas), NULL);
    gtk_widget_grab_focus(GTK_WIDGET(viewer->canvas));
    viewer_show_controls(viewer);
    gtk_widget_queue_draw(GTK_WIDGET(viewer->canvas));
    if (restore && viewer->animation_iter != NULL)
        viewer_schedule_frame(viewer);
}

static void
crop_cancel(Viewer *viewer)
{
    if (viewer->crop_active && !viewer->crop_saving)
        crop_finish(viewer, TRUE);
}

#include "image-crop-history.c"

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

static void
crop_cancel_clicked(GtkButton *button, gpointer data)
{
    (void)button;
    crop_cancel(data);
}

static void
crop_apply_clicked(GtkButton *button, gpointer data)
{
    (void)button;
    crop_apply(data);
}

static void
crop_transform_clicked(GtkButton *button, gpointer data)
{
    Viewer *viewer = data;
    if (!viewer->crop_active || viewer->crop_saving) return;
    gboolean flip = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "crop-flip"));
    GdkPixbuf *changed = flip ? gdk_pixbuf_flip(viewer->crop_source, TRUE) :
        gdk_pixbuf_rotate_simple(viewer->crop_source, GDK_PIXBUF_ROTATE_CLOCKWISE);
    g_set_object(&viewer->crop_source, changed);
    g_object_unref(changed);
    g_ptr_array_add(viewer->crop_operations, g_strdup(flip ? "-flop" : "-rotate"));
    if (!flip) g_ptr_array_add(viewer->crop_operations, g_strdup("90"));
    viewer_set_frame_texture(viewer, viewer->crop_source);
    int preset = 0;
    for (int i = 0; i < 4; i++)
        if (gtk_widget_has_css_class(viewer->crop_presets[i], "selected")) preset = i;
    crop_set_preset(viewer, preset);
    crop_layout(viewer);
    /* Selection history belongs to the current pixel orientation. */
    g_clear_pointer(&viewer->crop_history, g_array_unref);
    crop_history_record(viewer);
    crop_schedule_fit(viewer);
}

static void
crop_preset_icon(GtkDrawingArea *area, cairo_t *cr, int width, int height, gpointer data)
{
    (void)area;
    int preset = GPOINTER_TO_INT(data);
    const double ratios[] = {1.45, 16.0 / 9, 1, 4.0 / 3};
    double w = MIN(width - 4.0, (height - 4.0) * ratios[preset]);
    double h = w / ratios[preset];
    cairo_set_line_width(cr, 1.5);
    cairo_set_source_rgba(cr, 1, 1, 1, .88);
    cairo_rectangle(cr, (width - w) / 2, (height - h) / 2, w, h);
    cairo_stroke(cr);
}

static GtkWidget *
build_crop_toolbar(Viewer *viewer)
{
    GtkWidget *bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_add_css_class(bar, "viewer-crop-toolbar");
    gtk_widget_set_halign(bar, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(bar, GTK_ALIGN_START);
    gtk_widget_set_margin_top(bar, 14);
    gtk_widget_set_margin_start(bar, 8);
    gtk_widget_set_margin_end(bar, 8);
    GtkWidget *cancel = viewer_ui_icon_button("window-close-symbolic", "Cancel crop (Esc)");
    g_signal_connect(cancel, "clicked", G_CALLBACK(crop_cancel_clicked), viewer);
    gtk_box_append(GTK_BOX(bar), cancel);
    gtk_box_append(GTK_BOX(bar), gtk_separator_new(GTK_ORIENTATION_VERTICAL));
    const char *names[] = {"Original", "16:9", "Square", "4:3"};
    for (int i = 0; i < 4; i++) {
        GtkWidget *button = gtk_button_new();
        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 7);
        GtkWidget *icon = gtk_drawing_area_new();
        gtk_drawing_area_set_content_width(GTK_DRAWING_AREA(icon), 22);
        gtk_drawing_area_set_content_height(GTK_DRAWING_AREA(icon), 20);
        gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(icon), crop_preset_icon, GINT_TO_POINTER(i), NULL);
        gtk_box_append(GTK_BOX(row), icon);
        gtk_box_append(GTK_BOX(row), gtk_label_new(names[i]));
        gtk_button_set_child(GTK_BUTTON(button), row);
        gtk_widget_add_css_class(button, "viewer-crop-preset");
        gtk_accessible_update_property(GTK_ACCESSIBLE(button), GTK_ACCESSIBLE_PROPERTY_LABEL, names[i], -1);
        gtk_widget_set_tooltip_text(button, names[i]);
        g_object_set_data(G_OBJECT(button), "crop-preset", GINT_TO_POINTER(i));
        g_signal_connect(button, "clicked", G_CALLBACK(crop_preset_clicked), viewer);
        viewer->crop_presets[i] = button;
        gtk_box_append(GTK_BOX(bar), button);
    }
    gtk_box_append(GTK_BOX(bar), gtk_separator_new(GTK_ORIENTATION_VERTICAL));
    GtkWidget *transform = viewer_ui_icon_menu_button("object-rotate-right-symbolic", "Rotate & Flip");
    viewer->crop_transform_popover = gtk_popover_new();
    gtk_widget_add_css_class(viewer->crop_transform_popover, "viewer-popover");
    GtkWidget *actions = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    GtkWidget *rotate = viewer_ui_action_button("object-rotate-right-symbolic", "Rotate", FALSE);
    GtkWidget *flip = viewer_ui_action_button("object-flip-horizontal-symbolic", "Flip", FALSE);
    g_object_set_data(G_OBJECT(flip), "crop-flip", GINT_TO_POINTER(TRUE));
    g_signal_connect(rotate, "clicked", G_CALLBACK(crop_transform_clicked), viewer);
    g_signal_connect(flip, "clicked", G_CALLBACK(crop_transform_clicked), viewer);
    gtk_box_append(GTK_BOX(actions), rotate);
    gtk_box_append(GTK_BOX(actions), flip);
    gtk_popover_set_child(GTK_POPOVER(viewer->crop_transform_popover), actions);
    gtk_menu_button_set_popover(GTK_MENU_BUTTON(transform), viewer->crop_transform_popover);
    gtk_box_append(GTK_BOX(bar), transform);
    GtkWidget *apply = viewer_ui_icon_button("object-select-symbolic", "Apply crop (Enter / Ctrl+S)");
    gtk_widget_add_css_class(apply, "viewer-crop-apply");
    g_signal_connect(apply, "clicked", G_CALLBACK(crop_apply_clicked), viewer);
    gtk_box_append(GTK_BOX(bar), apply);
    gtk_widget_set_visible(bar, FALSE);
    return bar;
}

static void
button_crop(GtkButton *button, gpointer data)
{
    (void)button;
    Viewer *viewer = data;
    if (!viewer_has_image(viewer) || viewer->current_path == NULL || viewer->crop_active || viewer->crop_saving ||
        viewer->displayed_serial != viewer->load_serial)
        return;
    gtk_popover_popdown(GTK_POPOVER(viewer->actions_popover));
    GError *error = NULL;
    GdkPixbuf *oriented = NULL;
    if (viewer->animation_iter == NULL &&
        gdk_texture_get_width(viewer->canvas->texture) == viewer->canvas->source_width &&
        gdk_texture_get_height(viewer->canvas->texture) == viewer->canvas->source_height)
        oriented = image_texture_reuse_pixels(viewer->canvas->texture, viewer->current_path);
    if (oriented == NULL) {
        GdkPixbuf *source = gdk_pixbuf_new_from_file(viewer->current_path, &error);
        if (source != NULL) {
            oriented = fast_apply_orientation(source);
            g_object_unref(source);
        }
    }
    if (oriented == NULL) {
        viewer_toast(viewer, error != NULL ? error->message : "Failed to open image");
        g_clear_error(&error);
        return;
    }
    viewer->crop_operations = g_ptr_array_new_with_free_func(g_free);
    if (viewer->canvas->flip_horizontal) {
        GdkPixbuf *flipped = gdk_pixbuf_flip(oriented, TRUE);
        g_object_unref(oriented);
        oriented = flipped;
        g_ptr_array_add(viewer->crop_operations, g_strdup("-flop"));
    }
    int turns = ((int)lround(viewer->canvas->rotation / 90)) % 4;
    if (turns != 0) {
        GdkPixbufRotation rotation = turns == 1 ? GDK_PIXBUF_ROTATE_CLOCKWISE :
                                     turns == 2 ? GDK_PIXBUF_ROTATE_UPSIDEDOWN :
                                                  GDK_PIXBUF_ROTATE_COUNTERCLOCKWISE;
        GdkPixbuf *rotated = gdk_pixbuf_rotate_simple(oriented, rotation);
        g_object_unref(oriented);
        oriented = rotated;
        g_ptr_array_add(viewer->crop_operations, g_strdup("-rotate"));
        g_ptr_array_add(viewer->crop_operations, g_strdup_printf("%d", turns * 90));
    }
    GFile *file = g_file_new_for_path(viewer->current_path);
    GFileInfo *info = g_file_query_info(file, G_FILE_ATTRIBUTE_ETAG_VALUE, G_FILE_QUERY_INFO_NONE, NULL, NULL);
    viewer->crop_etag = info != NULL ? g_strdup(g_file_info_get_etag(info)) : NULL;
    g_clear_object(&info);
    g_object_unref(file);
    viewer_stop_zoom_animation(viewer);
    if (viewer->frame_timeout != 0) {
        g_source_remove(viewer->frame_timeout);
        viewer->frame_timeout = 0;
    }
    /* Invalidate full-resolution work started before entering the editor. */
    viewer->load_serial++;
    viewer->displayed_serial = viewer->load_serial;
    g_clear_pointer(&viewer->pending_load, load_request_free);
    viewer->crop_original_texture = g_object_ref(viewer->canvas->texture);
    viewer->crop_original_width = viewer->canvas->source_width;
    viewer->crop_original_height = viewer->canvas->source_height;
    viewer->crop_original_rotation = viewer->canvas->rotation;
    viewer->crop_original_flip = viewer->canvas->flip_horizontal;
    viewer->crop_original_scale = viewer->canvas->scale;
    viewer->crop_original_pan_x = viewer->canvas->pan_x;
    viewer->crop_original_pan_y = viewer->canvas->pan_y;
    viewer->crop_original_fit = viewer->fit_mode;
    viewer->crop_source = oriented;
    viewer->crop_active = TRUE;
    viewer->canvas->rotation = 0;
    viewer->canvas->flip_horizontal = FALSE;
    viewer_set_frame_texture(viewer, oriented);
    gtk_popover_popdown(GTK_POPOVER(viewer->info.popover));
    gtk_popover_popdown(GTK_POPOVER(viewer->actions_popover));
    gtk_widget_set_visible(viewer->crop_toolbar, TRUE);
    gtk_widget_set_visible(viewer->crop_size_label, TRUE);
    crop_set_preset(viewer, 0);
    crop_history_record(viewer);
    crop_layout(viewer);
    viewer_show_controls(viewer);
    gtk_widget_grab_focus(GTK_WIDGET(viewer->canvas));
}

static void
empty_open_pressed(GtkGestureClick *gesture,
                   int n_press,
                   double x,
                   double y,
                   gpointer data)
{
    (void)gesture;
    (void)n_press;
    (void)x;
    (void)y;
    Viewer *viewer = data;
    gtk_widget_add_css_class(viewer->empty_open_button, "active");
}

static void
empty_open_released(GtkGestureClick *gesture,
                    int n_press,
                    double x,
                    double y,
                    gpointer data)
{
    (void)gesture;
    (void)n_press;
    (void)x;
    (void)y;
    Viewer *viewer = data;
    gtk_widget_remove_css_class(viewer->empty_open_button, "active");
    viewer_open_dialog(viewer);
}

static void
empty_open_enter(GtkEventControllerMotion *motion,
                 double x,
                 double y,
                 gpointer data)
{
    (void)motion;
    (void)x;
    (void)y;
    gtk_widget_add_css_class(GTK_WIDGET(data), "hover");
}

static void
empty_open_leave(GtkEventControllerMotion *motion, gpointer data)
{
    (void)motion;
    GtkWidget *widget = data;
    gtk_widget_remove_css_class(widget, "hover");
    gtk_widget_remove_css_class(widget, "active");
}

static gboolean
empty_open_key_pressed(GtkEventControllerKey *controller,
                       guint keyval,
                       guint keycode,
                       GdkModifierType state,
                       gpointer data)
{
    (void)controller;
    (void)keycode;
    (void)state;
    if (keyval != GDK_KEY_Return && keyval != GDK_KEY_KP_Enter &&
        keyval != GDK_KEY_space)
        return FALSE;

    viewer_open_dialog(data);
    return TRUE;
}

static void button_rotate(GtkButton *button, gpointer data)
{
    (void)button;
    Viewer *viewer = data;
    viewer_rotate(viewer, 90.0);
}

static void
button_flip(GtkButton *button, gpointer data)
{
    (void)button;
    Viewer *viewer = data;
    if (!viewer_has_image(viewer))
        return;
    viewer->canvas->flip_horizontal = !viewer->canvas->flip_horizontal;
    if (viewer->canvas->flip_horizontal)
        gtk_widget_add_css_class(GTK_WIDGET(button), "selected");
    else
        gtk_widget_remove_css_class(GTK_WIDGET(button), "selected");
    gtk_widget_queue_draw(GTK_WIDGET(viewer->canvas));
}

static void
button_transform(GtkButton *button, gpointer data)
{
    (void)button;
    Viewer *viewer = data;
    gboolean revealed = gtk_revealer_get_reveal_child(GTK_REVEALER(viewer->transform_revealer));
    gtk_revealer_set_reveal_child(GTK_REVEALER(viewer->transform_revealer), !revealed);
}

static void button_previous(GtkButton *button, gpointer data)
{
    (void)button;
    viewer_navigate(data, -1);
}

static void button_next(GtkButton *button, gpointer data)
{
    (void)button;
    viewer_navigate(data, 1);
}

static void
on_window_focus_lost(gpointer user_data)
{
    Viewer *viewer = user_data;
    if (gtk_widget_get_mapped(viewer->info.popover))
        gtk_popover_popdown(GTK_POPOVER(viewer->info.popover));
    if (viewer->actions_popover != NULL &&
        gtk_widget_get_mapped(viewer->actions_popover))
        gtk_popover_popdown(GTK_POPOVER(viewer->actions_popover));
    if (viewer->crop_transform_popover != NULL &&
        gtk_widget_get_mapped(viewer->crop_transform_popover))
        gtk_popover_popdown(GTK_POPOVER(viewer->crop_transform_popover));
}

static gboolean
on_focus_refresh_idle(gpointer user_data)
{
    Viewer *viewer = user_data;
    viewer->focus_refresh_idle = 0;
    if (viewer->canvas != NULL && viewer_has_image(viewer)) {
        image_canvas_refresh_gpu_textures(viewer->canvas);
        gtk_widget_queue_draw(GTK_WIDGET(viewer->canvas));
    }
    return G_SOURCE_REMOVE;
}

static void
viewer_schedule_focus_refresh(Viewer *viewer)
{
    if (viewer == NULL || viewer->focus_refresh_idle != 0)
        return;
    viewer->focus_refresh_idle = g_idle_add(on_focus_refresh_idle, viewer);
}

static void
on_window_is_active_changed(GtkWindow *window, GParamSpec *pspec, gpointer user_data)
{
    (void)pspec;
    Viewer *viewer = user_data;
    if (viewer == NULL || viewer->canvas == NULL)
        return;
    if (viewer_has_image(viewer))
        image_canvas_refresh_gpu_textures(viewer->canvas);
    gtk_widget_queue_draw(GTK_WIDGET(viewer->canvas));
    if (gtk_window_is_active(window))
        viewer_schedule_focus_refresh(viewer);
}

static void
on_toplevel_state_changed(GdkToplevel *toplevel, GParamSpec *pspec, gpointer user_data)
{
    (void)pspec;
    Viewer *viewer = user_data;
    gboolean is_suspended =
        (gdk_toplevel_get_state(toplevel) & GDK_TOPLEVEL_STATE_SUSPENDED) != 0;
    gboolean was_suspended = viewer->toplevel_suspended;
    viewer->toplevel_suspended = is_suspended;
    if (was_suspended && !is_suspended && viewer->canvas != NULL) {
        if (viewer_has_image(viewer))
            image_canvas_refresh_gpu_textures(viewer->canvas);
        gtk_widget_queue_draw(GTK_WIDGET(viewer->canvas));
        viewer_schedule_focus_refresh(viewer);
    }
}

static void
on_window_realize(GtkWidget *widget, gpointer user_data)
{
    Viewer *viewer = user_data;
    GdkSurface *surface = gtk_native_get_surface(GTK_NATIVE(widget));
    if (surface != NULL && GDK_IS_TOPLEVEL(surface)) {
        viewer->toplevel = GDK_TOPLEVEL(surface);
        viewer->toplevel_suspended =
            (gdk_toplevel_get_state(viewer->toplevel) & GDK_TOPLEVEL_STATE_SUSPENDED) != 0;
        viewer->toplevel_state_handler =
            g_signal_connect(viewer->toplevel, "notify::state",
                             G_CALLBACK(on_toplevel_state_changed), viewer);
    }
}

static void
on_window_unrealize(GtkWidget *widget, gpointer user_data)
{
    (void)widget;
    Viewer *viewer = user_data;
    g_clear_handle_id(&viewer->focus_refresh_idle, g_source_remove);
    if (viewer->toplevel != NULL && viewer->toplevel_state_handler != 0) {
        g_signal_handler_disconnect(viewer->toplevel, viewer->toplevel_state_handler);
        viewer->toplevel_state_handler = 0;
    }
    viewer->toplevel = NULL;
    viewer->toplevel_suspended = FALSE;
}

static void
on_info_closed(GtkPopover *popover, gpointer user_data)
{
    (void)popover;
    viewer_show_controls(user_data);
}

static void
on_actions_closed(GtkPopover *popover, gpointer user_data)
{
    (void)popover;
    Viewer *viewer = user_data;
    viewer_show_controls(viewer);
}

static gboolean
on_info_button_event(GtkEventControllerLegacy *controller,
                     GdkEvent *event,
                     gpointer user_data)
{
    (void)controller;
    Viewer *viewer = user_data;
    GdkEventType type = gdk_event_get_event_type(event);
    if (type == GDK_BUTTON_PRESS || type == GDK_KEY_PRESS)
        viewer->info_control_click =
            (gdk_event_get_modifier_state(event) & GDK_CONTROL_MASK) != 0;
    return GDK_EVENT_PROPAGATE;
}

static void
on_info_button_clicked(GtkButton *button, gpointer user_data)
{
    (void)button;
    Viewer *viewer = user_data;
    gboolean actions = viewer->info_control_click;
    viewer->info_control_click = FALSE;
    GtkWidget *popover = actions ? viewer->actions_popover : viewer->info.popover;
    GtkWidget *other = actions ? viewer->info.popover : viewer->actions_popover;
    gtk_popover_popdown(GTK_POPOVER(other));
    if (gtk_widget_get_mapped(popover))
        gtk_popover_popdown(GTK_POPOVER(popover));
    else
        gtk_popover_popup(GTK_POPOVER(popover));
    viewer_show_controls(viewer);
}

static gboolean
on_window_close(GtkWindow *window, gpointer user_data)
{
    (void)window;
    Viewer *viewer = user_data;
    viewer->closing = TRUE;
    return FALSE;
}

static void
install_css(void)
{
    viewer_ui_install_css();
    static const char css[] =
        "window { font: 12px 'Inter', system-ui, 'Cantarell', 'Noto Sans', sans-serif; }"
        ".viewer-title {"
        "  color: rgba(255,255,255,.88);"
        "  font-weight: 600;"
        "}"
        ".viewer-info-card {"
        "  color: rgba(255,255,255,.92);"
        "  background: @viewer_control_bg;"
        "  border: 1px solid rgba(255,255,255,.07);"
        "  border-radius: 18px;"
        "  padding: 20px;"
        "  box-shadow: none;"
        "}"
        ".viewer-info-heading {"
        "  color: rgba(255,255,255,.48);"
        "  font-size: 12px;"
        "  font-weight: 700;"
        "}"
        ".viewer-info-name {"
        "  color: rgba(255,255,255,.96);"
        "  font-size: 18px;"
        "  font-weight: 700;"
        "}"
        ".viewer-info-summary {"
        "  color: rgba(255,255,255,.62);"
        "  font-size: 13px;"
        "}"
        ".viewer-info-key {"
        "  color: rgba(255,255,255,.46);"
        "  font-size: 13px;"
        "}"
        ".viewer-info-value {"
        "  color: rgba(255,255,255,.88);"
        "  font-size: 13px;"
        "}"
        ".viewer-info-path {"
        "  color: rgba(255,255,255,.52);"
        "  font-size: 12px;"
        "}"
        ".viewer-toast {"
        "  color: white;"
        "  background: @viewer_control_bg;"
        "  border-radius: 999px;"
        "  padding: 9px 15px;"
        "  box-shadow: none;"
        "}"
        "#status-box {"
        "  background: transparent;"
        "  padding: 24px;"
        "}"
        "#status-icon {"
        "  min-width: 82px;"
        "  min-height: 82px;"
        "  color: #eeeeee;"
        "  background: #444444;"
        "  border-radius: 999px;"
        "}"
        ".viewer-empty-title {"
        "  color: #dedede;"
        "  font-size: 16px;"
        "  font-weight: 600;"
        "}"
        "#status-label {"
        "  color: #b8b8b8;"
        "  font-family: 'Inter', system-ui, 'Cantarell', 'Noto Sans', sans-serif;"
        "  font-size: 13px;"
        "  font-weight: 500;"
        "}"
        "label.status-open-button {"
        "  min-width: 276px;"
        "  min-height: 44px;"
        "  padding: 0;"
        "  border: 0;"
        "  border-radius: 999px;"
        "  color: #ededed;"
        "  background-color: rgba(255,255,255,.16);"
        "  background-image: none;"
        "  box-shadow: none;"
        "  font-family: 'Inter', system-ui, 'Cantarell', 'Noto Sans', sans-serif;"
        "  font-size: 13px;"
        "  font-weight: 700;"
        "}"
        "label.status-open-button.hover {"
        "  background-color: rgba(255,255,255,.20);"
        "}"
        "label.status-open-button.active {"
        "  background-color: rgba(255,255,255,.24);"
        "}";

    GtkCssProvider *provider = gtk_css_provider_new();
    gtk_css_provider_load_from_string(provider, css);
    gtk_style_context_add_provider_for_display(
        gdk_display_get_default(),
        GTK_STYLE_PROVIDER(provider),
        GTK_STYLE_PROVIDER_PRIORITY_APPLICATION + 10);
    g_object_unref(provider);
}

static GtkWidget *
build_header(Viewer *viewer)
{
    viewer_ui_header_init(&viewer->header, "Image");
    viewer->title_label = viewer->header.title_label;
    viewer->info_button = viewer->header.info_button;
    viewer->fullscreen_image = viewer->header.fullscreen_image;
    gtk_image_set_from_icon_name(
        GTK_IMAGE(gtk_button_get_child(GTK_BUTTON(viewer->header.previous_button))),
        "go-previous-symbolic");
    gtk_image_set_from_icon_name(
        GTK_IMAGE(gtk_button_get_child(GTK_BUTTON(viewer->header.next_button))),
        "go-next-symbolic");
    gtk_widget_set_tooltip_text(viewer->header.previous_button,
                                "Previous image (←)");
    gtk_widget_set_tooltip_text(viewer->header.next_button,
                                "Next image (→)");

    g_signal_connect(viewer->header.fullscreen_button,
                     "clicked",
                     G_CALLBACK(button_fullscreen),
                     viewer);
    g_signal_connect(viewer->header.previous_button,
                     "clicked",
                     G_CALLBACK(button_previous),
                     viewer);
    g_signal_connect(viewer->header.next_button,
                     "clicked",
                     G_CALLBACK(button_next),
                     viewer);

    viewer_ui_info_popover_init(&viewer->info, viewer->header.info_button);
    viewer_ui_info_on_path_copied(&viewer->info, on_path_copied, viewer);
    g_object_ref(viewer->info.popover);
    g_signal_connect(viewer->info.popover,
                     "closed",
                     G_CALLBACK(on_info_closed),
                     viewer);

    viewer->actions_popover = gtk_popover_new();
    g_object_ref_sink(viewer->actions_popover);
    gtk_widget_add_css_class(viewer->actions_popover, "viewer-popover");
    gtk_popover_set_position(GTK_POPOVER(viewer->actions_popover), GTK_POS_BOTTOM);
    gtk_popover_set_autohide(GTK_POPOVER(viewer->actions_popover), TRUE);
    GtkWidget *actions_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_size_request(actions_box, 292, -1);
    gtk_widget_set_margin_top(actions_box, 14);
    gtk_widget_set_margin_bottom(actions_box, 14);
    gtk_widget_set_margin_start(actions_box, 14);
    gtk_widget_set_margin_end(actions_box, 14);
    GtkWidget *actions_title = gtk_label_new("Image Actions");
    gtk_label_set_xalign(GTK_LABEL(actions_title), 0.0f);
    gtk_widget_add_css_class(actions_title, "viewer-settings-heading");
    GtkWidget *transform = viewer_ui_action_button("object-rotate-right-symbolic",
                                                   "Rotate & Flip", FALSE);
    viewer->transform_revealer = gtk_revealer_new();
    gtk_revealer_set_transition_type(GTK_REVEALER(viewer->transform_revealer),
                                      GTK_REVEALER_TRANSITION_TYPE_SLIDE_DOWN);
    gtk_revealer_set_transition_duration(GTK_REVEALER(viewer->transform_revealer), 150);
    g_signal_connect(transform, "clicked", G_CALLBACK(button_transform), viewer);
    GtkWidget *actions_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_margin_top(actions_row, 8);
    GtkWidget *rotate =
        viewer_ui_action_button("object-rotate-right-symbolic", "Rotate", FALSE);
    GtkWidget *flip =
        viewer_ui_action_button("object-flip-horizontal-symbolic", "Flip", FALSE);
    GtkWidget *crop =
        viewer_ui_action_button("image-crop-symbolic", "Crop", FALSE);
    gtk_widget_set_hexpand(rotate, TRUE);
    gtk_widget_set_hexpand(flip, TRUE);
    gtk_widget_set_hexpand(crop, TRUE);
    g_signal_connect(rotate, "clicked", G_CALLBACK(button_rotate), viewer);
    g_signal_connect(flip, "clicked", G_CALLBACK(button_flip), viewer);
    g_signal_connect(crop, "clicked", G_CALLBACK(button_crop), viewer);
    gtk_box_append(GTK_BOX(actions_row), rotate);
    gtk_box_append(GTK_BOX(actions_row), flip);
    gtk_revealer_set_child(GTK_REVEALER(viewer->transform_revealer), actions_row);
    GtkWidget *transform_group = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_box_append(GTK_BOX(transform_group), transform);
    gtk_box_append(GTK_BOX(transform_group), viewer->transform_revealer);
    gtk_box_append(GTK_BOX(actions_box), actions_title);
    gtk_box_append(GTK_BOX(actions_box), transform_group);
    gtk_box_append(GTK_BOX(actions_box), crop);
    GtkWidget *shortcuts = viewer_ui_action_button("preferences-desktop-keyboard-shortcuts-symbolic",
                                                  "Keyboard Shortcuts", FALSE);
    gtk_widget_set_tooltip_text(shortcuts, "Keyboard Shortcuts (F1)");
    g_signal_connect(shortcuts, "clicked", G_CALLBACK(show_shortcuts), viewer);
    gtk_box_append(GTK_BOX(actions_box), shortcuts);
    gtk_popover_set_child(GTK_POPOVER(viewer->actions_popover), actions_box);
    viewer_ui_popover_attach(viewer->actions_popover, viewer->info_button);
    g_signal_connect(viewer->actions_popover,
                     "closed",
                     G_CALLBACK(on_actions_closed),
                     viewer);

    GtkEventController *info_events = gtk_event_controller_legacy_new();
    gtk_event_controller_set_propagation_phase(info_events,
                                               GTK_PHASE_CAPTURE);
    g_signal_connect(info_events,
                     "event",
                     G_CALLBACK(on_info_button_event),
                     viewer);
    gtk_widget_add_controller(viewer->info_button, info_events);
    g_signal_connect(viewer->info_button,
                     "clicked",
                     G_CALLBACK(on_info_button_clicked),
                     viewer);
    return viewer->header.root;
}

static Viewer *
viewer_new(GtkApplication *app)
{
    Viewer *viewer = g_new0(Viewer, 1);
    viewer->app = app;
    viewer->process_started = g_get_monotonic_time();
    viewer->fit_mode = TRUE;
    viewer->zoom_target = 1.0;
    viewer->background_mode = BACKGROUND_AUTO;
    gdk_rgba_parse(&viewer->automatic_background, APP_BACKGROUND);

    install_css();

    viewer->window = gtk_application_window_new(app);
    gtk_window_set_default_size(GTK_WINDOW(viewer->window), 1280, 720);
    gtk_window_set_decorated(GTK_WINDOW(viewer->window), g_getenv("VIEWER_BORDERLESS") == NULL);
    gtk_window_set_title(GTK_WINDOW(viewer->window), "Image");
    g_signal_connect(viewer->window, "close-request", G_CALLBACK(on_window_close), viewer);
    g_signal_connect(viewer->window, "realize", G_CALLBACK(on_window_realize), viewer);
    g_signal_connect(viewer->window, "unrealize", G_CALLBACK(on_window_unrealize), viewer);
    g_signal_connect(viewer->window,
                     "notify::is-active",
                     G_CALLBACK(on_window_is_active_changed),
                     viewer);
    g_signal_connect(viewer->window,
                     "notify::fullscreened",
                     G_CALLBACK(viewer_fullscreen_changed),
                     viewer);
    viewer_ui_watch_focus_loss(viewer->window, on_window_focus_lost, viewer);

    GtkWidget *overlay = gtk_overlay_new();
    gtk_widget_add_css_class(overlay, "viewer-root");
    gtk_window_set_child(GTK_WINDOW(viewer->window), overlay);

    viewer->canvas = g_object_new(image_canvas_get_type(), NULL);
    viewer->canvas->viewer = viewer;
    gtk_overlay_set_child(GTK_OVERLAY(overlay), GTK_WIDGET(viewer->canvas));

    viewer->header_revealer = build_header(viewer);
    gtk_overlay_add_overlay(GTK_OVERLAY(overlay), viewer->header_revealer);
    viewer->crop_toolbar = build_crop_toolbar(viewer);
    gtk_overlay_add_overlay(GTK_OVERLAY(overlay), viewer->crop_toolbar);
    viewer->crop_size_label = gtk_label_new("");
    gtk_widget_add_css_class(viewer->crop_size_label, "viewer-crop-size");
    gtk_widget_set_halign(viewer->crop_size_label, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(viewer->crop_size_label, GTK_ALIGN_END);
    gtk_widget_set_margin_bottom(viewer->crop_size_label, 22);
    gtk_widget_set_can_target(viewer->crop_size_label, FALSE);
    gtk_widget_set_visible(viewer->crop_size_label, FALSE);
    gtk_overlay_add_overlay(GTK_OVERLAY(overlay), viewer->crop_size_label);

    viewer->empty_state = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_name(viewer->empty_state, "status-box");
    gtk_widget_add_css_class(viewer->empty_state, "viewer-status");
    gtk_box_set_spacing(GTK_BOX(viewer->empty_state), 12);
    gtk_widget_set_halign(viewer->empty_state, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(viewer->empty_state, GTK_ALIGN_CENTER);
    gtk_widget_set_margin_start(viewer->empty_state, 24);
    gtk_widget_set_margin_end(viewer->empty_state, 24);

    GtkWidget *empty_icon = gtk_image_new_from_icon_name("image-x-generic-symbolic");
    gtk_widget_set_name(empty_icon, "status-icon");
    gtk_widget_add_css_class(empty_icon, "viewer-status-icon");
    gtk_image_set_pixel_size(GTK_IMAGE(empty_icon), 40);
    gtk_widget_set_size_request(empty_icon, 82, 82);
    gtk_widget_set_halign(empty_icon, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(empty_icon, GTK_ALIGN_CENTER);
    gtk_widget_set_margin_bottom(empty_icon, 8);

    viewer->empty_label = gtk_label_new("");
    gtk_label_set_wrap(GTK_LABEL(viewer->empty_label), TRUE);
    gtk_label_set_wrap_mode(GTK_LABEL(viewer->empty_label), PANGO_WRAP_WORD_CHAR);
    gtk_label_set_justify(GTK_LABEL(viewer->empty_label), GTK_JUSTIFY_CENTER);
    gtk_label_set_max_width_chars(GTK_LABEL(viewer->empty_label), 32);
    gtk_widget_add_css_class(viewer->empty_label, "viewer-empty-title");
    gtk_widget_add_css_class(viewer->empty_label, "viewer-status-title");
    gtk_widget_set_visible(viewer->empty_label, FALSE);

    GtkGesture *empty_click = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(empty_click), GDK_BUTTON_PRIMARY);
    g_signal_connect(empty_click, "pressed", G_CALLBACK(on_empty_label_clicked), viewer);
    gtk_widget_add_controller(viewer->empty_label, GTK_EVENT_CONTROLLER(empty_click));

    viewer->empty_subtitle =
        gtk_label_new("Drag an image here, paste with Ctrl+V, or choose a file");
    gtk_widget_set_name(viewer->empty_subtitle, "status-label");
    gtk_widget_add_css_class(viewer->empty_subtitle, "viewer-status-label");
    gtk_label_set_wrap(GTK_LABEL(viewer->empty_subtitle), TRUE);
    gtk_label_set_justify(GTK_LABEL(viewer->empty_subtitle), GTK_JUSTIFY_CENTER);
    gtk_label_set_max_width_chars(GTK_LABEL(viewer->empty_subtitle), 44);

    viewer->empty_open_button = gtk_label_new("Open Image…");
    gtk_widget_add_css_class(viewer->empty_open_button, "status-open-button");
    gtk_widget_add_css_class(viewer->empty_open_button, "viewer-open-action");
    gtk_widget_set_halign(viewer->empty_open_button, GTK_ALIGN_CENTER);
    gtk_widget_set_margin_top(viewer->empty_open_button, 14);
    gtk_widget_set_focusable(viewer->empty_open_button, TRUE);
    gtk_widget_set_cursor_from_name(viewer->empty_open_button, "pointer");

    GtkGesture *empty_open_click = gtk_gesture_click_new();
    g_signal_connect(empty_open_click,
                     "pressed",
                     G_CALLBACK(empty_open_pressed),
                     viewer);
    g_signal_connect(empty_open_click,
                     "released",
                     G_CALLBACK(empty_open_released),
                     viewer);
    gtk_widget_add_controller(viewer->empty_open_button,
                              GTK_EVENT_CONTROLLER(empty_open_click));

    GtkEventController *empty_open_motion = gtk_event_controller_motion_new();
    g_signal_connect(empty_open_motion,
                     "enter",
                     G_CALLBACK(empty_open_enter),
                     viewer->empty_open_button);
    g_signal_connect(empty_open_motion,
                     "leave",
                     G_CALLBACK(empty_open_leave),
                     viewer->empty_open_button);
    gtk_widget_add_controller(viewer->empty_open_button, empty_open_motion);

    GtkEventController *empty_open_key = gtk_event_controller_key_new();
    g_signal_connect(empty_open_key,
                     "key-pressed",
                     G_CALLBACK(empty_open_key_pressed),
                     viewer);
    gtk_widget_add_controller(viewer->empty_open_button, empty_open_key);

    gtk_box_append(GTK_BOX(viewer->empty_state), empty_icon);
    gtk_box_append(GTK_BOX(viewer->empty_state), viewer->empty_label);
    gtk_box_append(GTK_BOX(viewer->empty_state), viewer->empty_subtitle);
    gtk_box_append(GTK_BOX(viewer->empty_state), viewer->empty_open_button);
    gtk_overlay_add_overlay(GTK_OVERLAY(overlay), viewer->empty_state);

    viewer->spinner = gtk_spinner_new();
    gtk_widget_set_halign(viewer->spinner, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(viewer->spinner, GTK_ALIGN_CENTER);
    gtk_widget_set_margin_top(viewer->spinner, 68);
    gtk_widget_set_visible(viewer->spinner, FALSE);
    gtk_widget_set_can_target(viewer->spinner, FALSE);
    gtk_overlay_add_overlay(GTK_OVERLAY(overlay), viewer->spinner);

    viewer->toast_revealer = gtk_revealer_new();
    gtk_revealer_set_transition_type(GTK_REVEALER(viewer->toast_revealer),
                                     GTK_REVEALER_TRANSITION_TYPE_CROSSFADE);
    gtk_revealer_set_transition_duration(GTK_REVEALER(viewer->toast_revealer), 140);
    gtk_widget_set_halign(viewer->toast_revealer, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(viewer->toast_revealer, GTK_ALIGN_START);
    gtk_widget_set_margin_top(viewer->toast_revealer, 74);
    viewer->toast_label = gtk_label_new("");
    gtk_widget_add_css_class(viewer->toast_label, "viewer-toast");
    gtk_revealer_set_child(GTK_REVEALER(viewer->toast_revealer), viewer->toast_label);
    gtk_overlay_add_overlay(GTK_OVERLAY(overlay), viewer->toast_revealer);

    GtkEventController *keys = gtk_event_controller_key_new();
    g_signal_connect(keys, "key-pressed", G_CALLBACK(on_key_pressed), viewer);
    gtk_widget_add_controller(viewer->window, keys);

    GtkEventController *motion = gtk_event_controller_motion_new();
    gtk_event_controller_set_propagation_phase(motion, GTK_PHASE_CAPTURE);
    g_signal_connect(motion, "motion", G_CALLBACK(on_motion), viewer);
    g_signal_connect(motion, "enter", G_CALLBACK(on_enter), viewer);
    g_signal_connect(motion, "leave", G_CALLBACK(on_leave), viewer);
    gtk_widget_add_controller(overlay, motion);

    GtkEventController *scroll =
        gtk_event_controller_scroll_new(GTK_EVENT_CONTROLLER_SCROLL_BOTH_AXES);
    g_signal_connect(scroll, "scroll", G_CALLBACK(on_scroll), viewer);
    gtk_widget_add_controller(GTK_WIDGET(viewer->canvas), scroll);

    GtkGesture *drag = gtk_gesture_drag_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(drag), 0);
    g_signal_connect(drag, "drag-begin", G_CALLBACK(on_drag_begin), viewer);
    g_signal_connect(drag, "drag-update", G_CALLBACK(on_drag_update), viewer);
    g_signal_connect(drag, "drag-end", G_CALLBACK(on_drag_end), viewer);
    g_signal_connect(drag, "cancel", G_CALLBACK(on_drag_cancel), viewer);
    gtk_widget_add_controller(GTK_WIDGET(viewer->canvas), GTK_EVENT_CONTROLLER(drag));

    GtkGesture *click = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(click), GDK_BUTTON_PRIMARY);
    g_signal_connect(click, "pressed", G_CALLBACK(on_click_pressed), viewer);
    gtk_widget_add_controller(GTK_WIDGET(viewer->canvas), GTK_EVENT_CONTROLLER(click));

    GtkGesture *pinch = gtk_gesture_zoom_new();
    g_signal_connect(pinch, "begin", G_CALLBACK(on_pinch_begin), viewer);
    g_signal_connect(pinch, "scale-changed", G_CALLBACK(on_pinch_scale), viewer);
    g_signal_connect(pinch, "end", G_CALLBACK(on_pinch_end), viewer);
    g_signal_connect(pinch, "cancel", G_CALLBACK(on_pinch_end), viewer);
    gtk_widget_add_controller(GTK_WIDGET(viewer->canvas), GTK_EVENT_CONTROLLER(pinch));

    viewer_ui_install_file_input(viewer->window, viewer_input_files, viewer_input_texture,
                                  viewer_input_message, viewer);

    viewer_update_navigation(viewer);
    viewer_show_controls(viewer);
    gtk_window_maximize(GTK_WINDOW(viewer->window));
    return viewer;
}

static Viewer *
ensure_viewer(GtkApplication *app)
{
    if (global_viewer == NULL)
        global_viewer = viewer_new(app);
    return global_viewer;
}

static void
on_app_activate(GtkApplication *app, gpointer user_data)
{
    (void)user_data;
    Viewer *viewer = ensure_viewer(app);
    gtk_window_present(GTK_WINDOW(viewer->window));
}

static void
on_app_open(GApplication *application,
            GFile **files,
            int n_files,
            const char *hint,
            gpointer user_data)
{
    (void)hint;
    (void)user_data;
    Viewer *viewer = ensure_viewer(GTK_APPLICATION(application));
    viewer_set_open_files(viewer, files, n_files);
    gtk_window_present(GTK_WINDOW(viewer->window));
}

int
main(int argc, char **argv)
{
    const char *renderer = g_getenv("IMAGE_RENDERER");
    /* Prefer smooth pan/zoom on high-refresh displays. Keep the renderer
     * local to Image; IMAGE_RENDERER=cairo selects the lower-memory mode. */
    if (renderer == NULL || *renderer == '\0')
        renderer = "gl";
    g_setenv("GSK_RENDERER", renderer, TRUE);
    if (g_ascii_strcasecmp(renderer, "gl") == 0 ||
        g_ascii_strcasecmp(renderer, "opengl") == 0 ||
        g_ascii_strcasecmp(renderer, "ngl") == 0) {
        /* Partial redraws can lose an unchanged image on the Wayland/GL
         * surface while its texture and snapshot remain valid. Redraw each
         * requested frame in full; this does not schedule extra frames. */
        const char *debug = g_getenv("GSK_DEBUG");
        char *flags = g_strjoin(",", "full-redraw", debug, NULL);
        g_setenv("GSK_DEBUG", flags, TRUE);
        g_free(flags);
    }
    viewer_ui_configure_renderer();
    g_set_application_name("Image");
    prepare_initial_load(argc, argv);
    GtkApplication *app =
        gtk_application_new(APP_ID,
                            G_APPLICATION_HANDLES_OPEN | G_APPLICATION_NON_UNIQUE);
    g_signal_connect(app, "activate", G_CALLBACK(on_app_activate), NULL);
    g_signal_connect(app, "open", G_CALLBACK(on_app_open), NULL);
    int status = g_application_run(G_APPLICATION(app), argc, argv);
    cancel_early_load();
    if (global_viewer != NULL && global_viewer->svg_timeout != 0) {
        g_source_remove(global_viewer->svg_timeout);
        global_viewer->svg_timeout = 0;
    }
    if (global_viewer != NULL)
        g_clear_pointer(&global_viewer->clipboard_paths, g_ptr_array_unref);
    if (global_viewer != NULL)
        g_clear_pointer(&global_viewer->prefetch_skipped, g_hash_table_unref);
    g_object_unref(app);
    return status;
}
