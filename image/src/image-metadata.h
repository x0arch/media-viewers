#pragma once

#include <gio/gio.h>

G_BEGIN_DECLS
/* Updates the encoded buffer only; never writes to the source image. */
gboolean image_preserve_metadata(const char *source_path, char **buffer,
                                gsize *length, int width, int height,
                                GError **error);
G_END_DECLS
