static void
install_css(void)
{
    viewer_ui_install_css();
    static const char css[] =
        "window { font: 12px 'Inter', system-ui, 'Cantarell', 'Noto Sans', sans-serif; }"
        ".viewer-title {"
        "  color: rgba(255,255,255,.88);"
        "  font-weight: 600;"
        "}"
        ".viewer-info-card {"
        "  color: rgba(255,255,255,.92);"
        "  background: @viewer_control_bg;"
        "  border: 1px solid rgba(255,255,255,.07);"
        "  border-radius: 18px;"
        "  padding: 20px;"
        "  box-shadow: none;"
        "}"
        ".viewer-info-heading {"
        "  color: rgba(255,255,255,.48);"
        "  font-size: 12px;"
        "  font-weight: 700;"
        "}"
        ".viewer-info-name {"
        "  color: rgba(255,255,255,.96);"
        "  font-size: 18px;"
        "  font-weight: 700;"
        "}"
        ".viewer-info-summary {"
        "  color: rgba(255,255,255,.62);"
        "  font-size: 13px;"
        "}"
        ".viewer-info-key {"
        "  color: rgba(255,255,255,.46);"
        "  font-size: 13px;"
        "}"
        ".viewer-info-value {"
        "  color: rgba(255,255,255,.88);"
        "  font-size: 13px;"
        "}"
        ".viewer-info-path {"
        "  color: rgba(255,255,255,.52);"
        "  font-size: 12px;"
        "}"
        ".viewer-toast {"
        "  color: white;"
        "  background: @viewer_control_bg;"
        "  border-radius: 999px;"
        "  padding: 9px 15px;"
        "  box-shadow: none;"
        "}"
        "#status-box {"
        "  background: transparent;"
        "  padding: 24px;"
        "}"
        "#status-icon {"
        "  min-width: 82px;"
        "  min-height: 82px;"
        "  color: #eeeeee;"
        "  background: #444444;"
        "  border-radius: 999px;"
        "}"
        ".viewer-empty-title {"
        "  color: #dedede;"
        "  font-size: 16px;"
        "  font-weight: 600;"
        "}"
        "#status-label {"
        "  color: #b8b8b8;"
        "  font-family: 'Inter', system-ui, 'Cantarell', 'Noto Sans', sans-serif;"
        "  font-size: 13px;"
        "  font-weight: 500;"
        "}"
        "label.status-open-button {"
        "  min-width: 276px;"
        "  min-height: 44px;"
        "  padding: 0;"
        "  border: 0;"
        "  border-radius: 999px;"
        "  color: #ededed;"
        "  background-color: rgba(255,255,255,.16);"
        "  background-image: none;"
        "  box-shadow: none;"
        "  font-family: 'Inter', system-ui, 'Cantarell', 'Noto Sans', sans-serif;"
        "  font-size: 13px;"
        "  font-weight: 700;"
        "}"
        "label.status-open-button.hover {"
        "  background-color: rgba(255,255,255,.20);"
        "}"
        "label.status-open-button.active {"
        "  background-color: rgba(255,255,255,.24);"
        "}";

    GtkCssProvider *provider = gtk_css_provider_new();
    gtk_css_provider_load_from_string(provider, css);
    gtk_style_context_add_provider_for_display(
        gdk_display_get_default(),
        GTK_STYLE_PROVIDER(provider),
        GTK_STYLE_PROVIDER_PRIORITY_APPLICATION + 10);
    g_object_unref(provider);
}

static GtkWidget *
build_header(Viewer *viewer)
{
    viewer_ui_header_init(&viewer->header, "Image");
    viewer->title_label = viewer->header.title_label;
    viewer->info_button = viewer->header.info_button;
    viewer->fullscreen_image = viewer->header.fullscreen_image;
    gtk_image_set_from_icon_name(
        GTK_IMAGE(gtk_button_get_child(GTK_BUTTON(viewer->header.previous_button))),
        "go-previous-symbolic");
    gtk_image_set_from_icon_name(
        GTK_IMAGE(gtk_button_get_child(GTK_BUTTON(viewer->header.next_button))),
        "go-next-symbolic");
    gtk_widget_set_tooltip_text(viewer->header.previous_button,
                                "Previous image (←)");
    gtk_widget_set_tooltip_text(viewer->header.next_button,
                                "Next image (→)");

    g_signal_connect(viewer->header.fullscreen_button,
                     "clicked",
                     G_CALLBACK(button_fullscreen),
                     viewer);
    g_signal_connect(viewer->header.previous_button,
                     "clicked",
                     G_CALLBACK(button_previous),
                     viewer);
    g_signal_connect(viewer->header.next_button,
                     "clicked",
                     G_CALLBACK(button_next),
                     viewer);

    viewer_ui_info_popover_init(&viewer->info, viewer->header.info_button);
    viewer_ui_info_on_path_copied(&viewer->info, on_path_copied, viewer);
    g_object_ref(viewer->info.popover);
    g_signal_connect(viewer->info.popover,
                     "closed",
                     G_CALLBACK(on_info_closed),
                     viewer);

    viewer->actions_popover = gtk_popover_new();
    g_object_ref_sink(viewer->actions_popover);
    gtk_widget_add_css_class(viewer->actions_popover, "viewer-popover");
    gtk_popover_set_position(GTK_POPOVER(viewer->actions_popover), GTK_POS_BOTTOM);
    gtk_popover_set_autohide(GTK_POPOVER(viewer->actions_popover), TRUE);
    GtkWidget *actions_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_size_request(actions_box, 292, -1);
    gtk_widget_set_margin_top(actions_box, 14);
    gtk_widget_set_margin_bottom(actions_box, 14);
    gtk_widget_set_margin_start(actions_box, 14);
    gtk_widget_set_margin_end(actions_box, 14);
    GtkWidget *actions_title = gtk_label_new("Image Actions");
    gtk_label_set_xalign(GTK_LABEL(actions_title), 0.0f);
    gtk_widget_add_css_class(actions_title, "viewer-settings-heading");
    GtkWidget *transform = viewer_ui_action_button("object-rotate-right-symbolic",
                                                   "Rotate & Flip", FALSE);
    viewer->transform_revealer = gtk_revealer_new();
    gtk_revealer_set_transition_type(GTK_REVEALER(viewer->transform_revealer),
                                      GTK_REVEALER_TRANSITION_TYPE_SLIDE_DOWN);
    gtk_revealer_set_transition_duration(GTK_REVEALER(viewer->transform_revealer), 150);
    g_signal_connect(transform, "clicked", G_CALLBACK(button_transform), viewer);
    GtkWidget *actions_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_margin_top(actions_row, 8);
    GtkWidget *rotate =
        viewer_ui_action_button("object-rotate-right-symbolic", "Rotate", FALSE);
    GtkWidget *flip =
        viewer_ui_action_button("object-flip-horizontal-symbolic", "Flip", FALSE);
    GtkWidget *crop =
        viewer_ui_action_button("image-crop-symbolic", "Crop", FALSE);
    gtk_widget_set_hexpand(rotate, TRUE);
    gtk_widget_set_hexpand(flip, TRUE);
    gtk_widget_set_hexpand(crop, TRUE);
    g_signal_connect(rotate, "clicked", G_CALLBACK(button_rotate), viewer);
    g_signal_connect(flip, "clicked", G_CALLBACK(button_flip), viewer);
    g_signal_connect(crop, "clicked", G_CALLBACK(button_crop), viewer);
    gtk_box_append(GTK_BOX(actions_row), rotate);
    gtk_box_append(GTK_BOX(actions_row), flip);
    gtk_revealer_set_child(GTK_REVEALER(viewer->transform_revealer), actions_row);
    GtkWidget *transform_group = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_box_append(GTK_BOX(transform_group), transform);
    gtk_box_append(GTK_BOX(transform_group), viewer->transform_revealer);
    gtk_box_append(GTK_BOX(actions_box), actions_title);
    gtk_box_append(GTK_BOX(actions_box), transform_group);
    gtk_box_append(GTK_BOX(actions_box), crop);
    GtkWidget *shortcuts = viewer_ui_action_button("preferences-desktop-keyboard-shortcuts-symbolic",
                                                  "Keyboard Shortcuts", FALSE);
    gtk_widget_set_tooltip_text(shortcuts, "Keyboard Shortcuts (F1)");
    g_signal_connect(shortcuts, "clicked", G_CALLBACK(show_shortcuts), viewer);
    gtk_box_append(GTK_BOX(actions_box), shortcuts);
    gtk_popover_set_child(GTK_POPOVER(viewer->actions_popover), actions_box);
    viewer_ui_popover_attach(viewer->actions_popover, viewer->info_button);
    g_signal_connect(viewer->actions_popover,
                     "closed",
                     G_CALLBACK(on_actions_closed),
                     viewer);

    GtkEventController *info_events = gtk_event_controller_legacy_new();
    gtk_event_controller_set_propagation_phase(info_events,
                                               GTK_PHASE_CAPTURE);
    g_signal_connect(info_events,
                     "event",
                     G_CALLBACK(on_info_button_event),
                     viewer);
    gtk_widget_add_controller(viewer->info_button, info_events);
    g_signal_connect(viewer->info_button,
                     "clicked",
                     G_CALLBACK(on_info_button_clicked),
                     viewer);
    return viewer->header.root;
}
