static void
empty_open_pressed(GtkGestureClick *gesture,
                   int n_press,
                   double x,
                   double y,
                   gpointer data)
{
    (void)gesture;
    (void)n_press;
    (void)x;
    (void)y;
    Viewer *viewer = data;
    gtk_widget_add_css_class(viewer->empty_open_button, "active");
}

static void
empty_open_released(GtkGestureClick *gesture,
                    int n_press,
                    double x,
                    double y,
                    gpointer data)
{
    (void)gesture;
    (void)n_press;
    (void)x;
    (void)y;
    Viewer *viewer = data;
    gtk_widget_remove_css_class(viewer->empty_open_button, "active");
    viewer_open_dialog(viewer);
}

static void
empty_open_enter(GtkEventControllerMotion *motion,
                 double x,
                 double y,
                 gpointer data)
{
    (void)motion;
    (void)x;
    (void)y;
    gtk_widget_add_css_class(GTK_WIDGET(data), "hover");
}

static void
empty_open_leave(GtkEventControllerMotion *motion, gpointer data)
{
    (void)motion;
    GtkWidget *widget = data;
    gtk_widget_remove_css_class(widget, "hover");
    gtk_widget_remove_css_class(widget, "active");
}

static gboolean
empty_open_key_pressed(GtkEventControllerKey *controller,
                       guint keyval,
                       guint keycode,
                       GdkModifierType state,
                       gpointer data)
{
    (void)controller;
    (void)keycode;
    (void)state;
    if (keyval != GDK_KEY_Return && keyval != GDK_KEY_KP_Enter &&
        keyval != GDK_KEY_space)
        return FALSE;

    viewer_open_dialog(data);
    return TRUE;
}

static void button_rotate(GtkButton *button, gpointer data)
{
    (void)button;
    Viewer *viewer = data;
    viewer_rotate(viewer, 90.0);
}

static void
button_flip(GtkButton *button, gpointer data)
{
    (void)button;
    Viewer *viewer = data;
    if (!viewer_has_image(viewer))
        return;
    viewer->canvas->flip_horizontal = !viewer->canvas->flip_horizontal;
    if (viewer->canvas->flip_horizontal)
        gtk_widget_add_css_class(GTK_WIDGET(button), "selected");
    else
        gtk_widget_remove_css_class(GTK_WIDGET(button), "selected");
    gtk_widget_queue_draw(GTK_WIDGET(viewer->canvas));
}

static void
button_transform(GtkButton *button, gpointer data)
{
    (void)button;
    Viewer *viewer = data;
    gboolean revealed = gtk_revealer_get_reveal_child(GTK_REVEALER(viewer->transform_revealer));
    gtk_revealer_set_reveal_child(GTK_REVEALER(viewer->transform_revealer), !revealed);
}

static void button_previous(GtkButton *button, gpointer data)
{
    (void)button;
    viewer_navigate(data, -1);
}

static void button_next(GtkButton *button, gpointer data)
{
    (void)button;
    viewer_navigate(data, 1);
}

static void
on_window_focus_lost(gpointer user_data)
{
    Viewer *viewer = user_data;
    if (gtk_widget_get_mapped(viewer->info.popover))
        gtk_popover_popdown(GTK_POPOVER(viewer->info.popover));
    if (viewer->actions_popover != NULL &&
        gtk_widget_get_mapped(viewer->actions_popover))
        gtk_popover_popdown(GTK_POPOVER(viewer->actions_popover));
    if (viewer->crop_transform_popover != NULL &&
        gtk_widget_get_mapped(viewer->crop_transform_popover))
        gtk_popover_popdown(GTK_POPOVER(viewer->crop_transform_popover));
}

static gboolean
on_focus_refresh_idle(gpointer user_data)
{
    Viewer *viewer = user_data;
    viewer->focus_refresh_idle = 0;
    if (viewer->canvas != NULL && viewer_has_image(viewer)) {
        image_canvas_refresh_gpu_textures(viewer->canvas);
        gtk_widget_queue_draw(GTK_WIDGET(viewer->canvas));
    }
    return G_SOURCE_REMOVE;
}

static void
viewer_schedule_focus_refresh(Viewer *viewer)
{
    if (viewer == NULL || viewer->focus_refresh_idle != 0)
        return;
    viewer->focus_refresh_idle = g_idle_add(on_focus_refresh_idle, viewer);
}

static void
on_window_is_active_changed(GtkWindow *window, GParamSpec *pspec, gpointer user_data)
{
    (void)pspec;
    Viewer *viewer = user_data;
    if (viewer == NULL || viewer->canvas == NULL)
        return;
    if (viewer_has_image(viewer))
        image_canvas_refresh_gpu_textures(viewer->canvas);
    gtk_widget_queue_draw(GTK_WIDGET(viewer->canvas));
    if (gtk_window_is_active(window))
        viewer_schedule_focus_refresh(viewer);
}

static void
on_toplevel_state_changed(GdkToplevel *toplevel, GParamSpec *pspec, gpointer user_data)
{
    (void)pspec;
    Viewer *viewer = user_data;
    gboolean is_suspended =
        (gdk_toplevel_get_state(toplevel) & GDK_TOPLEVEL_STATE_SUSPENDED) != 0;
    gboolean was_suspended = viewer->toplevel_suspended;
    viewer->toplevel_suspended = is_suspended;
    if (was_suspended && !is_suspended && viewer->canvas != NULL) {
        if (viewer_has_image(viewer))
            image_canvas_refresh_gpu_textures(viewer->canvas);
        gtk_widget_queue_draw(GTK_WIDGET(viewer->canvas));
        viewer_schedule_focus_refresh(viewer);
    }
}

static void
on_window_realize(GtkWidget *widget, gpointer user_data)
{
    Viewer *viewer = user_data;
    GdkSurface *surface = gtk_native_get_surface(GTK_NATIVE(widget));
    if (surface != NULL && GDK_IS_TOPLEVEL(surface)) {
        viewer->toplevel = GDK_TOPLEVEL(surface);
        viewer->toplevel_suspended =
            (gdk_toplevel_get_state(viewer->toplevel) & GDK_TOPLEVEL_STATE_SUSPENDED) != 0;
        viewer->toplevel_state_handler =
            g_signal_connect(viewer->toplevel, "notify::state",
                             G_CALLBACK(on_toplevel_state_changed), viewer);
    }
}

static void
on_window_unrealize(GtkWidget *widget, gpointer user_data)
{
    (void)widget;
    Viewer *viewer = user_data;
    g_clear_handle_id(&viewer->focus_refresh_idle, g_source_remove);
    if (viewer->toplevel != NULL && viewer->toplevel_state_handler != 0) {
        g_signal_handler_disconnect(viewer->toplevel, viewer->toplevel_state_handler);
        viewer->toplevel_state_handler = 0;
    }
    viewer->toplevel = NULL;
    viewer->toplevel_suspended = FALSE;
}

static void
on_info_closed(GtkPopover *popover, gpointer user_data)
{
    (void)popover;
    viewer_show_controls(user_data);
}

static void
on_actions_closed(GtkPopover *popover, gpointer user_data)
{
    (void)popover;
    Viewer *viewer = user_data;
    viewer_show_controls(viewer);
}

static gboolean
on_info_button_event(GtkEventControllerLegacy *controller,
                     GdkEvent *event,
                     gpointer user_data)
{
    (void)controller;
    Viewer *viewer = user_data;
    GdkEventType type = gdk_event_get_event_type(event);
    if (type == GDK_BUTTON_PRESS || type == GDK_KEY_PRESS)
        viewer->info_control_click =
            (gdk_event_get_modifier_state(event) & GDK_CONTROL_MASK) != 0;
    return GDK_EVENT_PROPAGATE;
}

static void
on_info_button_clicked(GtkButton *button, gpointer user_data)
{
    (void)button;
    Viewer *viewer = user_data;
    gboolean actions = viewer->info_control_click;
    viewer->info_control_click = FALSE;
    GtkWidget *popover = actions ? viewer->actions_popover : viewer->info.popover;
    GtkWidget *other = actions ? viewer->info.popover : viewer->actions_popover;
    gtk_popover_popdown(GTK_POPOVER(other));
    if (gtk_widget_get_mapped(popover))
        gtk_popover_popdown(GTK_POPOVER(popover));
    else
        gtk_popover_popup(GTK_POPOVER(popover));
    viewer_show_controls(viewer);
}

static gboolean
on_window_close(GtkWindow *window, gpointer user_data)
{
    (void)window;
    Viewer *viewer = user_data;
    viewer->closing = TRUE;
    return FALSE;
}
