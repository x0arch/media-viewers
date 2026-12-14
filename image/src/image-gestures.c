static void
show_shortcuts(GtkButton *button, gpointer data)
{
    (void)button;
    Viewer *viewer = data;
    static const ViewerUiShortcut shortcuts[] = {
        {"Ctrl + O", "Open image"},
        {"Ctrl + V", "Paste image or file"},
        {"Drag & drop", "Open file in this window"},
        {"← / →", "Previous / next image"},
        {"Home / End", "First / last image"},
        {"+ / −", "Zoom in / out"},
        {"0", "Actual size (100%)"},
        {"F", "Fit to window"},
        {"F11", "Toggle fullscreen"},
        {"R / L", "Rotate right / left"},
        {"B", "Cycle background"},
        {"I", "File details (Ctrl+Click for actions)"},
        {"Ctrl + C", "Copy image"},
        {"Ctrl + Shift + C", "Copy file path"},
        {"Ctrl + L", "Reveal file in folder"},
        {"Ctrl + S", "Enter crop mode / save crop"},
        {"Ctrl + Z", "Undo crop"},
        {"Ctrl + Shift + Z", "Redo crop"},
        {"Enter / Esc", "Apply / cancel crop"},
        {"Q / Ctrl + W", "Close window"},
        {"F1", "Keyboard shortcuts"},
    };
    gtk_popover_popdown(GTK_POPOVER(viewer->actions_popover));
    gtk_popover_popdown(GTK_POPOVER(viewer->info.popover));
    viewer_ui_show_shortcuts(GTK_WINDOW(viewer->window), "Image", shortcuts, G_N_ELEMENTS(shortcuts));
}

static gboolean
on_key_pressed(GtkEventControllerKey *controller,
               guint keyval,
               guint keycode,
               GdkModifierType state,
               gpointer user_data)
{
    (void)controller;
    (void)keycode;
    Viewer *viewer = user_data;
    keyval = viewer_ui_shortcut_keyval(keyval);
    if (viewer_ui_shortcuts_key(GTK_WINDOW(viewer->window), keyval, state))
        return TRUE;
    if (viewer->crop_saving) return TRUE;
    gboolean control = (state & GDK_CONTROL_MASK) != 0;
    gboolean shift = (state & GDK_SHIFT_MASK) != 0;

    if (keyval == GDK_KEY_Escape && gtk_widget_get_mapped(viewer->actions_popover)) {
        gtk_popover_popdown(GTK_POPOVER(viewer->actions_popover));
        return TRUE;
    }

    if (keyval == GDK_KEY_F1) {
        show_shortcuts(NULL, viewer);
        return TRUE;
    }

    if (control && (keyval == GDK_KEY_v || keyval == GDK_KEY_V)) {
        viewer_ui_paste(viewer->window);
        return TRUE;
    }

    if (control && (keyval == GDK_KEY_z || keyval == GDK_KEY_Z)) {
        crop_history_step(viewer, shift);
        return TRUE;
    }

    if (viewer->crop_active) {
        if (keyval == GDK_KEY_Return || keyval == GDK_KEY_KP_Enter ||
            (control && (keyval == GDK_KEY_s || keyval == GDK_KEY_S)))
            crop_apply(viewer);
        else if (keyval == GDK_KEY_Escape)
            crop_cancel(viewer);
        else if (keyval == GDK_KEY_F11)
            viewer_toggle_fullscreen(viewer);
        return TRUE;
    }

    if (control && (keyval == GDK_KEY_s || keyval == GDK_KEY_S)) {
        button_crop(NULL, viewer);
        return TRUE;
    }

    if (control && (keyval == GDK_KEY_o || keyval == GDK_KEY_O)) {
        viewer_open_dialog(viewer);
        return TRUE;
    }
    if (control && (keyval == GDK_KEY_l || keyval == GDK_KEY_L)) {
        viewer_ui_info_reveal_file(&viewer->info);
        return TRUE;
    }
    if (control && (keyval == GDK_KEY_w || keyval == GDK_KEY_W ||
                    keyval == GDK_KEY_q || keyval == GDK_KEY_Q)) {
        gtk_window_close(GTK_WINDOW(viewer->window));
        return TRUE;
    }
    if (control && (keyval == GDK_KEY_c || keyval == GDK_KEY_C)) {
        if (shift && viewer->current_path != NULL) {
            gdk_clipboard_set_text(gtk_widget_get_clipboard(viewer->window),
                                   viewer->current_path);
            viewer_toast(viewer, "Path copied");
        } else {
            viewer_copy_image(viewer);
        }
        return TRUE;
    }

    switch (keyval) {
    case GDK_KEY_Escape:
        if (gtk_window_is_fullscreen(GTK_WINDOW(viewer->window)))
            viewer_toggle_fullscreen(viewer);
        else
            gtk_window_close(GTK_WINDOW(viewer->window));
        return TRUE;
    case GDK_KEY_F11:
        viewer_toggle_fullscreen(viewer);
        return TRUE;
    case GDK_KEY_plus:
    case GDK_KEY_equal:
    case GDK_KEY_KP_Add:
        viewer_zoom_at_pointer(viewer, ZOOM_BUTTON_FACTOR, TRUE);
        return TRUE;
    case GDK_KEY_minus:
    case GDK_KEY_KP_Subtract:
        viewer_zoom_at_pointer(viewer, 1.0 / ZOOM_BUTTON_FACTOR, TRUE);
        return TRUE;
    case GDK_KEY_0:
    case GDK_KEY_KP_0:
        viewer_zoom_actual(viewer);
        return TRUE;
    case GDK_KEY_f:
    case GDK_KEY_F:
        viewer_zoom_fit(viewer);
        return TRUE;
    case GDK_KEY_r:
    case GDK_KEY_R:
        viewer_rotate(viewer, 90.0);
        return TRUE;
    case GDK_KEY_l:
    case GDK_KEY_L:
        viewer_rotate(viewer, -90.0);
        return TRUE;
    case GDK_KEY_i:
    case GDK_KEY_I:
        viewer_toggle_info(viewer);
        return TRUE;
    case GDK_KEY_b:
    case GDK_KEY_B:
        viewer_cycle_background(viewer);
        return TRUE;
    case GDK_KEY_Left:
    case GDK_KEY_Page_Up:
    case GDK_KEY_BackSpace:
        viewer_navigate(viewer, -1);
        return TRUE;
    case GDK_KEY_Right:
    case GDK_KEY_Page_Down:
        viewer_navigate(viewer, 1);
        return TRUE;
    case GDK_KEY_Home:
        if (viewer->files != NULL && viewer->files->len > 0) {
            viewer->file_index = 0;
            viewer_load_current(viewer);
        }
        return TRUE;
    case GDK_KEY_End:
        if (viewer->files != NULL && viewer->files->len > 0) {
            viewer->file_index = viewer->files->len - 1;
            viewer_load_current(viewer);
        }
        return TRUE;
    case GDK_KEY_q:
    case GDK_KEY_Q:
        gtk_window_close(GTK_WINDOW(viewer->window));
        return TRUE;
    default:
        return FALSE;
    }
}

static gboolean
on_scroll(GtkEventControllerScroll *controller,
          double dx,
          double dy,
          gpointer user_data)
{
    Viewer *viewer = user_data;
    if (viewer->crop_active)
        return TRUE;
    if (!viewer_has_image(viewer))
        return TRUE;

    GdkModifierType state =
        gtk_event_controller_get_current_event_state(GTK_EVENT_CONTROLLER(controller));
    GdkDevice *device =
        gtk_event_controller_get_current_event_device(GTK_EVENT_CONTROLLER(controller));
    GdkInputSource source = device != NULL ? gdk_device_get_source(device) : GDK_SOURCE_MOUSE;
    GdkScrollUnit unit = gtk_event_controller_scroll_get_unit(controller);
    gboolean control = (state & GDK_CONTROL_MASK) != 0;
    gboolean shift = (state & GDK_SHIFT_MASK) != 0;

    if (source == GDK_SOURCE_TOUCHPAD && !control) {
        viewer_stop_zoom_animation(viewer);
        viewer->canvas->pan_x -= dx;
        viewer->canvas->pan_y -= dy;
        viewer_clamp_pan(viewer);
        gtk_widget_queue_draw(GTK_WIDGET(viewer->canvas));
        return TRUE;
    }

    if (source != GDK_SOURCE_TOUCHPAD && (control || shift)) {
        viewer_stop_zoom_animation(viewer);
        if (shift)
            viewer->canvas->pan_x -= dy * 56.0;
        else
            viewer->canvas->pan_y -= dy * 56.0;
        viewer_clamp_pan(viewer);
        gtk_widget_queue_draw(GTK_WIDGET(viewer->canvas));
        return TRUE;
    }

    double factor;
    gboolean animated;
    if (unit == GDK_SCROLL_UNIT_WHEEL) {
        factor = exp(-dy * log(ZOOM_WHEEL_FACTOR));
        animated = fabs(dy) >= 1.0;
    } else {
        factor = exp(-dy * log(ZOOM_SURFACE_FACTOR));
        animated = FALSE;
    }
    viewer_zoom_at_pointer(viewer, factor, animated);
    viewer_show_controls(viewer);
    return TRUE;
}

static void
on_motion(GtkEventControllerMotion *controller,
          double x,
          double y,
          gpointer user_data)
{
    (void)controller;
    Viewer *viewer = user_data;
    gboolean moved = !viewer->pointer_inside ||
                     x != viewer->pointer_x || y != viewer->pointer_y;
    viewer->pointer_inside = TRUE;
    viewer->pointer_x = x;
    viewer->pointer_y = y;
    if (moved)
        viewer_show_controls(viewer);
    if (viewer->crop_active)
        crop_pointer(viewer, x, y);
}

static void
on_enter(GtkEventControllerMotion *controller,
         double x,
         double y,
         gpointer user_data)
{
    on_motion(controller, x, y, user_data);
}

static void
on_leave(GtkEventControllerMotion *controller, gpointer user_data)
{
    (void)controller;
    Viewer *viewer = user_data;
    viewer->pointer_inside = FALSE;
}

static void
on_drag_begin(GtkGestureDrag *gesture, double x, double y, gpointer user_data)
{
    (void)x;
    (void)y;
    Viewer *viewer = user_data;
    guint button = gtk_gesture_single_get_current_button(GTK_GESTURE_SINGLE(gesture));
    if (button != GDK_BUTTON_PRIMARY && button != GDK_BUTTON_MIDDLE) {
        gtk_gesture_set_state(GTK_GESTURE(gesture), GTK_EVENT_SEQUENCE_DENIED);
        return;
    }
    if (viewer->crop_active) {
        if (viewer->crop_saving) {
            gtk_gesture_set_state(GTK_GESTURE(gesture), GTK_EVENT_SEQUENCE_DENIED);
            return;
        }
        crop_drag_begin(viewer, x, y);
        if (viewer->crop_drag_handle == 0)
            gtk_gesture_set_state(GTK_GESTURE(gesture), GTK_EVENT_SEQUENCE_DENIED);
        return;
    }
    viewer_stop_zoom_animation(viewer);
    viewer->drag_pan_x = viewer->canvas->pan_x;
    viewer->drag_pan_y = viewer->canvas->pan_y;
    gtk_widget_set_cursor_from_name(GTK_WIDGET(viewer->canvas), "grabbing");
}

static void
on_drag_update(GtkGestureDrag *gesture, double offset_x, double offset_y, gpointer user_data)
{
    (void)gesture;
    Viewer *viewer = user_data;
    if (viewer->crop_active) {
        crop_drag_update(viewer, offset_x, offset_y);
        return;
    }
    double previous_x = viewer->canvas->pan_x, previous_y = viewer->canvas->pan_y;
    viewer->canvas->pan_x = viewer->drag_pan_x + offset_x;
    viewer->canvas->pan_y = viewer->drag_pan_y + offset_y;
    viewer_clamp_pan(viewer);
    if (viewer->canvas->pan_x != previous_x || viewer->canvas->pan_y != previous_y)
        gtk_widget_queue_draw(GTK_WIDGET(viewer->canvas));
}

static void
on_drag_end(GtkGestureDrag *gesture, double offset_x, double offset_y, gpointer user_data)
{
    (void)gesture;
    (void)offset_x;
    (void)offset_y;
    Viewer *viewer = user_data;
    viewer->crop_drag_handle = 0;
    if (viewer->crop_active && !viewer->crop_saving) {
        crop_history_record(viewer);
        crop_schedule_fit(viewer);
    }
    gtk_widget_set_cursor(GTK_WIDGET(viewer->canvas), NULL);
}

static void
on_drag_cancel(GtkGesture *gesture, GdkEventSequence *sequence, gpointer user_data)
{
    (void)gesture;
    (void)sequence;
    Viewer *viewer = user_data;
    if (viewer->crop_edge_tick) {
        gtk_widget_remove_tick_callback(GTK_WIDGET(viewer->canvas), viewer->crop_edge_tick);
        viewer->crop_edge_tick = 0;
    }
    if (viewer->crop_drag_handle != 0) {
        viewer->crop_drag_handle = 0;
        if (viewer->crop_active && !viewer->crop_saving)
            crop_schedule_fit(viewer);
    }
    gtk_widget_set_cursor(GTK_WIDGET(viewer->canvas), NULL);
}

static void
on_click_pressed(GtkGestureClick *gesture,
                 int n_press,
                 double x,
                 double y,
                 gpointer user_data)
{
    (void)gesture;
    (void)x;
    (void)y;
    Viewer *viewer = user_data;
    if (n_press == 2 && !viewer->crop_active)
        viewer_toggle_fullscreen(viewer);
}

static void
on_pinch_begin(GtkGesture *gesture, GdkEventSequence *sequence, gpointer user_data)
{
    (void)sequence;
    Viewer *viewer = user_data;
    if (viewer->crop_active) {
        gtk_gesture_set_state(gesture, GTK_EVENT_SEQUENCE_DENIED);
        return;
    }
    if (!viewer_has_image(viewer))
        return;
    viewer_stop_zoom_animation(viewer);
    viewer->pinch_base_scale = viewer->canvas->scale;
    if (!gtk_gesture_get_bounding_box_center(gesture,
                                             &viewer->pinch_anchor_screen_x,
                                             &viewer->pinch_anchor_screen_y)) {
        viewer->pinch_anchor_screen_x =
            gtk_widget_get_width(GTK_WIDGET(viewer->canvas)) / 2.0;
        viewer->pinch_anchor_screen_y =
            gtk_widget_get_height(GTK_WIDGET(viewer->canvas)) / 2.0;
    }
    viewer_screen_to_image(viewer,
                           viewer->pinch_anchor_screen_x,
                           viewer->pinch_anchor_screen_y,
                           &viewer->pinch_anchor_image_x,
                           &viewer->pinch_anchor_image_y);
}

static void
on_pinch_scale(GtkGestureZoom *gesture, double scale_delta, gpointer user_data)
{
    (void)gesture;
    Viewer *viewer = user_data;
    if (viewer->crop_active)
        return;
    if (!viewer_has_image(viewer))
        return;

    double fit = viewer_fit_scale(viewer);
    double maximum = viewer_max_zoom(viewer);
    double target = viewer->pinch_base_scale * scale_delta;
    if (target < fit)
        target = fit * pow(MAX(target / fit, 0.01), 0.3);
    if (target > maximum)
        target = maximum * pow(target / maximum, 0.3);
    target = clamp_double(target, fit / 2.0, maximum * 2.0);
    if (g_object_get_data(G_OBJECT(viewer->canvas->texture), IMAGE_SVG_DATA) != NULL)
        target = MIN(target, maximum);
    viewer_request_full_resolution(viewer, target);

    viewer_apply_anchor(viewer,
                        target,
                        viewer->pinch_anchor_image_x,
                        viewer->pinch_anchor_image_y,
                        viewer->pinch_anchor_screen_x,
                        viewer->pinch_anchor_screen_y);
    viewer->zoom_target = target;
    viewer->fit_mode = FALSE;
}

static void
on_pinch_end(GtkGesture *gesture, GdkEventSequence *sequence, gpointer user_data)
{
    (void)gesture;
    (void)sequence;
    Viewer *viewer = user_data;
    if (viewer->crop_active)
        return;
    if (!viewer_has_image(viewer))
        return;
    double fit = viewer_fit_scale(viewer);
    double target = clamp_double(viewer->canvas->scale, fit, viewer_max_zoom(viewer));
    viewer_start_zoom(viewer,
                      target,
                      viewer->pinch_anchor_screen_x,
                      viewer->pinch_anchor_screen_y,
                      TRUE,
                      TRUE);
}
