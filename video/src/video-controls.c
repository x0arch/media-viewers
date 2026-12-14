static void on_play_clicked(GtkButton *button, gpointer data)
{
    (void)button;
    (void)data;
    toggle_play();
}

static void on_next_clicked(GtkButton *button, gpointer data)
{
    (void)button;
    (void)data;
    play_next();
}

static void on_previous_clicked(GtkButton *button, gpointer data)
{
    (void)button;
    (void)data;
    play_previous();
}

static void open_action(gpointer data)
{
    (void)data;
    open_dialog();
}

static void on_fullscreen_clicked(GtkButton *button, gpointer data)
{
    (void)button;
    (void)data;
    toggle_fullscreen();
}

static void
begin_seek(void)
{
    if (player.playbin == NULL || player.seeking)
        return;
    GstState state = GST_STATE_NULL;
    GstState pending = GST_STATE_VOID_PENDING;
    gst_element_get_state(player.playbin, &state, &pending, 0);
    player.resume_after_seek = player.seek_resume_pending || state == GST_STATE_PLAYING || pending == GST_STATE_PLAYING;
    player.seek_resume_pending = FALSE;
    player.seeking = TRUE;
    if (player.reload_seek_pending) player.reload_playing = FALSE;
    gst_element_set_state(player.playbin, GST_STATE_PAUSED);
    update_play_icon(FALSE);
    player.pending_seek_seconds =
        gtk_range_get_value(GTK_RANGE(player.seek_scale));
}

static void
finish_seek(void)
{
    if (!player.seeking)
        return;
    double seconds = gtk_range_get_value(GTK_RANGE(player.seek_scale));
    gboolean trim_dragging = player.trim_seeking;
    gint64 trim_target = player.trim_preview_target_ns;
    if (trim_dragging && player.trim_preview_id != 0) {
        g_source_remove(player.trim_preview_id);
        player.trim_preview_id = 0;
    }
    player.seeking = FALSE;
    player.seeking_touch = FALSE;
    player.trim_seeking = FALSE;
    if (trim_dragging) {
        player.trim_drag_handle = 0;
        seek_to_position(trim_target);
    } else {
        seek_to_seconds(seconds);
    }
    if (player.resume_after_seek) {
        if (player.seek_preview_in_flight || player.seek_queued || player.rate_busy || player.reload_seek_pending)
            player.seek_resume_pending = TRUE;
        else {
            gst_element_set_state(player.playbin, GST_STATE_PLAYING);
            update_play_icon(TRUE);
        }
    }
    player.resume_after_seek = FALSE;
    show_controls();
}

static gboolean
on_seek_event(GtkEventControllerLegacy *controller, GdkEvent *event, gpointer data)
{
    (void)controller;
    (void)data;
    GdkEventType type = gdk_event_get_event_type(event);
    if ((type == GDK_BUTTON_PRESS || type == GDK_BUTTON_RELEASE) &&
        gdk_button_event_get_button(event) != GDK_BUTTON_PRIMARY)
        return GDK_EVENT_STOP;
    return GDK_EVENT_PROPAGATE;
}

static double
seek_scale_value_at(double x)
{
    GdkRectangle rect;
    gtk_range_get_range_rect(GTK_RANGE(player.seek_scale), &rect);
    double start = rect.x + 6.0;
    double span = MAX(1.0, rect.width - 12.0);
    double frac = CLAMP((x - start) / span, 0.0, 1.0);
    GtkAdjustment *adj = gtk_range_get_adjustment(GTK_RANGE(player.seek_scale));
    double lower = gtk_adjustment_get_lower(adj);
    double upper = gtk_adjustment_get_upper(adj);
    return lower + frac * (upper - lower);
}

static void
on_seek_drag_begin(GtkGestureDrag *gesture, double x, double y, gpointer data)
{
    (void)y;
    (void)data;
    gtk_gesture_set_state(GTK_GESTURE(gesture), GTK_EVENT_SEQUENCE_CLAIMED);
    begin_seek();
    gtk_range_set_value(GTK_RANGE(player.seek_scale), seek_scale_value_at(x));
}

static void
on_seek_drag_update(GtkGestureDrag *gesture, double dx, double dy, gpointer data)
{
    (void)dy;
    (void)data;
    if (!player.seeking)
        return;
    double sx = 0;
    gtk_gesture_drag_get_start_point(gesture, &sx, NULL);
    gtk_range_set_value(GTK_RANGE(player.seek_scale), seek_scale_value_at(sx + dx));
}

static void
on_seek_drag_end(GtkGestureDrag *gesture, double dx, double dy, gpointer data)
{
    (void)dy;
    (void)data;
    if (!player.seeking)
        return;
    double sx = 0;
    gtk_gesture_drag_get_start_point(gesture, &sx, NULL);
    gtk_range_set_value(GTK_RANGE(player.seek_scale), seek_scale_value_at(sx + dx));
    finish_seek();
}

static void
on_seek_value_changed(GtkRange *range, gpointer data)
{
    (void)data;
    if (player.updating_position)
        return;
    player.pending_seek_seconds = gtk_range_get_value(range);
    char text[24];
    format_time((gint64)llround(player.pending_seek_seconds * GST_SECOND), text);
    const char *current_pos = gtk_label_get_text(GTK_LABEL(player.position_label));
    if (current_pos == NULL || strcmp(current_pos, text) != 0)
        gtk_label_set_text(GTK_LABEL(player.position_label), text);
    if (player.seeking)
        issue_preview_seek();
    else
        seek_to_seconds(player.pending_seek_seconds);
}

static void
apply_audio_volume(void)
{
    if (player.playbin == NULL || player.volume_scale == NULL) return;
    double volume = gtk_range_get_value(GTK_RANGE(player.volume_scale));
    if (player.trim_active || player.trim_applied) volume *= player.trim_volume;
    g_object_set(player.playbin, "volume", volume, NULL);
}

static void
on_volume_changed(GtkRange *range, gpointer data)
{
    (void)data;
    double value = gtk_range_get_value(range);
    if (player.playbin != NULL)
        g_object_set(player.playbin,
                     "mute",
                     value <= 0.001,
                     NULL);
    apply_audio_volume();
    char text[8];
    g_snprintf(text, sizeof(text), "%d%%", (int)lround(value * 100.0));
    gtk_label_set_text(GTK_LABEL(player.volume_value_label), text);
    show_controls();
}

static void
on_speed_changed(GtkRange *range, gpointer data)
{
    (void)data;
    double value = gtk_range_get_value(range);
    value = round(value * 20.0) / 20.0;
    player.playback_rate = CLAMP(value, 0.25, 2.0);
    char text[12];
    const char *format = "%.2f";
    if (fabs(player.playback_rate - round(player.playback_rate)) < 0.001)
        format = "%.0f";
    else if (fabs(player.playback_rate * 2.0 -
                  round(player.playback_rate * 2.0)) < 0.001)
        format = "%.1f";
    g_ascii_formatd(text, sizeof(text), format, player.playback_rate);
    g_strlcat(text, "x", sizeof(text));
    gtk_label_set_text(GTK_LABEL(player.speed_value_label), text);

    if (player.playbin != NULL && player.playlist != NULL)
        apply_effective_rate();
    show_controls();
}

static void
on_loop_changed(GObject *object, GParamSpec *pspec, gpointer data)
{
    (void)pspec;
    (void)data;
    gboolean loop = gtk_switch_get_active(GTK_SWITCH(object));
    if (player.loop == loop) return;
    player.loop = loop;
    if (player.audio_only) player.audio_loop = player.loop;
    else player.video_loop = player.loop;
    save_preference(player.audio_only ? "audio-loop" : "loop", player.loop);
}

static void
on_motion(GtkEventControllerMotion *motion, double x, double y, gpointer data)
{
    (void)motion;
    (void)data;
    gboolean moved = !player.pointer_known ||
                     x != player.pointer_x || y != player.pointer_y;
    player.pointer_known = TRUE;
    player.pointer_x = x;
    player.pointer_y = y;
    if (moved)
        show_controls();
}

static void
on_video_pressed(GtkGestureClick *gesture,
                 int n_press,
                 double x,
                 double y,
                 gpointer data)
{
    (void)gesture;
    (void)x;
    (void)y;
    (void)data;
    if (n_press == 2) {
        player.ignore_mouse_release = TRUE;
        player.mouse_down = FALSE;
        if (!player.space_down)
            finish_hold();
        toggle_fullscreen();
    }
}

static gboolean
on_video_button_event(GtkEventControllerLegacy *controller, GdkEvent *event, gpointer data)
{
    (void)controller;
    (void)data;
    GdkEventType type = gdk_event_get_event_type(event);
    if ((type != GDK_BUTTON_PRESS && type != GDK_BUTTON_RELEASE) ||
        gdk_button_event_get_button(event) != GDK_BUTTON_PRIMARY)
        return GDK_EVENT_PROPAGATE;
    if (type == GDK_BUTTON_PRESS) {
        gtk_widget_grab_focus(player.video_widget);
        player.ignore_mouse_release = FALSE;
        player.mouse_down = TRUE;
        begin_hold();
    } else {
        gboolean held = player.mouse_down;
        gboolean boosted = player.boost_active;
        player.mouse_down = FALSE;
        if (!player.space_down) {
            finish_hold();
            if (held && !boosted && !player.ignore_mouse_release)
                toggle_play();
        }
        player.ignore_mouse_release = FALSE;
    }
    return GDK_EVENT_PROPAGATE;
}
