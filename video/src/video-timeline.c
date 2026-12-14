static double
effective_playback_rate(void)
{
    return player.boost_active ? 2.0 :
        player.audio_only && player.trim_active ? player.audio_edit_speed : player.playback_rate;
}

static void
format_time(gint64 nanoseconds, char out[24])
{
    if (nanoseconds < 0)
        nanoseconds = 0;
    gint64 total = nanoseconds / GST_SECOND;
    gint64 hours = total / 3600;
    gint64 minutes = (total / 60) % 60;
    gint64 seconds = total % 60;
    if (hours > 0) {
        g_snprintf(out,
                   24,
                   "%" G_GINT64_FORMAT ":%02" G_GINT64_FORMAT ":%02" G_GINT64_FORMAT,
                   hours,
                   minutes,
                   seconds);
    } else {
        g_snprintf(out,
                   24,
                   "%02" G_GINT64_FORMAT ":%02" G_GINT64_FORMAT,
                   minutes,
                   seconds);
    }
}

static void
update_duration_label(gint64 position, gint64 duration)
{
    char time[24];
    format_time(player.show_remaining ? MAX((gint64)0, duration - position) : duration, time);
    char text[26];
    g_snprintf(text, sizeof(text), "%s%s", player.show_remaining ? "-" : "", time);
    const char *current_text = gtk_label_get_text(GTK_LABEL(player.duration_label));
    if (current_text == NULL || strcmp(current_text, text) != 0)
        gtk_label_set_text(GTK_LABEL(player.duration_label), text);
}

static gchar *
display_name_for_path(const char *path)
{
    return g_path_get_basename(path);
}

static void
set_cursor_hidden(gboolean hidden)
{
    if (player.window != NULL)
        gtk_widget_set_cursor_from_name(player.window, hidden ? "none" : NULL);
}

static gboolean
popover_is_open(GtkWidget *popover)
{
    return popover != NULL && gtk_widget_get_mapped(popover);
}

static gboolean
hide_controls_cb(gpointer user_data)
{
    (void)user_data;
    player.hide_id = 0;
    if (player.playbin == NULL || !player.controls_visible || player.status_visible)
        return G_SOURCE_REMOVE;
    if (player.audio_only || player.trim_active || player.crop_active || player.seeking)
        return G_SOURCE_REMOVE;
    if (popover_is_open(player.settings_popover) ||
        popover_is_open(player.info.popover) ||
        popover_is_open(player.actions_popover))
        return G_SOURCE_REMOVE;

    viewer_ui_header_set_revealed(&player.header, FALSE);
    gtk_revealer_set_reveal_child(GTK_REVEALER(player.bottom_wrap), FALSE);
    gtk_widget_set_sensitive(player.header.root, FALSE);
    gtk_widget_set_sensitive(player.bottom_wrap, FALSE);
    player.controls_visible = FALSE;
    update_tick_source();
    set_cursor_hidden(TRUE);
    return G_SOURCE_REMOVE;
}

static void
show_controls(void)
{
    if (player.window == NULL || player.status_visible || player.crop_active)
        return;
    viewer_ui_header_set_revealed(&player.header, TRUE);
    gtk_revealer_set_reveal_child(GTK_REVEALER(player.bottom_wrap), TRUE);
    gtk_widget_set_sensitive(player.header.root, TRUE);
    gtk_widget_set_sensitive(player.bottom_wrap, TRUE);
    player.controls_visible = TRUE;
    update_tick_source();
    tick_cb(NULL);
    set_cursor_hidden(FALSE);
    if (player.hide_id != 0)
        g_source_remove(player.hide_id);
    player.hide_id = g_timeout_add(5000, hide_controls_cb, NULL);
}

static void
update_play_icon(gboolean playing)
{
    if (player.play_image == NULL)
        return;
    gtk_image_set_from_icon_name(
        GTK_IMAGE(player.play_image),
        playing ? "media-playback-pause-symbolic" : "media-playback-start-symbolic");
    gtk_widget_set_tooltip_text(player.play_button,
                                playing ? "Pause (Space)"
                                        : "Play (Space)");
    if (player.trim_preview_image != NULL) {
        gtk_image_set_from_icon_name(GTK_IMAGE(player.trim_preview_image),
            playing ? "media-playback-pause-symbolic" : "media-playback-start-symbolic");
        gtk_widget_set_tooltip_text(player.trim_preview_button,
            playing ? "Pause preview (Space)" : "Preview clip (Space)");
    }
}

static void
update_fullscreen_icon(void)
{
    if (player.header.fullscreen_image == NULL)
        return;
    gboolean fullscreen = gtk_window_is_fullscreen(GTK_WINDOW(player.window));
    gtk_image_set_from_icon_name(
        GTK_IMAGE(player.header.fullscreen_image),
        fullscreen ? "view-restore-symbolic" : "view-fullscreen-symbolic");
    gtk_widget_set_tooltip_text(player.header.fullscreen_button,
                                fullscreen ? "Exit fullscreen (F)"
                                           : "Fullscreen (F)");
}

static gint64
frame_position_at(gint64 now)
{
    gint64 elapsed = MAX((gint64)0, now - player.last_position_time);
    /* Normally the backend refreshes the anchor every 100 ms. Do not let a
     * stalled decoder run the timeline far ahead of its last valid sample.
     * A rate worker deliberately suspends queries while playback continues. */
    if (!player.rate_busy) elapsed = MIN(elapsed, (gint64)150000);
    gint64 target = player.last_position_ns + (gint64)(elapsed * 1000.0 * player.applied_rate);
    if (player.visual_position_time > 0 && now >= player.visual_position_time) {
        gint64 step = (gint64)((now - player.visual_position_time) * 1000.0 * player.applied_rate);
        gint64 predicted = player.visual_position_ns + step;
        /* Backend samples and GTK's frame clock do not arrive at the same
         * instant. Correct their small phase error gradually, without moving
         * the playhead backwards at every position query. Explicit seeks
         * reset this clock, so backward seeking and loops remain immediate. */
        gint64 correction = CLAMP(target - predicted, -step / 10, step / 10);
        gint64 position = predicted + correction;
        if (!player.rate_busy && elapsed >= 150000)
            position = MIN(position, target);
        target = MAX(player.visual_position_ns, position);
    }
    player.visual_position_ns = target;
    player.visual_position_time = now;
    return target;
}

static gint64
frame_position(GdkFrameClock *clock)
{
    return frame_position_at(gdk_frame_clock_get_frame_time(clock));
}

static gboolean
progress_frame(GtkWidget *widget, GdkFrameClock *clock, gpointer data)
{
    (void)widget; (void)data;
    if (!player.is_playing || !player.controls_visible || player.status_visible ||
        player.trim_active || player.seeking || player.reload_seek_pending ||
        player.seek_preview_in_flight || player.seek_queued || player.at_eos ||
        player.last_position_time <= 0 || visible_duration() <= 0)
        return G_SOURCE_CONTINUE;

    gint64 position = CLAMP(visible_position(frame_position(clock)), 0, visible_duration());
    player.updating_position = TRUE;
    gtk_range_set_value(GTK_RANGE(player.seek_scale), position / (double)GST_SECOND);
    player.updating_position = FALSE;
    return G_SOURCE_CONTINUE;
}

static void
update_tick_source(void)
{
    gboolean needed = player.playbin != NULL && player.controls_visible &&
                      player.is_playing && !player.status_visible;
    if (!needed)
        player.visual_position_time = 0;
    if (needed && player.tick_id == 0)
        player.tick_id = g_timeout_add(100, tick_cb, NULL);
    else if (!needed && player.tick_id != 0) {
        g_source_remove(player.tick_id);
        player.tick_id = 0;
    }
    /* GTK drives the visible playhead at the monitor's refresh rate for both
     * video and audio. The separate timer still performs only ten backend
     * queries per second, so smooth audio progress adds no query load. */
    gboolean animate = needed && !player.trim_active && player.seek_scale != NULL;
    if (animate && player.progress_tick_id == 0)
        player.progress_tick_id = gtk_widget_add_tick_callback(player.seek_scale, progress_frame, NULL, NULL);
    else if (!animate && player.progress_tick_id != 0) {
        gtk_widget_remove_tick_callback(player.seek_scale, player.progress_tick_id);
        player.progress_tick_id = 0;
    }
}

static gboolean
query_position(gint64 *position)
{
    if (player.rate_busy) return FALSE;
    if (player.playbin == NULL) return FALSE;
    if (player.incomplete_eos) {
        *position = player.last_position_ns;
        return TRUE;
    }
    GstState state, pending;
    GstStateChangeReturn result = gst_element_get_state(player.playbin, &state, &pending, 0);
    if (state < GST_STATE_PAUSED || result == GST_STATE_CHANGE_ASYNC) return FALSE;
    gboolean ready = player.audio_only || g_atomic_int_get(&player.video_segment_ready);
    if (!ready) {
        if (player.video_sink == NULL) return FALSE;
        GstPad *pad = gst_element_get_static_pad(player.video_sink, "sink");
        if (pad == NULL) return FALSE;
        GstEvent *event = gst_pad_get_sticky_event(pad, GST_EVENT_SEGMENT, 0);
        gst_object_unref(pad);
        if (event == NULL) return FALSE;
        const GstSegment *segment = NULL;
        gst_event_parse_segment(event, &segment);
        ready = segment != NULL && segment->format == GST_FORMAT_TIME;
        if (ready) g_atomic_int_set(&player.video_segment_ready, 1);
        gst_event_unref(event);
    }
    gboolean found = ready && gst_element_query_position(player.playbin, GST_FORMAT_TIME, position);
    if (found) {
        player.last_position_ns = *position;
        player.last_position_time = g_get_monotonic_time();
    }
    return found;
}

static gboolean
tick_cb(gpointer user_data)
{
    (void)user_data;
    if (player.playbin == NULL || !player.controls_visible)
        return G_SOURCE_CONTINUE;

    /* The first preroll belongs to the beginning of the reopened file.
     * Keep the existing timeline until the seek to our saved position ends. */
    if (player.reload_seek_pending || player.seek_preview_in_flight) return G_SOURCE_CONTINUE;

    gint64 position = 0;
    gint64 duration = player.duration_ns;
    if (player.video_duration_ns > 0) duration = player.video_duration_ns;
    gboolean have_position = FALSE;
    if (player.rate_busy) {
        /* A non-flushing rate event can wait for a slow streaming pad. Keep
         * the visible timeline moving on the existing clock in that interval
         * without making GTK wait for another GStreamer query. */
        have_position = player.last_position_time > 0;
        position = position_hint();
        position = CLAMP(position, 0, MAX((gint64)0, duration));
    } else have_position = query_position(&position);
    gboolean have_duration = duration > 0 ||
        (!player.rate_busy && gst_element_query_duration(player.playbin, GST_FORMAT_TIME, &duration));
    char text[24];
    if (have_position) {
        format_time(visible_position(position), text);
        const char *current_pos = gtk_label_get_text(GTK_LABEL(player.position_label));
        if (current_pos == NULL || strcmp(current_pos, text) != 0)
            gtk_label_set_text(GTK_LABEL(player.position_label), text);
        if (player.trim_active && !player.seek_preview_in_flight) {
            if (player.audio_only || !player.is_playing || player.trim_drag_handle != 0) {
                player.trim_position_ns = position;
                trim_update_position();
            }
            GstState state = GST_STATE_NULL;
            gst_element_get_state(player.playbin, &state, NULL, 0);
            if (state == GST_STATE_PLAYING &&
                (position >= player.trim_end_ns || position < player.trim_start_ns))
                seek_to_position(player.trim_start_ns);
        }
        if (player.trim_applied && player.is_playing && position >= player.applied_end_ns) {
            if (player.loop) {
                if (player.trim_saved) reload_current_at(player.applied_start_ns, TRUE);
                else seek_to_position(player.applied_start_ns);
            }
            else {
                player.at_eos = TRUE;
                gst_element_set_state(player.playbin, GST_STATE_PAUSED);
                update_play_icon(FALSE);
            }
        }
    }
    if (have_duration && duration > 0) {
        gboolean duration_became_available = player.duration_ns <= 0;
        player.duration_ns = duration;
        update_duration_label(visible_position(position), visible_duration());
        if (duration_became_available)
            update_info();
        if (!player.seeking && !player.seek_preview_in_flight && have_position) {
            player.updating_position = TRUE;
            gtk_range_set_range(GTK_RANGE(player.seek_scale),
                                0.0,
                                (double)visible_duration() / GST_SECOND);
            if (player.progress_tick_id == 0 || player.at_eos)
                gtk_range_set_value(GTK_RANGE(player.seek_scale),
                                    (double)visible_position(position) / GST_SECOND);
            player.updating_position = FALSE;
        }
    }
    return G_SOURCE_CONTINUE;
}

static void
on_duration_clicked(gpointer data)
{
    (void)data;
    player.show_remaining = !player.show_remaining;
    save_preference("remaining-time", player.show_remaining);
    gtk_widget_set_tooltip_text(player.duration_label,
                                player.show_remaining ? "Show total duration"
                                                      : "Show remaining time");
    show_controls();
    tick_cb(NULL);
}
