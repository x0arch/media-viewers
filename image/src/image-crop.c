enum { CROP_LEFT = 1, CROP_RIGHT = 2, CROP_TOP = 4, CROP_BOTTOM = 8, CROP_MOVE = 16 };

static void
crop_update(Viewer *viewer)
{
    char *text = g_strdup_printf("%d × %d", (int)lround(viewer->crop_width),
                                 (int)lround(viewer->crop_height));
    gtk_label_set_text(GTK_LABEL(viewer->crop_size_label), text);
    g_free(text);
    gtk_widget_queue_draw(GTK_WIDGET(viewer->canvas));
}

static void
crop_view_target(Viewer *viewer, gboolean selection, double *scale, double *px, double *py)
{
    ImageCanvas *canvas = viewer->canvas;
    int width = gtk_widget_get_width(GTK_WIDGET(canvas));
    int height = gtk_widget_get_height(GTK_WIDGET(canvas));
    double top = height < 300 ? 60 : 82;
    double bottom = height < 300 ? 34 : 60;
    double w = selection ? viewer->crop_width : canvas->source_width;
    double h = selection ? viewer->crop_height : canvas->source_height;
    *scale = MIN(MAX(1.0, width - 64.0) / MAX(1.0, w),
                 MAX(1.0, height - top - bottom) / MAX(1.0, h));
    if (!selection) *scale = MIN(1.0, *scale);
    *px = selection ? (canvas->source_width / 2.0 - viewer->crop_x - w / 2) * *scale : 0;
    *py = (top - bottom) / 2 +
        (selection ? (canvas->source_height / 2.0 - viewer->crop_y - h / 2) * *scale : 0);
}

static void
crop_stop_view(Viewer *viewer)
{
    if (viewer->crop_edge_tick) {
        gtk_widget_remove_tick_callback(GTK_WIDGET(viewer->canvas), viewer->crop_edge_tick);
        viewer->crop_edge_tick = 0;
    }
    if (viewer->crop_settle_timeout) {
        g_source_remove(viewer->crop_settle_timeout);
        viewer->crop_settle_timeout = 0;
    }
    if (viewer->crop_view_tick) {
        gtk_widget_remove_tick_callback(GTK_WIDGET(viewer->canvas), viewer->crop_view_tick);
        viewer->crop_view_tick = 0;
    }
}

static gboolean
crop_view_animate(GtkWidget *widget, GdkFrameClock *clock, gpointer data)
{
    Viewer *viewer = data;
    double t = clamp_double((gdk_frame_clock_get_frame_time(clock) - viewer->crop_view_started) / 220000.0, 0, 1);
    double eased = 1 - pow(1 - t, 3);
    viewer->canvas->scale = viewer->crop_view_from_scale +
        (viewer->crop_view_to_scale - viewer->crop_view_from_scale) * eased;
    viewer->canvas->pan_x = viewer->crop_view_from_x +
        (viewer->crop_view_to_x - viewer->crop_view_from_x) * eased;
    viewer->canvas->pan_y = viewer->crop_view_from_y +
        (viewer->crop_view_to_y - viewer->crop_view_from_y) * eased;
    viewer->zoom_target = viewer->canvas->scale;
    gtk_widget_queue_draw(widget);
    if (t < 1) return G_SOURCE_CONTINUE;
    viewer->crop_view_tick = 0;
    return G_SOURCE_REMOVE;
}

static gboolean
crop_fit_after_rest(gpointer data)
{
    Viewer *viewer = data;
    viewer->crop_settle_timeout = 0;
    if (!viewer->crop_active || viewer->crop_saving || viewer->crop_drag_handle || viewer->closing)
        return G_SOURCE_REMOVE;
    viewer->crop_focused = TRUE;
    viewer->crop_outside_hidden = TRUE;
    gtk_widget_queue_draw(GTK_WIDGET(viewer->canvas));
    viewer->crop_view_from_scale = viewer->canvas->scale;
    viewer->crop_view_from_x = viewer->canvas->pan_x;
    viewer->crop_view_from_y = viewer->canvas->pan_y;
    crop_view_target(viewer, TRUE, &viewer->crop_view_to_scale,
                     &viewer->crop_view_to_x, &viewer->crop_view_to_y);
    viewer->crop_view_started = g_get_monotonic_time();
    viewer->crop_view_tick = gtk_widget_add_tick_callback(GTK_WIDGET(viewer->canvas),
                                                         crop_view_animate, viewer, NULL);
    return G_SOURCE_REMOVE;
}

static void
crop_schedule_fit(Viewer *viewer)
{
    crop_stop_view(viewer);
    if (viewer->crop_active && !viewer->crop_saving && !viewer->closing) {
        viewer->crop_outside_hidden = FALSE;
        gtk_widget_queue_draw(GTK_WIDGET(viewer->canvas));
        viewer->crop_settle_timeout = g_timeout_add(750, crop_fit_after_rest, viewer);
    }
}

static void
crop_layout(Viewer *viewer)
{
    ImageCanvas *canvas = viewer->canvas;
    crop_stop_view(viewer);
    crop_view_target(viewer, viewer->crop_focused, &canvas->scale, &canvas->pan_x, &canvas->pan_y);
    viewer->zoom_target = canvas->scale;
    int width = gtk_widget_get_width(GTK_WIDGET(canvas));
    for (guint i = 0; i < G_N_ELEMENTS(viewer->crop_presets); i++) {
        GtkWidget *row = gtk_button_get_child(GTK_BUTTON(viewer->crop_presets[i]));
        gtk_widget_set_visible(gtk_widget_get_last_child(row), width >= 680);
    }
    gtk_widget_queue_draw(GTK_WIDGET(canvas));
}

static void
crop_screen_rect(Viewer *viewer, double *x, double *y, double *w, double *h)
{
    ImageCanvas *canvas = viewer->canvas;
    *x = gtk_widget_get_width(GTK_WIDGET(canvas)) / 2.0 + canvas->pan_x +
         (viewer->crop_x - canvas->source_width / 2.0) * canvas->scale;
    *y = gtk_widget_get_height(GTK_WIDGET(canvas)) / 2.0 + canvas->pan_y +
         (viewer->crop_y - canvas->source_height / 2.0) * canvas->scale;
    *w = viewer->crop_width * canvas->scale;
    *h = viewer->crop_height * canvas->scale;
}

static void
crop_append_image(Viewer *viewer, GtkSnapshot *snapshot, GtkSnapshot *layer)
{
    GskRenderNode *image = gtk_snapshot_free_to_node(layer);
    if (!image) return;
    double x, y, w, h;
    crop_screen_rect(viewer, &x, &y, &w, &h);
    graphene_rect_t selection = GRAPHENE_RECT_INIT(x, y, w, h);
    if (!viewer->crop_outside_hidden) {
        double width = gtk_widget_get_width(GTK_WIDGET(viewer->canvas));
        double height = gtk_widget_get_height(GTK_WIDGET(viewer->canvas));
        double left = clamp_double(x, 0, width), right = clamp_double(x + w, 0, width);
        double top = clamp_double(y, 0, height), bottom = clamp_double(y + h, 0, height);
        graphene_rect_t outside[] = {
            GRAPHENE_RECT_INIT(0, 0, width, top),
            GRAPHENE_RECT_INIT(0, bottom, width, height - bottom),
            GRAPHENE_RECT_INIT(0, top, left, bottom - top),
            GRAPHENE_RECT_INIT(right, top, width - right, bottom - top),
        };
        /* Fade only image pixels. The window's own background is untouched. */
        for (guint i = 0; i < G_N_ELEMENTS(outside); i++) {
            if (outside[i].size.width <= 0 || outside[i].size.height <= 0) continue;
            gtk_snapshot_push_clip(snapshot, &outside[i]);
            gtk_snapshot_push_opacity(snapshot, .60);
            gtk_snapshot_append_node(snapshot, image);
            gtk_snapshot_pop(snapshot);
            gtk_snapshot_pop(snapshot);
        }
    }
    gtk_snapshot_push_clip(snapshot, &selection);
    gtk_snapshot_append_node(snapshot, image);
    gtk_snapshot_pop(snapshot);
    gsk_render_node_unref(image);
}

static void
crop_snapshot(Viewer *viewer, GtkSnapshot *snapshot)
{
    int width = gtk_widget_get_width(GTK_WIDGET(viewer->canvas));
    int height = gtk_widget_get_height(GTK_WIDGET(viewer->canvas));
    graphene_rect_t bounds = GRAPHENE_RECT_INIT(0, 0, width, height);
    cairo_t *cr = gtk_snapshot_append_cairo(snapshot, &bounds);
    double x, y, w, h;
    crop_screen_rect(viewer, &x, &y, &w, &h);
    /* Only frame guides belong here; image fading/clipping is handled above. */

    cairo_set_line_width(cr, 1);
    cairo_set_source_rgba(cr, 1, 1, 1, .30);
    for (int i = 1; i < 3; i++) {
        cairo_move_to(cr, x + w * i / 3, y);
        cairo_line_to(cr, x + w * i / 3, y + h);
        cairo_move_to(cr, x, y + h * i / 3);
        cairo_line_to(cr, x + w, y + h * i / 3);
    }
    cairo_stroke(cr);
    cairo_set_source_rgba(cr, 1, 1, 1, .90);
    cairo_rectangle(cr, x, y, w, h);
    cairo_stroke(cr);

    double length = MIN(18.0, MIN(w, h) / 4);
    cairo_set_line_width(cr, 3);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_set_source_rgb(cr, 1, 1, 1);
    for (int i = 0; i < 4; i++) {
        double cx = x + (i & 1 ? w : 0);
        double cy = y + (i & 2 ? h : 0);
        double sx = i & 1 ? -1 : 1, sy = i & 2 ? -1 : 1;
        cairo_move_to(cr, cx + sx * length, cy);
        cairo_line_to(cr, cx, cy);
        cairo_line_to(cr, cx, cy + sy * length);
    }
    if (w > 80 && h > 80) {
        cairo_move_to(cr, x + w / 2 - 9, y);
        cairo_line_to(cr, x + w / 2 + 9, y);
        cairo_move_to(cr, x + w / 2 - 9, y + h);
        cairo_line_to(cr, x + w / 2 + 9, y + h);
        cairo_move_to(cr, x, y + h / 2 - 9);
        cairo_line_to(cr, x, y + h / 2 + 9);
        cairo_move_to(cr, x + w, y + h / 2 - 9);
        cairo_line_to(cr, x + w, y + h / 2 + 9);
    }
    cairo_stroke(cr);
    cairo_destroy(cr);
}

static int
crop_hit(Viewer *viewer, double px, double py)
{
    double x, y, w, h;
    crop_screen_rect(viewer, &x, &y, &w, &h);
    double hit = MIN(12.0, MIN(w, h) / 4);
    if (px < x - hit || px > x + w + hit || py < y - hit || py > y + h + hit)
        return 0;
    int handle = 0;
    if (fabs(px - x) <= hit) handle |= CROP_LEFT;
    else if (fabs(px - x - w) <= hit) handle |= CROP_RIGHT;
    if (fabs(py - y) <= hit) handle |= CROP_TOP;
    else if (fabs(py - y - h) <= hit) handle |= CROP_BOTTOM;
    return handle != 0 ? handle : CROP_MOVE;
}

static void
crop_pointer(Viewer *viewer, double x, double y)
{
    int handle = viewer->crop_drag_handle != 0 ? viewer->crop_drag_handle : crop_hit(viewer, x, y);
    const char *cursor = "default";
    if (handle == CROP_MOVE) cursor = viewer->crop_drag_handle ? "grabbing" : "grab";
    else if (handle == CROP_LEFT || handle == CROP_RIGHT) cursor = "ew-resize";
    else if (handle == CROP_TOP || handle == CROP_BOTTOM) cursor = "ns-resize";
    else if (handle == (CROP_LEFT | CROP_TOP) || handle == (CROP_RIGHT | CROP_BOTTOM))
        cursor = "nwse-resize";
    else if (handle != 0) cursor = "nesw-resize";
    gtk_widget_set_cursor_from_name(GTK_WIDGET(viewer->canvas), cursor);
}

static void
crop_drag_update(Viewer *viewer, double dx, double dy);

static gboolean
crop_expand_at_edge(GtkWidget *widget, GdkFrameClock *clock, gpointer data)
{
    Viewer *viewer = data;
    int handle = viewer->crop_drag_handle;
    gint64 now = gdk_frame_clock_get_frame_time(clock);
    double dt = clamp_double((now - viewer->crop_edge_time) / 1000000.0, 0, .05);
    viewer->crop_edge_time = now;
    if (!viewer->crop_active || !handle || viewer->crop_saving) {
        viewer->crop_edge_tick = 0;
        return G_SOURCE_REMOVE;
    }
    if (!viewer->crop_focused || handle == CROP_MOVE) return G_SOURCE_CONTINUE;
    int height = gtk_widget_get_height(widget);
    double top = height < 300 ? 60 : 82, bottom = height < 300 ? 34 : 60;
    double x = viewer->crop_drag_start_x + viewer->crop_pointer_dx;
    double y = viewer->crop_drag_start_y + viewer->crop_pointer_dy;
    double dx = 0, dy = 0;
    if ((handle & CROP_LEFT) && x < 24 && viewer->crop_x > .01) dx = -1;
    if ((handle & CROP_RIGHT) && x > gtk_widget_get_width(widget) - 24 &&
        viewer->crop_x + viewer->crop_width < viewer->canvas->source_width - .01) dx = 1;
    if ((handle & CROP_TOP) && y < top - 8 && viewer->crop_y > .01) dy = -1;
    if ((handle & CROP_BOTTOM) && y > height - bottom + 8 &&
        viewer->crop_y + viewer->crop_height < viewer->canvas->source_height - .01) dy = 1;
    if (dx || dy) {
        /* Keep revealing pixels when the pointer reaches the screen edge.
         * A tiny fitted crop can thus expand fully without a 10,000 px drag. */
        viewer->crop_edge_dx += dx * MAX(viewer->crop_width, viewer->canvas->source_width * .05) *
            viewer->canvas->scale * dt;
        viewer->crop_edge_dy += dy * MAX(viewer->crop_height, viewer->canvas->source_height * .05) *
            viewer->canvas->scale * dt;
        crop_drag_update(viewer, viewer->crop_pointer_dx, viewer->crop_pointer_dy);
    }
    return G_SOURCE_CONTINUE;
}

static void
crop_drag_begin(Viewer *viewer, double x, double y)
{
    crop_stop_view(viewer);
    viewer->crop_drag_handle = crop_hit(viewer, x, y);
    if (viewer->crop_drag_handle) {
        viewer->crop_outside_hidden = FALSE;
        gtk_widget_queue_draw(GTK_WIDGET(viewer->canvas));
    }
    viewer->crop_drag_x = viewer->crop_x;
    viewer->crop_drag_y = viewer->crop_y;
    viewer->crop_drag_width = viewer->crop_width;
    viewer->crop_drag_height = viewer->crop_height;
    viewer->crop_drag_dx = viewer->crop_drag_dy = 0;
    viewer->crop_pointer_dx = viewer->crop_pointer_dy = 0;
    viewer->crop_edge_dx = viewer->crop_edge_dy = 0;
    viewer->crop_drag_start_x = x;
    viewer->crop_drag_start_y = y;
    viewer->crop_edge_time = g_get_monotonic_time();
    if (viewer->crop_drag_handle && viewer->crop_drag_handle != CROP_MOVE)
        viewer->crop_edge_tick = gtk_widget_add_tick_callback(GTK_WIDGET(viewer->canvas),
                                                             crop_expand_at_edge, viewer, NULL);
    crop_pointer(viewer, x, y);
}

static double
crop_minimum_side(Viewer *viewer)
{
    double side = MIN(viewer->canvas->source_width, viewer->canvas->source_height);
    /* Keep handles usable on photographs without prohibiting small icons. */
    return MIN(side, MAX(16.0, ceil(side * .03)));
}

static void
crop_drag_update(Viewer *viewer, double dx, double dy)
{
    int handle = viewer->crop_drag_handle;
    if (handle == 0 || viewer->crop_saving)
        return;
    viewer->crop_pointer_dx = dx;
    viewer->crop_pointer_dy = dy;
    dx += viewer->crop_edge_dx;
    dy += viewer->crop_edge_dy;
    double total_dx = dx, total_dy = dy;
    dx = (dx - viewer->crop_drag_dx) / viewer->canvas->scale;
    dy = (dy - viewer->crop_drag_dy) / viewer->canvas->scale;
    viewer->crop_drag_dx = total_dx;
    viewer->crop_drag_dy = total_dy;
    double iw = viewer->canvas->source_width, ih = viewer->canvas->source_height;
    double x = viewer->crop_x, y = viewer->crop_y;
    double w = viewer->crop_width, h = viewer->crop_height;
    double minimum = crop_minimum_side(viewer);
    if (handle == CROP_MOVE) {
        viewer->crop_x = clamp_double(x + dx, 0, iw - w);
        viewer->crop_y = clamp_double(y + dy, 0, ih - h);
    } else if (viewer->crop_ratio > 0) {
        double ratio = viewer->crop_ratio;
        gboolean horizontal = (handle & (CROP_LEFT | CROP_RIGHT)) != 0;
        gboolean vertical = (handle & (CROP_TOP | CROP_BOTTOM)) != 0;
        double ax = horizontal ? (handle & CROP_LEFT ? x + w : x) : x + w / 2;
        double ay = vertical ? (handle & CROP_TOP ? y + h : y) : y + h / 2;
        double nw = horizontal ? w + (handle & CROP_LEFT ? -dx : dx) :
                                 (h + (handle & CROP_TOP ? -dy : dy)) * ratio;
        if (horizontal && vertical) {
            double from_y = (h + (handle & CROP_TOP ? -dy : dy)) * ratio;
            if (fabs(from_y - w) > fabs(nw - w)) nw = from_y;
        }
        double maxw = horizontal ? (handle & CROP_LEFT ? ax : iw - ax) :
                                   2 * MIN(ax, iw - ax);
        double maxh = vertical ? (handle & CROP_TOP ? ay : ih - ay) :
                                 2 * MIN(ay, ih - ay);
        double upper = MAX(1.0, MIN(maxw, maxh * ratio));
        nw = clamp_double(nw, MIN(upper, MAX(minimum, minimum * ratio)), upper);
        double nh = nw / ratio;
        viewer->crop_x = horizontal ? (handle & CROP_LEFT ? ax - nw : ax) : ax - nw / 2;
        viewer->crop_y = vertical ? (handle & CROP_TOP ? ay - nh : ay) : ay - nh / 2;
        viewer->crop_width = nw;
        viewer->crop_height = nh;
    } else {
        double right = x + w, bottom = y + h;
        if (handle & CROP_LEFT) x = clamp_double(x + dx, 0, MAX(0, right - minimum));
        if (handle & CROP_RIGHT) right = clamp_double(right + dx, MIN(iw, x + minimum), iw);
        if (handle & CROP_TOP) y = clamp_double(y + dy, 0, MAX(0, bottom - minimum));
        if (handle & CROP_BOTTOM) bottom = clamp_double(bottom + dy, MIN(ih, y + minimum), ih);
        viewer->crop_x = x;
        viewer->crop_y = y;
        viewer->crop_width = right - x;
        viewer->crop_height = bottom - y;
    }
    /* An enlarged selection remains editable. When a handle grows past the
     * available area, back the view out; never replace the original pixels. */
    if (viewer->crop_focused) {
        double scale, px, py;
        crop_view_target(viewer, TRUE, &scale, &px, &py);
        if (scale < viewer->canvas->scale) {
            viewer->canvas->scale = scale;
            viewer->canvas->pan_x = px;
            viewer->canvas->pan_y = py;
            viewer->zoom_target = scale;
        }
    }
    crop_update(viewer);
}

static void
crop_set_preset(Viewer *viewer, int preset)
{
    crop_stop_view(viewer);
    double iw = viewer->canvas->source_width, ih = viewer->canvas->source_height;
    const double ratios[] = {iw / ih, 16.0 / 9, 1, 4.0 / 3};
    viewer->crop_ratio = preset == 0 ? 0 : ratios[preset];
    double ratio = ratios[preset];
    double w = MIN(iw, ih * ratio), h = w / ratio;
    viewer->crop_x = (iw - w) / 2;
    viewer->crop_y = (ih - h) / 2;
    viewer->crop_width = w;
    viewer->crop_height = h;
    for (int i = 0; i < 4; i++) {
        if (i == preset) gtk_widget_add_css_class(viewer->crop_presets[i], "selected");
        else gtk_widget_remove_css_class(viewer->crop_presets[i], "selected");
        gtk_accessible_update_state(GTK_ACCESSIBLE(viewer->crop_presets[i]),
                                     GTK_ACCESSIBLE_STATE_PRESSED, i == preset, -1);
    }
    crop_update(viewer);
    if (viewer->crop_focused) crop_layout(viewer);
}

static void
crop_preset_clicked(GtkButton *button, gpointer data)
{
    Viewer *viewer = data;
    int preset = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "crop-preset"));
    crop_set_preset(viewer, preset);
    crop_history_record(viewer);
    crop_schedule_fit(viewer);
    gtk_widget_grab_focus(GTK_WIDGET(viewer->canvas));
}

static void
crop_finish(Viewer *viewer, gboolean restore)
{
    crop_stop_view(viewer);
    viewer->crop_focused = FALSE;
    viewer->crop_outside_hidden = FALSE;
    if (restore) {
        image_canvas_set_texture(viewer->canvas, viewer->crop_original_texture,
                                  viewer->crop_original_width, viewer->crop_original_height);
        viewer->canvas->rotation = viewer->crop_original_rotation;
        viewer->canvas->flip_horizontal = viewer->crop_original_flip;
        viewer->canvas->scale = viewer->crop_original_scale;
        viewer->canvas->pan_x = viewer->crop_original_pan_x;
        viewer->canvas->pan_y = viewer->crop_original_pan_y;
        viewer->fit_mode = viewer->crop_original_fit;
        viewer->zoom_target = viewer->canvas->scale;
    }
    gtk_popover_popdown(GTK_POPOVER(viewer->crop_transform_popover));
    viewer->crop_active = FALSE;
    viewer->crop_drag_handle = 0;
    gtk_widget_set_visible(viewer->crop_toolbar, FALSE);
    gtk_widget_set_visible(viewer->crop_size_label, FALSE);
    g_clear_object(&viewer->crop_source);
    g_clear_object(&viewer->crop_original_texture);
    g_clear_pointer(&viewer->crop_operations, g_ptr_array_unref);
    g_clear_pointer(&viewer->crop_etag, g_free);
    g_clear_pointer(&viewer->crop_history, g_array_unref);
    gtk_widget_set_cursor(GTK_WIDGET(viewer->canvas), NULL);
    gtk_widget_grab_focus(GTK_WIDGET(viewer->canvas));
    viewer_show_controls(viewer);
    gtk_widget_queue_draw(GTK_WIDGET(viewer->canvas));
    if (restore && viewer->animation_iter != NULL)
        viewer_schedule_frame(viewer);
}

static void
crop_cancel(Viewer *viewer)
{
    if (viewer->crop_active && !viewer->crop_saving)
        crop_finish(viewer, TRUE);
}
