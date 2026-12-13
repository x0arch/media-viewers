/* Read neighbouring packet timestamps only on an explicit frame-step request.
 * This avoids a full-file index and handles variable frame intervals and B-frames. */
typedef struct {
    char *path;
    gint64 position, offset, radius;
    int direction;
    guint serial;
    gint media_generation;
    gboolean origin_known;
} FrameRequest;
typedef struct {
    gint64 start, end;
    GArray *timestamps;
} FrameCacheWindow;
static GQueue frame_requests = G_QUEUE_INIT;
static GCancellable *frame_cancel;
static guint frame_serial;
static gboolean frame_busy;
static gint frame_origin_generation = -1;
static gint64 frame_origin;
static GArray *frame_cache;
static gint64 frame_cache_start, frame_cache_end;
static gint frame_cache_generation = -1;

static void frame_request_free(gpointer data)
{
    FrameRequest *request = data;
    g_free(request->path);
    g_free(request);
}

static void frame_cache_window_free(gpointer data)
{
    FrameCacheWindow *window = data;
    if (window->timestamps) g_array_unref(window->timestamps);
    g_free(window);
}

static gint frame_cmp_i64(gconstpointer a, gconstpointer b)
{
    gint64 va = *(const gint64 *)a, vb = *(const gint64 *)b;
    return (va > vb) - (va < vb);
}

static void frame_cancel_process(GCancellable *cancel, gpointer data)
{
    (void)cancel;
    g_subprocess_force_exit(G_SUBPROCESS(data));
}

static void frame_reset(void)
{
    frame_serial++;
    g_queue_clear(&frame_requests);
    if (frame_cancel) g_cancellable_cancel(frame_cancel);
    g_clear_object(&frame_cancel);
    frame_busy = FALSE;
    frame_precision = FALSE;
    g_clear_pointer(&frame_cache, g_array_unref);
    frame_cache_generation = -1;
}

static gboolean frame_neighbor_from_cache(gint64 position, int direction, gint64 *out)
{
    if (!frame_cache || frame_cache->len == 0) return FALSE;
    if (frame_cache_generation != g_atomic_int_get(&player.media_generation)) return FALSE;
    if (position < frame_cache_start || position > frame_cache_end) return FALSE;
    gint64 current = -1;
    for (guint i = 0; i < frame_cache->len; i++) {
        gint64 ts = g_array_index(frame_cache, gint64, i);
        if (ts <= position + 2 * GST_USECOND) current = ts;
        else break;
    }
    if (current < 0) current = position;
    gint64 best = -1;
    if (direction > 0) {
        for (guint i = 0; i < frame_cache->len; i++) {
            gint64 ts = g_array_index(frame_cache, gint64, i);
            if (ts > current + 2 * GST_USECOND) { best = ts; break; }
        }
        /* Do not accept cache miss near the right boundary; re-probe the next window. */
        if (best < 0 && position + MAX(player.frame_duration_ns * 2, 200 * GST_MSECOND) >= frame_cache_end)
            return FALSE;
    } else {
        for (guint i = frame_cache->len; i > 0; i--) {
            gint64 ts = g_array_index(frame_cache, gint64, i - 1);
            if (ts < current - 2 * GST_USECOND) { best = ts; break; }
        }
        if (best < 0 && frame_cache_start > 0 &&
            position - MAX(player.frame_duration_ns * 2, 200 * GST_MSECOND) <= frame_cache_start)
            return FALSE;
    }
    *out = best;
    return best >= 0;
}

static void frame_find_worker(GTask *task, gpointer source, gpointer data, GCancellable *cancel)
{
    (void)source;
    FrameRequest *request = data;
    if (!request->origin_known) {
        GError *error = NULL;
        GSubprocess *probe = g_subprocess_new(G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_SILENCE,
            &error, "ffprobe", "-v", "error", "-show_entries", "format=start_time",
            "-of", "default=noprint_wrappers=1:nokey=1", request->path, NULL);
        if (!probe) { g_task_return_error(task, error); return; }
        gulong handler = g_cancellable_connect(cancel, G_CALLBACK(frame_cancel_process),
                                               g_object_ref(probe), g_object_unref);
        char *text = NULL;
        gboolean ok = g_subprocess_communicate_utf8(probe, NULL, cancel, &text, NULL, &error);
        if (!ok) { g_subprocess_force_exit(probe); g_subprocess_wait(probe, NULL, NULL); }
        else if (!g_subprocess_get_successful(probe))
            g_set_error_literal(&error, G_IO_ERROR, G_IO_ERROR_FAILED, "Failed to read video timestamps");
        if (handler) g_cancellable_disconnect(cancel, handler);
        g_object_unref(probe);
        if (error) { g_free(text); g_task_return_error(task, error); return; }
        double origin = text ? g_ascii_strtod(text, NULL) : 0;
        request->offset = isfinite(origin) && fabs(origin) < (double)G_MAXINT64 / GST_SECOND
            ? (gint64)llround(origin * GST_SECOND) : 0;
        g_free(text);
    }
    char start[G_ASCII_DTOSTR_BUF_SIZE], end[G_ASCII_DTOSTR_BUF_SIZE];
    double absolute = (double)(request->position + request->offset) / GST_SECOND;
    double radius = (double)request->radius / GST_SECOND;
    g_ascii_dtostr(start, sizeof(start), MAX(0.0, absolute - radius));
    g_ascii_dtostr(end, sizeof(end), absolute + radius);
    char *interval = g_strdup_printf("%s%%%s", start, end);
    GError *error = NULL;
    GSubprocess *process = g_subprocess_new(G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_PIPE,
        &error, "ffprobe", "-v", "error", "-select_streams", "v:0", "-read_intervals", interval,
        "-show_entries", "packet=pts_time", "-of", "csv=p=0", request->path, NULL);
    g_free(interval);
    if (!process) { g_task_return_error(task, error); return; }
    gulong handler = g_cancellable_connect(cancel, G_CALLBACK(frame_cancel_process),
                                           g_object_ref(process), g_object_unref);
    char *output = NULL, *messages = NULL;
    gboolean success = g_subprocess_communicate_utf8(process, NULL, cancel, &output, &messages, &error);
    if (!success) {
        g_subprocess_force_exit(process);
        g_subprocess_wait(process, NULL, NULL);
    } else if (!g_subprocess_get_successful(process)) {
        g_set_error(&error, G_IO_ERROR, G_IO_ERROR_FAILED, "Failed to locate adjacent frame: %.180s",
                    messages ? messages : "ffprobe");
    }
    if (handler) g_cancellable_disconnect(cancel, handler);
    g_object_unref(process);
    g_free(messages);
    if (error) { g_free(output); g_task_return_error(task, error); return; }
    GArray *timestamps = g_array_new(FALSE, FALSE, sizeof(gint64));
    const char *p = output ? output : "";
    while (*p) {
        char *tail = NULL;
        double seconds = g_ascii_strtod(p, &tail);
        if (tail != p && isfinite(seconds) && fabs(seconds) <= (double)G_MAXINT64 / GST_SECOND) {
            gint64 timestamp = (gint64)llround(seconds * GST_SECOND) - request->offset;
            if (timestamp >= 0) g_array_append_val(timestamps, timestamp);
        }
        while (*tail && *tail != '\n') tail++;
        if (*tail == '\n') tail++;
        p = tail;
    }
    g_array_sort(timestamps, frame_cmp_i64);
    g_free(output);
    FrameCacheWindow *window = g_new0(FrameCacheWindow, 1);
    double win_start = MAX(0.0, absolute - radius) - (double)request->offset / GST_SECOND;
    double win_end = (absolute + radius) - (double)request->offset / GST_SECOND;
    window->start = MAX((gint64)0, (gint64)llround(win_start * GST_SECOND));
    window->end = MAX(window->start, (gint64)llround(win_end * GST_SECOND));
    window->timestamps = timestamps;
    g_task_return_pointer(task, window, frame_cache_window_free);
}

static void frame_apply_target(gint64 target)
{
    gboolean in_range = target >= 0;
    if (in_range && player.trim_active)
        in_range = target >= player.trim_start_ns && target < player.trim_end_ns;
    if (in_range && player.trim_applied)
        in_range = target >= player.applied_start_ns && target < player.applied_end_ns;
    if (in_range && !player.is_playing && !player.trim_saving && !player.seeking) {
        if (player.trim_active) {
            player.trim_position_ns = target;
            trim_update_position();
        }
        frame_seek_call = TRUE;
        frame_precision = TRUE;
        // Round inside the chosen frame, never into the preceding frame.
        seek_to_position(target + GST_USECOND);
        frame_seek_call = FALSE;
    }
}

static void frame_found(GObject *source, GAsyncResult *result, gpointer data)
{
    (void)source; (void)data;
    GTask *task = G_TASK(result);
    FrameRequest *request = g_task_get_task_data(task);
    GError *error = NULL;
    FrameCacheWindow *window = g_task_propagate_pointer(task, &error);
    if (request->serial == frame_serial) {
        frame_busy = FALSE;
        if (!error) {
            frame_origin = request->offset;
            frame_origin_generation = request->media_generation;
            if (window && window->timestamps) {
                g_clear_pointer(&frame_cache, g_array_unref);
                frame_cache = g_array_ref(window->timestamps);
                frame_cache_start = window->start;
                frame_cache_end = window->end;
                frame_cache_generation = request->media_generation;
            }
        }
        if (error && !g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED)) video_notice(error->message, FALSE);
        gint64 target = -1;
        if (window && frame_neighbor_from_cache(request->position, request->direction, &target))
            frame_apply_target(target);
        frame_next();
    }
    if (window) frame_cache_window_free(window);
    g_clear_error(&error);
}

static void frame_next(void)
{
    if (frame_busy || player.seek_preview_in_flight || player.reload_seek_pending || player.rate_busy ||
        g_queue_is_empty(&frame_requests)) return;
    if (player.is_playing || !player.playbin || player.trim_saving || player.seeking) { frame_reset(); return; }
    gint64 position = 0;
    if (!query_position(&position)) { frame_reset(); return; }
    int direction = GPOINTER_TO_INT(g_queue_peek_head(&frame_requests));
    gint64 cached = -1;
    if (frame_neighbor_from_cache(position, direction, &cached)) {
        g_queue_pop_head(&frame_requests);
        frame_apply_target(cached);
        frame_next();
        return;
    }
    FrameRequest *request = g_new0(FrameRequest, 1);
    request->path = viewer_ui_safe_path(g_ptr_array_index(player.playlist, player.current_index));
    request->position = position;
    request->media_generation = g_atomic_int_get(&player.media_generation);
    request->origin_known = frame_origin_generation == request->media_generation;
    request->offset = request->origin_known ? frame_origin : 0;
    request->radius = MAX(2 * GST_SECOND, player.frame_duration_ns * 2);
    request->direction = GPOINTER_TO_INT(g_queue_pop_head(&frame_requests));
    request->serial = frame_serial;
    frame_busy = TRUE;
    g_clear_object(&frame_cancel);
    frame_cancel = g_cancellable_new();
    GTask *task = g_task_new(NULL, frame_cancel, frame_found, NULL);
    g_task_set_task_data(task, request, frame_request_free);
    g_task_run_in_thread(task, frame_find_worker);
    g_object_unref(task);
}

static void frame_step(int direction)
{
    if (player.audio_only) return;
    if (!player.playbin || !player.playlist || !player.playlist->len || player.is_playing ||
        player.trim_saving || player.seeking || player.status_visible) return;
    if (g_queue_get_length(&frame_requests) < 32)
        g_queue_push_tail(&frame_requests, GINT_TO_POINTER(direction));
    frame_next();
    show_controls();
}
