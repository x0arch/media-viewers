/* Rate requests are coalesced on the GTK thread. GStreamer may wait for a
 * streaming pad while handling an instant-rate event, so send it in a single
 * worker and serialize it with file replacement and flushing seeks. */
typedef struct {
    GstElement *pipeline;
    gint generation;
    double rate;
} RateRequest;

static void
rate_request_free(gpointer data)
{
    RateRequest *request = data;
    gst_object_unref(request->pipeline);
    g_free(request);
}

static void
rate_worker(GTask *task, gpointer object, gpointer data, GCancellable *cancel)
{
    (void)object; (void)cancel;
    RateRequest *request = data;
    gboolean accepted = FALSE;
    gint64 started = g_get_monotonic_time();
    if (g_getenv("VIDEO_RATE_TRACE") != NULL) g_printerr("rate worker begin %.2f\n", request->rate);
    g_mutex_lock(&rate_mutex);
    if (request->generation == g_atomic_int_get(&player.media_generation)) {
        GstEvent *event = gst_event_new_seek(request->rate, GST_FORMAT_TIME,
            GST_SEEK_FLAG_INSTANT_RATE_CHANGE,
            GST_SEEK_TYPE_NONE, 0, GST_SEEK_TYPE_NONE, 0);
        g_atomic_int_set(&player.instant_rate_seqnum, gst_event_get_seqnum(event));
        accepted = gst_element_send_event(request->pipeline, event);
        if (!accepted) {
            gint64 position = 0;
            g_atomic_int_set(&player.instant_rate_seqnum, GST_SEQNUM_INVALID);
            if (gst_element_query_position(request->pipeline, GST_FORMAT_TIME, &position))
                accepted = gst_element_seek(request->pipeline, request->rate,
                    GST_FORMAT_TIME, GST_SEEK_FLAG_NONE, GST_SEEK_TYPE_SET, position,
                    GST_SEEK_TYPE_NONE, GST_CLOCK_TIME_NONE);
        }
    }
    g_mutex_unlock(&rate_mutex);
    if (g_getenv("VIDEO_RATE_TRACE") != NULL) g_printerr("rate worker end %.2f accepted=%d elapsed_ms=%.3f\n",
        request->rate, accepted, (double)(g_get_monotonic_time() - started)/1000);
    g_task_return_boolean(task, accepted);
}

static void
rate_done(GObject *object, GAsyncResult *result, gpointer data)
{
    (void)object; (void)data;
    RateRequest *request = g_task_get_task_data(G_TASK(result));
    gboolean accepted = g_task_propagate_boolean(G_TASK(result), NULL);
    player.rate_busy = FALSE;
    if (g_getenv("VIDEO_RATE_TRACE") != NULL) g_printerr("rate done %.2f playing=%d controls=%d tick=%u seeking=%d\n",
        request->rate, player.is_playing, player.controls_visible, player.tick_id, player.seek_preview_in_flight);
    if (player.playbin == NULL) return;
    if (request->generation == g_atomic_int_get(&player.media_generation) && accepted)
        player.applied_rate = request->rate;
    player.rate_needs_apply = fabs(player.applied_rate - effective_playback_rate()) > .0001;
    if (player.seek_queued && !player.seek_preview_in_flight) {
        gint64 target = player.queued_seek_ns;
        player.seek_queued = FALSE;
        seek_to_position(target);
    } else if (player.rate_needs_apply && (accepted ||
               request->generation != g_atomic_int_get(&player.media_generation))) apply_effective_rate();
}

static gboolean
rate_start(gpointer data)
{
    (void)data;
    player.rate_timer_id = 0;
    if (player.playbin == NULL || player.rate_busy || player.seek_preview_in_flight || player.seeking)
        return G_SOURCE_REMOVE;
    GstState state, pending;
    if (gst_element_get_state(player.playbin, &state, &pending, 0) == GST_STATE_CHANGE_ASYNC ||
        state < GST_STATE_PAUSED || player.at_eos)
        return G_SOURCE_REMOVE;
    double rate = effective_playback_rate();
    if (fabs(player.applied_rate - rate) < .0001) {
        player.rate_needs_apply = FALSE;
        return G_SOURCE_REMOVE;
    }
    /* Audio parsers can reject instant-rate changes, then deadlock on the
     * non-flushing fallback while paused. A bounded flushing audio seek also
     * makes the sink resample at the new rate, so pitch follows speed. */
    if (player.audio_only) {
        gint64 position = position_hint();
        query_position(&position);
        if (seek_to_position(position)) player.rate_needs_apply = FALSE;
        return G_SOURCE_REMOVE;
    }
    RateRequest *request = g_new0(RateRequest, 1);
    request->pipeline = gst_object_ref(player.playbin);
    request->generation = g_atomic_int_get(&player.media_generation);
    request->rate = rate;
    player.rate_busy = TRUE;
    GTask *task = g_task_new(NULL, NULL, rate_done, NULL);
    g_task_set_task_data(task, request, rate_request_free);
    g_task_run_in_thread(task, rate_worker);
    g_object_unref(task);
    return G_SOURCE_REMOVE;
}

static void
apply_effective_rate(void)
{
    player.rate_needs_apply = fabs(player.applied_rate - effective_playback_rate()) > .0001;
    if (player.rate_needs_apply && player.playbin != NULL && player.rate_timer_id == 0 && !player.rate_busy)
        player.rate_timer_id = g_timeout_add(35, rate_start, NULL);
}
