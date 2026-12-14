static gboolean
viewer_has_image(Viewer *viewer)
{
    return viewer->canvas->texture != NULL;
}

static void
viewer_unscaled_extents(Viewer *viewer, double *width, double *height)
{
    if (!viewer_has_image(viewer)) {
        *width = 1.0;
        *height = 1.0;
        return;
    }

    double image_width = viewer->canvas->source_width;
    double image_height = viewer->canvas->source_height;
    double radians = viewer->canvas->rotation * G_PI / 180.0;
    double cosine = fabs(cos(radians));
    double sine = fabs(sin(radians));

    *width = image_width * cosine + image_height * sine;
    *height = image_width * sine + image_height * cosine;
}

static double
viewer_fit_scale(Viewer *viewer)
{
    if (!viewer_has_image(viewer))
        return 1.0;

    int width = gtk_widget_get_width(GTK_WIDGET(viewer->canvas));
    int height = gtk_widget_get_height(GTK_WIDGET(viewer->canvas));
    if (width <= 1 || height <= 1)
        return 1.0;

    double image_width;
    double image_height;
    viewer_unscaled_extents(viewer, &image_width, &image_height);
    return MIN(1.0, MIN(width / image_width, height / image_height));
}

static double
viewer_max_zoom(Viewer *viewer)
{
    ImageSvg *svg = viewer_has_image(viewer) ?
        g_object_get_data(G_OBJECT(viewer->canvas->texture), IMAGE_SVG_DATA) : NULL;
    if (svg == NULL || viewer->crop_active)
        return MAX_ZOOM;
    double factor = gtk_widget_get_scale_factor(GTK_WIDGET(viewer->canvas));
    return MAX(viewer_fit_scale(viewer), MIN(MAX_ZOOM, image_svg_max_scale(svg) / factor));
}

static void
viewer_clamp_pan(Viewer *viewer)
{
    if (!viewer_has_image(viewer))
        return;

    int width = gtk_widget_get_width(GTK_WIDGET(viewer->canvas));
    int height = gtk_widget_get_height(GTK_WIDGET(viewer->canvas));
    double image_width;
    double image_height;
    viewer_unscaled_extents(viewer, &image_width, &image_height);
    image_width *= viewer->canvas->scale;
    image_height *= viewer->canvas->scale;

    double limit_x = MAX(0.0, (image_width - width) / 2.0);
    double limit_y = MAX(0.0, (image_height - height) / 2.0);

    viewer->canvas->pan_x = clamp_double(viewer->canvas->pan_x, -limit_x, limit_x);
    viewer->canvas->pan_y = clamp_double(viewer->canvas->pan_y, -limit_y, limit_y);
}

static void
viewer_screen_to_image(Viewer *viewer,
                       double screen_x,
                       double screen_y,
                       double *image_x,
                       double *image_y)
{
    double center_x = gtk_widget_get_width(GTK_WIDGET(viewer->canvas)) / 2.0;
    double center_y = gtk_widget_get_height(GTK_WIDGET(viewer->canvas)) / 2.0;
    double dx = screen_x - center_x - viewer->canvas->pan_x;
    double dy = screen_y - center_y - viewer->canvas->pan_y;
    double radians = viewer->canvas->rotation * G_PI / 180.0;
    double cosine = cos(radians);
    double sine = sin(radians);
    double scale = MAX(viewer->canvas->scale, 0.000001);

    *image_x = (cosine * dx + sine * dy) / scale;
    *image_y = (-sine * dx + cosine * dy) / scale;
}

static void
viewer_apply_anchor(Viewer *viewer,
                    double scale,
                    double image_x,
                    double image_y,
                    double screen_x,
                    double screen_y)
{
    double center_x = gtk_widget_get_width(GTK_WIDGET(viewer->canvas)) / 2.0;
    double center_y = gtk_widget_get_height(GTK_WIDGET(viewer->canvas)) / 2.0;
    double radians = viewer->canvas->rotation * G_PI / 180.0;
    double cosine = cos(radians);
    double sine = sin(radians);
    double rotated_x = (cosine * image_x - sine * image_y) * scale;
    double rotated_y = (sine * image_x + cosine * image_y) * scale;

    viewer->canvas->scale = scale;
    viewer->canvas->pan_x = screen_x - center_x - rotated_x;
    viewer->canvas->pan_y = screen_y - center_y - rotated_y;
    viewer_clamp_pan(viewer);
    viewer_update_zoom_label(viewer);
    gtk_widget_queue_draw(GTK_WIDGET(viewer->canvas));
}

static void
viewer_stop_zoom_animation(Viewer *viewer)
{
    viewer->zoom_animating = FALSE;
    viewer->zoom_anchor_valid = FALSE;
    if (viewer->tick_id != 0) {
        gtk_widget_remove_tick_callback(GTK_WIDGET(viewer->canvas), viewer->tick_id);
        viewer->tick_id = 0;
    }
}

static gboolean
viewer_animation_tick(GtkWidget *widget, GdkFrameClock *clock, gpointer user_data)
{
    (void)widget;
    Viewer *viewer = user_data;
    if (!viewer->zoom_animating) {
        viewer->tick_id = 0;
        return G_SOURCE_REMOVE;
    }

    gint64 now = gdk_frame_clock_get_frame_time(clock);
    double progress = (double)(now - viewer->zoom_started) / ZOOM_DURATION_US;
    progress = clamp_double(progress, 0.0, 1.0);
    double eased = 1.0 - pow(1.0 - progress, 3.0);
    double scale = viewer->zoom_from + (viewer->zoom_to - viewer->zoom_from) * eased;

    viewer_apply_anchor(viewer,
                        scale,
                        viewer->zoom_anchor_image_x,
                        viewer->zoom_anchor_image_y,
                        viewer->zoom_anchor_screen_x,
                        viewer->zoom_anchor_screen_y);

    if (progress >= 1.0) {
        viewer->zoom_animating = FALSE;
        viewer->zoom_anchor_valid = FALSE;
        viewer->canvas->scale = viewer->zoom_to;
        viewer->zoom_target = viewer->zoom_to;
        viewer_clamp_pan(viewer);
        viewer_update_zoom_label(viewer);
        gtk_widget_queue_draw(GTK_WIDGET(viewer->canvas));
        viewer->tick_id = 0;
        return G_SOURCE_REMOVE;
    }

    return G_SOURCE_CONTINUE;
}

static void
viewer_start_zoom(Viewer *viewer,
                  double requested_scale,
                  double screen_x,
                  double screen_y,
                  gboolean force_new_anchor,
                  gboolean animated)
{
    if (!viewer_has_image(viewer))
        return;

    double fit = viewer_fit_scale(viewer);
    double target = clamp_double(requested_scale, fit, viewer_max_zoom(viewer));
    viewer->fit_mode = target <= fit + 0.000001;
    if (viewer->fit_mode)
        target = fit;
    viewer_request_full_resolution(viewer, target);

    if (!animated) {
        viewer_stop_zoom_animation(viewer);
        double image_x;
        double image_y;
        viewer_screen_to_image(viewer, screen_x, screen_y, &image_x, &image_y);
        viewer_apply_anchor(viewer, target, image_x, image_y, screen_x, screen_y);
        viewer->zoom_target = target;
        return;
    }

    if (!viewer->zoom_anchor_valid || force_new_anchor) {
        viewer_screen_to_image(viewer,
                               screen_x,
                               screen_y,
                               &viewer->zoom_anchor_image_x,
                               &viewer->zoom_anchor_image_y);
        viewer->zoom_anchor_screen_x = screen_x;
        viewer->zoom_anchor_screen_y = screen_y;
        viewer->zoom_anchor_valid = TRUE;
    }

    viewer->zoom_from = viewer->canvas->scale;
    viewer->zoom_to = target;
    viewer->zoom_target = target;
    viewer->zoom_started = g_get_monotonic_time();
    viewer->zoom_animating = TRUE;

    if (viewer->tick_id == 0) {
        viewer->tick_id =
            gtk_widget_add_tick_callback(GTK_WIDGET(viewer->canvas),
                                         viewer_animation_tick,
                                         viewer,
                                         NULL);
    }
}

static void
viewer_zoom_at_pointer(Viewer *viewer, double factor, gboolean animated)
{
    double x = viewer->pointer_inside
                   ? viewer->pointer_x
                   : gtk_widget_get_width(GTK_WIDGET(viewer->canvas)) / 2.0;
    double y = viewer->pointer_inside
                   ? viewer->pointer_y
                   : gtk_widget_get_height(GTK_WIDGET(viewer->canvas)) / 2.0;
    viewer_start_zoom(viewer, viewer->zoom_target * factor, x, y, FALSE, animated);
}

static void
viewer_zoom_center(Viewer *viewer, double target)
{
    double x = gtk_widget_get_width(GTK_WIDGET(viewer->canvas)) / 2.0;
    double y = gtk_widget_get_height(GTK_WIDGET(viewer->canvas)) / 2.0;
    viewer_start_zoom(viewer, target, x, y, TRUE, TRUE);
}

static void
viewer_zoom_fit(Viewer *viewer)
{
    viewer->fit_mode = TRUE;
    viewer_zoom_center(viewer, viewer_fit_scale(viewer));
}

static void
viewer_zoom_actual(Viewer *viewer)
{
    viewer->fit_mode = FALSE;
    viewer_zoom_center(viewer, MAX(viewer_fit_scale(viewer), 1.0));
}

static void
viewer_update_zoom_label(Viewer *viewer)
{
    (void)viewer;
}

static void
viewer_canvas_resized(Viewer *viewer)
{
    if (!viewer_has_image(viewer))
        return;
    if (viewer->crop_active) {
        crop_layout(viewer);
        return;
    }

    if (viewer->fit_mode) {
        viewer_stop_zoom_animation(viewer);
        viewer->canvas->scale = viewer_fit_scale(viewer);
        viewer->zoom_target = viewer->canvas->scale;
        viewer->canvas->pan_x = 0.0;
        viewer->canvas->pan_y = 0.0;
    } else {
        if (g_object_get_data(G_OBJECT(viewer->canvas->texture), IMAGE_SVG_DATA) != NULL &&
            viewer->canvas->scale > viewer_max_zoom(viewer)) {
            viewer_stop_zoom_animation(viewer);
            viewer->canvas->scale = viewer_max_zoom(viewer);
            viewer->zoom_target = viewer->canvas->scale;
        }
        viewer_clamp_pan(viewer);
    }
    viewer_request_full_resolution(viewer, viewer->canvas->scale);
    viewer_update_zoom_label(viewer);
    gtk_widget_queue_draw(GTK_WIDGET(viewer->canvas));
}
