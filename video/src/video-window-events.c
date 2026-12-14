static void
finish_audio_window_restore(gpointer data)
{
    (void)data;
    if (player.playbin && player.audio_only && !gtk_window_is_fullscreen(GTK_WINDOW(player.window)))
        gtk_window_unmaximize(GTK_WINDOW(player.window));
}

static void
on_fullscreen_changed(GObject *object, GParamSpec *pspec, gpointer data)
{
    (void)pspec;
    (void)data;
    if (GTK_IS_WINDOW(object) && !player.audio_only) {
        gboolean fs = gtk_window_is_fullscreen(GTK_WINDOW(object));
        if (player.fullscreen != fs) {
            player.fullscreen = fs;
            save_preference("fullscreen", player.fullscreen);
        }
    } else if (GTK_IS_WINDOW(object) && !gtk_window_is_fullscreen(GTK_WINDOW(object))) {
        /* Wayland restores the old maximized state asynchronously on leaving
         * fullscreen, after the initial unmaximize request. */
        g_idle_add_once(finish_audio_window_restore, NULL);
    }
    update_fullscreen_icon();
    show_controls();
}

static void
on_window_focus_lost(gpointer data)
{
    (void)data;
    finish_seek();
    cancel_hold();
    if (popover_is_open(player.settings_popover))
        gtk_popover_popdown(GTK_POPOVER(player.settings_popover));
    if (popover_is_open(player.info.popover))
        gtk_popover_popdown(GTK_POPOVER(player.info.popover));
    if (popover_is_open(player.actions_popover))
        gtk_popover_popdown(GTK_POPOVER(player.actions_popover));
    if (popover_is_open(player.trim_volume_popover))
        gtk_popover_popdown(GTK_POPOVER(player.trim_volume_popover));
}

static gboolean
on_focus_refresh_idle(gpointer data)
{
    (void)data;
    player.focus_refresh_idle = 0;
    if (player.window == NULL || !gtk_widget_get_mapped(player.window))
        return G_SOURCE_REMOVE;
    if (player.video_widget != NULL)
        gtk_widget_queue_draw(player.video_widget);
    if (player.transition_picture != NULL && gtk_widget_get_visible(player.transition_picture))
        gtk_widget_queue_draw(player.transition_picture);
    if (player.audio_only && player.audio_picture != NULL &&
        gtk_widget_get_visible(player.audio_picture)) {
        GdkPaintable *paintable = gtk_picture_get_paintable(GTK_PICTURE(player.audio_picture));
        if (GDK_IS_TEXTURE(paintable)) {
            int width = gdk_texture_get_width(GDK_TEXTURE(paintable));
            int height = gdk_texture_get_height(GDK_TEXTURE(paintable));
            if (width > 0 && height > 0) {
                gsize stride = (gsize)width * 4;
                guint8 *pixels = g_malloc_n((gsize)height, stride);
                gdk_texture_download(GDK_TEXTURE(paintable), pixels, stride);
                GBytes *bytes = g_bytes_new_take(pixels, (gsize)height * stride);
                GdkTexture *fresh = gdk_memory_texture_new(width, height, GDK_MEMORY_DEFAULT, bytes, stride);
                gtk_picture_set_paintable(GTK_PICTURE(player.audio_picture), GDK_PAINTABLE(fresh));
                g_object_unref(fresh);
                g_bytes_unref(bytes);
            }
        }
        gtk_widget_queue_draw(player.audio_picture);
    }
    if (player.overlay != NULL)
        gtk_widget_queue_draw(player.overlay);
    gtk_widget_queue_draw(player.window);
    return G_SOURCE_REMOVE;
}

static void
video_schedule_focus_refresh(void)
{
    if (player.focus_refresh_idle != 0)
        return;
    player.focus_refresh_idle = g_idle_add(on_focus_refresh_idle, NULL);
}

static void
on_window_active_changed(GObject *object, GParamSpec *pspec, gpointer data)
{
    (void)pspec;
    (void)data;
    if (!gtk_window_is_active(GTK_WINDOW(object)))
        cancel_hold();
    video_schedule_focus_refresh();
}

static void
on_toplevel_state_changed(GObject *object, GParamSpec *pspec, gpointer data)
{
    (void)pspec;
    (void)data;
    GdkToplevel *toplevel = GDK_TOPLEVEL(object);
    gboolean suspended =
        (gdk_toplevel_get_state(toplevel) & GDK_TOPLEVEL_STATE_SUSPENDED) != 0;
    if (player.surface_suspended && !suspended)
        video_schedule_focus_refresh();
    player.surface_suspended = suspended;
}

static void
on_window_surface_changed(GObject *object, GParamSpec *pspec, gpointer data)
{
    (void)pspec;
    (void)data;
    if (player.toplevel != NULL) {
        if (player.toplevel_state_id != 0) {
            g_signal_handler_disconnect(player.toplevel, player.toplevel_state_id);
            player.toplevel_state_id = 0;
        }
        player.toplevel = NULL;
    }
    player.surface_suspended = FALSE;
    GdkSurface *surface = gtk_native_get_surface(GTK_NATIVE(object));
    if (GDK_IS_TOPLEVEL(surface)) {
        player.toplevel = GDK_TOPLEVEL(surface);
        player.surface_suspended =
            (gdk_toplevel_get_state(player.toplevel) & GDK_TOPLEVEL_STATE_SUSPENDED) != 0;
        player.toplevel_state_id = g_signal_connect(player.toplevel, "notify::state",
                                                    G_CALLBACK(on_toplevel_state_changed), NULL);
    }
}

static void
on_popover_closed(GtkPopover *popover, gpointer data)
{
    (void)popover;
    (void)data;
    show_controls();
}

static gboolean
on_info_button_event(GtkEventControllerLegacy *controller, GdkEvent *event, gpointer data)
{
    (void)controller;
    (void)data;
    GdkEventType type = gdk_event_get_event_type(event);
    if (type == GDK_BUTTON_PRESS || type == GDK_KEY_PRESS)
        player.info_control_click =
            (gdk_event_get_modifier_state(event) & GDK_CONTROL_MASK) != 0;
    return GDK_EVENT_PROPAGATE;
}

static void
on_info_button_clicked(GtkButton *button, gpointer data)
{
    (void)button;
    (void)data;
    gboolean actions = player.info_control_click;
    player.info_control_click = FALSE;
    GtkWidget *popover = actions ? player.actions_popover : player.info.popover;
    GtkWidget *other = actions ? player.info.popover : player.actions_popover;
    gtk_popover_popdown(GTK_POPOVER(player.settings_popover));
    gtk_popover_popdown(GTK_POPOVER(other));
    if (popover_is_open(popover))
        gtk_popover_popdown(GTK_POPOVER(popover));
    else
        gtk_popover_popup(GTK_POPOVER(popover));
    show_controls();
}

static void
set_widget_visible(GtkWidget *widget, gboolean visible)
{
    if (widget != NULL && gtk_widget_get_visible(widget) != visible)
        gtk_widget_set_visible(widget, visible);
}

static void
on_window_size_changed(GObject *object, GParamSpec *pspec, gpointer data)
{
    (void)object;
    (void)pspec;
    (void)data;
    int width = gtk_widget_get_width(player.window);
    int height = gtk_widget_get_height(player.window);
    if (width <= 0 || height <= 0)
        return;
    gboolean show_previous_next = width >= 500;
    gboolean show_info = width >= 400;
    gboolean show_fullscreen = width >= 300;
    gboolean show_times = width >= 560;
    gboolean show_menu = width >= 260;
    gboolean show_header = height >= 170;
    set_widget_visible(player.header.fullscreen_button, show_fullscreen);
    set_widget_visible(player.header.previous_button, show_previous_next);
    set_widget_visible(player.header.next_button, show_previous_next);
    set_widget_visible(player.header.info_button, show_info);
    set_widget_visible(player.position_label, show_times);
    set_widget_visible(player.duration_label, show_times);
    set_widget_visible(player.menu_button, show_menu);
    set_widget_visible(player.header.root, !player.status_visible && show_header);
    viewer_ui_header_fit_width(&player.header, width);
    int edge_margin = (width < 500 || height < 360) ? 8 : 14;
    if (width < 300 || height < 220)
        edge_margin = 5;
    int shadow_margin = width < 500 ? 12 : 22;
    gtk_widget_set_margin_bottom(player.bottom_bar, edge_margin);
    gtk_widget_set_margin_start(player.bottom_bar, shadow_margin);
    gtk_widget_set_margin_end(player.bottom_bar, shadow_margin);
    int available = MAX(120, width - shadow_margin * 2);
    int controls_width = MIN(500, available);
    gtk_widget_set_size_request(player.bottom_bar,
                                controls_width,
                                -1);
    if (player.trim_bar != NULL) {
        gtk_widget_set_margin_bottom(player.trim_bar, edge_margin);
        gtk_widget_set_margin_start(player.trim_bar, shadow_margin);
        gtk_widget_set_margin_end(player.trim_bar, shadow_margin);
        gtk_widget_set_size_request(player.trim_bar, MIN(MAX(controls_width, 680), available), -1);
        gtk_widget_set_visible(player.trim_duration_label, width >= 600);
    }
    if (player.video_sink != NULL) {
        hold_transition_frame();
        g_object_set(player.video_sink,
                     "window-width",
                     (guint)width,
                     "window-height",
                     (guint)height,
                     NULL);
    }
    limit_video_output(width, height);
    audio_layout();
    if (player.crop_active)
        crop_layout();
}

static void
on_layout_resized(GtkDrawingArea *area, int width, int height, gpointer data)
{
    (void)area;
    (void)data;
    if (width == player.layout_width && height == player.layout_height)
        return;
    player.layout_width = width;
    player.layout_height = height;
    on_window_size_changed(NULL, NULL, NULL);
}
