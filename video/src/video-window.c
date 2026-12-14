static GtkWidget *
build_status(void)
{
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_add_css_class(box, "viewer-status");
    gtk_widget_set_halign(box, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(box, GTK_ALIGN_CENTER);
    GtkWidget *icon = gtk_image_new_from_icon_name("video-x-generic-symbolic");
    gtk_widget_add_css_class(icon, "viewer-status-icon");
    gtk_image_set_pixel_size(GTK_IMAGE(icon), 40);
    gtk_widget_set_size_request(icon, 82, 82);
    gtk_widget_set_halign(icon, GTK_ALIGN_CENTER);
    gtk_widget_set_margin_bottom(icon, 8);

    player.status_title = gtk_label_new("");
    gtk_label_set_wrap(GTK_LABEL(player.status_title), TRUE);
    gtk_label_set_wrap_mode(GTK_LABEL(player.status_title), PANGO_WRAP_WORD_CHAR);
    gtk_label_set_justify(GTK_LABEL(player.status_title), GTK_JUSTIFY_CENTER);
    gtk_label_set_max_width_chars(GTK_LABEL(player.status_title), 32);
    gtk_widget_add_css_class(player.status_title, "viewer-empty-title");
    gtk_widget_add_css_class(player.status_title, "viewer-status-title");
    gtk_widget_set_visible(player.status_title, FALSE);

    GtkGesture *title_click = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(title_click), GDK_BUTTON_PRIMARY);
    g_signal_connect(title_click, "pressed", G_CALLBACK(on_status_title_clicked), NULL);
    gtk_widget_add_controller(player.status_title, GTK_EVENT_CONTROLLER(title_click));

    player.status_label =
        gtk_label_new("Drag a video or track here, paste with Ctrl+V, or choose a file");
    gtk_widget_add_css_class(player.status_label, "viewer-status-label");
    gtk_label_set_justify(GTK_LABEL(player.status_label), GTK_JUSTIFY_CENTER);
    gtk_label_set_wrap(GTK_LABEL(player.status_label), TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(player.status_label), 44);
    player.status_open_button =
        viewer_ui_action_label_new("Open File…", open_action, NULL);
    gtk_widget_set_margin_top(player.status_open_button, 14);
    gtk_box_append(GTK_BOX(box), icon);
    gtk_box_append(GTK_BOX(box), player.status_title);
    gtk_box_append(GTK_BOX(box), player.status_label);
    gtk_box_append(GTK_BOX(box), player.status_open_button);
    return box;
}

static void
install_css(void)
{
    viewer_ui_install_css();
    static const char css[] =
        ".viewer-controls {"
        "  padding: 2px 7px;"
        "  min-height: 34px;"
        "  border-radius: 19px;"
        "}"
        "scale.viewer-scale, scale.viewer-scale.fine-tune,"
        "scale.viewer-scale.horizontal, scale.viewer-scale.horizontal.fine-tune {"
        "  padding: 6px 6px;"
        "  min-height: 16px;"
        "  margin: 0;"
        "}"
        "scale.viewer-scale.fine-tune trough, scale.viewer-scale.fine-tune highlight {"
        "  min-height: 4px;"
        "  margin: 0;"
        "}"
        "scale.viewer-scale.fine-tune slider {"
        "  min-width: 12px;"
        "  min-height: 12px;"
        "  margin: -5px;"
        "}";

    GtkCssProvider *provider = gtk_css_provider_new();
    gtk_css_provider_load_from_string(provider, css);
    gtk_style_context_add_provider_for_display(
        gdk_display_get_default(),
        GTK_STYLE_PROVIDER(provider),
        GTK_STYLE_PROVIDER_PRIORITY_USER + 10);
    g_object_unref(provider);
}

static void
create_playback(void)
{
    /* playbin3/decodebin3 can acknowledge an EOS seek on a very short clip
     * without delivering its next frame. playbin preserves the same sink,
     * hardware decoding and controls, with a stable repeat/seek path. */
    player.playbin = gst_element_factory_make("playbin", "player");
    if (player.playbin == NULL)
        player.playbin = gst_element_factory_make("playbin3", "player");
    if (player.playbin != NULL)
        gst_object_ref_sink(player.playbin);
    if (player.playbin != NULL) {
        g_signal_connect(player.playbin, "deep-element-added", G_CALLBACK(watch_sink_rate_events), NULL);
        guint flags = 0;
        g_object_get(player.playbin, "flags", &flags, NULL);
        /* No color controls are exposed. Keep automatic conversion and
         * deinterlacing, but omit the unused software color-balance filter. */
        flags &= ~((1u << 10) | (1u << 4));
        flags |= (1u << 6);
        g_object_set(player.playbin, "flags", flags, NULL);
        GstBus *bus = gst_element_get_bus(player.playbin);
        player.bus_watch_id = gst_bus_add_watch(bus, bus_cb, NULL);
        gst_object_unref(bus);
    }
    finish_video_acceleration();
    apply_audio_volume();
}

static gboolean
complete_video_startup(gpointer data)
{
    (void)data;
    if (!g_atomic_int_get(&video_startup_done)) return G_SOURCE_CONTINUE;
    video_startup_poll = 0;
    video_startup_pending = FALSE;
    create_playback();
    if (video_startup_paths != NULL)
        replace_playlist(g_steal_pointer(&video_startup_paths));
    return G_SOURCE_REMOVE;
}

static void
complete_video_startup_idle(gpointer data)
{
    (void)data;
    if (!video_startup_pending || player.window == NULL || g_atomic_int_get(&video_startup_cancelled))
        return;
    if (video_startup_poll != 0) {
        g_source_remove(video_startup_poll);
        video_startup_poll = 0;
    }
    complete_video_startup(NULL);
}

static void
on_startup_window_map(GtkWidget *widget, gpointer data)
{
    (void)widget;
    (void)data;
    static gboolean reported;
    if (!reported) startup_mark("window mapped");
    reported = TRUE;
}

static void
create_window(void)
{
    if (player.window != NULL)
        return;
    load_preferences();
    player.playback_rate = 1.0;
    install_css();
    player.window = gtk_application_window_new(player.application);
    g_signal_connect(player.window, "map", G_CALLBACK(on_startup_window_map), NULL);
    /* GTK closes the window before application shutdown. Retain its children
     * until shutdown has finished using the playback controls. */
    g_object_ref(player.window);
    gtk_window_set_default_size(GTK_WINDOW(player.window), player.initial_audio_window ? 840 : 1280, 720);
    gtk_window_set_title(GTK_WINDOW(player.window), "Video");
    gtk_window_set_decorated(GTK_WINDOW(player.window), g_getenv("VIEWER_BORDERLESS") == NULL);
    g_signal_connect(player.window,
                     "notify::fullscreened",
                     G_CALLBACK(on_fullscreen_changed),
                     NULL);
    viewer_ui_watch_focus_loss(player.window, on_window_focus_lost, NULL);
    g_signal_connect(player.window, "notify::is-active", G_CALLBACK(on_window_active_changed), NULL);
    g_signal_connect(player.window, "notify::surface", G_CALLBACK(on_window_surface_changed), NULL);
    player.overlay = gtk_overlay_new();
    gtk_widget_add_css_class(player.overlay, "viewer-root");
    gtk_window_set_child(GTK_WINDOW(player.window), player.overlay);
    player.video_widget = gtk_picture_new();
    gtk_picture_set_content_fit(GTK_PICTURE(player.video_widget), GTK_CONTENT_FIT_CONTAIN);
    gtk_picture_set_can_shrink(GTK_PICTURE(player.video_widget), TRUE);
    gtk_widget_set_hexpand(player.video_widget, TRUE);
    gtk_widget_set_vexpand(player.video_widget, TRUE);
    gtk_widget_add_css_class(player.video_widget, "viewer-surface");
    gtk_overlay_set_child(GTK_OVERLAY(player.overlay), player.video_widget);
    player.transition_picture = gtk_picture_new();
    /* Cover the whole video area, including the letterbox/pillarbox margins.
     * On reload the sink loses its intrinsic size and briefly paints black
     * across its widget, outside the rectangle covered by the held frame. */
    gtk_widget_add_css_class(player.transition_picture, "viewer-surface");
    gtk_picture_set_content_fit(GTK_PICTURE(player.transition_picture), GTK_CONTENT_FIT_CONTAIN);
    gtk_widget_set_hexpand(player.transition_picture, TRUE);
    gtk_widget_set_vexpand(player.transition_picture, TRUE);
    gtk_widget_set_can_target(player.transition_picture, FALSE);
    /* Keep the empty overlay allocated, so a resize can show the retained
     * frame immediately without waiting for another layout pass. */
    gtk_overlay_add_overlay(GTK_OVERLAY(player.overlay), player.transition_picture);
    player.audio_view = build_audio_view();
    gtk_overlay_add_overlay(GTK_OVERLAY(player.overlay), player.audio_view);
    GtkWidget *layout_observer = gtk_drawing_area_new();
    gtk_widget_set_hexpand(layout_observer, TRUE);
    gtk_widget_set_vexpand(layout_observer, TRUE);
    gtk_widget_set_can_target(layout_observer, FALSE);
    g_signal_connect(layout_observer, "resize", G_CALLBACK(on_layout_resized), NULL);
    gtk_overlay_add_overlay(GTK_OVERLAY(player.overlay), layout_observer);
    GtkWidget *header = build_header();
    player.bottom_wrap = build_bottombar();
    player.status_box = build_status();
    gtk_overlay_add_overlay(GTK_OVERLAY(player.overlay), header);
    gtk_overlay_add_overlay(GTK_OVERLAY(player.overlay), player.bottom_wrap);
    gtk_overlay_add_overlay(GTK_OVERLAY(player.overlay), player.status_box);
    player.feedback_area = gtk_drawing_area_new();
    gtk_widget_set_hexpand(player.feedback_area, TRUE);
    gtk_widget_set_vexpand(player.feedback_area, TRUE);
    gtk_widget_set_can_target(player.feedback_area, FALSE);
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(player.feedback_area), feedback_draw, NULL, NULL);
    gtk_widget_set_visible(player.feedback_area, FALSE);
    gtk_overlay_add_overlay(GTK_OVERLAY(player.overlay), player.feedback_area);
    player.notice_revealer = gtk_revealer_new();
    gtk_revealer_set_transition_type(GTK_REVEALER(player.notice_revealer), GTK_REVEALER_TRANSITION_TYPE_CROSSFADE);
    gtk_widget_set_halign(player.notice_revealer, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(player.notice_revealer, GTK_ALIGN_START);
    gtk_widget_set_margin_top(player.notice_revealer, 74);
    gtk_widget_set_can_target(player.notice_revealer, FALSE);
    player.notice_label = gtk_label_new("");
    gtk_label_set_wrap(GTK_LABEL(player.notice_label), TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(player.notice_label), 64);
    gtk_widget_add_css_class(player.notice_label, "viewer-toast");
    gtk_revealer_set_child(GTK_REVEALER(player.notice_revealer), player.notice_label);
    gtk_overlay_add_overlay(GTK_OVERLAY(player.overlay), player.notice_revealer);
    player.boost_revealer = gtk_revealer_new();
    gtk_widget_set_visible(player.boost_revealer, FALSE);
    gtk_revealer_set_transition_type(GTK_REVEALER(player.boost_revealer), GTK_REVEALER_TRANSITION_TYPE_CROSSFADE);
    gtk_revealer_set_transition_duration(GTK_REVEALER(player.boost_revealer), 100);
    gtk_widget_set_halign(player.boost_revealer, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(player.boost_revealer, GTK_ALIGN_START);
    gtk_widget_set_margin_top(player.boost_revealer, 72);
    gtk_widget_set_can_target(player.boost_revealer, FALSE);
    GtkWidget *boost_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 5);
    gtk_widget_add_css_class(boost_box, "viewer-boost");
    GtkWidget *boost_text = gtk_label_new("2x");
    GtkWidget *boost_icon = gtk_image_new_from_icon_name("media-seek-forward-symbolic");
    gtk_image_set_pixel_size(GTK_IMAGE(boost_icon), 12);
    gtk_box_append(GTK_BOX(boost_box), boost_text);
    gtk_box_append(GTK_BOX(boost_box), boost_icon);
    gtk_revealer_set_child(GTK_REVEALER(player.boost_revealer), boost_box);
    gtk_overlay_add_overlay(GTK_OVERLAY(player.overlay), player.boost_revealer);
    gtk_widget_set_focusable(player.video_widget, TRUE);

    GtkEventController *motion = gtk_event_controller_motion_new();
    gtk_event_controller_set_propagation_phase(motion, GTK_PHASE_CAPTURE);
    g_signal_connect(motion, "motion", G_CALLBACK(on_motion), NULL);
    gtk_widget_add_controller(player.overlay, motion);
    GtkGesture *video_click = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(video_click), GDK_BUTTON_PRIMARY);
    g_signal_connect(video_click, "pressed", G_CALLBACK(on_video_pressed), NULL);
    gtk_widget_add_controller(player.video_widget, GTK_EVENT_CONTROLLER(video_click));
    GtkEventController *video_buttons = gtk_event_controller_legacy_new();
    gtk_event_controller_set_propagation_phase(video_buttons, GTK_PHASE_CAPTURE);
    g_signal_connect(video_buttons, "event", G_CALLBACK(on_video_button_event), NULL);
    gtk_widget_add_controller(player.video_widget, video_buttons);
    GtkEventController *keys = gtk_event_controller_key_new();
    g_signal_connect(keys, "key-pressed", G_CALLBACK(on_key_pressed), NULL);
    gtk_widget_add_controller(player.window, keys);
    GtkEventController *hold_keys = gtk_event_controller_key_new();
    gtk_event_controller_set_propagation_phase(hold_keys, GTK_PHASE_CAPTURE);
    g_signal_connect(hold_keys, "key-pressed", G_CALLBACK(on_hold_key_pressed), NULL);
    g_signal_connect(hold_keys, "key-released", G_CALLBACK(on_key_released), NULL);
    gtk_widget_add_controller(player.window, hold_keys);
    viewer_ui_info_on_path_copied(&player.info, on_path_copied, NULL);
    GtkEventController *seek_release = gtk_event_controller_legacy_new();
    gtk_event_controller_set_propagation_phase(seek_release, GTK_PHASE_CAPTURE);
    g_signal_connect(seek_release, "event", G_CALLBACK(on_window_seek_release), NULL);
    gtk_widget_add_controller(player.window, seek_release);
    viewer_ui_install_file_input(player.window, video_input_files, NULL, video_input_message, NULL);
    resume_update_timer();
    player.controls_visible = TRUE;
    if (!player.initial_audio_window) {
        gtk_window_maximize(GTK_WINDOW(player.window));
        if (player.fullscreen)
            gtk_window_fullscreen(GTK_WINDOW(player.window));
    }
    set_status(NULL, "Drag a video or track here, paste with Ctrl+V, or choose a file", TRUE);
    if (video_startup_pending && g_atomic_int_get(&video_startup_done))
        complete_video_startup(NULL);
    else if (video_startup_pending)
        video_startup_poll = g_timeout_add(10, complete_video_startup, NULL);
    else
        create_playback();
}
