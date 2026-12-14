static void
crop_cancel_clicked(GtkButton *button, gpointer data)
{
    (void)button;
    crop_cancel(data);
}

static void
crop_apply_clicked(GtkButton *button, gpointer data)
{
    (void)button;
    crop_apply(data);
}

static void
crop_transform_clicked(GtkButton *button, gpointer data)
{
    Viewer *viewer = data;
    if (!viewer->crop_active || viewer->crop_saving) return;
    gboolean flip = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "crop-flip"));
    GdkPixbuf *changed = flip ? gdk_pixbuf_flip(viewer->crop_source, TRUE) :
        gdk_pixbuf_rotate_simple(viewer->crop_source, GDK_PIXBUF_ROTATE_CLOCKWISE);
    g_set_object(&viewer->crop_source, changed);
    g_object_unref(changed);
    g_ptr_array_add(viewer->crop_operations, g_strdup(flip ? "-flop" : "-rotate"));
    if (!flip) g_ptr_array_add(viewer->crop_operations, g_strdup("90"));
    viewer_set_frame_texture(viewer, viewer->crop_source);
    int preset = 0;
    for (int i = 0; i < 4; i++)
        if (gtk_widget_has_css_class(viewer->crop_presets[i], "selected")) preset = i;
    crop_set_preset(viewer, preset);
    crop_layout(viewer);
    /* Selection history belongs to the current pixel orientation. */
    g_clear_pointer(&viewer->crop_history, g_array_unref);
    crop_history_record(viewer);
    crop_schedule_fit(viewer);
}

static void
crop_preset_icon(GtkDrawingArea *area, cairo_t *cr, int width, int height, gpointer data)
{
    (void)area;
    int preset = GPOINTER_TO_INT(data);
    const double ratios[] = {1.45, 16.0 / 9, 1, 4.0 / 3};
    double w = MIN(width - 4.0, (height - 4.0) * ratios[preset]);
    double h = w / ratios[preset];
    cairo_set_line_width(cr, 1.5);
    cairo_set_source_rgba(cr, 1, 1, 1, .88);
    cairo_rectangle(cr, (width - w) / 2, (height - h) / 2, w, h);
    cairo_stroke(cr);
}

static GtkWidget *
build_crop_toolbar(Viewer *viewer)
{
    GtkWidget *bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_add_css_class(bar, "viewer-crop-toolbar");
    gtk_widget_set_halign(bar, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(bar, GTK_ALIGN_START);
    gtk_widget_set_margin_top(bar, 14);
    gtk_widget_set_margin_start(bar, 8);
    gtk_widget_set_margin_end(bar, 8);
    GtkWidget *cancel = viewer_ui_icon_button("window-close-symbolic", "Cancel crop (Esc)");
    g_signal_connect(cancel, "clicked", G_CALLBACK(crop_cancel_clicked), viewer);
    gtk_box_append(GTK_BOX(bar), cancel);
    gtk_box_append(GTK_BOX(bar), gtk_separator_new(GTK_ORIENTATION_VERTICAL));
    const char *names[] = {"Original", "16:9", "Square", "4:3"};
    for (int i = 0; i < 4; i++) {
        GtkWidget *button = gtk_button_new();
        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 7);
        GtkWidget *icon = gtk_drawing_area_new();
        gtk_drawing_area_set_content_width(GTK_DRAWING_AREA(icon), 22);
        gtk_drawing_area_set_content_height(GTK_DRAWING_AREA(icon), 20);
        gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(icon), crop_preset_icon, GINT_TO_POINTER(i), NULL);
        gtk_box_append(GTK_BOX(row), icon);
        gtk_box_append(GTK_BOX(row), gtk_label_new(names[i]));
        gtk_button_set_child(GTK_BUTTON(button), row);
        gtk_widget_add_css_class(button, "viewer-crop-preset");
        gtk_accessible_update_property(GTK_ACCESSIBLE(button), GTK_ACCESSIBLE_PROPERTY_LABEL, names[i], -1);
        gtk_widget_set_tooltip_text(button, names[i]);
        g_object_set_data(G_OBJECT(button), "crop-preset", GINT_TO_POINTER(i));
        g_signal_connect(button, "clicked", G_CALLBACK(crop_preset_clicked), viewer);
        viewer->crop_presets[i] = button;
        gtk_box_append(GTK_BOX(bar), button);
    }
    gtk_box_append(GTK_BOX(bar), gtk_separator_new(GTK_ORIENTATION_VERTICAL));
    GtkWidget *transform = viewer_ui_icon_menu_button("object-rotate-right-symbolic", "Rotate & Flip");
    viewer->crop_transform_popover = gtk_popover_new();
    gtk_widget_add_css_class(viewer->crop_transform_popover, "viewer-popover");
    GtkWidget *actions = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    GtkWidget *rotate = viewer_ui_action_button("object-rotate-right-symbolic", "Rotate", FALSE);
    GtkWidget *flip = viewer_ui_action_button("object-flip-horizontal-symbolic", "Flip", FALSE);
    g_object_set_data(G_OBJECT(flip), "crop-flip", GINT_TO_POINTER(TRUE));
    g_signal_connect(rotate, "clicked", G_CALLBACK(crop_transform_clicked), viewer);
    g_signal_connect(flip, "clicked", G_CALLBACK(crop_transform_clicked), viewer);
    gtk_box_append(GTK_BOX(actions), rotate);
    gtk_box_append(GTK_BOX(actions), flip);
    gtk_popover_set_child(GTK_POPOVER(viewer->crop_transform_popover), actions);
    gtk_menu_button_set_popover(GTK_MENU_BUTTON(transform), viewer->crop_transform_popover);
    gtk_box_append(GTK_BOX(bar), transform);
    GtkWidget *apply = viewer_ui_icon_button("object-select-symbolic", "Apply crop (Enter / Ctrl+S)");
    gtk_widget_add_css_class(apply, "viewer-crop-apply");
    g_signal_connect(apply, "clicked", G_CALLBACK(crop_apply_clicked), viewer);
    gtk_box_append(GTK_BOX(bar), apply);
    gtk_widget_set_visible(bar, FALSE);
    return bar;
}

static void
button_crop(GtkButton *button, gpointer data)
{
    (void)button;
    Viewer *viewer = data;
    if (!viewer_has_image(viewer) || viewer->current_path == NULL || viewer->crop_active || viewer->crop_saving ||
        viewer->displayed_serial != viewer->load_serial)
        return;
    gtk_popover_popdown(GTK_POPOVER(viewer->actions_popover));
    GError *error = NULL;
    GdkPixbuf *oriented = NULL;
    if (viewer->animation_iter == NULL &&
        gdk_texture_get_width(viewer->canvas->texture) == viewer->canvas->source_width &&
        gdk_texture_get_height(viewer->canvas->texture) == viewer->canvas->source_height)
        oriented = image_texture_reuse_pixels(viewer->canvas->texture, viewer->current_path);
    if (oriented == NULL) {
        GdkPixbuf *source = gdk_pixbuf_new_from_file(viewer->current_path, &error);
        if (source != NULL) {
            oriented = fast_apply_orientation(source);
            g_object_unref(source);
        }
    }
    if (oriented == NULL) {
        viewer_toast(viewer, error != NULL ? error->message : "Failed to open image");
        g_clear_error(&error);
        return;
    }
    viewer->crop_operations = g_ptr_array_new_with_free_func(g_free);
    if (viewer->canvas->flip_horizontal) {
        GdkPixbuf *flipped = gdk_pixbuf_flip(oriented, TRUE);
        g_object_unref(oriented);
        oriented = flipped;
        g_ptr_array_add(viewer->crop_operations, g_strdup("-flop"));
    }
    int turns = ((int)lround(viewer->canvas->rotation / 90)) % 4;
    if (turns != 0) {
        GdkPixbufRotation rotation = turns == 1 ? GDK_PIXBUF_ROTATE_CLOCKWISE :
                                     turns == 2 ? GDK_PIXBUF_ROTATE_UPSIDEDOWN :
                                                  GDK_PIXBUF_ROTATE_COUNTERCLOCKWISE;
        GdkPixbuf *rotated = gdk_pixbuf_rotate_simple(oriented, rotation);
        g_object_unref(oriented);
        oriented = rotated;
        g_ptr_array_add(viewer->crop_operations, g_strdup("-rotate"));
        g_ptr_array_add(viewer->crop_operations, g_strdup_printf("%d", turns * 90));
    }
    GFile *file = g_file_new_for_path(viewer->current_path);
    GFileInfo *info = g_file_query_info(file, G_FILE_ATTRIBUTE_ETAG_VALUE, G_FILE_QUERY_INFO_NONE, NULL, NULL);
    viewer->crop_etag = info != NULL ? g_strdup(g_file_info_get_etag(info)) : NULL;
    g_clear_object(&info);
    g_object_unref(file);
    viewer_stop_zoom_animation(viewer);
    if (viewer->frame_timeout != 0) {
        g_source_remove(viewer->frame_timeout);
        viewer->frame_timeout = 0;
    }
    /* Invalidate full-resolution work started before entering the editor. */
    viewer->load_serial++;
    viewer->displayed_serial = viewer->load_serial;
    g_clear_pointer(&viewer->pending_load, load_request_free);
    viewer->crop_original_texture = g_object_ref(viewer->canvas->texture);
    viewer->crop_original_width = viewer->canvas->source_width;
    viewer->crop_original_height = viewer->canvas->source_height;
    viewer->crop_original_rotation = viewer->canvas->rotation;
    viewer->crop_original_flip = viewer->canvas->flip_horizontal;
    viewer->crop_original_scale = viewer->canvas->scale;
    viewer->crop_original_pan_x = viewer->canvas->pan_x;
    viewer->crop_original_pan_y = viewer->canvas->pan_y;
    viewer->crop_original_fit = viewer->fit_mode;
    viewer->crop_source = oriented;
    viewer->crop_active = TRUE;
    viewer->canvas->rotation = 0;
    viewer->canvas->flip_horizontal = FALSE;
    viewer_set_frame_texture(viewer, oriented);
    gtk_popover_popdown(GTK_POPOVER(viewer->info.popover));
    gtk_popover_popdown(GTK_POPOVER(viewer->actions_popover));
    gtk_widget_set_visible(viewer->crop_toolbar, TRUE);
    gtk_widget_set_visible(viewer->crop_size_label, TRUE);
    crop_set_preset(viewer, 0);
    crop_history_record(viewer);
    crop_layout(viewer);
    viewer_show_controls(viewer);
    gtk_widget_grab_focus(GTK_WIDGET(viewer->canvas));
}
