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

#include "image-canvas.c"
#include "image-zoom.c"
#include "image-controls.c"
#include "image-cache.c"
#include "image-decode.c"
#include "image-load.c"
#include "image-navigation.c"
#include "image-gestures.c"
#include "image-input.c"

static void button_fullscreen(GtkButton *button, gpointer data)
{
    (void)button;
    viewer_toggle_fullscreen(data);
}

#include "image-crop.c"
#include "image-crop-history.c"
#include "image-crop-save.c"
#include "image-crop-toolbar.c"
#include "image-window-events.c"
#include "image-header.c"
#include "image-window.c"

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
