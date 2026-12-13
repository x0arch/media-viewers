/* Small, bounded previews. Seeking skips the intervening video frames. */
typedef struct {
    char *path;
    gint64 duration;
    guint serial;
    int count;
    gboolean use_gpu;
    gboolean audio;
} ThumbnailRequest;

static void
thumbnail_process_cancelled(GCancellable *cancel, gpointer data)
{
    (void)cancel;
    g_subprocess_force_exit(G_SUBPROCESS(data));
}

static void
thumbnail_request_free(gpointer data)
{
    ThumbnailRequest *request = data;
    g_free(request->path);
    g_free(request);
}

static gboolean
thumbnail_batch(ThumbnailRequest *request, cairo_surface_t *strip, int width, int height,
                gboolean use_gpu, GCancellable *cancel)
{
    int count = request->count;
    GPtrArray *argv = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(argv, g_strdup("ffmpeg"));
    g_ptr_array_add(argv, g_strdup("-hide_banner"));
    g_ptr_array_add(argv, g_strdup("-loglevel"));
    g_ptr_array_add(argv, g_strdup("error"));
    g_ptr_array_add(argv, g_strdup("-nostdin"));
    if (use_gpu) {
        g_ptr_array_add(argv, g_strdup("-init_hw_device"));
        g_ptr_array_add(argv, g_strdup("cuda=thumb:0"));
        g_ptr_array_add(argv, g_strdup("-filter_hw_device"));
        g_ptr_array_add(argv, g_strdup("thumb"));
    }
    for (int i = 0; i < count; i++) {
        char time[G_ASCII_DTOSTR_BUF_SIZE];
        g_ascii_dtostr(time, sizeof(time), (double)request->duration / GST_SECOND * (i + .5) / count);
        if (use_gpu) {
            g_ptr_array_add(argv, g_strdup("-hwaccel"));
            g_ptr_array_add(argv, g_strdup("cuda"));
            g_ptr_array_add(argv, g_strdup("-hwaccel_device"));
            g_ptr_array_add(argv, g_strdup("thumb"));
            g_ptr_array_add(argv, g_strdup("-hwaccel_output_format"));
            g_ptr_array_add(argv, g_strdup("cuda"));
        }
        g_ptr_array_add(argv, g_strdup("-threads"));
        g_ptr_array_add(argv, g_strdup("1"));
        g_ptr_array_add(argv, g_strdup("-ss"));
        g_ptr_array_add(argv, g_strdup(time));
        g_ptr_array_add(argv, g_strdup("-i"));
        g_ptr_array_add(argv, g_strdup(request->path));
    }
    GString *filters = g_string_new(NULL);
    for (int i = 0; i < count; i++) {
        g_string_append_printf(filters, "[%d:v]trim=end_frame=1,%s,setpts=PTS-STARTPTS[v%d];",
            i,
            use_gpu
                ? "scale_cuda=96:54:force_original_aspect_ratio=increase:force_divisible_by=2:format=nv12,hwdownload,format=nv12,crop=96:54,format=rgb24"
                : "scale=96:54:force_original_aspect_ratio=increase,crop=96:54,format=rgb24",
            i);
    }
    for (int i = 0; i < count; i++) g_string_append_printf(filters, "[v%d]", i);
    g_string_append_printf(filters, "concat=n=%d:v=1:a=0[strip]", count);
    g_ptr_array_add(argv, g_strdup("-filter_complex_threads"));
    g_ptr_array_add(argv, g_strdup("1"));
    g_ptr_array_add(argv, g_strdup("-filter_complex"));
    g_ptr_array_add(argv, g_string_free(filters, FALSE));
    g_ptr_array_add(argv, g_strdup("-map"));
    g_ptr_array_add(argv, g_strdup("[strip]"));
    g_ptr_array_add(argv, g_strdup("-an"));
    g_ptr_array_add(argv, g_strdup("-fps_mode"));
    g_ptr_array_add(argv, g_strdup("passthrough"));
    g_ptr_array_add(argv, g_strdup("-frames:v"));
    g_ptr_array_add(argv, g_strdup_printf("%d", count));
    g_ptr_array_add(argv, g_strdup("-pix_fmt"));
    g_ptr_array_add(argv, g_strdup("rgb24"));
    g_ptr_array_add(argv, g_strdup("-threads"));
    g_ptr_array_add(argv, g_strdup("1"));
    g_ptr_array_add(argv, g_strdup("-f"));
    g_ptr_array_add(argv, g_strdup("rawvideo"));
    g_ptr_array_add(argv, g_strdup("pipe:1"));
    g_ptr_array_add(argv, NULL);

    GSubprocess *process = g_subprocess_newv((const char *const *)argv->pdata,
        G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_SILENCE, NULL);
    g_ptr_array_unref(argv);
    if (process == NULL) return FALSE;
    gulong cancelled = g_cancellable_connect(cancel, G_CALLBACK(thumbnail_process_cancelled),
                                             g_object_ref(process), g_object_unref);
    GBytes *bytes = NULL;
    gboolean ok = g_subprocess_communicate(process, NULL, cancel, &bytes, NULL, NULL);
    if (!ok) {
        g_subprocess_force_exit(process);
        g_subprocess_wait(process, NULL, NULL);
    }
    gsize length = 0;
    const unsigned char *source = bytes != NULL ? g_bytes_get_data(bytes, &length) : NULL;
    gsize frame_bytes = (gsize)width * height * 3;
    gboolean valid = ok && g_subprocess_get_successful(process) &&
        source != NULL && length == (gsize)count * frame_bytes;
    if (valid) {
        unsigned char *pixels = cairo_image_surface_get_data(strip);
        int stride = cairo_image_surface_get_stride(strip);
        for (int i = 0; i < count; i++) {
            const unsigned char *frame = source + (gsize)i * frame_bytes;
            for (int y = 0; y < height; y++) {
                guint32 * restrict row = (guint32 *)(pixels + y * stride) + i * width;
                const unsigned char * restrict rgb = frame + y * width * 3;
                for (int x = 0; x < width; x++) {
                    row[x] = ((guint32)rgb[0] << 16) | ((guint32)rgb[1] << 8) | (guint32)rgb[2];
                    rgb += 3;
                }
            }
        }
    }
    if (cancelled != 0) g_cancellable_disconnect(cancel, cancelled);
    g_object_unref(process);
    g_clear_pointer(&bytes, g_bytes_unref);
    return valid;
}

static void
thumbnail_worker(GTask *task, gpointer object, gpointer data, GCancellable *cancel)
{
    (void)object;
    ThumbnailRequest *request = data;
    const int width = 96, height = 54;
    cairo_surface_t *strip = cairo_image_surface_create(CAIRO_FORMAT_RGB24, width * request->count, height);
    unsigned char *pixels = cairo_image_surface_get_data(strip);
    int stride = cairo_image_surface_get_stride(strip);
    if (request->audio) {
        /* Downsample a mono analysis stream, bounded to about two million samples.
         * There is no video decoder, CUDA context or continuously running visualizer. */
        int samples = CLAMP((int)(2000000.0 / MAX(1.0, (double)request->duration / GST_SECOND)), 20, 4000);
        char *filter = g_strdup_printf("aformat=channel_layouts=mono,aresample=%d,"
            "showwavespic=s=%dx54:colors=0xd8d8d8:scale=sqrt:filter=peak,format=rgb24", samples, width * request->count);
        const char *args[] = {"ffmpeg", "-v", "error", "-nostdin", "-threads", "1", "-i", request->path,
            "-filter_complex_threads", "1", "-filter_complex", filter, "-frames:v", "1", "-an", "-threads", "1",
            "-f", "rawvideo", "-pix_fmt", "rgb24", "pipe:1", NULL};
        GSubprocess *process = g_subprocess_newv(args, G_SUBPROCESS_FLAGS_STDOUT_PIPE |
                                                G_SUBPROCESS_FLAGS_STDERR_SILENCE, NULL);
        GBytes *bytes = NULL;
        if (process != NULL) {
            gulong id = g_cancellable_connect(cancel, G_CALLBACK(thumbnail_process_cancelled),
                                              g_object_ref(process), g_object_unref);
            gboolean ok = g_subprocess_communicate(process, NULL, cancel, &bytes, NULL, NULL);
            if (!ok) { g_subprocess_force_exit(process); g_subprocess_wait(process, NULL, NULL); }
            gsize size = 0;
            const guint8 *rgb = bytes ? g_bytes_get_data(bytes, &size) : NULL;
            if (ok && g_subprocess_get_successful(process) && size == (gsize)width * request->count * height * 3) {
                for (int y = 0; y < height; y++) {
                    guint32 *row = (guint32 *)(pixels + y * stride);
                    for (int x = 0; x < width * request->count; x++, rgb += 3)
                        row[x] = ((guint32)MAX(35, rgb[0]) << 16) | ((guint32)MAX(35, rgb[1]) << 8) | MAX(35, rgb[2]);
                }
            }
            if (id) g_cancellable_disconnect(cancel, id);
            g_object_unref(process);
        }
        g_clear_pointer(&bytes, g_bytes_unref);
        g_free(filter);
        cairo_surface_mark_dirty(strip);
        if (g_cancellable_is_cancelled(cancel)) {
            cairo_surface_destroy(strip);
            g_task_return_new_error(task, G_IO_ERROR, G_IO_ERROR_CANCELLED, "Cancelled");
        } else g_task_return_pointer(task, strip, (GDestroyNotify)cairo_surface_destroy);
        return;
    }
    gboolean ok = FALSE;
    if (request->use_gpu && !g_cancellable_is_cancelled(cancel))
        ok = thumbnail_batch(request, strip, width, height, TRUE, cancel);
    if (!ok && !g_cancellable_is_cancelled(cancel))
        ok = thumbnail_batch(request, strip, width, height, FALSE, cancel);
    (void)ok;
    cairo_surface_mark_dirty(strip);
    if (g_cancellable_is_cancelled(cancel)) {
        cairo_surface_destroy(strip);
        g_task_return_new_error(task, G_IO_ERROR, G_IO_ERROR_CANCELLED, "Cancelled");
    } else {
        g_task_return_pointer(task, strip, (GDestroyNotify)cairo_surface_destroy);
    }
}

static void
thumbnail_done(GObject *object, GAsyncResult *result, gpointer data)
{
    (void)object;
    (void)data;
    GError *error = NULL;
    cairo_surface_t *strip = g_task_propagate_pointer(G_TASK(result), &error);
    ThumbnailRequest *request = g_task_get_task_data(G_TASK(result));
    if (strip != NULL && player.playbin != NULL && player.trim_active &&
        request->serial == player.trim_thumbnail_serial) {
        g_clear_pointer(&player.trim_strip, cairo_surface_destroy);
        player.trim_strip = strip;
        gtk_widget_queue_draw(player.trim_timeline);
    } else if (strip != NULL) {
        cairo_surface_destroy(strip);
    }
    g_clear_error(&error);
}

static void
trim_load_thumbnails(void)
{
    if (player.trim_thumbnail_cancel != NULL)
        g_cancellable_cancel(player.trim_thumbnail_cancel);
    g_clear_object(&player.trim_thumbnail_cancel);
    g_clear_pointer(&player.trim_strip, cairo_surface_destroy);
    player.trim_thumbnail_cancel = g_cancellable_new();
    ThumbnailRequest *request = g_new0(ThumbnailRequest, 1);
    request->path = viewer_ui_safe_path(player.trim_path);
    request->duration = player.duration_ns;
    request->audio = player.audio_only;
    request->serial = ++player.trim_thumbnail_serial;
    request->count = CLAMP((gtk_widget_get_width(player.trim_timeline) - 40) / 64, 6, 12);
    request->use_gpu = (double)player.video_width * player.video_height >= 3000000 &&
                       g_getenv("VIDEO_TRIM_DISABLE_HW") == NULL;
    GTask *task = g_task_new(player.window, player.trim_thumbnail_cancel, thumbnail_done, NULL);
    g_task_set_task_data(task, request, thumbnail_request_free);
    g_task_run_in_thread(task, thumbnail_worker);
    g_object_unref(task);
}
