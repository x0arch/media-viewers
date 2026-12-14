static gboolean
recover_stalled_repeat(gpointer data)
{
    (void)data;
    player.repeat_recovery_id = 0;
    /* Some demuxer/decoder combinations acknowledge a seek from EOS without
     * producing another frame. Reload only after proving that no frame arrived,
     * and never override a user pause or a newer seek. */
    if (player.playbin != NULL && player.is_playing && (player.loop || player.trim_active) &&
        !player.seeking && !player.seek_preview_in_flight && !player.reload_seek_pending &&
        !player.rate_busy && !player.seek_queued &&
        g_atomic_int_get(&player.rendered_frames) == player.repeat_frame_serial)
        reload_current_at(player.trim_active ? player.trim_start_ns :
                          player.trim_applied ? player.applied_start_ns : 0, TRUE);
    return G_SOURCE_REMOVE;
}

static gboolean
stop_incomplete_video(void)
{
    if (player.audio_only || player.trim_active || player.trim_applied) return FALSE;
    gint64 duration = player.video_duration_ns > 0 ? player.video_duration_ns : player.duration_ns;
    gint64 decoded_end = atomic_load_explicit(&player.video_last_end_ns, memory_order_relaxed);
    /* Container duration describes the intended file, even when Telegram's
     * local copy contains only the beginning. Check frames already delivered
     * to the sink; opening a file must not require a separate full scan. */
    if (duration <= 0 || decoded_end <= 0 ||
        duration - decoded_end <= MAX((gint64)GST_SECOND, player.frame_duration_ns * 3))
        return FALSE;
    if (player.seek_queued) {
        gint64 target = player.queued_seek_ns;
        gboolean playing = player.is_playing || player.seek_resume_pending;
        reload_current_at(target, playing);
        return TRUE;
    }
    frame_reset();
    player.incomplete_eos = TRUE;
    player.at_eos = TRUE;
    player.seek_preview_in_flight = FALSE;
    player.seek_resume_pending = FALSE;
    player.resume_after_seek = FALSE;
    player.reload_seek_pending = FALSE;
    player.repeat_pending = FALSE;
    if (player.seek_watchdog_id != 0) g_source_remove(player.seek_watchdog_id);
    player.seek_watchdog_id = 0;
    if (player.repeat_recovery_id != 0) g_source_remove(player.repeat_recovery_id);
    player.repeat_recovery_id = 0;
    gint64 target = (gint64)llround(player.issued_seek_seconds * GST_SECOND);
    player.last_position_ns = target > decoded_end ? target : MAX((gint64)0, decoded_end - player.frame_duration_ns);
    player.last_position_time = g_get_monotonic_time();
    player.visual_position_time = 0;
    gst_element_set_state(player.playbin, GST_STATE_PAUSED);
    update_play_icon(FALSE);
    tick_cb(NULL);
    show_controls();
    video_notice("This part of the video is unavailable. The file may be corrupted or incomplete.", TRUE);
    return TRUE;
}

static gboolean
bus_cb(GstBus *bus, GstMessage *message, gpointer user_data)
{
    (void)bus;
    (void)user_data;
    switch (GST_MESSAGE_TYPE(message)) {
    case GST_MESSAGE_EOS:
        if (stop_incomplete_video()) break;
        if (!player.audio_only && !player.trim_active && !player.trim_applied) {
            player.at_eos = TRUE;
            resume_save();
        }
        if (player.trim_active || player.loop) {
            /* Keep the decoder and audio clock alive across a repeat. A
             * flushing seek keeps the sink's last frame. Taking an offscreen
             * snapshot here stalls GTK on every repeat of a very short clip,
             * especially with a fullscreen 10-bit frame. Only file reloads
             * need the separate transition picture. */
            player.at_eos = FALSE;
            player.repeat_pending = TRUE;
            if (player.repeat_recovery_id != 0) g_source_remove(player.repeat_recovery_id);
            player.repeat_recovery_id = 0;
            player.repeat_frame_serial = g_atomic_int_get(&player.rendered_frames);
            if (!player.audio_only && visible_duration() <= GST_SECOND)
                player.repeat_recovery_id = g_timeout_add(
                    (guint)CLAMP(player.frame_duration_ns / GST_MSECOND * 2, 50, 250),
                    recover_stalled_repeat, NULL);
            if (!seek_to_position(player.trim_active ? player.trim_start_ns :
                                  player.trim_applied ? player.applied_start_ns : 0))
                player.repeat_pending = FALSE;
        } else if (player.trim_applied) {
            player.at_eos = TRUE;
            gst_element_set_state(player.playbin, GST_STATE_PAUSED);
            update_play_icon(FALSE);
            show_controls();
        } else if (player.playlist != NULL && player.current_index + 1 < player.playlist->len) {
            play_next();
        } else {
            player.at_eos = TRUE;
            gst_element_set_state(player.playbin, GST_STATE_PAUSED);
            update_play_icon(FALSE);
            show_controls();
        }
        break;
    case GST_MESSAGE_ERROR: {
        GError *error = NULL;
        gchar *debug = NULL;
        gst_message_parse_error(message, &error, &debug);
        set_status("Failed to play file",
                   error != NULL ? error->message : "Unknown error",
                   TRUE);
        g_warning("GStreamer: %s\n%s",
                  error != NULL ? error->message : "error",
                  debug != NULL ? debug : "");
        g_clear_error(&error);
        g_free(debug);
        break;
    }
    case GST_MESSAGE_STATE_CHANGED:
        if (GST_MESSAGE_SRC(message) == GST_OBJECT(player.playbin)) {
            GstState old_state;
            GstState new_state;
            GstState pending;
            gst_message_parse_state_changed(message,
                                            &old_state,
                                            &new_state,
                                            &pending);
            (void)old_state;
            (void)pending;
            /* NULL/READY/PAUSED during a reload are internal transitions,
             * not a user pause. Do not flash the play button or timeline. */
            if (player.reload_seek_pending || player.repeat_pending) break;
            /* A flushing seek queues an intermediate PAUSED message before
             * playbin restores PLAYING. By delivery time that message can be
             * stale; use the current state/target for the controls. */
            gst_element_get_state(player.playbin, &new_state, &pending, 0);
            if (player.seeking && (new_state == GST_STATE_PLAYING || pending == GST_STATE_PLAYING))
                gst_element_set_state(player.playbin, GST_STATE_PAUSED);
            player.is_playing = !player.seeking &&
                (new_state == GST_STATE_PLAYING || pending == GST_STATE_PLAYING);
            if (g_getenv("VIDEO_RATE_TRACE") != NULL)
                g_printerr("pipeline state %s -> %s pending %s seek=%d rate_busy=%d\n",
                    gst_element_state_get_name(old_state), gst_element_state_get_name(new_state),
                    gst_element_state_get_name(pending), player.seek_preview_in_flight, player.rate_busy);
            update_play_icon(player.is_playing);
            update_tick_source();
            if (new_state == GST_STATE_PLAYING && player.rate_needs_apply)
                apply_effective_rate();
            tick_cb(NULL);
        }
        break;
    case GST_MESSAGE_ASYNC_DONE:
        if (GST_MESSAGE_SRC(message) == GST_OBJECT(player.playbin)) {
            /* Duration is playback state, even when fullscreen controls hide
             * before the first UI tick. Resume must not depend on their visibility. */
            if (player.duration_ns <= 0)
                gst_element_query_duration(player.playbin, GST_FORMAT_TIME, &player.duration_ns);
            audio_detect_streams();
            if (player.seek_preview_in_flight) complete_seek();
            else if (player.reload_seek_pending) {
                /* Only frames from the requested position may replace the
                 * held image, never the initial preroll or its clear event. */
                player.transition_frame_serial = g_atomic_int_get(&player.rendered_frames);
                if (player.video_sink != NULL)
                    g_object_set(player.video_sink, "show-preroll-frame", TRUE, NULL);
                player.reload_seek_pending = FALSE;
                seek_to_position(player.reload_position_ns);
                gboolean playing = player.reload_playing && !player.seeking;
                gst_element_set_state(player.playbin, playing ? GST_STATE_PLAYING : GST_STATE_PAUSED);
                update_play_icon(playing);
            }
            resume_ready = !player.reload_seek_pending && !player.seek_preview_in_flight;
            update_info();
            tick_cb(NULL);
            if (player.rate_needs_apply) {
                apply_effective_rate();
            }
            if (player.saved_action && !player.reload_seek_pending &&
                !player.seek_preview_in_flight && !player.seek_queued && !player.rate_busy) {
                guint action = player.saved_action;
                player.saved_action = 0;
                if (action == 1) trim_begin(NULL, NULL);
                else if (action == 3) crop_begin(NULL, NULL);
            }
            if (!player.benchmark_printed && g_getenv("FIV_BENCHMARK") != NULL) {
                double milliseconds =
                    (g_get_monotonic_time() - player.process_started) / 1000.0;
                g_printerr("video: first frame ready in %.1f ms\n", milliseconds);
                player.benchmark_printed = TRUE;
            }
        }
        break;
    default:
        break;
    }
    return G_SOURCE_CONTINUE;
}
