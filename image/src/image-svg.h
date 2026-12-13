#pragma once
#include <gtk/gtk.h>
#ifdef HAVE_RESVG
#include <resvg.h>
#else
#include <librsvg/rsvg.h>
#endif

/* One bounded raster, regenerated from the retained vector document on zoom. */
#define IMAGE_SVG_MAX_SIDE 8192
#define IMAGE_SVG_MAX_PIXELS (8 * 1024 * 1024)
#define IMAGE_SVG_INITIAL_SS4_MAX_PIXELS (2 * 1024 * 1024)
#define IMAGE_SVG_INITIAL_SS2_MAX_PIXELS (4 * 1024 * 1024)
#define IMAGE_SVG_DATA "image-svg-document"

typedef struct {
    gatomicrefcount refs;
    GMutex render_lock;
#ifdef HAVE_RESVG
    resvg_render_tree *tree;
#else
    RsvgHandle *handle;
#endif
    double intrinsic_width, intrinsic_height;
    int width, height;
} ImageSvg;

ImageSvg *image_svg_open(const char *path, GError **error);
ImageSvg *image_svg_ref(ImageSvg *svg);
void image_svg_unref(gpointer svg);
double image_svg_max_scale(const ImageSvg *svg);
double image_svg_initial_scale(const ImageSvg *svg, int target_width, int target_height);
void image_svg_dimensions(const ImageSvg *svg, double scale, int *width, int *height);
GdkPixbuf *image_svg_render(ImageSvg *svg, double scale, GError **error);
