/* Draw only while a user action is being shown; idle playback has no animation. */
static gboolean
feedback_tick(GtkWidget *widget, GdkFrameClock *clock, gpointer data)
{
    (void)clock;
    (void)data;
    if (g_get_monotonic_time() - player.feedback_started >= 650000) {
        player.feedback_tick_id = 0;
        gtk_widget_set_visible(widget, FALSE);
        return G_SOURCE_REMOVE;
    }
    gtk_widget_queue_draw(widget);
    return G_SOURCE_CONTINUE;
}

static void
feedback_draw(GtkDrawingArea *area, cairo_t *cr, int width, int height, gpointer data)
{
    (void)area;
    (void)data;
    gint64 elapsed_us = g_get_monotonic_time() - player.feedback_started;
    if (elapsed_us >= 650000)
        return;
    double elapsed = elapsed_us / 1000.0;
    double alpha = CLAMP((650.0 - elapsed) / 180.0, 0.0, 1.0);
    if (alpha <= 0.0)
        return;
    gboolean seek = abs(player.feedback_kind) == 10;
    double x = width * (seek ? (player.feedback_kind < 0 ? .25 : .75) : .5);
    double y = height / 2.0;
    cairo_set_source_rgba(cr, .08, .08, .08, .65 * alpha);
    cairo_arc(cr, x, y, seek ? 53 : 42, 0, 2 * G_PI);
    cairo_fill(cr);
    cairo_set_source_rgba(cr, 1, 1, 1, alpha);
    if (seek) {
        double direction = player.feedback_kind < 0 ? -1 : 1;
        for (int i = 0; i < 2; i++) {
            double cx = x + (i * 17 - 8.5) * direction;
            cairo_move_to(cr, cx - direction * 7, y - 21);
            cairo_line_to(cr, cx + direction * 7, y - 12);
            cairo_line_to(cr, cx - direction * 7, y - 3);
            cairo_close_path(cr);
            cairo_fill(cr);
        }
        cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
        cairo_set_font_size(cr, 16);
        cairo_text_extents_t extents;
        cairo_text_extents(cr, "10 sec", &extents);
        cairo_move_to(cr, x - extents.width / 2 - extents.x_bearing, y + 24);
        cairo_show_text(cr, "10 sec");
    } else if (player.feedback_kind == 1) {
        cairo_move_to(cr, x - 9, y - 15);
        cairo_line_to(cr, x + 16, y);
        cairo_line_to(cr, x - 9, y + 15);
        cairo_close_path(cr);
        cairo_fill(cr);
    } else {
        cairo_rectangle(cr, x - 12, y - 14, 8, 28);
        cairo_rectangle(cr, x + 4, y - 14, 8, 28);
        cairo_fill(cr);
    }
}

static void
show_feedback(int kind)
{
    if (player.feedback_area == NULL)
        return;
    player.feedback_kind = kind;
    player.feedback_started = g_get_monotonic_time();
    gtk_widget_set_visible(player.feedback_area, TRUE);
    gtk_widget_queue_draw(player.feedback_area);
    if (player.feedback_tick_id == 0)
        player.feedback_tick_id = gtk_widget_add_tick_callback(player.feedback_area,
                                                               feedback_tick, NULL, NULL);
}
