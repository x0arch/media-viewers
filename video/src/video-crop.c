/* Interactive video crop overlay, auto-centering view, and zero-copy GdkPaintable crop. */
enum {
    CROP_LEFT = 1,
    CROP_RIGHT = 2,
    CROP_TOP = 4,
    CROP_BOTTOM = 8,
    CROP_MOVE = 16
};

typedef struct {
    GObject parent;
    GdkPaintable *source;
    gulong contents, size;
} VideoCropPaintable;
typedef GObjectClass VideoCropPaintableClass;
static void video_crop_paintable_iface(GdkPaintableInterface *iface);
G_DEFINE_TYPE_WITH_CODE(VideoCropPaintable, video_crop_paintable, G_TYPE_OBJECT,
    G_IMPLEMENT_INTERFACE(GDK_TYPE_PAINTABLE, video_crop_paintable_iface))

static void
crop_video_dimensions(int *vw, int *vh)
{
    int w = player.video_width;
    int h = player.video_height;
    if ((w <= 0 || h <= 0) && player.crop_paintable != NULL) {
        VideoCropPaintable *cp = (VideoCropPaintable *)player.crop_paintable;
        if (cp->source != NULL) {
            w = gdk_paintable_get_intrinsic_width(cp->source);
            h = gdk_paintable_get_intrinsic_height(cp->source);
        }
    } else if ((w <= 0 || h <= 0) && player.video_widget != NULL) {
        GdkPaintable *paintable = gtk_picture_get_paintable(GTK_PICTURE(player.video_widget));
        if (paintable != NULL && paintable != player.crop_paintable) {
            w = gdk_paintable_get_intrinsic_width(paintable);
            h = gdk_paintable_get_intrinsic_height(paintable);
        }
    }
    *vw = MAX(0, w);
    *vh = MAX(0, h);
}

static void
crop_widget_size(int *ow, int *oh)
{
    int w = player.crop_overlay ? gtk_widget_get_width(player.crop_overlay) : 0;
    int h = player.crop_overlay ? gtk_widget_get_height(player.crop_overlay) : 0;
    if ((w <= 0 || h <= 0) && player.video_widget != NULL) {
        w = gtk_widget_get_width(player.video_widget);
        h = gtk_widget_get_height(player.video_widget);
    }
    if ((w <= 0 || h <= 0) && player.window != NULL) {
        w = gtk_widget_get_width(player.window);
        h = gtk_widget_get_height(player.window);
    }
    *ow = MAX(1, w);
    *oh = MAX(1, h);
}

static void
crop_screen_rect_for(int ow, int oh, double *x, double *y, double *w, double *h)
{
    int vw = 0, vh = 0;
    crop_video_dimensions(&vw, &vh);
    if (vw <= 0 || vh <= 0 || player.crop_view_scale <= 0) {
        *x = *y = *w = *h = 0;
        return;
    }
    double scale = player.crop_view_scale;
    *x = ow / 2.0 + player.crop_view_pan_x + (player.crop_x - vw / 2.0) * scale;
    *y = oh / 2.0 + player.crop_view_pan_y + (player.crop_y - vh / 2.0) * scale;
    *w = player.crop_w * scale;
    *h = player.crop_h * scale;
}

static void
crop_screen_rect(double *x, double *y, double *w, double *h)
{
    int ow = 0, oh = 0;
    crop_widget_size(&ow, &oh);
    crop_screen_rect_for(ow, oh, x, y, w, h);
}

static void
crop_forward_contents(GdkPaintable *source, gpointer data)
{
    (void)source;
    gdk_paintable_invalidate_contents(GDK_PAINTABLE(data));
}

static void
crop_forward_size(GdkPaintable *source, gpointer data)
{
    (void)source;
    gdk_paintable_invalidate_size(GDK_PAINTABLE(data));
}

static void
video_crop_paintable_dispose(GObject *object)
{
    VideoCropPaintable *self = (VideoCropPaintable *)object;
    if (self->source) {
        g_signal_handler_disconnect(self->source, self->contents);
        g_signal_handler_disconnect(self->source, self->size);
    }
    g_clear_object(&self->source);
    G_OBJECT_CLASS(video_crop_paintable_parent_class)->dispose(object);
}

static void
video_crop_paintable_class_init(VideoCropPaintableClass *klass)
{
    klass->dispose = video_crop_paintable_dispose;
}

static void
video_crop_paintable_init(VideoCropPaintable *self)
{
    (void)self;
}

static int
crop_paintable_width(GdkPaintable *paintable)
{
    VideoCropPaintable *self = (VideoCropPaintable *)paintable;
    if (player.crop_active) return 0;
    if (player.crop_applied && player.applied_crop_w > 0) return player.applied_crop_w;
    return self->source ? gdk_paintable_get_intrinsic_width(self->source) : 0;
}

static int
crop_paintable_height(GdkPaintable *paintable)
{
    VideoCropPaintable *self = (VideoCropPaintable *)paintable;
    if (player.crop_active) return 0;
    if (player.crop_applied && player.applied_crop_h > 0) return player.applied_crop_h;
    return self->source ? gdk_paintable_get_intrinsic_height(self->source) : 0;
}

static double
crop_paintable_aspect(GdkPaintable *paintable)
{
    VideoCropPaintable *self = (VideoCropPaintable *)paintable;
    if (player.crop_active) return 0;
    if (player.crop_applied && player.applied_crop_w > 0 && player.applied_crop_h > 0)
        return (double)player.applied_crop_w / player.applied_crop_h;
    return self->source ? gdk_paintable_get_intrinsic_aspect_ratio(self->source) : 0;
}

static void
crop_paintable_snapshot(GdkPaintable *paintable, GdkSnapshot *snapshot, double width, double height)
{
    VideoCropPaintable *self = (VideoCropPaintable *)paintable;
    if (self->source == NULL || width <= 0 || height <= 0) return;
    GtkSnapshot *out = GTK_SNAPSHOT(snapshot);
    int vw = 0, vh = 0;
    crop_video_dimensions(&vw, &vh);
    if (vw <= 0 || vh <= 0) {
        gdk_paintable_snapshot(self->source, snapshot, width, height);
        return;
    }

    if (player.crop_active) {
        double scale = player.crop_view_scale > 0 ? player.crop_view_scale : MIN(width / vw, height / vh);
        double vx = width / 2.0 + player.crop_view_pan_x - vw * scale / 2.0;
        double vy = height / 2.0 + player.crop_view_pan_y - vh * scale / 2.0;
        double vsw = vw * scale;
        double vsh = vh * scale;

        GtkSnapshot *layer = gtk_snapshot_new();
        gtk_snapshot_save(layer);
        gtk_snapshot_translate(layer, &GRAPHENE_POINT_INIT((float)vx, (float)vy));
        gdk_paintable_snapshot(self->source, GDK_SNAPSHOT(layer), vsw, vsh);
        gtk_snapshot_restore(layer);
        GskRenderNode *node = gtk_snapshot_free_to_node(layer);
        if (!node) return;

        double sx, sy, sw, sh;
        crop_screen_rect_for((int)lround(width), (int)lround(height), &sx, &sy, &sw, &sh);
        if (!player.crop_outside_hidden) {
            double left = CLAMP(sx, 0, width), right = CLAMP(sx + sw, 0, width);
            double top = CLAMP(sy, 0, height), bottom = CLAMP(sy + sh, 0, height);
            graphene_rect_t outside[] = {
                GRAPHENE_RECT_INIT(0, 0, (float)width, (float)top),
                GRAPHENE_RECT_INIT(0, (float)bottom, (float)width, (float)(height - bottom)),
                GRAPHENE_RECT_INIT(0, (float)top, (float)left, (float)(bottom - top)),
                GRAPHENE_RECT_INIT((float)right, (float)top, (float)(width - right), (float)(bottom - top)),
            };
            for (guint i = 0; i < G_N_ELEMENTS(outside); i++) {
                if (outside[i].size.width <= 0 || outside[i].size.height <= 0) continue;
                gtk_snapshot_push_clip(out, &outside[i]);
                gtk_snapshot_push_opacity(out, 0.60);
                gtk_snapshot_append_node(out, node);
                gtk_snapshot_pop(out);
                gtk_snapshot_pop(out);
            }
        }
        graphene_rect_t selection = GRAPHENE_RECT_INIT((float)sx, (float)sy, (float)sw, (float)sh);
        gtk_snapshot_push_clip(out, &selection);
        gtk_snapshot_append_node(out, node);
        gtk_snapshot_pop(out);
        gsk_render_node_unref(node);
        return;
    }

    if (player.crop_applied && player.applied_crop_w > 0 && player.applied_crop_h > 0) {
        double sx = width / player.applied_crop_w;
        double sy = height / player.applied_crop_h;
        graphene_rect_t bounds = GRAPHENE_RECT_INIT(0, 0, (float)width, (float)height);
        gtk_snapshot_push_clip(out, &bounds);
        gtk_snapshot_translate(out, &GRAPHENE_POINT_INIT(
            -(float)(player.applied_crop_x * sx), -(float)(player.applied_crop_y * sy)));
        gdk_paintable_snapshot(self->source, snapshot, vw * sx, vh * sy);
        gtk_snapshot_pop(out);
        return;
    }

    gdk_paintable_snapshot(self->source, snapshot, width, height);
}

static void
video_crop_paintable_iface(GdkPaintableInterface *iface)
{
    iface->snapshot = crop_paintable_snapshot;
    iface->get_intrinsic_width = crop_paintable_width;
    iface->get_intrinsic_height = crop_paintable_height;
    iface->get_intrinsic_aspect_ratio = crop_paintable_aspect;
}

static void
crop_install_paintable(void)
{
    if (player.crop_paintable != NULL || player.video_widget == NULL) return;
    GdkPaintable *current = gtk_picture_get_paintable(GTK_PICTURE(player.video_widget));
    if (current == NULL) return;
    VideoCropPaintable *self = g_object_new(video_crop_paintable_get_type(), NULL);
    self->source = g_object_ref(current);
    self->contents = g_signal_connect(current, "invalidate-contents", G_CALLBACK(crop_forward_contents), self);
    self->size = g_signal_connect(current, "invalidate-size", G_CALLBACK(crop_forward_size), self);
    player.crop_paintable = GDK_PAINTABLE(self);
    gtk_picture_set_paintable(GTK_PICTURE(player.video_widget), player.crop_paintable);
}

static void
crop_uninstall_paintable(void)
{
    if (player.crop_paintable == NULL) return;
    VideoCropPaintable *self = (VideoCropPaintable *)player.crop_paintable;
    if (player.video_widget != NULL &&
        gtk_picture_get_paintable(GTK_PICTURE(player.video_widget)) == player.crop_paintable) {
        gtk_picture_set_paintable(GTK_PICTURE(player.video_widget), self->source);
        gtk_picture_set_content_fit(GTK_PICTURE(player.video_widget), GTK_CONTENT_FIT_CONTAIN);
    }
    g_clear_object(&player.crop_paintable);
}

static void
crop_clear_applied(void)
{
    player.crop_applied = FALSE;
    player.applied_crop_x = player.applied_crop_y = 0;
    player.applied_crop_w = player.applied_crop_h = 0;
    if (!player.crop_active)
        crop_uninstall_paintable();
}

static void
crop_redraw(void)
{
    if (player.crop_paintable) gdk_paintable_invalidate_contents(player.crop_paintable);
    if (player.crop_overlay) gtk_widget_queue_draw(player.crop_overlay);
}

static void
crop_view_target(gboolean selection, double *scale, double *px, double *py)
{
    int ow = 0, oh = 0;
    crop_widget_size(&ow, &oh);
    int vw = 0, vh = 0;
    crop_video_dimensions(&vw, &vh);
    if (vw <= 0 || vh <= 0) {
        *scale = 1.0;
        *px = *py = 0;
        return;
    }
    double top = oh < 300 ? 60 : 82;
    double bottom = oh < 300 ? 34 : 60;
    double w = selection ? player.crop_w : vw;
    double h = selection ? player.crop_h : vh;
    *scale = MIN(MAX(1.0, ow - 64.0) / MAX(1.0, w),
                 MAX(1.0, oh - top - bottom) / MAX(1.0, h));
    if (!selection)
        *scale = MIN(1.0, *scale);
    *px = selection ? (vw / 2.0 - player.crop_x - w / 2.0) * *scale : 0;
    *py = (top - bottom) / 2.0 +
          (selection ? (vh / 2.0 - player.crop_y - h / 2.0) * *scale : 0);
}

static void
crop_stop_view(void)
{
    if (player.crop_settle_timeout) {
        g_source_remove(player.crop_settle_timeout);
        player.crop_settle_timeout = 0;
    }
    if (player.crop_view_tick && player.crop_overlay) {
        gtk_widget_remove_tick_callback(player.crop_overlay, player.crop_view_tick);
        player.crop_view_tick = 0;
    }
}

static gboolean
crop_view_animate(GtkWidget *widget, GdkFrameClock *clock, gpointer data)
{
    (void)widget;
    (void)data;
    double t = CLAMP((gdk_frame_clock_get_frame_time(clock) - player.crop_view_started) / 220000.0, 0.0, 1.0);
    double eased = 1.0 - pow(1.0 - t, 3.0);
    player.crop_view_scale = player.crop_view_from_scale +
        (player.crop_view_to_scale - player.crop_view_from_scale) * eased;
    player.crop_view_pan_x = player.crop_view_from_x +
        (player.crop_view_to_x - player.crop_view_from_x) * eased;
    player.crop_view_pan_y = player.crop_view_from_y +
        (player.crop_view_to_y - player.crop_view_from_y) * eased;
    crop_redraw();
    if (t < 1.0) return G_SOURCE_CONTINUE;
    player.crop_view_tick = 0;
    return G_SOURCE_REMOVE;
}

static gboolean
crop_fit_after_rest(gpointer data)
{
    (void)data;
    player.crop_settle_timeout = 0;
    if (!player.crop_active || player.crop_saving || player.crop_drag_handle != 0)
        return G_SOURCE_REMOVE;
    player.crop_focused = TRUE;
    player.crop_outside_hidden = TRUE;
    crop_redraw();
    player.crop_view_from_scale = player.crop_view_scale;
    player.crop_view_from_x = player.crop_view_pan_x;
    player.crop_view_from_y = player.crop_view_pan_y;
    crop_view_target(TRUE, &player.crop_view_to_scale,
                     &player.crop_view_to_x, &player.crop_view_to_y);
    player.crop_view_started = g_get_monotonic_time();
    if (player.crop_overlay != NULL)
        player.crop_view_tick = gtk_widget_add_tick_callback(player.crop_overlay,
                                                             crop_view_animate, NULL, NULL);
    return G_SOURCE_REMOVE;
}

static void
crop_schedule_fit(void)
{
    crop_stop_view();
    if (player.crop_active && !player.crop_saving) {
        player.crop_outside_hidden = FALSE;
        crop_redraw();
        player.crop_settle_timeout = g_timeout_add(750, crop_fit_after_rest, NULL);
    }
}

static void
crop_layout(void)
{
    crop_stop_view();
    crop_view_target(player.crop_focused,
                     &player.crop_view_scale, &player.crop_view_pan_x, &player.crop_view_pan_y);
    int ow = 0, oh = 0;
    crop_widget_size(&ow, &oh);
    for (guint i = 0; i < G_N_ELEMENTS(player.crop_presets); i++) {
        if (player.crop_presets[i] == NULL) continue;
        GtkWidget *row = gtk_button_get_child(GTK_BUTTON(player.crop_presets[i]));
        gtk_widget_set_visible(gtk_widget_get_last_child(row), ow >= 680);
    }
    crop_redraw();
}

static void
crop_rounded_rect(int *cx, int *cy, int *cw, int *ch)
{
    int vw = 0, vh = 0;
    crop_video_dimensions(&vw, &vh);
    int x = (int)llround(player.crop_x);
    int y = (int)llround(player.crop_y);
    int w = (int)llround(player.crop_w);
    int h = (int)llround(player.crop_h);
    x &= ~1;
    y &= ~1;
    w &= ~1;
    h &= ~1;
    if (vw >= 16 && vh >= 16) {
        int max_w = vw & ~1;
        int max_h = vh & ~1;
        x = CLAMP(x, 0, MAX(0, max_w - 16));
        y = CLAMP(y, 0, MAX(0, max_h - 16));
        w = CLAMP(w, 16, max_w - x);
        h = CLAMP(h, 16, max_h - y);
        w &= ~1;
        h &= ~1;
    }
    *cx = x;
    *cy = y;
    *cw = w;
    *ch = h;
}

static void
crop_update_size_label(void)
{
    if (player.crop_size_label == NULL) return;
    int cx, cy, cw, ch;
    crop_rounded_rect(&cx, &cy, &cw, &ch);
    char text[32];
    g_snprintf(text, sizeof(text), "%d × %d", cw, ch);
    const char *cur = gtk_label_get_text(GTK_LABEL(player.crop_size_label));
    if (cur == NULL || strcmp(cur, text) != 0)
        gtk_label_set_text(GTK_LABEL(player.crop_size_label), text);
}

static void
crop_draw(GtkDrawingArea *area, cairo_t *cr, int width, int height, gpointer data)
{
    (void)area;
    (void)width;
    (void)height;
    (void)data;
    if (!player.crop_active) return;
    double x, y, w, h;
    crop_screen_rect(&x, &y, &w, &h);
    if (w <= 0 || h <= 0) return;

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
}

static int
crop_hit(double px, double py)
{
    double x, y, w, h;
    crop_screen_rect(&x, &y, &w, &h);
    if (w <= 0 || h <= 0) return 0;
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
crop_update_cursor(double x, double y)
{
    if (player.crop_overlay == NULL) return;
    int handle = player.crop_drag_handle != 0 ? player.crop_drag_handle : crop_hit(x, y);
    const char *cursor = "default";
    if (handle == CROP_MOVE) cursor = player.crop_drag_handle ? "grabbing" : "grab";
    else if (handle == CROP_LEFT || handle == CROP_RIGHT) cursor = "ew-resize";
    else if (handle == CROP_TOP || handle == CROP_BOTTOM) cursor = "ns-resize";
    else if (handle == (CROP_LEFT | CROP_TOP) || handle == (CROP_RIGHT | CROP_BOTTOM))
        cursor = "nwse-resize";
    else if (handle != 0) cursor = "nesw-resize";
    gtk_widget_set_cursor_from_name(player.crop_overlay, cursor);
}

static void
crop_motion(GtkEventControllerMotion *controller, double x, double y, gpointer data)
{
    (void)controller;
    (void)data;
    if (!player.crop_active) return;
    crop_update_cursor(x, y);
}

static void
crop_drag_begin(GtkGestureDrag *gesture, double x, double y, gpointer data)
{
    (void)gesture;
    (void)data;
    if (!player.crop_active || player.crop_saving) return;
    crop_stop_view();
    player.crop_drag_handle = crop_hit(x, y);
    if (player.crop_drag_handle) {
        player.crop_outside_hidden = FALSE;
        crop_redraw();
    }
    player.crop_drag_x = player.crop_x;
    player.crop_drag_y = player.crop_y;
    player.crop_drag_w = player.crop_w;
    player.crop_drag_h = player.crop_h;
    player.crop_drag_dx = 0;
    player.crop_drag_dy = 0;
    crop_update_cursor(x, y);
    gtk_widget_grab_focus(player.video_widget);
}

static void
crop_drag_update(GtkGestureDrag *gesture, double dx, double dy, gpointer data)
{
    (void)gesture;
    (void)data;
    int handle = player.crop_drag_handle;
    if (!player.crop_active || player.crop_saving || handle == 0) return;
    int vw = 0, vh = 0;
    crop_video_dimensions(&vw, &vh);
    double view_scale = player.crop_view_scale > 0 ? player.crop_view_scale : 1.0;
    if (vw <= 0 || vh <= 0) return;
    double step_dx = (dx - player.crop_drag_dx) / view_scale;
    double step_dy = (dy - player.crop_drag_dy) / view_scale;
    player.crop_drag_dx = dx;
    player.crop_drag_dy = dy;

    double side = MIN(vw, vh);
    double min_size = MIN(side, MAX(16.0, ceil(side * 0.03)));
    double x = player.crop_x, y = player.crop_y;
    double w = player.crop_w, h = player.crop_h;
    if (handle == CROP_MOVE) {
        player.crop_x = CLAMP(x + step_dx, 0, vw - w);
        player.crop_y = CLAMP(y + step_dy, 0, vh - h);
    } else if (player.crop_ratio > 0) {
        double ratio = player.crop_ratio;
        gboolean horizontal = (handle & (CROP_LEFT | CROP_RIGHT)) != 0;
        gboolean vertical = (handle & (CROP_TOP | CROP_BOTTOM)) != 0;
        double ax = horizontal ? (handle & CROP_LEFT ? x + w : x) : x + w / 2.0;
        double ay = vertical ? (handle & CROP_TOP ? y + h : y) : y + h / 2.0;
        double nw = horizontal ? w + (handle & CROP_LEFT ? -step_dx : step_dx)
                               : (h + (handle & CROP_TOP ? -step_dy : step_dy)) * ratio;
        if (horizontal && vertical) {
            double from_y = (h + (handle & CROP_TOP ? -step_dy : step_dy)) * ratio;
            if (fabs(from_y - w) > fabs(nw - w)) nw = from_y;
        }
        double maxw = horizontal ? (handle & CROP_LEFT ? ax : vw - ax) : 2.0 * MIN(ax, vw - ax);
        double maxh = vertical ? (handle & CROP_TOP ? ay : vh - ay) : 2.0 * MIN(ay, vh - ay);
        double upper = MAX(1.0, MIN(maxw, maxh * ratio));
        nw = CLAMP(nw, MIN(upper, MAX(min_size, min_size * ratio)), upper);
        double nh = nw / ratio;
        player.crop_x = horizontal ? (handle & CROP_LEFT ? ax - nw : ax) : ax - nw / 2.0;
        player.crop_y = vertical ? (handle & CROP_TOP ? ay - nh : ay) : ay - nh / 2.0;
        player.crop_w = nw;
        player.crop_h = nh;
    } else {
        double right = x + w, bottom = y + h;
        if (handle & CROP_LEFT) x = CLAMP(x + step_dx, 0, MAX(0.0, right - min_size));
        if (handle & CROP_RIGHT) right = CLAMP(right + step_dx, MIN((double)vw, x + min_size), (double)vw);
        if (handle & CROP_TOP) y = CLAMP(y + step_dy, 0, MAX(0.0, bottom - min_size));
        if (handle & CROP_BOTTOM) bottom = CLAMP(bottom + step_dy, MIN((double)vh, y + min_size), (double)vh);
        player.crop_x = x;
        player.crop_y = y;
        player.crop_w = right - x;
        player.crop_h = bottom - y;
    }
    if (player.crop_focused) {
        double scale, px, py;
        crop_view_target(TRUE, &scale, &px, &py);
        if (scale < player.crop_view_scale) {
            player.crop_view_scale = scale;
            player.crop_view_pan_x = px;
            player.crop_view_pan_y = py;
        }
    }
    crop_update_size_label();
    crop_redraw();
}

static void
crop_drag_end(GtkGestureDrag *gesture, double dx, double dy, gpointer data)
{
    crop_drag_update(gesture, dx, dy, data);
    gboolean moved = player.crop_drag_handle != 0;
    player.crop_drag_handle = 0;
    double sx = 0, sy = 0;
    gtk_gesture_drag_get_start_point(gesture, &sx, &sy);
    crop_update_cursor(sx + dx, sy + dy);
    if (moved) crop_schedule_fit();
}

static void
crop_set_preset(int preset)
{
    crop_stop_view();
    int vw = 0, vh = 0;
    crop_video_dimensions(&vw, &vh);
    if (vw <= 0 || vh <= 0) return;
    double iw = vw, ih = vh;
    const double ratios[] = {iw / ih, 16.0 / 9.0, 1.0, 4.0 / 3.0};
    player.crop_ratio = preset == 0 ? 0 : ratios[preset];
    double ratio = ratios[preset];
    double w = MIN(iw, ih * ratio), h = w / ratio;
    player.crop_x = (iw - w) * 0.5;
    player.crop_y = (ih - h) * 0.5;
    player.crop_w = w;
    player.crop_h = h;
    for (int i = 0; i < 4; i++) {
        if (player.crop_presets[i] == NULL) continue;
        if (i == preset) gtk_widget_add_css_class(player.crop_presets[i], "selected");
        else gtk_widget_remove_css_class(player.crop_presets[i], "selected");
    }
    crop_update_size_label();
    if (player.crop_focused) crop_layout();
    else crop_redraw();
}

static void
crop_preset_icon(GtkDrawingArea *area, cairo_t *cr, int width, int height, gpointer data)
{
    (void)area;
    int preset = GPOINTER_TO_INT(data);
    static const double ratios[] = {1.3, 16.0 / 9.0, 1.0, 4.0 / 3.0};
    double w = MIN(width - 4.0, (height - 4.0) * ratios[preset]);
    double h = w / ratios[preset];
    cairo_set_line_width(cr, 1.5);
    cairo_set_source_rgba(cr, 1, 1, 1, .88);
    cairo_rectangle(cr, (width - w) / 2, (height - h) / 2, w, h);
    cairo_stroke(cr);
}

static void
crop_preset_clicked(GtkButton *button, gpointer data)
{
    (void)data;
    int preset = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "crop-preset"));
    crop_set_preset(preset);
    crop_schedule_fit();
    gtk_widget_grab_focus(player.video_widget);
}

static void
crop_leave(gboolean restore_playback)
{
    if (!player.crop_active) return;
    crop_stop_view();
    player.crop_active = FALSE;
    player.crop_focused = FALSE;
    player.crop_outside_hidden = FALSE;
    player.crop_drag_handle = 0;
    if (player.crop_overlay) {
        gtk_widget_set_cursor(player.crop_overlay, NULL);
        gtk_widget_set_visible(player.crop_overlay, FALSE);
    }
    if (player.crop_toolbar) gtk_widget_set_visible(player.crop_toolbar, FALSE);
    if (player.crop_size_label) gtk_widget_set_visible(player.crop_size_label, FALSE);
    if (player.crop_applied && player.crop_paintable != NULL) {
        gtk_picture_set_content_fit(GTK_PICTURE(player.video_widget), GTK_CONTENT_FIT_CONTAIN);
        gdk_paintable_invalidate_size(player.crop_paintable);
        gdk_paintable_invalidate_contents(player.crop_paintable);
    } else {
        crop_uninstall_paintable();
    }
    if (restore_playback && player.playbin && player.crop_was_playing) {
        gst_element_set_state(player.playbin, GST_STATE_PLAYING);
        update_play_icon(TRUE);
    }
    gtk_widget_grab_focus(player.video_widget);
    show_controls();
    malloc_trim(0);
}

static void
crop_cancel(void)
{
    if (player.crop_saving && player.trim_saving) {
        g_cancellable_cancel(player.trim_cancel_save);
        return;
    }
    crop_leave(TRUE);
}

static void
crop_cancel_clicked(GtkButton *button, gpointer data)
{
    (void)button; (void)data;
    crop_cancel();
}

static void
crop_apply(gboolean copy)
{
    if (!player.crop_active || player.crop_saving || player.trim_saving) return;
    if (player.playlist == NULL || player.current_index >= player.playlist->len) return;
    int vw = 0, vh = 0;
    crop_video_dimensions(&vw, &vh);
    int cx = 0, cy = 0, cw = 0, ch = 0;
    crop_rounded_rect(&cx, &cy, &cw, &ch);
    if (vw < 16 || vh < 16 || cw < 16 || ch < 16) {
        video_notice("Crop region is too small", FALSE);
        return;
    }
    if (cx == 0 && cy == 0 && cw == (vw & ~1) && ch == (vh & ~1)) {
        crop_leave(TRUE);
        video_notice("Frame unchanged", FALSE);
        return;
    }
    const char *path = g_ptr_array_index(player.playlist, player.current_index);
    GStatBuf st;
    if (g_stat(path, &st) != 0) {
        video_notice("Failed to read source video", FALSE);
        return;
    }
    TrimSave *save = g_new0(TrimSave, 1);
    save->copy = copy;
    save->path = viewer_ui_safe_path(path);
    save->original = st;
    save->start_ns = 0;
    save->end_ns = player.duration_ns;
    save->volume = 1.0;
    save->crop_x = cx;
    save->crop_y = cy;
    save->crop_w = cw;
    save->crop_h = ch;
    char *directory = g_path_get_dirname(save->path);
    char *base = g_path_get_basename(save->path);
    save->directory = g_build_filename(directory, ".video-trim-XXXXXX", NULL);
    if (g_mkdtemp(save->directory) == NULL) {
        video_notice("Failed to create temporary directory beside video", FALSE);
        trim_save_free(save);
        g_free(directory);
        g_free(base);
        return;
    }
    g_chmod(save->directory, 0700);
    save->output = g_build_filename(save->directory, base, NULL);
    save->evidence = g_build_filename(save->directory, "source-frames.rgb", NULL);
    g_free(directory);
    g_free(base);
    player.trim_source_fd = open(save->path, O_RDONLY | O_CLOEXEC);
    if (player.trim_source_fd < 0) {
        video_notice("Failed to open source video", FALSE);
        trim_save_free(save);
        return;
    }
    GError *error = NULL;
    if (!export_job_start(save, &error)) {
        close(player.trim_source_fd);
        player.trim_source_fd = -1;
        video_notice(error->message, FALSE);
        g_clear_error(&error);
        trim_save_free(save);
        return;
    }
    player.trim_saving = TRUE;
    player.crop_saving = TRUE;
    player.save_in_background = TRUE;
    player.trim_cancel_save = g_cancellable_new();
    player.crop_applied = TRUE;
    player.applied_crop_x = cx;
    player.applied_crop_y = cy;
    player.applied_crop_w = cw;
    player.applied_crop_h = ch;
    crop_leave(TRUE);
    update_info();
    video_notice(copy ? "Saving video copy…" : "Replacing original…", TRUE);
    GTask *task = g_task_new(player.window, player.trim_cancel_save, trim_save_done, NULL);
    g_task_set_return_on_cancel(task, FALSE);
    g_task_set_check_cancellable(task, FALSE);
    g_task_set_task_data(task, save, trim_save_free);
    g_task_run_in_thread(task, export_job_wait);
    g_object_unref(task);
}

static void
crop_apply_clicked(GtkButton *button, gpointer data)
{
    (void)button; (void)data;
    crop_apply(TRUE);
}

static void
crop_ensure_ui(void)
{
    if (player.crop_overlay != NULL) return;
    player.crop_overlay = gtk_drawing_area_new();
    gtk_widget_set_hexpand(player.crop_overlay, TRUE);
    gtk_widget_set_vexpand(player.crop_overlay, TRUE);
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(player.crop_overlay), crop_draw, NULL, NULL);
    gtk_widget_set_visible(player.crop_overlay, FALSE);

    GtkGesture *drag = gtk_gesture_drag_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(drag), GDK_BUTTON_PRIMARY);
    g_signal_connect(drag, "drag-begin", G_CALLBACK(crop_drag_begin), NULL);
    g_signal_connect(drag, "drag-update", G_CALLBACK(crop_drag_update), NULL);
    g_signal_connect(drag, "drag-end", G_CALLBACK(crop_drag_end), NULL);
    gtk_widget_add_controller(player.crop_overlay, GTK_EVENT_CONTROLLER(drag));

    GtkEventController *motion = gtk_event_controller_motion_new();
    g_signal_connect(motion, "enter", G_CALLBACK(crop_motion), NULL);
    g_signal_connect(motion, "motion", G_CALLBACK(crop_motion), NULL);
    gtk_widget_add_controller(player.crop_overlay, motion);
    gtk_overlay_add_overlay(GTK_OVERLAY(player.overlay), player.crop_overlay);

    GtkWidget *bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_add_css_class(bar, "viewer-crop-toolbar");
    gtk_widget_set_halign(bar, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(bar, GTK_ALIGN_START);
    gtk_widget_set_margin_top(bar, 14);
    gtk_widget_set_margin_start(bar, 8);
    gtk_widget_set_margin_end(bar, 8);
    GtkWidget *cancel = viewer_ui_icon_button("window-close-symbolic", "Cancel crop (Esc)");
    g_signal_connect(cancel, "clicked", G_CALLBACK(crop_cancel_clicked), NULL);
    gtk_box_append(GTK_BOX(bar), cancel);
    gtk_box_append(GTK_BOX(bar), gtk_separator_new(GTK_ORIENTATION_VERTICAL));

    static const char *names[] = {"Original", "16:9", "Square", "4:3"};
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
        g_signal_connect(button, "clicked", G_CALLBACK(crop_preset_clicked), NULL);
        player.crop_presets[i] = button;
        gtk_box_append(GTK_BOX(bar), button);
    }
    gtk_box_append(GTK_BOX(bar), gtk_separator_new(GTK_ORIENTATION_VERTICAL));
    GtkWidget *apply = viewer_ui_icon_button("object-select-symbolic", "Save video copy (Enter) / replace original (Ctrl+Shift+Enter)");
    gtk_widget_add_css_class(apply, "viewer-crop-apply");
    g_signal_connect(apply, "clicked", G_CALLBACK(crop_apply_clicked), NULL);
    gtk_box_append(GTK_BOX(bar), apply);
    gtk_widget_set_visible(bar, FALSE);
    player.crop_toolbar = bar;
    gtk_overlay_add_overlay(GTK_OVERLAY(player.overlay), player.crop_toolbar);

    player.crop_size_label = gtk_label_new("");
    gtk_widget_add_css_class(player.crop_size_label, "viewer-crop-size");
    gtk_widget_set_halign(player.crop_size_label, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(player.crop_size_label, GTK_ALIGN_END);
    gtk_widget_set_margin_bottom(player.crop_size_label, 14);
    gtk_widget_set_can_target(player.crop_size_label, FALSE);
    gtk_widget_set_visible(player.crop_size_label, FALSE);
    gtk_overlay_add_overlay(GTK_OVERLAY(player.overlay), player.crop_size_label);
}

static void
crop_begin(GtkButton *button, gpointer data)
{
    (void)button; (void)data;
    if (player.playbin == NULL || player.playlist == NULL || player.duration_ns <= 0 ||
        player.audio_only || player.crop_active || player.trim_active || player.trim_saving)
        return;
    int vw = 0, vh = 0;
    crop_video_dimensions(&vw, &vh);
    if (vw < 16 || vh < 16) return;
    if (player.trim_saved) {
        player.saved_action = 3;
        reload_current_at(position_hint(), player.is_playing);
        return;
    }
    finish_seek();
    cancel_hold();
    gtk_popover_popdown(GTK_POPOVER(player.settings_popover));
    gtk_popover_popdown(GTK_POPOVER(player.info.popover));
    gtk_popover_popdown(GTK_POPOVER(player.actions_popover));

    GstState state = GST_STATE_NULL;
    gst_element_get_state(player.playbin, &state, NULL, 0);
    player.crop_was_playing = state == GST_STATE_PLAYING;
    if (player.crop_was_playing) {
        gst_element_set_state(player.playbin, GST_STATE_PAUSED);
        update_play_icon(FALSE);
    }

    crop_ensure_ui();
    crop_install_paintable();
    gtk_picture_set_content_fit(GTK_PICTURE(player.video_widget), GTK_CONTENT_FIT_FILL);
    player.crop_active = TRUE;
    player.crop_focused = FALSE;
    player.crop_outside_hidden = FALSE;
    crop_set_preset(0);
    crop_layout();
    if (player.crop_paintable) {
        gdk_paintable_invalidate_size(player.crop_paintable);
        gdk_paintable_invalidate_contents(player.crop_paintable);
    }
    viewer_ui_header_set_revealed(&player.header, FALSE);
    gtk_revealer_set_reveal_child(GTK_REVEALER(player.bottom_wrap), FALSE);
    gtk_widget_set_sensitive(player.header.root, FALSE);
    gtk_widget_set_sensitive(player.bottom_wrap, FALSE);
    player.controls_visible = FALSE;
    update_tick_source();
    gtk_widget_set_visible(player.crop_overlay, TRUE);
    gtk_widget_set_visible(player.crop_toolbar, TRUE);
    gtk_widget_set_visible(player.crop_size_label, TRUE);
    gtk_widget_grab_focus(player.video_widget);
}
