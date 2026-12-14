static GtkWidget *
make_settings_popover(GtkWidget *menu_button)
{
    GtkWidget *popover = gtk_popover_new();
    viewer_ui_watch_popover_focus(popover);
    gtk_widget_add_css_class(popover, "viewer-popover");
    gtk_popover_set_position(GTK_POPOVER(popover), GTK_POS_TOP);
    gtk_popover_set_autohide(GTK_POPOVER(popover), TRUE);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_size_request(box, 304, -1);
    gtk_widget_set_margin_top(box, 14);
    gtk_widget_set_margin_bottom(box, 14);
    gtk_widget_set_margin_start(box, 14);
    gtk_widget_set_margin_end(box, 14);
    GtkWidget *heading = gtk_label_new("Settings");
    gtk_label_set_xalign(GTK_LABEL(heading), 0.0f);
    gtk_widget_add_css_class(heading, "viewer-settings-heading");

    GtkWidget *playback_title = gtk_label_new("PLAYBACK");
    gtk_label_set_xalign(GTK_LABEL(playback_title), 0.0f);
    gtk_widget_add_css_class(playback_title, "viewer-section-title");
    GtkWidget *loop_group = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    gtk_widget_add_css_class(loop_group, "viewer-settings-group");
    GtkWidget *loop_text = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    GtkWidget *loop_label = gtk_label_new("Repeat video");
    player.loop_label = loop_label;
    GtkWidget *loop_detail = gtk_label_new("Restart when playback finishes");
    gtk_label_set_xalign(GTK_LABEL(loop_label), 0.0f);
    gtk_label_set_xalign(GTK_LABEL(loop_detail), 0.0f);
    gtk_widget_set_hexpand(loop_text, TRUE);
    gtk_widget_add_css_class(loop_label, "viewer-settings-label");
    gtk_widget_add_css_class(loop_detail, "viewer-settings-detail");
    gtk_box_append(GTK_BOX(loop_text), loop_label);
    gtk_box_append(GTK_BOX(loop_text), loop_detail);
    player.loop_switch = gtk_switch_new();
    gtk_switch_set_active(GTK_SWITCH(player.loop_switch), player.loop);
    gtk_widget_set_valign(player.loop_switch, GTK_ALIGN_CENTER);
    g_signal_connect(player.loop_switch,
                     "notify::active",
                     G_CALLBACK(on_loop_changed),
                     NULL);
    gtk_box_append(GTK_BOX(loop_group), loop_text);
    gtk_box_append(GTK_BOX(loop_group), player.loop_switch);

    GtkWidget *speed_group = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_add_css_class(speed_group, "viewer-settings-group");
    GtkWidget *speed_icon =
        gtk_image_new_from_icon_name("media-playback-start-symbolic");
    GtkWidget *speed_label = gtk_label_new("Speed");
    gtk_image_set_pixel_size(GTK_IMAGE(speed_icon), 16);
    gtk_widget_set_valign(speed_icon, GTK_ALIGN_CENTER);
    gtk_label_set_xalign(GTK_LABEL(speed_label), 0.0f);
    gtk_widget_add_css_class(speed_label, "viewer-settings-label");
    player.speed_scale =
        gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, 0.25, 2.0, 0.05);
    gtk_scale_set_draw_value(GTK_SCALE(player.speed_scale), FALSE);
    gtk_range_set_value(GTK_RANGE(player.speed_scale), 1.0);
    gtk_widget_set_hexpand(player.speed_scale, TRUE);
    gtk_widget_set_size_request(player.speed_scale, 108, -1);
    gtk_widget_add_css_class(player.speed_scale, "viewer-scale");
    player.speed_value_label = gtk_label_new("1x");
    gtk_widget_set_size_request(player.speed_value_label, 38, -1);
    gtk_label_set_xalign(GTK_LABEL(player.speed_value_label), 1.0f);
    gtk_widget_add_css_class(player.speed_value_label, "viewer-volume-value");
    g_signal_connect(player.speed_scale,
                     "value-changed",
                     G_CALLBACK(on_speed_changed),
                     NULL);
    gtk_box_append(GTK_BOX(speed_group), speed_icon);
    gtk_box_append(GTK_BOX(speed_group), speed_label);
    gtk_box_append(GTK_BOX(speed_group), player.speed_scale);
    gtk_box_append(GTK_BOX(speed_group), player.speed_value_label);

    GtkWidget *sound_title = gtk_label_new("AUDIO");
    gtk_label_set_xalign(GTK_LABEL(sound_title), 0.0f);
    gtk_widget_add_css_class(sound_title, "viewer-section-title");
    GtkWidget *volume_group = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_add_css_class(volume_group, "viewer-settings-group");
    GtkWidget *volume_icon = gtk_image_new_from_icon_name("audio-volume-high-symbolic");
    GtkWidget *volume_label = gtk_label_new("Volume");
    player.volume_value_label = gtk_label_new("100%");
    gtk_image_set_pixel_size(GTK_IMAGE(volume_icon), 17);
    gtk_widget_set_valign(volume_icon, GTK_ALIGN_CENTER);
    gtk_label_set_xalign(GTK_LABEL(volume_label), 0.0f);
    gtk_widget_add_css_class(volume_label, "viewer-settings-label");
    gtk_widget_add_css_class(player.volume_value_label, "viewer-volume-value");
    player.volume_scale =
        gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, 0.0, 1.0, 0.01);
    gtk_scale_set_draw_value(GTK_SCALE(player.volume_scale), FALSE);
    gtk_range_set_value(GTK_RANGE(player.volume_scale), 1.0);
    gtk_widget_set_hexpand(player.volume_scale, TRUE);
    gtk_widget_set_size_request(player.volume_scale, 92, -1);
    gtk_widget_add_css_class(player.volume_scale, "viewer-scale");
    g_signal_connect(player.volume_scale,
                     "value-changed",
                     G_CALLBACK(on_volume_changed),
                     NULL);
    gtk_widget_set_size_request(player.volume_value_label, 34, -1);
    gtk_label_set_xalign(GTK_LABEL(player.volume_value_label), 1.0f);
    gtk_box_append(GTK_BOX(volume_group), volume_icon);
    gtk_box_append(GTK_BOX(volume_group), volume_label);
    gtk_box_append(GTK_BOX(volume_group), player.volume_scale);
    gtk_box_append(GTK_BOX(volume_group), player.volume_value_label);

    gtk_box_append(GTK_BOX(box), heading);
    gtk_box_append(GTK_BOX(box), playback_title);
    gtk_box_append(GTK_BOX(box), loop_group);
    gtk_box_append(GTK_BOX(box), speed_group);
    gtk_box_append(GTK_BOX(box), sound_title);
    gtk_box_append(GTK_BOX(box), volume_group);
    GtkWidget *trim = viewer_ui_action_button("edit-cut-symbolic", "Trim video", FALSE);
    player.trim_action = trim;
    player.trim_action_label = gtk_widget_get_last_child(gtk_button_get_child(GTK_BUTTON(trim)));
    g_signal_connect(trim, "clicked", G_CALLBACK(trim_begin), NULL);
    gtk_box_append(GTK_BOX(box), trim);
    player.audio_settings_cover = viewer_ui_action_button("insert-image-symbolic", "Change cover art", FALSE);
    g_signal_connect(player.audio_settings_cover, "clicked", G_CALLBACK(audio_choose_cover), NULL);
    gtk_widget_set_visible(player.audio_settings_cover, FALSE);
    gtk_box_append(GTK_BOX(box), player.audio_settings_cover);
    gtk_popover_set_child(GTK_POPOVER(popover), box);
    gtk_menu_button_set_popover(GTK_MENU_BUTTON(menu_button), popover);
    return popover;
}

static GtkWidget *
make_actions_popover(GtkWidget *info_button)
{
    GtkWidget *popover = gtk_popover_new();
    g_object_ref_sink(popover);
    gtk_widget_add_css_class(popover, "viewer-popover");
    gtk_popover_set_position(GTK_POPOVER(popover), GTK_POS_BOTTOM);
    gtk_popover_set_autohide(GTK_POPOVER(popover), TRUE);
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_size_request(box, 292, -1);
    gtk_widget_set_margin_top(box, 14);
    gtk_widget_set_margin_bottom(box, 14);
    gtk_widget_set_margin_start(box, 14);
    gtk_widget_set_margin_end(box, 14);
    GtkWidget *heading = gtk_label_new("Video Actions");
    player.actions_heading = heading;
    gtk_label_set_xalign(GTK_LABEL(heading), 0.0f);
    gtk_widget_add_css_class(heading, "viewer-settings-heading");
    gtk_box_append(GTK_BOX(box), heading);
    GtkWidget *remember_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    GtkWidget *remember_label = gtk_label_new("Remember position");
    gtk_label_set_xalign(GTK_LABEL(remember_label), 0.0f);
    gtk_widget_set_hexpand(remember_label, TRUE);
    player.remember_switch = gtk_switch_new();
    gtk_widget_set_valign(player.remember_switch, GTK_ALIGN_CENTER);
    gtk_switch_set_active(GTK_SWITCH(player.remember_switch), player.remember_position);
    gtk_accessible_update_property(GTK_ACCESSIBLE(player.remember_switch),
        GTK_ACCESSIBLE_PROPERTY_LABEL, "Remember video playback position", -1);
    g_signal_connect(player.remember_switch, "notify::active", G_CALLBACK(on_remember_changed), NULL);
    gtk_box_append(GTK_BOX(remember_row), remember_label);
    gtk_box_append(GTK_BOX(remember_row), player.remember_switch);
    gtk_box_append(GTK_BOX(box), remember_row);
    GtkWidget *shortcuts = viewer_ui_action_button("preferences-desktop-keyboard-shortcuts-symbolic",
                                                  "Keyboard Shortcuts", FALSE);
    gtk_widget_set_tooltip_text(shortcuts, "Keyboard Shortcuts (F1)");
    g_signal_connect(shortcuts, "clicked", G_CALLBACK(show_shortcuts), NULL);
    gtk_box_append(GTK_BOX(box), shortcuts);
    GtkWidget *crop = viewer_ui_action_button("image-crop-symbolic", "Crop", FALSE);
    player.crop_button = crop;
    g_signal_connect(crop, "clicked", G_CALLBACK(crop_begin), NULL);
    gtk_box_append(GTK_BOX(box), crop);
    player.actions_menu = box;
    gtk_popover_set_child(GTK_POPOVER(popover), box);
    viewer_ui_popover_attach(popover, info_button);
    g_signal_connect(popover, "closed", G_CALLBACK(on_popover_closed), NULL);
    return popover;
}

static GtkWidget *
build_header(void)
{
    viewer_ui_header_init(&player.header, "Video");
    viewer_ui_info_popover_init(&player.info, player.header.info_button);
    g_object_ref(player.info.popover);
    g_signal_connect(player.info.popover,
                     "closed",
                     G_CALLBACK(on_popover_closed),
                     NULL);
    player.actions_popover = make_actions_popover(player.header.info_button);
    GtkEventController *info_events = gtk_event_controller_legacy_new();
    gtk_event_controller_set_propagation_phase(info_events, GTK_PHASE_CAPTURE);
    g_signal_connect(info_events, "event", G_CALLBACK(on_info_button_event), NULL);
    gtk_widget_add_controller(player.header.info_button, info_events);
    g_signal_connect(player.header.fullscreen_button,
                     "clicked",
                     G_CALLBACK(on_fullscreen_clicked),
                     NULL);
    g_signal_connect(player.header.previous_button,
                     "clicked",
                     G_CALLBACK(on_previous_clicked),
                     NULL);
    g_signal_connect(player.header.next_button,
                     "clicked",
                     G_CALLBACK(on_next_clicked),
                     NULL);
    gtk_widget_set_sensitive(player.header.previous_button, FALSE);
    gtk_widget_set_sensitive(player.header.next_button, FALSE);
    g_signal_connect(player.header.info_button,
                     "clicked",
                     G_CALLBACK(on_info_button_clicked),
                     NULL);
    return player.header.root;
}

static GtkWidget *
build_bottombar(void)
{
    GtkWidget *wrap = gtk_revealer_new();
    gtk_revealer_set_transition_type(GTK_REVEALER(wrap),
                                     GTK_REVEALER_TRANSITION_TYPE_CROSSFADE);
    gtk_revealer_set_transition_duration(GTK_REVEALER(wrap), 180);
    gtk_revealer_set_reveal_child(GTK_REVEALER(wrap), TRUE);
    gtk_widget_set_halign(wrap, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(wrap, GTK_ALIGN_END);
    gtk_widget_set_overflow(wrap, GTK_OVERFLOW_VISIBLE);
    gtk_widget_add_css_class(wrap, "viewer-controls-wrap");
    player.bottom_bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_add_css_class(player.bottom_bar, "viewer-controls");
    gtk_widget_set_overflow(player.bottom_bar, GTK_OVERFLOW_VISIBLE);
    gtk_widget_set_margin_top(player.bottom_bar, 22);
    gtk_widget_set_margin_bottom(player.bottom_bar, 14);
    gtk_widget_set_margin_start(player.bottom_bar, 22);
    gtk_widget_set_margin_end(player.bottom_bar, 22);
    gtk_widget_set_size_request(player.bottom_bar, 500, -1);
    player.play_button =
        viewer_ui_icon_button("media-playback-start-symbolic",
                              "Play (Space)");
    player.play_image = gtk_button_get_child(GTK_BUTTON(player.play_button));
    player.position_label = gtk_label_new("00:00");
    player.duration_label = viewer_ui_action_label_new("00:00", on_duration_clicked, NULL);
    gtk_widget_remove_css_class(player.duration_label, "viewer-open-action");
    gtk_widget_set_tooltip_text(player.duration_label, player.show_remaining ?
                                "Show total duration" : "Show remaining time");
    gtk_widget_add_css_class(player.position_label, "viewer-time");
    gtk_widget_add_css_class(player.duration_label, "viewer-time");
    gtk_widget_set_size_request(player.position_label, 40, -1);
    gtk_widget_set_size_request(player.duration_label, 40, -1);
    gtk_widget_set_valign(player.position_label, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(player.duration_label, GTK_ALIGN_CENTER);
    gtk_label_set_xalign(GTK_LABEL(player.position_label), 0.0f);
    gtk_label_set_xalign(GTK_LABEL(player.duration_label), 1.0f);
    player.seek_scale =
        gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, 0, 1, 0.001);
    gtk_scale_set_draw_value(GTK_SCALE(player.seek_scale), FALSE);
    gtk_range_set_round_digits(GTK_RANGE(player.seek_scale), -1);
    gtk_range_set_increments(GTK_RANGE(player.seek_scale), 0.001, 1.0);
    gtk_widget_set_hexpand(player.seek_scale, TRUE);
    gtk_widget_add_css_class(player.seek_scale, "viewer-scale");
    player.menu_button =
        viewer_ui_icon_menu_button("view-more-symbolic", "More");
    player.settings_popover = make_settings_popover(player.menu_button);
    g_object_ref(player.settings_popover);
    g_signal_connect(player.settings_popover,
                     "closed",
                     G_CALLBACK(on_popover_closed),
                     NULL);
    g_signal_connect(player.play_button,
                     "clicked",
                     G_CALLBACK(on_play_clicked),
                     NULL);
    g_signal_connect(player.seek_scale,
                     "value-changed",
                     G_CALLBACK(on_seek_value_changed),
                     NULL);
    GtkGesture *seek_drag = gtk_gesture_drag_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(seek_drag), GDK_BUTTON_PRIMARY);
    gtk_event_controller_set_propagation_phase(GTK_EVENT_CONTROLLER(seek_drag), GTK_PHASE_CAPTURE);
    g_signal_connect(seek_drag, "drag-begin", G_CALLBACK(on_seek_drag_begin), NULL);
    g_signal_connect(seek_drag, "drag-update", G_CALLBACK(on_seek_drag_update), NULL);
    g_signal_connect(seek_drag, "drag-end", G_CALLBACK(on_seek_drag_end), NULL);
    gtk_widget_add_controller(player.seek_scale, GTK_EVENT_CONTROLLER(seek_drag));
    GtkEventController *seek_events = gtk_event_controller_legacy_new();
    gtk_event_controller_set_propagation_phase(seek_events, GTK_PHASE_CAPTURE);
    g_signal_connect(seek_events, "event", G_CALLBACK(on_seek_event), NULL);
    gtk_widget_add_controller(player.seek_scale, seek_events);
    gtk_box_append(GTK_BOX(player.bottom_bar), player.play_button);
    gtk_box_append(GTK_BOX(player.bottom_bar), player.position_label);
    gtk_box_append(GTK_BOX(player.bottom_bar), player.seek_scale);
    gtk_box_append(GTK_BOX(player.bottom_bar), player.duration_label);
    gtk_box_append(GTK_BOX(player.bottom_bar), player.menu_button);
    GtkWidget *content = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_box_append(GTK_BOX(content), player.bottom_bar);
    player.trim_bar = build_trim_bar();
    gtk_box_append(GTK_BOX(content), player.trim_bar);
    gtk_revealer_set_child(GTK_REVEALER(wrap), content);
    return wrap;
}
