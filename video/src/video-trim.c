static gboolean
hide_notice(gpointer data)
{
    (void)data;
    player.notice_id = 0;
    gtk_revealer_set_reveal_child(GTK_REVEALER(player.notice_revealer), FALSE);
    return G_SOURCE_REMOVE;
}

static void
video_notice(const char *text, gboolean persistent)
{
    gtk_label_set_text(GTK_LABEL(player.notice_label), text);
    gtk_revealer_set_reveal_child(GTK_REVEALER(player.notice_revealer), TRUE);
    if (player.notice_id != 0) g_source_remove(player.notice_id);
    player.notice_id = persistent ? 0 : g_timeout_add(4000, hide_notice, NULL);
}

static void
format_trim_time(gint64 nanoseconds, char out[32])
{
    char seconds[24];
    format_time(nanoseconds, seconds);
    g_snprintf(out, 32, "%s.%03d", seconds, (int)(nanoseconds / GST_MSECOND % 1000));
}

static void
trim_update_position(void)
{
    char time[32];
    format_trim_time(CLAMP(player.trim_position_ns, player.trim_start_ns, player.trim_end_ns), time);
    char label[64];
    g_snprintf(label, sizeof(label), "Clip %s", time);
    const char *current_text = gtk_label_get_text(GTK_LABEL(player.trim_duration_label));
    if (current_text == NULL || strcmp(current_text, label) != 0)
        gtk_label_set_text(GTK_LABEL(player.trim_duration_label), label);
    gtk_widget_queue_draw(player.trim_timeline);
}

static void
trim_update(void)
{
    char start[32], end[32];
    format_trim_time(player.trim_start_ns, start);
    format_trim_time(player.trim_end_ns, end);
    const char *cur_start = gtk_label_get_text(GTK_LABEL(player.trim_start_label));
    if (cur_start == NULL || strcmp(cur_start, start) != 0)
        gtk_label_set_text(GTK_LABEL(player.trim_start_label), start);
    const char *cur_end = gtk_label_get_text(GTK_LABEL(player.trim_end_label));
    if (cur_end == NULL || strcmp(cur_end, end) != 0)
        gtk_label_set_text(GTK_LABEL(player.trim_end_label), end);
    trim_update_position();
    audio_update_fades();
}

static gboolean
trim_frame(GtkWidget *widget, GdkFrameClock *clock, gpointer data)
{
    (void)widget; (void)data;
    if (!player.trim_active) return G_SOURCE_CONTINUE;
    if (player.is_playing && !player.seek_preview_in_flight && !player.reload_seek_pending &&
        !player.seek_queued && player.trim_drag_handle == 0 && player.controls_visible &&
        player.trim_preview_id == 0 && player.last_position_time > 0) {
        player.trim_position_ns = CLAMP(frame_position(clock),
            player.trim_start_ns, player.trim_end_ns);
        trim_update_position();
    }
    return G_SOURCE_CONTINUE;
}

static gboolean
trim_preview_seek(gpointer data)
{
    (void)data;
    player.trim_preview_id = 0;
    if (player.trim_active && !player.trim_saving)
        seek_to_position(player.trim_preview_target_ns);
    return G_SOURCE_REMOVE;
}

static void
trim_queue_preview(gint64 target)
{
    player.trim_preview_target_ns = target;
    player.trim_position_ns = CLAMP(target, player.trim_start_ns, player.trim_end_ns);
    trim_update_position();
    if (!player.seek_preview_in_flight && player.trim_preview_id == 0) {
        seek_to_position(target);
        return;
    }
    if (player.trim_preview_id == 0)
        player.trim_preview_id = g_timeout_add(16, trim_preview_seek, NULL);
}

static void
trim_draw(GtkDrawingArea *area, cairo_t *cr, int width, int height, gpointer data)
{
    (void)area;
    (void)data;
    if (player.duration_ns <= 0) return;
    double span = MAX(1, width - 40), y = height / 2.0;
    double start = 20 + span * player.trim_start_ns / player.duration_ns;
    double end = 20 + span * player.trim_end_ns / player.duration_ns;
    cairo_save(cr);
    cairo_rectangle(cr, 20, y - 22, span, 44);
    cairo_clip(cr);
    if (player.trim_strip != NULL) {
        cairo_translate(cr, 20, y - 22);
        cairo_scale(cr, span / cairo_image_surface_get_width(player.trim_strip),
                        44.0 / cairo_image_surface_get_height(player.trim_strip));
        cairo_set_source_surface(cr, player.trim_strip, 0, 0);
        cairo_paint(cr);
    } else {
        cairo_set_source_rgb(cr, .22, .22, .22);
        cairo_paint(cr);
    }
    cairo_restore(cr);
    cairo_set_source_rgba(cr, 0, 0, 0, .62);
    cairo_rectangle(cr, 20, y - 22, start - 20, 44);
    cairo_rectangle(cr, end, y - 22, width - 20 - end, 44);
    cairo_fill(cr);
    cairo_set_line_width(cr, 3);
    cairo_set_source_rgb(cr, 1, 1, 1);
    cairo_rectangle(cr, start, y - 23, end - start, 46);
    cairo_stroke(cr);
    double playhead = 20 + span * CLAMP(player.trim_position_ns, player.trim_start_ns,
                                       player.trim_end_ns) / player.duration_ns;
    cairo_set_source_rgba(cr, 1, 1, 1, .85);
    cairo_set_line_width(cr, 2);
    cairo_move_to(cr, playhead, y - 20);
    cairo_line_to(cr, playhead, y + 20);
    cairo_stroke(cr);
    for (int i = 0; i < 2; i++) {
        double x = i == 0 ? start : end;
        cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
        cairo_set_line_width(cr, 13);
        cairo_set_source_rgb(cr, 1, 1, 1);
        cairo_move_to(cr, x, y - 18);
        cairo_line_to(cr, x, y + 18);
        cairo_stroke(cr);
        cairo_set_line_width(cr, 1.8);
        cairo_set_source_rgb(cr, .18, .18, .18);
        double direction = i == 0 ? 1 : -1;
        cairo_move_to(cr, x - direction * 2, y - 3);
        cairo_line_to(cr, x + direction * 1, y);
        cairo_line_to(cr, x - direction * 2, y + 3);
        cairo_stroke(cr);
    }
}

static gint64
trim_time_at(double x)
{
    int width = gtk_widget_get_width(player.trim_timeline);
    return (gint64)llround(CLAMP((x - 20) / MAX(1.0, width - 40.0), 0.0, 1.0) * player.duration_ns);
}

static void
trim_begin_seek(void)
{
    if (player.trim_seeking) return;
    begin_seek();
    player.trim_seeking = player.seeking;
    player.trim_preview_target_ns = player.trim_position_ns;
}

static gboolean
trim_seek_event(GtkEventControllerLegacy *controller, GdkEvent *event, gpointer data)
{
    (void)controller;
    (void)data;
    if (!player.trim_active || player.trim_saving) return GDK_EVENT_PROPAGATE;
    GdkEventType type = gdk_event_get_event_type(event);
    if ((type == GDK_BUTTON_PRESS && gdk_button_event_get_button(event) == GDK_BUTTON_PRIMARY) ||
        type == GDK_TOUCH_BEGIN) {
        trim_begin_seek();
        if (type == GDK_TOUCH_BEGIN) player.seeking_touch = TRUE;
    }
    return GDK_EVENT_PROPAGATE;
}

static void
trim_drag_begin(GtkGestureDrag *gesture, double x, double y, gpointer data)
{
    (void)gesture;
    (void)y;
    (void)data;
    if (!player.trim_active || player.trim_saving) return;
    trim_begin_seek();
    gint64 time = trim_time_at(x);
    double span = MAX(1, gtk_widget_get_width(player.trim_timeline) - 40);
    double left = 20 + span * player.trim_start_ns / player.duration_ns;
    double right = 20 + span * player.trim_end_ns / player.duration_ns;
    player.trim_drag_handle = fabs(x - left) < 15 ? 1 : fabs(x - right) < 15 ? 2 : 3;
    player.trim_drag_start_ns = player.trim_start_ns;
    player.trim_drag_end_ns = player.trim_end_ns;
    if (player.trim_drag_handle == 3) trim_queue_preview(time);
    gtk_widget_grab_focus(player.video_widget);
}

static void
trim_drag_update(GtkGestureDrag *gesture, double dx, double dy, gpointer data)
{
    (void)dy;
    (void)data;
    if (!player.trim_active || player.trim_saving || player.trim_drag_handle == 0) return;
    GdkEvent *event = gtk_event_controller_get_current_event(GTK_EVENT_CONTROLLER(gesture));
    gboolean fine = event != NULL && (gdk_event_get_modifier_state(event) & GDK_SHIFT_MASK) != 0;
    double effective_dx = fine ? dx * 0.1 : dx;
    double span = MAX(1, gtk_widget_get_width(player.trim_timeline) - 40);
    gint64 delta = (gint64)llround(effective_dx / span * player.duration_ns);
    gint64 minimum = MIN((gint64)(100 * GST_MSECOND), player.duration_ns);
    if (player.trim_drag_handle == 1) {
        player.trim_start_ns = CLAMP(player.trim_drag_start_ns + delta, 0, player.trim_end_ns - minimum);
        trim_queue_preview(player.trim_start_ns);
    } else if (player.trim_drag_handle == 2) {
        player.trim_end_ns = CLAMP(player.trim_drag_end_ns + delta,
                                  player.trim_start_ns + minimum, player.duration_ns);
        trim_queue_preview(MAX(player.trim_start_ns, player.trim_end_ns - player.frame_duration_ns));
    } else {
        double x = 0;
        gtk_gesture_drag_get_start_point(gesture, &x, NULL);
        trim_queue_preview(trim_time_at(x + effective_dx));
    }
    trim_update();
}

static void
trim_drag_end(GtkGestureDrag *gesture, double dx, double dy, gpointer data)
{
    trim_drag_update(gesture, dx, dy, data);
    if (player.trim_preview_id != 0) {
        g_source_remove(player.trim_preview_id);
        trim_preview_seek(NULL);
    }
    /* Raw release on the window finishes the shared seek, including releases
     * outside the strip. Ending a GTK gesture alone must not resume playback. */
    show_controls();
}

static void
trim_leave(void)
{
    gtk_popover_popdown(GTK_POPOVER(player.trim_volume_popover));
    gtk_popover_popdown(GTK_POPOVER(player.audio_speed_popover));
    if (player.trim_tick_id != 0) gtk_widget_remove_tick_callback(player.trim_timeline, player.trim_tick_id);
    player.trim_tick_id = 0;
    if (player.trim_thumbnail_cancel != NULL) g_cancellable_cancel(player.trim_thumbnail_cancel);
    g_clear_object(&player.trim_thumbnail_cancel);
    g_clear_pointer(&player.trim_strip, cairo_surface_destroy);
    if (player.trim_preview_id != 0) {
        g_source_remove(player.trim_preview_id);
        player.trim_preview_id = 0;
    }
    player.trim_active = FALSE;
    audio_update_fades();
    if (player.audio_only) {
        player.playback_rate = player.audio_original_rate;
        gtk_range_set_value(GTK_RANGE(player.speed_scale), player.playback_rate);
        apply_effective_rate();
    }
    apply_audio_volume();
    player.trim_drag_handle = 0;
    if (player.trim_seeking) {
        player.trim_seeking = FALSE;
        player.seeking = FALSE;
        player.seeking_touch = FALSE;
        player.resume_after_seek = FALSE;
        player.seek_resume_pending = FALSE;
    }
    gtk_widget_set_visible(player.trim_bar, FALSE);
    gtk_widget_set_visible(player.bottom_bar, TRUE);
    gtk_widget_set_sensitive(player.trim_bar, TRUE);
    gtk_widget_set_sensitive(player.header.previous_button, player.current_index > 0);
    gtk_widget_set_sensitive(player.header.next_button, player.current_index + 1 < player.playlist->len);
    g_clear_pointer(&player.trim_path, g_free);
    gtk_widget_grab_focus(player.video_widget);
    show_controls();
    audio_layout();
    malloc_trim(0);
}

static void
trim_cancel(void)
{
    if (player.trim_saving) {
        g_cancellable_cancel(player.trim_cancel_save);
        return;
    }
    if (!player.trim_active) return;
    /* Escape cancels the edit, not navigation. Keep the newest requested
     * position even if the preview timer/decoder has not reached it yet. */
    gint64 position = player.trim_position_ns;
    if (player.trim_preview_id != 0)
        position = player.trim_preview_target_ns;
    else if (player.seek_queued)
        position = player.queued_seek_ns;
    else if (player.seek_preview_in_flight)
        position = (gint64)(player.issued_seek_seconds * GST_SECOND);
    else if (player.reload_seek_pending)
        position = player.reload_position_ns;
    else
        query_position(&position);
    trim_leave();
    seek_to_position(position);
    player.updating_position = TRUE;
    gtk_range_set_range(GTK_RANGE(player.seek_scale), 0, (double)visible_duration() / GST_SECOND);
    gtk_range_set_value(GTK_RANGE(player.seek_scale), (double)visible_position(position) / GST_SECOND);
    player.updating_position = FALSE;
    char time[24];
    format_time(visible_position(position), time);
    gtk_label_set_text(GTK_LABEL(player.position_label), time);
    update_duration_label(visible_position(position), visible_duration());
    gst_element_set_state(player.playbin, player.trim_was_playing ? GST_STATE_PLAYING : GST_STATE_PAUSED);
    update_play_icon(player.trim_was_playing);
}

typedef struct {
    char *path, *output, *directory, *evidence;
    gint64 start_ns, end_ns;
    double volume;
    gboolean verify_gpu, direct_gpu;
    GStatBuf original;
    int source_width, source_height;
    gboolean copy;
    char *destination;
    gboolean worker_owns_files;
    GSubprocess *export_process;
    gboolean audio, cover_change;
    double speed, fade_in, fade_out;
    char *cover_source;
    int crop_x, crop_y, crop_w, crop_h;
} TrimSave;
static gboolean export_job_start(TrimSave *save, GError **error);
static void export_job_wait(GTask *task, gpointer object, gpointer data, GCancellable *cancel);
static gboolean audio_encode(TrimSave *save, GCancellable *cancel, GError **error);
static void audio_apply(gboolean copy);

static void
trim_save_free(gpointer data)
{
    TrimSave *save = data;
    if (!save->worker_owns_files) {
        if (save->directory) {
            char *job = g_build_filename(save->directory, ".export.ini", NULL);
            char *cancel = g_build_filename(save->directory, ".cancel", NULL);
            g_remove(job); g_remove(cancel); g_free(job); g_free(cancel);
        }
        if (save->output != NULL) g_remove(save->output);
        if (save->evidence != NULL) g_remove(save->evidence);
        if (save->directory != NULL) g_rmdir(save->directory);
    }
    g_clear_object(&save->export_process);
    g_free(save->destination);
    g_free(save->path);
    g_free(save->output);
    g_free(save->evidence);
    g_free(save->directory);
    g_free(save->cover_source);
    g_free(save);
}

#include "video-encode.c"

static gboolean export_commit_copy(TrimSave *save, GError **error)
{
    char *directory = g_path_get_dirname(save->path), *base = g_path_get_basename(save->path);
    char *dot = strrchr(base, '.'), *extension = g_strdup(dot ? dot : "");
    if (dot) *dot = '\0';
    gboolean ok = FALSE;
    for (int i = 0; i < 10000; i++) {
        char *name = i ? g_strdup_printf("%s_edit_%d%s", base, i + 1, extension) : g_strdup_printf("%s_edit%s", base, extension);
        char *destination = g_build_filename(directory, name, NULL);
        g_free(name);
        /* An atomic hard link cannot overwrite an existing or concurrent copy. */
        if (link(save->output, destination) == 0) { save->destination = destination; ok = TRUE; break; }
        int failure = errno;
        g_free(destination);
        if (failure != EEXIST) break;
    }
    if (!ok) g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED, "Failed to save edited copy");
    g_free(directory); g_free(base); g_free(extension);
    return ok;
}

static void
trim_save_worker(GTask *task, gpointer object, gpointer data, GCancellable *cancel)
{
    (void)object;
    TrimSave *save = data;
    GError *error = NULL;
    if (save->audio ? audio_encode(save, cancel, &error) : trim_encode_and_validate(save, cancel, &error)) {
        GStatBuf current, output;
        if (g_stat(save->path, &current) != 0 || current.st_size != save->original.st_size ||
            current.st_mtim.tv_sec != save->original.st_mtim.tv_sec ||
            current.st_mtim.tv_nsec != save->original.st_mtim.tv_nsec ||
            current.st_ino != save->original.st_ino || current.st_dev != save->original.st_dev) {
            g_set_error_literal(&error, G_IO_ERROR, G_IO_ERROR_WRONG_ETAG,
                                 "File changed while saving");
        } else if (g_stat(save->output, &output) != 0 || output.st_size == 0) {
            g_set_error_literal(&error, G_IO_ERROR, G_IO_ERROR_FAILED,
                                 "Failed to save clip");
        } else if (!g_cancellable_set_error_if_cancelled(cancel, &error)) {
            if (g_chmod(save->output, save->original.st_mode & 0777) != 0 ||
                (save->copy ? !export_commit_copy(save, &error) :
                 g_rename(save->output, save->path) != 0)) {
                if (error == NULL) g_set_error_literal(&error, G_IO_ERROR, G_IO_ERROR_FAILED,
                                                       "Failed to save file");
            }
        }
    }
    if (error != NULL) g_task_return_error(task, error);
    else g_task_return_boolean(task, TRUE);
}

static void
trim_save_done(GObject *object, GAsyncResult *result, gpointer data)
{
    (void)object;
    (void)data;
    GError *error = NULL;
    gboolean success = g_task_propagate_boolean(G_TASK(result), &error);
    g_clear_object(&player.trim_cancel_save);
    player.trim_saving = FALSE;
    player.crop_saving = FALSE;
    player.save_in_background = FALSE;
    int source_fd = player.trim_source_fd;
    player.trim_source_fd = -1;
    if (player.playbin == NULL) {
        if (source_fd >= 0) close(source_fd);
        g_clear_error(&error);
        return;
    }
    gtk_widget_set_sensitive(player.trim_bar, TRUE);
    gint64 position = player.reload_seek_pending ? player.reload_position_ns : position_hint();
    if (player.seek_preview_in_flight)
        position = player.seek_queued ? player.queued_seek_ns : (gint64)(player.issued_seek_seconds * GST_SECOND);
    else if (!player.reload_seek_pending) query_position(&position);
    gboolean playing = player.is_playing;
    TrimSave *save = g_task_get_task_data(G_TASK(result));
    if (success && save->copy) {
        player.trim_applied = FALSE;
        reload_current_at(position, playing);
        video_notice("Video copy saved beside original", FALSE);
    } else if (success) {
        gint64 relative = player.at_eos ? 0 : visible_position(position);
        if ((playing || player.crop_applied) && !player.at_eos && player.pending_playlist == NULL) {
            /* The decoder still owns the original inode. Keep its audio and
             * clock running; reopen the saved file on the next edit/reload. */
            player.trim_saved = TRUE;
            player.trim_source_fd = source_fd;
            source_fd = -1;
            g_stat(g_ptr_array_index(player.playlist, player.current_index), &resume_media_stat);
            update_info();
        } else {
            player.trim_applied = FALSE;
            reload_current_at(relative, playing);
        }
        video_notice("Original video replaced", FALSE);
    } else {
        player.trim_applied = FALSE;
        reload_current_at(position, playing);
        video_notice(g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED) ? "Trim cancelled" :
            error != NULL ? error->message : "Failed to save video", FALSE);
        tick_cb(NULL);
    }
    /* Keep /proc/self/fd playback valid until the old source has stopped.
     * The replacement pipeline now opens the regular pathname. */
    if (source_fd >= 0) close(source_fd);
    g_clear_error(&error);
    if (player.pending_playlist != NULL) {
        GPtrArray *paths = player.pending_playlist;
        player.pending_playlist = NULL;
        replace_playlist(paths);
    }
}

static void
trim_apply(gboolean copy)
{
    if (!player.trim_active || player.trim_saving) return;
    if (player.audio_only) { audio_apply(FALSE); return; }
    if (player.trim_thumbnail_cancel != NULL) g_cancellable_cancel(player.trim_thumbnail_cancel);
    if (player.trim_preview_id != 0) {
        g_source_remove(player.trim_preview_id);
        player.trim_preview_id = 0;
    }
    TrimSave *save = g_new0(TrimSave, 1);
    save->copy = copy;
    save->path = viewer_ui_safe_path(player.trim_path);
    save->original = player.trim_stat;
    save->start_ns = player.trim_start_ns;
    save->end_ns = player.trim_end_ns;
    save->volume = player.trim_volume;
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
    /* Keep replay attached to the same source inode even if the worker has
     * committed its replacement just before the completion callback runs. */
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
    player.save_in_background = TRUE;
    player.trim_cancel_save = g_cancellable_new();
    player.trim_applied = TRUE;
    player.applied_start_ns = save->start_ns;
    player.applied_end_ns = save->end_ns;
    gboolean playing = player.is_playing || player.seek_resume_pending ||
        (player.trim_seeking && player.resume_after_seek);
    trim_leave();
    seek_to_position(save->start_ns);
    gst_element_set_state(player.playbin, playing ? GST_STATE_PLAYING : GST_STATE_PAUSED);
    update_play_icon(playing);
    player.updating_position = TRUE;
    gtk_range_set_range(GTK_RANGE(player.seek_scale), 0, (double)visible_duration() / GST_SECOND);
    gtk_range_set_value(GTK_RANGE(player.seek_scale), 0);
    player.updating_position = FALSE;
    gtk_label_set_text(GTK_LABEL(player.position_label), "00:00");
    update_duration_label(0, visible_duration());
    video_notice(copy ? "Saving clip copy…" : "Replacing original…", TRUE);
    GTask *task = g_task_new(player.window, player.trim_cancel_save, trim_save_done, NULL);
    g_task_set_return_on_cancel(task, FALSE);
    g_task_set_check_cancellable(task, FALSE);
    g_task_set_task_data(task, save, trim_save_free);
    g_task_run_in_thread(task, export_job_wait);
    g_object_unref(task);
}

static void
trim_begin(GtkButton *button, gpointer data)
{
    (void)button;
    (void)data;
    if (player.playbin == NULL || player.playlist == NULL || player.duration_ns <= 0 || player.trim_active || player.trim_saving)
        return;
    if (player.trim_saved) {
        player.saved_action = 1;
        reload_current_at(position_hint(), player.is_playing);
        return;
    }
    finish_seek();
    cancel_hold();
    player.audio_original_rate = player.playback_rate;
    if (!player.audio_only) {
        player.playback_rate = 1.0;
        gtk_range_set_value(GTK_RANGE(player.speed_scale), 1.0);
        apply_effective_rate();
    }
    player.trim_path = g_strdup(g_ptr_array_index(player.playlist, player.current_index));
    if (g_stat(player.trim_path, &player.trim_stat) != 0) {
        g_clear_pointer(&player.trim_path, g_free);
        return;
    }
    GstState state = GST_STATE_NULL;
    gst_element_get_state(player.playbin, &state, NULL, 0);
    player.trim_was_playing = state == GST_STATE_PLAYING;
    player.trim_original_position_ns = player.seek_preview_in_flight || player.seek_queued
        ? (player.seek_queued ? player.queued_seek_ns : (gint64)(player.issued_seek_seconds * GST_SECOND)) : position_hint();
    if (!player.seek_preview_in_flight && !player.seek_queued) query_position(&player.trim_original_position_ns);
    player.trim_position_ns = player.trim_original_position_ns;
    player.trim_start_ns = 0;
    player.trim_end_ns = player.duration_ns;
    player.trim_active = TRUE;
    if (player.audio_only) {
        player.audio_edit_speed = player.audio_original_rate;
        gtk_range_set_value(GTK_RANGE(player.audio_speed_scale), player.audio_edit_speed);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(player.audio_fade_in), 0);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(player.audio_fade_out), 0);
    }
    gtk_widget_set_visible(player.audio_edit_options, player.audio_only);
    gtk_widget_set_visible(player.trim_preview_button, !player.audio_only);
    gtk_widget_set_tooltip_text(player.trim_apply_button, player.audio_only ? "Apply audio trim (Enter)" :
        "Save video copy (Enter) / replace original (Ctrl+Shift+Enter)");
    gtk_widget_set_visible(player.audio_trim_speed_button, player.audio_only);
    gtk_widget_set_tooltip_text(player.trim_volume_button,
        player.audio_only ? "Volume and fade in / out" : "Audio volume");
    player.trim_volume = 1.0;
    gtk_range_set_value(GTK_RANGE(player.trim_volume_scale), 100);
    apply_audio_volume();
    if (!player.audio_only)
        player.trim_tick_id = gtk_widget_add_tick_callback(player.trim_timeline, trim_frame, NULL, NULL);
    char time[32];
    format_trim_time(player.duration_ns, time);
    gtk_label_set_width_chars(GTK_LABEL(player.trim_start_label), strlen(time));
    gtk_label_set_width_chars(GTK_LABEL(player.trim_end_label), strlen(time));
    gtk_label_set_width_chars(GTK_LABEL(player.trim_duration_label), strlen(time) + 10);
    gtk_popover_popdown(GTK_POPOVER(player.settings_popover));
    gtk_popover_popdown(GTK_POPOVER(player.info.popover));
    gtk_popover_popdown(GTK_POPOVER(player.actions_popover));
    gtk_widget_set_visible(player.bottom_bar, FALSE);
    gtk_widget_set_visible(player.trim_bar, TRUE);
    gtk_widget_set_sensitive(player.header.previous_button, FALSE);
    gtk_widget_set_sensitive(player.header.next_button, FALSE);
    update_play_icon(player.trim_was_playing);
    seek_to_position(player.trim_position_ns);
    trim_update();
    gtk_widget_grab_focus(player.video_widget);
    show_controls();
    audio_layout();
    trim_load_thumbnails();
}

static void trim_cancel_clicked(GtkButton *button, gpointer data)
{
    (void)button; (void)data; trim_cancel();
}

static void trim_apply_clicked(GtkButton *button, gpointer data)
{
    (void)button; (void)data; trim_apply(TRUE);
}

static void
trim_volume_changed(GtkRange *range, gpointer data)
{
    (void)data;
    player.trim_volume = round(gtk_range_get_value(range)) / 100.0;
    char text[12];
    g_snprintf(text, sizeof(text), "%d%%", (int)lround(player.trim_volume * 100));
    gtk_label_set_text(GTK_LABEL(player.trim_volume_label), text);
    apply_audio_volume();
    show_controls();
}

static void
trim_timeline_motion(GtkEventControllerMotion *controller, double x, double y, gpointer data)
{
    (void)controller;
    (void)y;
    (void)data;
    player.trim_hover_x = x;
}

static gboolean
trim_timeline_scroll(GtkEventControllerScroll *controller, double dx, double dy, gpointer data)
{
    (void)controller;
    (void)data;
    if (!player.trim_active || player.trim_saving || player.audio_only || player.duration_ns <= 0)
        return GDK_EVENT_PROPAGATE;
    if (player.is_playing) {
        gst_element_set_state(player.playbin, GST_STATE_PAUSED);
        update_play_icon(FALSE);
    }
    int dir = (dy < 0 || dx > 0) ? 1 : -1;
    double span = MAX(1, gtk_widget_get_width(player.trim_timeline) - 40);
    double left = 20 + span * player.trim_start_ns / player.duration_ns;
    double right = 20 + span * player.trim_end_ns / player.duration_ns;
    gint64 minimum = MIN((gint64)(100 * GST_MSECOND), player.duration_ns);
    gint64 step = MAX((gint64)GST_MSECOND, player.frame_duration_ns);
    if (fabs(player.trim_hover_x - left) < 18) {
        gint64 next = player.trim_start_ns;
        if (!frame_neighbor_from_cache(player.trim_start_ns, dir, &next))
            next = player.trim_start_ns + dir * step;
        player.trim_start_ns = CLAMP(next, 0, player.trim_end_ns - minimum);
        frame_precision = TRUE;
        trim_queue_preview(player.trim_start_ns);
        frame_precision = FALSE;
        trim_update();
    } else if (fabs(player.trim_hover_x - right) < 18) {
        gint64 next = player.trim_end_ns;
        if (!frame_neighbor_from_cache(player.trim_end_ns, dir, &next))
            next = player.trim_end_ns + dir * step;
        player.trim_end_ns = CLAMP(next, player.trim_start_ns + minimum, player.duration_ns);
        frame_precision = TRUE;
        trim_queue_preview(MAX(player.trim_start_ns, player.trim_end_ns - step));
        frame_precision = FALSE;
        trim_update();
    } else {
        frame_step(dir);
    }
    show_controls();
    return GDK_EVENT_STOP;
}

static GtkWidget *
build_trim_bar(void)
{
    GtkWidget *bar = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    GtkWidget *strip = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    GtkWidget *times = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_widget_set_halign(times, GTK_ALIGN_CENTER);
    gtk_widget_add_css_class(bar, "viewer-controls");
    gtk_widget_add_css_class(bar, "viewer-trim-controls");
    gtk_widget_set_margin_top(bar, 22);
    gtk_widget_set_margin_bottom(bar, 14);
    gtk_widget_set_margin_start(bar, 22);
    gtk_widget_set_margin_end(bar, 22);
    gtk_widget_set_size_request(bar, 680, -1);
    GtkWidget *cancel = viewer_ui_icon_button("window-close-symbolic", "Cancel trim (Esc)");
    GtkWidget *preview = viewer_ui_icon_button("media-playback-start-symbolic", "Preview clip (Space)");
    player.trim_preview_button = preview;
    player.trim_preview_image = gtk_button_get_child(GTK_BUTTON(preview));
    player.audio_trim_speed_button = build_audio_speed_button();
    gtk_widget_set_visible(player.audio_trim_speed_button, FALSE);
    GtkWidget *apply = viewer_ui_icon_button("object-select-symbolic", "Apply trim (Enter)");
    player.trim_apply_button = apply;
    player.trim_volume_button = viewer_ui_icon_menu_button("audio-volume-high-symbolic", "Audio volume");
    gtk_widget_add_css_class(apply, "viewer-crop-apply");
    g_signal_connect(cancel, "clicked", G_CALLBACK(trim_cancel_clicked), NULL);
    g_signal_connect(preview, "clicked", G_CALLBACK(on_play_clicked), NULL);
    g_signal_connect(apply, "clicked", G_CALLBACK(trim_apply_clicked), NULL);
    player.trim_start_label = gtk_label_new("");
    player.trim_end_label = gtk_label_new("");
    player.trim_duration_label = gtk_label_new("");
    gtk_widget_add_css_class(player.trim_start_label, "viewer-time");
    gtk_widget_add_css_class(player.trim_end_label, "viewer-time");
    gtk_widget_add_css_class(player.trim_duration_label, "viewer-time");
    gtk_label_set_xalign(GTK_LABEL(player.trim_duration_label), 0);
    player.trim_timeline = gtk_drawing_area_new();
    gtk_drawing_area_set_content_width(GTK_DRAWING_AREA(player.trim_timeline), 100);
    gtk_drawing_area_set_content_height(GTK_DRAWING_AREA(player.trim_timeline), 54);
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(player.trim_timeline), trim_draw, NULL, NULL);
    gtk_widget_set_hexpand(player.trim_timeline, TRUE);
    gtk_widget_set_cursor_from_name(player.trim_timeline, "ew-resize");
    gtk_accessible_update_property(GTK_ACCESSIBLE(player.trim_timeline),
                                    GTK_ACCESSIBLE_PROPERTY_LABEL, "Clip bounds",
                                    GTK_ACCESSIBLE_PROPERTY_DESCRIPTION,
                                    "Left handle sets start, right handle sets end", -1);
    GtkEventController *motion = gtk_event_controller_motion_new();
    g_signal_connect(motion, "enter", G_CALLBACK(trim_timeline_motion), NULL);
    g_signal_connect(motion, "motion", G_CALLBACK(trim_timeline_motion), NULL);
    gtk_widget_add_controller(player.trim_timeline, motion);
    GtkEventController *scroll = gtk_event_controller_scroll_new(
        GTK_EVENT_CONTROLLER_SCROLL_BOTH_AXES | GTK_EVENT_CONTROLLER_SCROLL_DISCRETE);
    g_signal_connect(scroll, "scroll", G_CALLBACK(trim_timeline_scroll), NULL);
    gtk_widget_add_controller(player.trim_timeline, scroll);
    GtkGesture *drag = gtk_gesture_drag_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(drag), GDK_BUTTON_PRIMARY);
    g_signal_connect(drag, "drag-begin", G_CALLBACK(trim_drag_begin), NULL);
    g_signal_connect(drag, "drag-update", G_CALLBACK(trim_drag_update), NULL);
    g_signal_connect(drag, "drag-end", G_CALLBACK(trim_drag_end), NULL);
    gtk_widget_add_controller(player.trim_timeline, GTK_EVENT_CONTROLLER(drag));
    GtkEventController *seek_events = gtk_event_controller_legacy_new();
    gtk_event_controller_set_propagation_phase(seek_events, GTK_PHASE_CAPTURE);
    g_signal_connect(seek_events, "event", G_CALLBACK(trim_seek_event), NULL);
    gtk_widget_add_controller(player.trim_timeline, seek_events);
    gtk_box_append(GTK_BOX(strip), cancel);
    gtk_box_append(GTK_BOX(strip), preview);
    gtk_box_append(GTK_BOX(strip), player.audio_trim_speed_button);
    gtk_box_append(GTK_BOX(strip), player.trim_timeline);
    gtk_box_append(GTK_BOX(strip), player.trim_volume_button);
    gtk_box_append(GTK_BOX(strip), apply);
    gtk_box_append(GTK_BOX(times), player.trim_start_label);
    gtk_box_append(GTK_BOX(times), gtk_label_new("→"));
    gtk_box_append(GTK_BOX(times), player.trim_end_label);
    gtk_box_append(GTK_BOX(times), player.trim_duration_label);
    gtk_box_append(GTK_BOX(bar), strip);
    gtk_box_append(GTK_BOX(bar), times);
    GtkWidget *audio = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    gtk_widget_set_margin_top(audio, 10);
    gtk_widget_set_margin_bottom(audio, 10);
    gtk_widget_set_margin_start(audio, 12);
    gtk_widget_set_margin_end(audio, 12);
    player.trim_volume_label = gtk_label_new("100%");
    gtk_widget_add_css_class(player.trim_volume_label, "viewer-volume-value");
    gtk_label_set_width_chars(GTK_LABEL(player.trim_volume_label), 5);
    gtk_label_set_xalign(GTK_LABEL(player.trim_volume_label), 1);
    player.trim_volume_scale = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, 0, 150, 1);
    gtk_scale_set_draw_value(GTK_SCALE(player.trim_volume_scale), FALSE);
    gtk_range_set_value(GTK_RANGE(player.trim_volume_scale), 100);
    gtk_scale_add_mark(GTK_SCALE(player.trim_volume_scale), 100, GTK_POS_BOTTOM, NULL);
    gtk_widget_set_size_request(player.trim_volume_scale, 210, -1);
    gtk_widget_add_css_class(player.trim_volume_scale, "viewer-scale");
    gtk_widget_set_tooltip_text(player.trim_volume_scale, "Output volume · 100% is original");
    gtk_accessible_update_property(GTK_ACCESSIBLE(player.trim_volume_scale),
                                   GTK_ACCESSIBLE_PROPERTY_LABEL, "Output volume", -1);
    g_signal_connect(player.trim_volume_scale, "value-changed", G_CALLBACK(trim_volume_changed), NULL);
    gtk_box_append(GTK_BOX(audio), player.trim_volume_scale);
    gtk_box_append(GTK_BOX(audio), player.trim_volume_label);
    player.trim_volume_popover = gtk_popover_new();
    gtk_widget_add_css_class(player.trim_volume_popover, "viewer-popover");
    gtk_popover_set_position(GTK_POPOVER(player.trim_volume_popover), GTK_POS_TOP);
    GtkWidget *options = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_box_append(GTK_BOX(options), audio);
    player.audio_edit_options = build_audio_edit_options();
    gtk_widget_set_visible(player.audio_edit_options, FALSE);
    gtk_box_append(GTK_BOX(options), player.audio_edit_options);
    gtk_popover_set_child(GTK_POPOVER(player.trim_volume_popover), options);
    viewer_ui_watch_popover_focus(player.trim_volume_popover);
    gtk_menu_button_set_popover(GTK_MENU_BUTTON(player.trim_volume_button), player.trim_volume_popover);
    gtk_widget_set_visible(bar, FALSE);
    return bar;
}


