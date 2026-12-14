static void
toggle_play(void)
{
    frame_reset();
    if (player.playbin == NULL || player.playlist == NULL ||
        player.playlist->len == 0)
        return;
    if (player.seeking) return;
    if (player.reload_seek_pending) {
        /* The decoder must finish its hidden preroll before it can play.
         * A click here changes the intended state, not that temporary pause. */
        player.reload_playing = !player.reload_playing;
        player.is_playing = player.reload_playing;
        update_play_icon(player.reload_playing);
        show_feedback(player.reload_playing ? 1 : 2);
        show_controls();
        return;
    }
    if (player.repeat_pending) {
        player.is_playing = !player.is_playing;
        gst_element_set_state(player.playbin, player.is_playing ? GST_STATE_PLAYING : GST_STATE_PAUSED);
        update_play_icon(player.is_playing);
        update_tick_source();
        show_feedback(player.is_playing ? 1 : 2);
        show_controls();
        return;
    }
    if (player.at_eos) {
        /* An exhausted pipeline may still report PLAYING while a held key
         * or a pending state change completes. Restart before testing state. */
        reload_current_at(player.trim_applied ? player.applied_start_ns : 0, TRUE);
        update_play_icon(TRUE);
        show_feedback(1);
        show_controls();
        return;
    }
    GstState state = GST_STATE_NULL, pending = GST_STATE_VOID_PENDING;
    gst_element_get_state(player.playbin, &state, &pending, 0);
    if (state == GST_STATE_PLAYING || pending == GST_STATE_PLAYING) {
        player.is_playing = FALSE;
        gst_element_set_state(player.playbin, GST_STATE_PAUSED);
        update_play_icon(FALSE);
        show_feedback(2);
    } else {
        player.is_playing = TRUE;
        gst_element_set_state(player.playbin, GST_STATE_PLAYING);
        update_play_icon(TRUE);
        show_feedback(1);
    }
    show_controls();
}

static gboolean
seek_watchdog(gpointer data)
{
    (void)data;
    if (!player.seek_preview_in_flight) {
        player.seek_watchdog_id = 0;
        return G_SOURCE_REMOVE;
    }
    GstState state, pending;
    gst_element_get_state(player.playbin, &state, &pending, 0);
    gint64 elapsed = g_get_monotonic_time() - player.seek_started;
    gint64 position = 0;
    gboolean have_position = elapsed > 250000 && query_position(&position);
    double allowance = state == GST_STATE_PLAYING ? elapsed / 1000000.0 * effective_playback_rate() : 0;
    gboolean near_target = have_position && fabs((double)position / GST_SECOND - player.issued_seek_seconds) < .25 + allowance;
    if ((elapsed > 250000 && pending == GST_STATE_VOID_PENDING && near_target) || elapsed > 3000000) {
        player.seek_watchdog_id = 0;
        complete_seek();
        return G_SOURCE_REMOVE;
    }
    return G_SOURCE_CONTINUE;
}

static gboolean
seek_to_position(gint64 target)
{
    if (!frame_seek_call) frame_reset();
    if (player.playbin == NULL)
        return FALSE;
    gint64 duration = 0;
    duration = player.duration_ns;
    if (duration <= 0 && !player.rate_busy)
        gst_element_query_duration(player.playbin, GST_FORMAT_TIME, &duration);
    gint64 frame = frame_precision ? 0 : MAX((gint64)GST_MSECOND, player.frame_duration_ns);
    gint64 margin = frame_precision ? 1 : GST_MSECOND;
    if (player.trim_active)
        target = CLAMP(target, player.trim_start_ns, MAX(player.trim_start_ns, player.trim_end_ns - frame - margin));
    if (player.trim_applied)
        target = CLAMP(target, player.applied_start_ns, MAX(player.applied_start_ns, player.applied_end_ns - frame - margin));
    target = MAX((gint64)0, target);
    if (duration > 0)
        target = MIN(target, MAX((gint64)0, (player.video_duration_ns > 0 ? player.video_duration_ns : duration) -
                                 frame - margin));
    if (player.reload_seek_pending) {
        player.reload_position_ns = target;
        return TRUE;
    }
    if (player.at_eos) {
        reload_current_at(target, player.is_playing);
        return TRUE;
    }
    if (player.seek_preview_in_flight || player.rate_busy) {
        player.queued_seek_ns = target;
        player.seek_queued = TRUE;
        return TRUE;
    }
    player.at_eos = FALSE;
    g_atomic_int_set(&player.instant_rate_seqnum, GST_SEQNUM_INVALID);
    g_atomic_int_set(&player.rate_segment_seqnum, gst_util_seqnum_next());
    gboolean accepted = gst_element_seek(player.playbin,
                     effective_playback_rate(),
                     GST_FORMAT_TIME,
                     GST_SEEK_FLAG_FLUSH | GST_SEEK_FLAG_ACCURATE,
                     GST_SEEK_TYPE_SET,
                     target,
                     player.trim_active || player.trim_applied ? GST_SEEK_TYPE_SET : GST_SEEK_TYPE_NONE,
                     player.trim_active ? player.trim_end_ns : player.trim_applied ? player.applied_end_ns : (gint64)GST_CLOCK_TIME_NONE);
    if (accepted) {
        player.seek_preview_in_flight = TRUE;
        player.issued_seek_seconds = (double)target / GST_SECOND;
        player.applied_rate = effective_playback_rate();
        player.seek_started = g_get_monotonic_time();
        player.last_position_ns = target;
        player.last_position_time = player.seek_started;
        player.visual_position_time = 0;
        player.seek_watchdog_id = g_timeout_add(50, seek_watchdog, NULL);
    }
    return accepted;
}

static void
complete_seek(void)
{
    player.seek_preview_in_flight = FALSE;
    if (player.seek_watchdog_id != 0) g_source_remove(player.seek_watchdog_id);
    player.seek_watchdog_id = 0;
    if (player.seek_queued) {
        gint64 target = player.queued_seek_ns;
        player.seek_queued = FALSE;
        frame_seek_call = frame_precision;
        seek_to_position(target);
        frame_seek_call = FALSE;
    } else {
        if (player.repeat_pending) {
            player.repeat_pending = FALSE;
            gst_element_set_state(player.playbin,
                player.is_playing && !player.seeking ? GST_STATE_PLAYING : GST_STATE_PAUSED);
        }
        if (player.seek_resume_pending && !player.seeking) {
            player.seek_resume_pending = FALSE;
            gst_element_set_state(player.playbin, GST_STATE_PLAYING);
            update_play_icon(TRUE);
        }
        if (player.rate_needs_apply) apply_effective_rate();
        tick_cb(NULL);
        frame_precision = FALSE;
        frame_next();
    }
}

#include "video-step.c"

static void
seek_relative(gint seconds)
{
    frame_reset();
    if (player.playbin == NULL)
        return;
    gint64 position = 0;
    gint64 duration = 0;
    if (player.seek_preview_in_flight || player.seek_queued)
        position = player.seek_queued ? player.queued_seek_ns : (gint64)(player.issued_seek_seconds * GST_SECOND);
    else if (!query_position(&position)) {
        if (player.last_position_time <= 0) return;
        position = position_hint();
    }
    duration = player.duration_ns;
    if (duration <= 0 && !player.rate_busy)
        gst_element_query_duration(player.playbin, GST_FORMAT_TIME, &duration);
    gint64 target = CLAMP(position + (gint64)seconds * GST_SECOND,
                          0,
                          duration > 0 ? duration : G_MAXINT64);
    seek_to_position(target);
    show_feedback(seconds);
    show_controls();
}

#include "video-rate.c"

static gboolean
activate_hold(gpointer data)
{
    (void)data;
    player.hold_id = 0;
    if ((!player.mouse_down && !player.space_down) || player.status_visible ||
        player.playbin == NULL || player.playlist == NULL)
        return G_SOURCE_REMOVE;
    GstState state = GST_STATE_NULL;
    GstState pending = GST_STATE_VOID_PENDING;
    gst_element_get_state(player.playbin, &state, &pending, 0);
    player.boost_restore_paused = state != GST_STATE_PLAYING && pending != GST_STATE_PLAYING;
    if (player.at_eos) {
        /* Holding play after the end must reopen the media too. load_current
         * cancels input holds, so restore the physical key/button afterwards. */
        gboolean mouse_down = player.mouse_down, space_down = player.space_down;
        reload_current_at(player.trim_applied ? player.applied_start_ns : 0, TRUE);
        player.mouse_down = mouse_down;
        player.space_down = space_down;
    }
    player.boost_active = TRUE;
    apply_effective_rate();
    gst_element_set_state(player.playbin, GST_STATE_PLAYING);
    gtk_widget_set_visible(player.boost_revealer, TRUE);
    gtk_revealer_set_reveal_child(GTK_REVEALER(player.boost_revealer), TRUE);
    show_controls();
    return G_SOURCE_REMOVE;
}

static void
begin_hold(void)
{
    if (player.hold_id == 0 && !player.boost_active && !player.status_visible && !player.trim_active)
        player.hold_id = g_timeout_add(250, activate_hold, NULL);
}

static void
finish_hold(void)
{
    if (player.hold_id != 0) {
        g_source_remove(player.hold_id);
        player.hold_id = 0;
    }
    if (!player.boost_active)
        return;
    player.boost_active = FALSE;
    player.playback_rate = 1.0;
    gtk_range_set_value(GTK_RANGE(player.speed_scale), 1.0);
    apply_effective_rate();
    if (player.boost_restore_paused) {
        if (player.reload_seek_pending) player.reload_playing = FALSE;
        gst_element_set_state(player.playbin, GST_STATE_PAUSED);
    }
    gtk_revealer_set_reveal_child(GTK_REVEALER(player.boost_revealer), FALSE);
    gtk_widget_set_visible(player.boost_revealer, FALSE);
    show_controls();
}

static void
cancel_hold(void)
{
    player.mouse_down = FALSE;
    player.space_down = FALSE;
    player.ignore_mouse_release = FALSE;
    finish_hold();
}

static void
seek_to_seconds(double seconds)
{
    frame_reset();
    if (player.playbin == NULL)
        return;
    gint64 target = (gint64)llround(MAX(0.0, seconds) * GST_SECOND);
    if (player.trim_applied) target += player.applied_start_ns;
    seek_to_position(target);
}

static void
issue_preview_seek(void)
{
    if (player.playbin == NULL || !player.seeking)
        return;
    seek_to_seconds(player.pending_seek_seconds);
}

static void
toggle_fullscreen(void)
{
    if (gtk_window_is_fullscreen(GTK_WINDOW(player.window)))
        gtk_window_unfullscreen(GTK_WINDOW(player.window));
    else
        gtk_window_fullscreen(GTK_WINDOW(player.window));
}
