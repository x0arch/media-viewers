#include "image-svg.h"
#include <math.h>
#include <string.h>

#define IMAGE_SVG_MAX_DECOMPRESSED_BYTES (64u * 1024u * 1024u)

ImageSvg *image_svg_ref(ImageSvg *svg)
{
    g_atomic_ref_count_inc(&svg->refs);
    return svg;
}

void image_svg_unref(gpointer data)
{
    ImageSvg *svg = data;
    if (g_atomic_ref_count_dec(&svg->refs)) {
#ifdef HAVE_RESVG
        if (svg->tree != NULL) resvg_tree_destroy(svg->tree);
#else
        g_clear_object(&svg->handle);
#endif
        g_mutex_clear(&svg->render_lock);
        g_free(svg);
    }
}

static guchar *svg_maybe_decompress_gzip(const guchar *data, gsize len, gsize *out_len)
{
    if (len < 2 || data[0] != 0x1f || data[1] != 0x8b) return NULL;
    GZlibDecompressor *decomp = g_zlib_decompressor_new(G_ZLIB_COMPRESSOR_FORMAT_GZIP);
    GByteArray *out = g_byte_array_new();
    gsize in_pos = 0;
    gboolean ok = TRUE;
    while (ok) {
        guchar chunk[32768];
        gsize bytes_read = 0, bytes_written = 0;
        GConverterFlags flags = in_pos >= len ? G_CONVERTER_INPUT_AT_END : G_CONVERTER_NO_FLAGS;
        GConverterResult res = g_converter_convert(G_CONVERTER(decomp),
                                                   data + in_pos, len - in_pos,
                                                   chunk, sizeof(chunk), flags,
                                                   &bytes_read, &bytes_written, NULL);
        if (bytes_written > 0) {
            if (out->len + bytes_written > IMAGE_SVG_MAX_DECOMPRESSED_BYTES) {
                ok = FALSE;
                break;
            }
            g_byte_array_append(out, chunk, (guint)bytes_written);
        }
        in_pos += bytes_read;
        if (res == G_CONVERTER_FINISHED) break;
        if (res == G_CONVERTER_ERROR || (bytes_read == 0 && bytes_written == 0)) {
            ok = FALSE;
            break;
        }
    }
    g_object_unref(decomp);
    if (!ok) {
        g_byte_array_free(out, TRUE);
        return NULL;
    }
    *out_len = out->len;
    return g_byte_array_free(out, FALSE);
}

#ifdef HAVE_RESVG
static gboolean svg_data_has_text(const char *data, gsize len)
{
    const char needle[] = "<text";
    const gsize nlen = sizeof(needle) - 1;
    if (len < nlen) return FALSE;
    for (gsize i = 0; i <= len - nlen; i++) {
        if (data[i] != '<') continue;
        gboolean match = TRUE;
        for (gsize j = 1; j < nlen; j++) {
            if (g_ascii_tolower((guchar)data[i + j]) != (guchar)needle[j]) {
                match = FALSE;
                break;
            }
        }
        if (match) return TRUE;
    }
    return FALSE;
}

static resvg_options *svg_make_options(gboolean load_fonts)
{
    resvg_options *opt = resvg_options_create();
    resvg_options_set_dpi(opt, 96.0f);
    resvg_options_set_shape_rendering_mode(opt, RESVG_SHAPE_RENDERING_GEOMETRIC_PRECISION);
    resvg_options_set_image_rendering_mode(opt, RESVG_IMAGE_RENDERING_OPTIMIZE_QUALITY);
    if (load_fonts) resvg_options_load_system_fonts(opt);
    return opt;
}
#endif

ImageSvg *image_svg_open(const char *path, GError **error)
{
    gchar *raw = NULL;
    gsize raw_len = 0;
    if (!g_file_get_contents(path, &raw, &raw_len, error)) return NULL;

    gsize decomp_len = 0;
    guchar *decomp = svg_maybe_decompress_gzip((const guchar *)raw, raw_len, &decomp_len);

#ifdef HAVE_RESVG
    gboolean needs_fonts = decomp != NULL
        ? svg_data_has_text((const char *)decomp, decomp_len)
        : svg_data_has_text(raw, raw_len);
    g_free(decomp);

    static GMutex opt_lock;
    static resvg_options *svg_options_fast = NULL;
    static resvg_options *svg_options_fonts = NULL;

    char *dir = g_path_get_dirname(path);
    resvg_render_tree *tree = NULL;

    g_mutex_lock(&opt_lock);
    resvg_options *opt = needs_fonts ? svg_options_fonts : svg_options_fast;
    if (opt == NULL) {
        opt = svg_make_options(needs_fonts);
        if (needs_fonts) svg_options_fonts = opt;
        else svg_options_fast = opt;
    }
    resvg_options_set_resources_dir(opt, dir);
    int32_t rc = resvg_parse_tree_from_data(raw, (uintptr_t)raw_len, opt, &tree);
    resvg_options_set_resources_dir(opt, NULL);
    g_mutex_unlock(&opt_lock);

    g_free(dir);
    g_free(raw);

    if (rc != RESVG_OK || tree == NULL) {
        if (tree != NULL) resvg_tree_destroy(tree);
        const char *msg = rc == RESVG_ERROR_INVALID_SIZE
            ? "Invalid SVG dimensions"
            : "Failed to parse SVG";
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, msg);
        return NULL;
    }

    resvg_size size = resvg_get_image_size(tree);
    if (!isfinite(size.width) || !isfinite(size.height) || size.width <= 0.0f || size.height <= 0.0f ||
        size.width > (double)G_MAXINT || size.height > (double)G_MAXINT) {
        resvg_tree_destroy(tree);
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "Invalid SVG dimensions");
        return NULL;
    }

    ImageSvg *svg = g_new0(ImageSvg, 1);
    g_atomic_ref_count_init(&svg->refs);
    g_mutex_init(&svg->render_lock);
    svg->tree = tree;
    svg->intrinsic_width = size.width;
    svg->intrinsic_height = size.height;
    svg->width = MAX(1, (int)ceil(size.width));
    svg->height = MAX(1, (int)ceil(size.height));
    return svg;
#else
    const guint8 *svg_bytes = decomp != NULL ? decomp : (const guint8 *)raw;
    gsize svg_len = decomp != NULL ? decomp_len : raw_len;
    RsvgHandle *handle = rsvg_handle_new();
    GFile *base_file = g_file_new_for_path(path);
    rsvg_handle_set_base_gfile(handle, base_file);
    g_object_unref(base_file);
    rsvg_handle_set_dpi(handle, 96.0);
    GInputStream *stream = g_memory_input_stream_new_from_data(svg_bytes, (gssize)svg_len, NULL);
    gboolean loaded = rsvg_handle_read_stream_sync(handle, stream, NULL, error);
    g_object_unref(stream);
    g_free(decomp);
    g_free(raw);
    if (!loaded) {
        g_object_unref(handle);
        return NULL;
    }

    gdouble intrinsic_w = 0.0, intrinsic_h = 0.0;
    if (!rsvg_handle_get_intrinsic_size_in_pixels(handle, &intrinsic_w, &intrinsic_h) ||
        !isfinite(intrinsic_w) || !isfinite(intrinsic_h) ||
        intrinsic_w <= 0.0 || intrinsic_h <= 0.0) {
        RsvgRectangle vp = {0.0, 0.0, 1024.0, 1024.0};
        RsvgRectangle ink = {0}, logical = {0};
        if (rsvg_handle_get_geometry_for_layer(handle, NULL, &vp, &ink, &logical, NULL)) {
            intrinsic_w = logical.width > 0.0 ? logical.width : ink.width;
            intrinsic_h = logical.height > 0.0 ? logical.height : ink.height;
        }
    }
    if (!isfinite(intrinsic_w) || !isfinite(intrinsic_h) ||
        intrinsic_w <= 0.0 || intrinsic_h <= 0.0 ||
        intrinsic_w > (double)G_MAXINT || intrinsic_h > (double)G_MAXINT) {
        g_object_unref(handle);
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "Invalid SVG dimensions");
        return NULL;
    }

    ImageSvg *svg = g_new0(ImageSvg, 1);
    g_atomic_ref_count_init(&svg->refs);
    g_mutex_init(&svg->render_lock);
    svg->handle = handle;
    svg->intrinsic_width = intrinsic_w;
    svg->intrinsic_height = intrinsic_h;
    svg->width = MAX(1, (int)ceil(intrinsic_w));
    svg->height = MAX(1, (int)ceil(intrinsic_h));
    return svg;
#endif
}

double image_svg_max_scale(const ImageSvg *svg)
{
    return MIN((double)IMAGE_SVG_MAX_SIDE / MAX(svg->width, svg->height),
               sqrt((double)IMAGE_SVG_MAX_PIXELS / ((double)svg->width * svg->height)));
}

double image_svg_initial_scale(const ImageSvg *svg, int target_width, int target_height)
{
    double max_scale = image_svg_max_scale(svg);
    double base = 1.0;
    if (target_width > 0 && target_height > 0)
        base = MIN(1.0, MIN((double)target_width / svg->width,
                            (double)target_height / svg->height));
    base = MIN(base, max_scale);
    double base_pixels = (double)svg->width * svg->height * base * base;
    double ss = 1.0;
    if (base * 4.0 <= max_scale && base_pixels * 16.0 <= IMAGE_SVG_INITIAL_SS4_MAX_PIXELS)
        ss = 4.0;
    else if (base * 2.0 <= max_scale && base_pixels * 4.0 <= IMAGE_SVG_INITIAL_SS2_MAX_PIXELS)
        ss = 2.0;
    return MIN(base * ss, max_scale);
}

void image_svg_dimensions(const ImageSvg *svg, double scale, int *width, int *height)
{
    scale = isfinite(scale) ? MIN(MAX(scale, 0), image_svg_max_scale(svg)) : image_svg_max_scale(svg);
    *width = MAX(1, (int)floor(svg->width * scale));
    *height = MAX(1, (int)floor(svg->height * scale));
}

static void image_svg_free_pixels(guchar *pixels, gpointer data)
{
    (void)data;
    g_free(pixels);
}

GdkPixbuf *image_svg_render(ImageSvg *svg, double scale, GError **error)
{
    int width, height;
    image_svg_dimensions(svg, scale, &width, &height);
    gsize row_bytes = 0, byte_count = 0;
    if (!g_size_checked_mul(&row_bytes, (gsize)width, 4) ||
        !g_size_checked_mul(&byte_count, row_bytes, (gsize)height)) {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "SVG raster size overflow");
        return NULL;
    }
    guchar *pixels = g_try_malloc0(byte_count);
    if (pixels == NULL) {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED, "Failed to allocate SVG buffer");
        return NULL;
    }

#ifdef HAVE_RESVG
    resvg_transform transform = {
        (float)((double)width / svg->intrinsic_width), 0.0f,
        0.0f, (float)((double)height / svg->intrinsic_height),
        0.0f, 0.0f,
    };
    g_mutex_lock(&svg->render_lock);
    resvg_render(svg->tree, transform, (uint32_t)width, (uint32_t)height, (char *)pixels);
    g_mutex_unlock(&svg->render_lock);

    for (gsize i = 0; i < byte_count; i += 4) {
        guint a = pixels[i + 3];
        if (a == 0) {
            pixels[i] = pixels[i + 1] = pixels[i + 2] = 0;
        } else if (a < 255) {
            guint r = (pixels[i] * 255u + a / 2u) / a;
            guint g = (pixels[i + 1] * 255u + a / 2u) / a;
            guint b = (pixels[i + 2] * 255u + a / 2u) / a;
            pixels[i] = (guchar)MIN(r, 255u);
            pixels[i + 1] = (guchar)MIN(g, 255u);
            pixels[i + 2] = (guchar)MIN(b, 255u);
        }
    }
#else
    cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height);
    if (cairo_surface_status(surface) != CAIRO_STATUS_SUCCESS) {
        cairo_surface_destroy(surface);
        g_free(pixels);
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED, "Failed to create Cairo surface for SVG");
        return NULL;
    }
    cairo_t *cr = cairo_create(surface);
    RsvgRectangle viewport = {0.0, 0.0, (double)width, (double)height};
    g_mutex_lock(&svg->render_lock);
    gboolean rendered = rsvg_handle_render_document(svg->handle, cr, &viewport, error);
    g_mutex_unlock(&svg->render_lock);
    cairo_destroy(cr);
    if (!rendered) {
        cairo_surface_destroy(surface);
        g_free(pixels);
        return NULL;
    }
    cairo_surface_flush(surface);
    const guchar *src = cairo_image_surface_get_data(surface);
    int src_stride = cairo_image_surface_get_stride(surface);
    for (int y = 0; y < height; y++) {
        const guint32 *src_row = (const guint32 *)(src + (gsize)y * (gsize)src_stride);
        guchar *dst = pixels + (gsize)y * row_bytes;
        for (int x = 0; x < width; x++) {
            guint32 argb = src_row[x];
            guint a = (argb >> 24) & 0xffu;
            guint r = (argb >> 16) & 0xffu;
            guint g = (argb >> 8) & 0xffu;
            guint b = argb & 0xffu;
            if (a > 0 && a < 255) {
                r = (r * 255u + a / 2u) / a;
                g = (g * 255u + a / 2u) / a;
                b = (b * 255u + a / 2u) / a;
            }
            dst[x * 4 + 0] = a == 0 ? 0 : (guchar)MIN(r, 255u);
            dst[x * 4 + 1] = a == 0 ? 0 : (guchar)MIN(g, 255u);
            dst[x * 4 + 2] = a == 0 ? 0 : (guchar)MIN(b, 255u);
            dst[x * 4 + 3] = (guchar)a;
        }
    }
    cairo_surface_destroy(surface);
#endif

    GdkPixbuf *pixbuf = gdk_pixbuf_new_from_data(pixels, GDK_COLORSPACE_RGB, TRUE, 8,
                                                 width, height, (int)row_bytes,
                                                 image_svg_free_pixels, NULL);
    if (pixbuf == NULL) {
        g_free(pixels);
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED, "Failed to render SVG");
        return NULL;
    }
    g_object_set_data_full(G_OBJECT(pixbuf), IMAGE_SVG_DATA, image_svg_ref(svg), image_svg_unref);
    return pixbuf;
}
