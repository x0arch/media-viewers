static Viewer *
viewer_new(GtkApplication *app)
{
    Viewer *viewer = g_new0(Viewer, 1);
    viewer->app = app;
    viewer->process_started = g_get_monotonic_time();
    viewer->fit_mode = TRUE;
    viewer->zoom_target = 1.0;
    viewer->background_mode = BACKGROUND_AUTO;
    gdk_rgba_parse(&viewer->automatic_background, APP_BACKGROUND);

    install_css();

    viewer->window = gtk_application_window_new(app);
    gtk_window_set_default_size(GTK_WINDOW(viewer->window), 1280, 720);
    gtk_window_set_decorated(GTK_WINDOW(viewer->window), g_getenv("VIEWER_BORDERLESS") == NULL);
    gtk_window_set_title(GTK_WINDOW(viewer->window), "Image");
    g_signal_connect(viewer->window, "close-request", G_CALLBACK(on_window_close), viewer);
    g_signal_connect(viewer->window, "realize", G_CALLBACK(on_window_realize), viewer);
    g_signal_connect(viewer->window, "unrealize", G_CALLBACK(on_window_unrealize), viewer);
    g_signal_connect(viewer->window,
                     "notify::is-active",
                     G_CALLBACK(on_window_is_active_changed),
                     viewer);
    g_signal_connect(viewer->window,
                     "notify::fullscreened",
                     G_CALLBACK(viewer_fullscreen_changed),
                     viewer);
    viewer_ui_watch_focus_loss(viewer->window, on_window_focus_lost, viewer);

    GtkWidget *overlay = gtk_overlay_new();
    gtk_widget_add_css_class(overlay, "viewer-root");
    gtk_window_set_child(GTK_WINDOW(viewer->window), overlay);

    viewer->canvas = g_object_new(image_canvas_get_type(), NULL);
    viewer->canvas->viewer = viewer;
    gtk_overlay_set_child(GTK_OVERLAY(overlay), GTK_WIDGET(viewer->canvas));

    viewer->header_revealer = build_header(viewer);
    gtk_overlay_add_overlay(GTK_OVERLAY(overlay), viewer->header_revealer);
    viewer->crop_toolbar = build_crop_toolbar(viewer);
    gtk_overlay_add_overlay(GTK_OVERLAY(overlay), viewer->crop_toolbar);
    viewer->crop_size_label = gtk_label_new("");
    gtk_widget_add_css_class(viewer->crop_size_label, "viewer-crop-size");
    gtk_widget_set_halign(viewer->crop_size_label, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(viewer->crop_size_label, GTK_ALIGN_END);
    gtk_widget_set_margin_bottom(viewer->crop_size_label, 22);
    gtk_widget_set_can_target(viewer->crop_size_label, FALSE);
    gtk_widget_set_visible(viewer->crop_size_label, FALSE);
    gtk_overlay_add_overlay(GTK_OVERLAY(overlay), viewer->crop_size_label);

    viewer->empty_state = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_name(viewer->empty_state, "status-box");
    gtk_widget_add_css_class(viewer->empty_state, "viewer-status");
    gtk_box_set_spacing(GTK_BOX(viewer->empty_state), 12);
    gtk_widget_set_halign(viewer->empty_state, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(viewer->empty_state, GTK_ALIGN_CENTER);
    gtk_widget_set_margin_start(viewer->empty_state, 24);
    gtk_widget_set_margin_end(viewer->empty_state, 24);

    GtkWidget *empty_icon = gtk_image_new_from_icon_name("image-x-generic-symbolic");
    gtk_widget_set_name(empty_icon, "status-icon");
    gtk_widget_add_css_class(empty_icon, "viewer-status-icon");
    gtk_image_set_pixel_size(GTK_IMAGE(empty_icon), 40);
    gtk_widget_set_size_request(empty_icon, 82, 82);
    gtk_widget_set_halign(empty_icon, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(empty_icon, GTK_ALIGN_CENTER);
    gtk_widget_set_margin_bottom(empty_icon, 8);

    viewer->empty_label = gtk_label_new("");
    gtk_label_set_wrap(GTK_LABEL(viewer->empty_label), TRUE);
    gtk_label_set_wrap_mode(GTK_LABEL(viewer->empty_label), PANGO_WRAP_WORD_CHAR);
    gtk_label_set_justify(GTK_LABEL(viewer->empty_label), GTK_JUSTIFY_CENTER);
    gtk_label_set_max_width_chars(GTK_LABEL(viewer->empty_label), 32);
    gtk_widget_add_css_class(viewer->empty_label, "viewer-empty-title");
    gtk_widget_add_css_class(viewer->empty_label, "viewer-status-title");
    gtk_widget_set_visible(viewer->empty_label, FALSE);

    GtkGesture *empty_click = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(empty_click), GDK_BUTTON_PRIMARY);
    g_signal_connect(empty_click, "pressed", G_CALLBACK(on_empty_label_clicked), viewer);
    gtk_widget_add_controller(viewer->empty_label, GTK_EVENT_CONTROLLER(empty_click));

    viewer->empty_subtitle =
        gtk_label_new("Drag an image here, paste with Ctrl+V, or choose a file");
    gtk_widget_set_name(viewer->empty_subtitle, "status-label");
    gtk_widget_add_css_class(viewer->empty_subtitle, "viewer-status-label");
    gtk_label_set_wrap(GTK_LABEL(viewer->empty_subtitle), TRUE);
    gtk_label_set_justify(GTK_LABEL(viewer->empty_subtitle), GTK_JUSTIFY_CENTER);
    gtk_label_set_max_width_chars(GTK_LABEL(viewer->empty_subtitle), 44);

    viewer->empty_open_button = gtk_label_new("Open Image…");
    gtk_widget_add_css_class(viewer->empty_open_button, "status-open-button");
    gtk_widget_add_css_class(viewer->empty_open_button, "viewer-open-action");
    gtk_widget_set_halign(viewer->empty_open_button, GTK_ALIGN_CENTER);
    gtk_widget_set_margin_top(viewer->empty_open_button, 14);
    gtk_widget_set_focusable(viewer->empty_open_button, TRUE);
    gtk_widget_set_cursor_from_name(viewer->empty_open_button, "pointer");

    GtkGesture *empty_open_click = gtk_gesture_click_new();
    g_signal_connect(empty_open_click,
                     "pressed",
                     G_CALLBACK(empty_open_pressed),
                     viewer);
    g_signal_connect(empty_open_click,
                     "released",
                     G_CALLBACK(empty_open_released),
                     viewer);
    gtk_widget_add_controller(viewer->empty_open_button,
                              GTK_EVENT_CONTROLLER(empty_open_click));

    GtkEventController *empty_open_motion = gtk_event_controller_motion_new();
    g_signal_connect(empty_open_motion,
                     "enter",
                     G_CALLBACK(empty_open_enter),
                     viewer->empty_open_button);
    g_signal_connect(empty_open_motion,
                     "leave",
                     G_CALLBACK(empty_open_leave),
                     viewer->empty_open_button);
    gtk_widget_add_controller(viewer->empty_open_button, empty_open_motion);

    GtkEventController *empty_open_key = gtk_event_controller_key_new();
    g_signal_connect(empty_open_key,
                     "key-pressed",
                     G_CALLBACK(empty_open_key_pressed),
                     viewer);
    gtk_widget_add_controller(viewer->empty_open_button, empty_open_key);

    gtk_box_append(GTK_BOX(viewer->empty_state), empty_icon);
    gtk_box_append(GTK_BOX(viewer->empty_state), viewer->empty_label);
    gtk_box_append(GTK_BOX(viewer->empty_state), viewer->empty_subtitle);
    gtk_box_append(GTK_BOX(viewer->empty_state), viewer->empty_open_button);
    gtk_overlay_add_overlay(GTK_OVERLAY(overlay), viewer->empty_state);

    viewer->spinner = gtk_spinner_new();
    gtk_widget_set_halign(viewer->spinner, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(viewer->spinner, GTK_ALIGN_CENTER);
    gtk_widget_set_margin_top(viewer->spinner, 68);
    gtk_widget_set_visible(viewer->spinner, FALSE);
    gtk_widget_set_can_target(viewer->spinner, FALSE);
    gtk_overlay_add_overlay(GTK_OVERLAY(overlay), viewer->spinner);

    viewer->toast_revealer = gtk_revealer_new();
    gtk_revealer_set_transition_type(GTK_REVEALER(viewer->toast_revealer),
                                     GTK_REVEALER_TRANSITION_TYPE_CROSSFADE);
    gtk_revealer_set_transition_duration(GTK_REVEALER(viewer->toast_revealer), 140);
    gtk_widget_set_halign(viewer->toast_revealer, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(viewer->toast_revealer, GTK_ALIGN_START);
    gtk_widget_set_margin_top(viewer->toast_revealer, 74);
    viewer->toast_label = gtk_label_new("");
    gtk_widget_add_css_class(viewer->toast_label, "viewer-toast");
    gtk_revealer_set_child(GTK_REVEALER(viewer->toast_revealer), viewer->toast_label);
    gtk_overlay_add_overlay(GTK_OVERLAY(overlay), viewer->toast_revealer);

    GtkEventController *keys = gtk_event_controller_key_new();
    g_signal_connect(keys, "key-pressed", G_CALLBACK(on_key_pressed), viewer);
    gtk_widget_add_controller(viewer->window, keys);

    GtkEventController *motion = gtk_event_controller_motion_new();
    gtk_event_controller_set_propagation_phase(motion, GTK_PHASE_CAPTURE);
    g_signal_connect(motion, "motion", G_CALLBACK(on_motion), viewer);
    g_signal_connect(motion, "enter", G_CALLBACK(on_enter), viewer);
    g_signal_connect(motion, "leave", G_CALLBACK(on_leave), viewer);
    gtk_widget_add_controller(overlay, motion);

    GtkEventController *scroll =
        gtk_event_controller_scroll_new(GTK_EVENT_CONTROLLER_SCROLL_BOTH_AXES);
    g_signal_connect(scroll, "scroll", G_CALLBACK(on_scroll), viewer);
    gtk_widget_add_controller(GTK_WIDGET(viewer->canvas), scroll);

    GtkGesture *drag = gtk_gesture_drag_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(drag), 0);
    g_signal_connect(drag, "drag-begin", G_CALLBACK(on_drag_begin), viewer);
    g_signal_connect(drag, "drag-update", G_CALLBACK(on_drag_update), viewer);
    g_signal_connect(drag, "drag-end", G_CALLBACK(on_drag_end), viewer);
    g_signal_connect(drag, "cancel", G_CALLBACK(on_drag_cancel), viewer);
    gtk_widget_add_controller(GTK_WIDGET(viewer->canvas), GTK_EVENT_CONTROLLER(drag));

    GtkGesture *click = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(click), GDK_BUTTON_PRIMARY);
    g_signal_connect(click, "pressed", G_CALLBACK(on_click_pressed), viewer);
    gtk_widget_add_controller(GTK_WIDGET(viewer->canvas), GTK_EVENT_CONTROLLER(click));

    GtkGesture *pinch = gtk_gesture_zoom_new();
    g_signal_connect(pinch, "begin", G_CALLBACK(on_pinch_begin), viewer);
    g_signal_connect(pinch, "scale-changed", G_CALLBACK(on_pinch_scale), viewer);
    g_signal_connect(pinch, "end", G_CALLBACK(on_pinch_end), viewer);
    g_signal_connect(pinch, "cancel", G_CALLBACK(on_pinch_end), viewer);
    gtk_widget_add_controller(GTK_WIDGET(viewer->canvas), GTK_EVENT_CONTROLLER(pinch));

    viewer_ui_install_file_input(viewer->window, viewer_input_files, viewer_input_texture,
                                  viewer_input_message, viewer);

    viewer_update_navigation(viewer);
    viewer_show_controls(viewer);
    gtk_window_maximize(GTK_WINDOW(viewer->window));
    return viewer;
}
