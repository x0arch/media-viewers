static void
load_current(void)
{
    if (player.trim_saving)
        return;
    if (player.trim_active)
        trim_cancel();
    if (player.crop_active)
        crop_cancel();
    if (player.playbin == NULL || player.playlist == NULL ||
        player.playlist->len == 0) {
        crop_clear_applied();
        return;
    }
    hold_transition_frame();
    if (!player.force_reload) {
        resume_save();
        player.saved_action = 0;
        gtk_popover_popdown(GTK_POPOVER(player.actions_popover));
    }
    frame_reset();
    if (!player.force_reload)
        frame_copy_reset();
    cancel_hold();
    if (player.incomplete_eos) {
        if (player.notice_id != 0) g_source_remove(player.notice_id);
        player.notice_id = 0;
        gtk_revealer_set_reveal_child(GTK_REVEALER(player.notice_revealer), FALSE);
    }
    player.incomplete_eos = FALSE;
    int saved_source_fd = -1;
    if (player.trim_saved) {
        saved_source_fd = player.trim_source_fd;
        player.trim_source_fd = -1;
        player.trim_saved = FALSE;
    }
    g_atomic_int_inc(&player.media_generation);
    if (player.rate_timer_id != 0) g_source_remove(player.rate_timer_id);
    player.rate_timer_id = 0;
    player.trim_applied = FALSE;
    crop_clear_applied();
    apply_audio_volume();
    player.at_eos = FALSE;
    player.reload_seek_pending = FALSE;
    player.last_position_ns = 0;
    player.last_position_time = 0;
    player.issued_seek_seconds = 0;
    player.visual_position_time = 0;
    g_atomic_int_set(&player.instant_rate_seqnum, GST_SEQNUM_INVALID);
    player.seeking = FALSE;
    player.seeking_touch = FALSE;
    player.trim_seeking = FALSE;
    player.trim_drag_handle = 0;
    player.seek_preview_in_flight = FALSE;
    player.seek_queued = FALSE;
    player.repeat_pending = FALSE;
    if (player.repeat_recovery_id != 0) g_source_remove(player.repeat_recovery_id);
    player.repeat_recovery_id = 0;
    if (player.seek_watchdog_id != 0) g_source_remove(player.seek_watchdog_id);
    player.seek_watchdog_id = 0;
    player.resume_after_seek = FALSE;
    player.seek_resume_pending = FALSE;
    player.duration_ns = 0;
    player.video_duration_ns = 0;
    player.frame_duration_ns = GST_SECOND / 30;
    player.applied_rate = 1.0;
    player.is_playing = FALSE;
    player.video_width = 0;
    player.video_height = 0;
    player.rate_needs_apply = fabs(effective_playback_rate() - 1.0) > 0.001;
    if (player.current_index >= player.playlist->len)
        player.current_index = 0;

    const char *path = g_ptr_array_index(player.playlist, player.current_index);
    gboolean was_audio = player.audio_only;
    gboolean audio = g_strcmp0(player.audio_probed_path, path) == 0
        ? player.audio_probed_only : is_audio_path(path);
    player.video_frame_pending = !audio;
    audio_set_mode(audio);
    gint64 resume_position = resume_prepare(path, player.force_reload);
    char *source = player.trim_source_fd >= 0 ? g_strdup_printf("/proc/self/fd/%d", player.trim_source_fd) : NULL;
    gchar *uri = gst_filename_to_uri(source != NULL ? source : path, NULL);
    g_free(source);
    gchar *title = display_name_for_path(path);
    GstBus *bus = gst_element_get_bus(player.playbin);
    gst_bus_set_flushing(bus, TRUE);
    g_mutex_lock(&rate_mutex);
    g_atomic_int_set(&player.instant_rate_seqnum, GST_SEQNUM_INVALID);
    g_atomic_int_set(&player.rate_segment_seqnum, gst_util_seqnum_next());
    gboolean reloading = player.force_reload;
    gst_element_set_state(player.playbin, player.force_reload || was_audio != audio ? GST_STATE_NULL : GST_STATE_READY);
    if (saved_source_fd >= 0) close(saved_source_fd);
    g_atomic_int_set(&player.video_segment_ready, 0);
    atomic_store_explicit(&player.video_last_end_ns, 0, memory_order_relaxed);
    guint flags = 0;
    g_object_get(player.playbin, "flags", &flags, NULL);
    if (audio) {
        flags &= ~((1u << 0) | (1u << 2) | (1u << 3));
        release_video_output();
    } else {
        flags |= (1u << 0) | (1u << 2);
        ensure_video_output();
    }
    g_object_set(player.playbin, "flags", flags, NULL);
    audio_configure_filter(audio);
    player.force_reload = FALSE;
    gst_bus_set_flushing(bus, FALSE);
    gst_object_unref(bus);
    g_object_set(player.playbin, "uri", uri, NULL);
    player.transition_frame_serial = g_atomic_int_get(&player.rendered_frames);
    /* A reload first prerolls at the beginning of the file, then seeks to
     * the saved position. Keep that temporary frame off screen. */
    if (player.video_sink != NULL)
        g_object_set(player.video_sink, "show-preroll-frame", !reloading, NULL);
    if (resume_position > 0) {
        player.reload_seek_pending = TRUE;
        player.reload_position_ns = resume_position;
        player.reload_playing = TRUE;
    }
    gst_element_set_state(player.playbin, reloading || resume_position > 0 ? GST_STATE_PAUSED : GST_STATE_PLAYING);
    g_mutex_unlock(&rate_mutex);
    gtk_label_set_text(GTK_LABEL(player.header.title_label), title);
    gtk_window_set_title(GTK_WINDOW(player.window), title);
    gtk_widget_set_sensitive(player.header.previous_button, player.current_index > 0);
    gtk_widget_set_sensitive(player.header.next_button, player.current_index + 1 < player.playlist->len);
    if (!reloading && resume_position <= 0) {
        gtk_label_set_text(GTK_LABEL(player.position_label), "00:00");
        update_duration_label(0, 0);
        player.updating_position = TRUE;
        gtk_range_set_range(GTK_RANGE(player.seek_scale), 0, 1);
        gtk_range_set_value(GTK_RANGE(player.seek_scale), 0);
        player.updating_position = FALSE;
    }
    set_status(NULL, NULL, FALSE);
    audio_load_metadata(path);
    update_info();
    show_controls();
    if (player.memory_cleanup_id != 0) g_source_remove(player.memory_cleanup_id);
    player.memory_cleanup_id = g_timeout_add_seconds_full(G_PRIORITY_LOW, 2,
                                                          release_unused_memory, NULL, NULL);
    g_free(title);
    g_free(uri);
}

static void
select_playlist_index(guint index)
{
    if (player.trim_saving) {
        GPtrArray *paths = g_ptr_array_new_with_free_func(g_free);
        g_ptr_array_add(paths, g_strdup(g_ptr_array_index(player.playlist, index)));
        replace_playlist(paths);
        return;
    }
    player.current_index = index;
    load_current();
}

static void
play_next(void)
{
    if (player.trim_active || player.playlist == NULL ||
        player.current_index + 1 >= player.playlist->len)
        return;
    select_playlist_index(player.current_index + 1);
}

static void
play_previous(void)
{
    if (player.trim_active || player.playlist == NULL || player.current_index == 0)
        return;
    select_playlist_index(player.current_index - 1);
}

static void
reload_current_at(gint64 position, gboolean playing)
{
    hold_transition_frame();
    int saved_source_fd = -1;
    if (player.trim_saved) {
        position = visible_position(position);
        player.trim_saved = FALSE;
        player.trim_applied = FALSE;
        saved_source_fd = player.trim_source_fd;
        player.trim_source_fd = -1;
    }
    gboolean applied = player.trim_applied, editing = player.trim_active, saving = player.trim_saving;
    gboolean dragging = player.seeking, touch = player.seeking_touch;
    gboolean trim_dragging = player.trim_seeking;
    int trim_handle = player.trim_drag_handle;
    gboolean resume = player.resume_after_seek, resume_pending = player.seek_resume_pending;
    double upper = gtk_adjustment_get_upper(gtk_range_get_adjustment(GTK_RANGE(player.seek_scale)));
    double selected = gtk_range_get_value(GTK_RANGE(player.seek_scale));
    gint64 start = player.applied_start_ns, end = player.applied_end_ns;
    player.trim_active = FALSE;
    player.trim_saving = FALSE;
    player.force_reload = TRUE;
    load_current();
    if (saved_source_fd >= 0) close(saved_source_fd);
    player.trim_saving = saving;
    player.trim_active = editing;
    player.trim_applied = applied;
    audio_update_fades();
    apply_audio_volume();
    player.seeking = dragging;
    player.seeking_touch = touch;
    player.trim_seeking = trim_dragging;
    player.trim_drag_handle = trim_handle;
    player.resume_after_seek = resume;
    player.seek_resume_pending = resume_pending;
    if (dragging) {
        player.updating_position = TRUE;
        gtk_range_set_range(GTK_RANGE(player.seek_scale), 0, upper);
        gtk_range_set_value(GTK_RANGE(player.seek_scale), selected);
        player.updating_position = FALSE;
        player.pending_seek_seconds = selected;
    }
    player.applied_start_ns = start;
    player.applied_end_ns = end;
    player.reload_position_ns = position;
    player.reload_playing = playing && !dragging;
    player.reload_seek_pending = TRUE;
    player.is_playing = player.reload_playing;
    player.last_position_ns = position;
    player.last_position_time = g_get_monotonic_time();
    if (!playing || dragging) gst_element_set_state(player.playbin, GST_STATE_PAUSED);
    if (editing) {
        gtk_widget_set_sensitive(player.header.previous_button, FALSE);
        gtk_widget_set_sensitive(player.header.next_button, FALSE);
    }
}
