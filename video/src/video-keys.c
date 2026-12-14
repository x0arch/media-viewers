static void
show_shortcuts(GtkButton *button, gpointer data)
{
    cancel_hold();
    (void)button; (void)data;
    static const ViewerUiShortcut shortcuts[] = {
        {"Space / K", "Play / pause"},
        {"Hold Space", "Temporarily play at 2x"},
        {"← / →", "Seek 10 seconds (step frame in trim)"},
        {", / .", "Previous / next frame when paused"},
        {"[ / ]", "Set clip start / end"},
        {"Ctrl + ← / →", "Previous / next file"},
        {"0 … 9", "Jump to 0 … 90% of file"},
        {"↑ / ↓", "Volume up / down"},
        {"M", "Mute / unmute"},
        {"F / F11", "Toggle fullscreen"},
        {"Ctrl + O", "Open video or track"},
        {"Ctrl + V", "Open file from clipboard"},
        {"Drag & drop", "Open file in this window"},
        {"Ctrl + C", "Copy frame or cover art"},
        {"Ctrl + Shift + C", "Copy file path"},
        {"Ctrl + L", "Show file in folder"},
        {"Enter / Esc", "Save video copy / cancel edit"},
        {"Ctrl+Shift+Enter", "Replace original video"},
        {"Q / Ctrl + W", "Close window"},
        {"F1", "Keyboard shortcuts"},
    };
    gtk_popover_popdown(GTK_POPOVER(player.settings_popover));
    gtk_popover_popdown(GTK_POPOVER(player.info.popover));
    gtk_popover_popdown(GTK_POPOVER(player.actions_popover));
    viewer_ui_show_shortcuts(GTK_WINDOW(player.window), "Video", shortcuts, G_N_ELEMENTS(shortcuts));
}

static gboolean
on_key_pressed(GtkEventControllerKey *controller,
               guint keyval,
               guint keycode,
               GdkModifierType state,
               gpointer data)
{
    (void)controller;
    (void)keycode;
    (void)data;
    keyval = viewer_ui_shortcut_keyval(keyval);
    if (viewer_ui_shortcuts_key(GTK_WINDOW(player.window), keyval, state))
        return GDK_EVENT_STOP;
    if (!player.audio_only && !(state & (GDK_CONTROL_MASK | GDK_ALT_MASK | GDK_SUPER_MASK)) &&
        (keyval == GDK_KEY_comma || keyval == GDK_KEY_period ||
         keyval == GDK_KEY_Cyrillic_be || keyval == GDK_KEY_Cyrillic_BE ||
         keyval == GDK_KEY_Cyrillic_yu || keyval == GDK_KEY_Cyrillic_YU)) {
        frame_step(keyval == GDK_KEY_comma || keyval == GDK_KEY_Cyrillic_be ||
                   keyval == GDK_KEY_Cyrillic_BE ? -1 : 1);
        return GDK_EVENT_STOP;
    }
    if (keyval == GDK_KEY_F1) {
        show_shortcuts(NULL, NULL);
        return GDK_EVENT_STOP;
    }
    if ((state & GDK_CONTROL_MASK) && (keyval == GDK_KEY_v || keyval == GDK_KEY_V)) {
        viewer_ui_paste(player.window);
        return GDK_EVENT_STOP;
    }
    if ((state & GDK_CONTROL_MASK) && (keyval == GDK_KEY_l || keyval == GDK_KEY_L)) {
        viewer_ui_info_reveal_file(&player.info);
        return GDK_EVENT_STOP;
    }
    if ((state & GDK_CONTROL_MASK) && !(state & (GDK_ALT_MASK | GDK_SUPER_MASK)) &&
        (keyval == GDK_KEY_c || keyval == GDK_KEY_C)) {
        if (state & GDK_SHIFT_MASK) {
            if (player.playlist != NULL && player.current_index < player.playlist->len) {
                gdk_clipboard_set_text(gtk_widget_get_clipboard(player.window),
                                       g_ptr_array_index(player.playlist, player.current_index));
                on_path_copied(NULL);
            }
        } else {
            copy_current_frame();
        }
        return GDK_EVENT_STOP;
    }
    if (keyval == GDK_KEY_Escape && popover_is_open(player.actions_popover)) {
        gtk_popover_popdown(GTK_POPOVER(player.actions_popover));
        return GDK_EVENT_STOP;
    }
    if (player.trim_saving && keyval == GDK_KEY_Escape) {
        g_cancellable_cancel(player.trim_cancel_save);
        return GDK_EVENT_STOP;
    }
    gboolean replace_video = (keyval == GDK_KEY_Return || keyval == GDK_KEY_KP_Enter) &&
        (state & (GDK_CONTROL_MASK | GDK_SHIFT_MASK)) == (GDK_CONTROL_MASK | GDK_SHIFT_MASK);
    if (player.crop_active) {
        if (keyval == GDK_KEY_space) {
            toggle_play();
            return GDK_EVENT_STOP;
        }
        if ((keyval == GDK_KEY_Return || keyval == GDK_KEY_KP_Enter) ||
            ((state & GDK_CONTROL_MASK) && (keyval == GDK_KEY_s || keyval == GDK_KEY_S))) {
            crop_apply(!replace_video);
            return GDK_EVENT_STOP;
        }
        if (keyval == GDK_KEY_Escape) {
            crop_cancel();
            return GDK_EVENT_STOP;
        }
        return GDK_EVENT_STOP;
    }
    if (player.trim_active && (keyval == GDK_KEY_Return || keyval == GDK_KEY_KP_Enter)) {
        trim_apply(!replace_video);
        return GDK_EVENT_STOP;
    }
    if (player.trim_active && keyval == GDK_KEY_Escape) {
        trim_cancel();
        return GDK_EVENT_STOP;
    }
    if (player.trim_active && !player.audio_only &&
        !(state & (GDK_CONTROL_MASK | GDK_ALT_MASK | GDK_SUPER_MASK))) {
        if (keyval == GDK_KEY_Left || keyval == GDK_KEY_Right) {
            if (player.is_playing) {
                gst_element_set_state(player.playbin, GST_STATE_PAUSED);
                update_play_icon(FALSE);
            }
            frame_step(keyval == GDK_KEY_Left ? -1 : 1);
            return GDK_EVENT_STOP;
        }
        if (keyval == GDK_KEY_bracketleft || keyval == GDK_KEY_Cyrillic_ha ||
            keyval == GDK_KEY_bracketright || keyval == GDK_KEY_Cyrillic_hardsign) {
            gint64 minimum = MIN((gint64)(100 * GST_MSECOND), player.duration_ns);
            gint64 pos = CLAMP(player.trim_position_ns, 0, player.duration_ns);
            if (keyval == GDK_KEY_bracketleft || keyval == GDK_KEY_Cyrillic_ha)
                player.trim_start_ns = CLAMP(pos, 0, player.trim_end_ns - minimum);
            else
                player.trim_end_ns = CLAMP(pos, player.trim_start_ns + minimum, player.duration_ns);
            trim_update();
            show_controls();
            return GDK_EVENT_STOP;
        }
    }
    int digit = keyval >= GDK_KEY_0 && keyval <= GDK_KEY_9 ? (int)(keyval - GDK_KEY_0) :
                keyval >= GDK_KEY_KP_0 && keyval <= GDK_KEY_KP_9 ? (int)(keyval - GDK_KEY_KP_0) : -1;
    if (digit >= 0 && player.duration_ns > 0 &&
        !popover_is_open(player.settings_popover) && !popover_is_open(player.info.popover) &&
        !popover_is_open(player.actions_popover)) {
        seek_to_seconds((double)(visible_duration() / 10 * digit) / GST_SECOND);
        show_controls();
        return GDK_EVENT_STOP;
    }
    switch (keyval) {
    case GDK_KEY_space:
        if (player.status_visible || popover_is_open(player.settings_popover) ||
            popover_is_open(player.info.popover) || popover_is_open(player.actions_popover))
            return GDK_EVENT_PROPAGATE;
        if (!player.space_down) {
            player.space_down = TRUE;
            begin_hold();
        }
        return GDK_EVENT_STOP;
    case GDK_KEY_k:
    case GDK_KEY_K:
        toggle_play();
        return GDK_EVENT_STOP;
    case GDK_KEY_Left:
        if (state & GDK_CONTROL_MASK)
            play_previous();
        else
            seek_relative(-10);
        return GDK_EVENT_STOP;
    case GDK_KEY_Right:
        if (state & GDK_CONTROL_MASK)
            play_next();
        else
            seek_relative(10);
        return GDK_EVENT_STOP;
    case GDK_KEY_Up: {
        double volume = gtk_range_get_value(GTK_RANGE(player.volume_scale));
        gtk_range_set_value(GTK_RANGE(player.volume_scale),
                            MIN(1.0, volume + 0.05));
        return GDK_EVENT_STOP;
    }
    case GDK_KEY_Down: {
        double volume = gtk_range_get_value(GTK_RANGE(player.volume_scale));
        gtk_range_set_value(GTK_RANGE(player.volume_scale),
                            MAX(0.0, volume - 0.05));
        return GDK_EVENT_STOP;
    }
    case GDK_KEY_m:
    case GDK_KEY_M: {
        gboolean muted = FALSE;
        g_object_get(player.playbin, "mute", &muted, NULL);
        g_object_set(player.playbin, "mute", !muted, NULL);
        show_controls();
        return GDK_EVENT_STOP;
    }
    case GDK_KEY_f:
    case GDK_KEY_F:
    case GDK_KEY_F11:
        toggle_fullscreen();
        return GDK_EVENT_STOP;
    case GDK_KEY_o:
    case GDK_KEY_O:
        open_dialog();
        return GDK_EVENT_STOP;
    case GDK_KEY_q:
    case GDK_KEY_Q:
        if (!(state & GDK_ALT_MASK)) {
            gtk_window_close(GTK_WINDOW(player.window));
            return GDK_EVENT_STOP;
        }
        return GDK_EVENT_PROPAGATE;
    case GDK_KEY_w:
    case GDK_KEY_W:
        if (state & GDK_CONTROL_MASK) {
            gtk_window_close(GTK_WINDOW(player.window));
            return GDK_EVENT_STOP;
        }
        return GDK_EVENT_PROPAGATE;
    case GDK_KEY_Escape:
        if (gtk_window_is_fullscreen(GTK_WINDOW(player.window)))
            gtk_window_unfullscreen(GTK_WINDOW(player.window));
        else
            gtk_window_close(GTK_WINDOW(player.window));
        return GDK_EVENT_STOP;
    default:
        return GDK_EVENT_PROPAGATE;
    }
}

static void
on_key_released(GtkEventControllerKey *controller, guint keyval,
                 guint keycode, GdkModifierType state, gpointer data)
{
    (void)controller;
    (void)keycode;
    (void)state;
    (void)data;
    if (keyval != GDK_KEY_space || !player.space_down)
        return;
    gboolean boosted = player.boost_active;
    player.space_down = FALSE;
    if (!player.mouse_down) {
        finish_hold();
        if (!boosted)
            toggle_play();
    }
}

static gboolean
on_hold_key_pressed(GtkEventControllerKey *controller, guint keyval,
                     guint keycode, GdkModifierType state, gpointer data)
{
    if (viewer_ui_shortcuts_visible(GTK_WINDOW(player.window)))
        return GDK_EVENT_PROPAGATE;
    keyval = viewer_ui_shortcut_keyval(keyval);
    GtkWidget *focus = gtk_window_get_focus(GTK_WINDOW(player.window));
    if (player.audio_only && player.trim_active && focus &&
        ((player.audio_edit_options && (focus == player.audio_edit_options || gtk_widget_is_ancestor(focus, player.audio_edit_options))) ||
         (player.audio_speed_popover && (focus == player.audio_speed_popover || gtk_widget_is_ancestor(focus, player.audio_speed_popover)))))
        return GDK_EVENT_PROPAGATE;
    if (player.trim_active && focus != NULL &&
        (focus == player.trim_volume_scale || gtk_widget_is_ancestor(focus, player.trim_volume_scale)) &&
        !(state & (GDK_CONTROL_MASK | GDK_ALT_MASK)) &&
        (keyval == GDK_KEY_Left || keyval == GDK_KEY_Right ||
         keyval == GDK_KEY_Up || keyval == GDK_KEY_Down ||
         keyval == GDK_KEY_Home || keyval == GDK_KEY_End ||
         keyval == GDK_KEY_Page_Up || keyval == GDK_KEY_Page_Down))
        return GDK_EVENT_PROPAGATE;
    gboolean file_shortcut = (state & GDK_CONTROL_MASK) &&
        !(state & (GDK_ALT_MASK | GDK_SUPER_MASK)) &&
        ((keyval == GDK_KEY_v || keyval == GDK_KEY_V) ||
         (keyval == GDK_KEY_l || keyval == GDK_KEY_L) ||
         (keyval == GDK_KEY_c || keyval == GDK_KEY_C));
    if (keyval == GDK_KEY_F1 || file_shortcut ||
        player.trim_active || player.crop_active || keyval == GDK_KEY_space ||
        ((!popover_is_open(player.settings_popover) && !popover_is_open(player.info.popover) &&
          !popover_is_open(player.actions_popover)) &&
         (keyval == GDK_KEY_Left || keyval == GDK_KEY_Right ||
          (keyval >= GDK_KEY_0 && keyval <= GDK_KEY_9) ||
          (keyval >= GDK_KEY_KP_0 && keyval <= GDK_KEY_KP_9))))
        return on_key_pressed(controller, keyval, keycode, state, data);
    return GDK_EVENT_PROPAGATE;
}
