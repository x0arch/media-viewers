typedef struct {
    char *path;
    gint64 position_ns;
    gint64 frame_duration_ns;
    gboolean audio_only;
    guint serial;
    GdkTexture *fallback_texture;
} FrameCopyRequest;

static void
frame_copy_request_free(gpointer data)
{
    FrameCopyRequest *request = data;
    g_clear_object(&request->fallback_texture);
    g_free(request->path);
    g_free(request);
}

static void
frame_copy_cancel_process(GCancellable *cancel, gpointer data)
{
    (void)cancel;
    g_subprocess_force_exit(G_SUBPROCESS(data));
}

static void
frame_copy_reset(void)
{
    player.frame_copy_serial++;
    if (player.frame_copy_notice_id != 0) {
        g_source_remove(player.frame_copy_notice_id);
        player.frame_copy_notice_id = 0;
    }
    if (player.frame_copy_notice_shown) {
        player.frame_copy_notice_shown = FALSE;
        if (player.notice_revealer != NULL)
            gtk_revealer_set_reveal_child(GTK_REVEALER(player.notice_revealer), FALSE);
    }
    if (player.frame_copy_cancel != NULL)
        g_cancellable_cancel(player.frame_copy_cancel);
    g_clear_object(&player.frame_copy_cancel);
}

static GBytes *
frame_copy_texture_to_png(GdkTexture *texture, GError **error)
{
    GBytes *png = gdk_texture_save_to_png_bytes(texture);
    if (png == NULL)
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                            "Failed to encode cover art");
    return png;
}

static gboolean
frame_copy_run_ffmpeg(const char *const *args,
                      GCancellable *cancel,
                      GBytes **output,
                      char **error_message,
                      GError **error)
{
    if (g_cancellable_set_error_if_cancelled(cancel, error))
        return FALSE;
    GSubprocess *process = g_subprocess_newv(
        args, G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_PIPE, error);
    if (process == NULL)
        return FALSE;
    gulong handler = g_cancellable_connect(
        cancel, G_CALLBACK(frame_copy_cancel_process),
        g_object_ref(process), g_object_unref);
    GBytes *stdout_bytes = NULL;
    GBytes *stderr_bytes = NULL;
    gboolean ok = g_subprocess_communicate(process, NULL, cancel,
                                           &stdout_bytes, &stderr_bytes, error);
    if (!ok) {
        g_subprocess_force_exit(process);
        g_subprocess_wait(process, NULL, NULL);
    }
    if (handler != 0)
        g_cancellable_disconnect(cancel, handler);
    if (ok && g_cancellable_set_error_if_cancelled(cancel, error))
        ok = FALSE;
    if (ok && !g_subprocess_get_successful(process)) {
        if (error_message != NULL && *error_message == NULL && stderr_bytes != NULL) {
            gsize len = 0;
            const char *raw = g_bytes_get_data(stderr_bytes, &len);
            if (len > 0)
                *error_message = g_strstrip(g_strndup(raw, MIN(len, (gsize)512)));
        }
        ok = FALSE;
    }
    g_clear_pointer(&stderr_bytes, g_bytes_unref);
    g_object_unref(process);
    if (ok && stdout_bytes != NULL && g_bytes_get_size(stdout_bytes) > 0) {
        *output = stdout_bytes;
        return TRUE;
    }
    g_clear_pointer(&stdout_bytes, g_bytes_unref);
    return FALSE;
}

static void
frame_copy_worker(GTask *task, gpointer source, gpointer data, GCancellable *cancel)
{
    (void)source;
    FrameCopyRequest *request = data;
    GError *error = NULL;
    GBytes *extracted = NULL;
    GBytes *png = NULL;
    char *ffmpeg_err = NULL;

    if (request->audio_only) {
        const char *args_png[] = {
            "ffmpeg", "-hide_banner", "-loglevel", "error", "-nostdin",
            "-threads", "1", "-i", request->path,
            "-map", "0:v:0", "-an", "-sn", "-dn", "-frames:v", "1",
            "-f", "image2pipe", "-c:v", "png", "pipe:1", NULL
        };
        frame_copy_run_ffmpeg(args_png, cancel, &extracted, &ffmpeg_err, &error);
        if (extracted != NULL) {
            png = g_steal_pointer(&extracted);
        } else if (error == NULL || g_error_matches(error, G_SPAWN_ERROR, G_SPAWN_ERROR_NOENT)) {
            if (request->fallback_texture != NULL) {
                g_clear_error(&error);
                png = frame_copy_texture_to_png(request->fallback_texture, &error);
            } else if (error == NULL) {
                g_set_error_literal(&error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND, "Track has no embedded cover");
            }
        }
    } else {
        gint64 eps = MIN(request->frame_duration_ns / 4, 2 * GST_MSECOND);
        gint64 target_ns = request->position_ns > eps ? request->position_ns - eps : 0;
        double target_seconds = (double)target_ns / GST_SECOND;
        char time_str[G_ASCII_DTOSTR_BUF_SIZE];
        g_ascii_dtostr(time_str, sizeof(time_str), target_seconds);
        const char *primary[] = {
            "ffmpeg", "-hide_banner", "-loglevel", "error", "-nostdin",
            "-threads", "2", "-ss", time_str, "-i", request->path,
            "-map", "0:v:0", "-an", "-sn", "-dn", "-frames:v", "1",
            "-pix_fmt", "rgb24", "-f", "image2pipe", "-c:v", "png", "pipe:1", NULL
        };
        if (!frame_copy_run_ffmpeg(primary, cancel, &extracted, &ffmpeg_err, &error) &&
            error == NULL && target_seconds > 0.0) {
            if (target_seconds <= 5.0) {
                const char *accurate[] = {
                    "ffmpeg", "-hide_banner", "-loglevel", "error", "-nostdin",
                    "-threads", "2", "-i", request->path, "-ss", time_str,
                    "-map", "0:v:0", "-an", "-sn", "-dn", "-frames:v", "1",
                    "-pix_fmt", "rgb24", "-f", "image2pipe", "-c:v", "png", "pipe:1", NULL
                };
                frame_copy_run_ffmpeg(accurate, cancel, &extracted, &ffmpeg_err, &error);
            }
            if (extracted == NULL && error == NULL) {
                const char *tail[] = {
                    "ffmpeg", "-hide_banner", "-loglevel", "error", "-nostdin",
                    "-threads", "2", "-sseof", "-1.0", "-i", request->path,
                    "-map", "0:v:0", "-an", "-sn", "-dn", "-frames:v", "1",
                    "-pix_fmt", "rgb24", "-f", "image2pipe", "-c:v", "png", "pipe:1", NULL
                };
                frame_copy_run_ffmpeg(tail, cancel, &extracted, &ffmpeg_err, &error);
            }
            if (extracted == NULL && error == NULL) {
                const char *first[] = {
                    "ffmpeg", "-hide_banner", "-loglevel", "error", "-nostdin",
                    "-threads", "2", "-i", request->path,
                    "-map", "0:v:0", "-an", "-sn", "-dn", "-frames:v", "1",
                    "-pix_fmt", "rgb24", "-f", "image2pipe", "-c:v", "png", "pipe:1", NULL
                };
                frame_copy_run_ffmpeg(first, cancel, &extracted, &ffmpeg_err, &error);
            }
        }
        if (extracted != NULL) {
            png = g_steal_pointer(&extracted);
        } else if (error == NULL) {
            g_set_error_literal(&error, G_IO_ERROR, G_IO_ERROR_FAILED,
                                ffmpeg_err != NULL && *ffmpeg_err != '\0'
                                    ? ffmpeg_err : "Failed to copy frame");
        }
    }

    g_clear_pointer(&extracted, g_bytes_unref);
    g_free(ffmpeg_err);
    if (png != NULL && g_cancellable_set_error_if_cancelled(cancel, &error))
        g_clear_pointer(&png, g_bytes_unref);
    if (png != NULL)
        g_task_return_pointer(task, png, (GDestroyNotify)g_bytes_unref);
    else
        g_task_return_error(task, error);
}

static gboolean
frame_copy_delayed_notice(gpointer data)
{
    guint serial = GPOINTER_TO_UINT(data);
    player.frame_copy_notice_id = 0;
    if (player.playbin != NULL && serial == player.frame_copy_serial) {
        player.frame_copy_notice_shown = TRUE;
        video_notice(player.audio_only ? "Copying cover…" : "Copying frame…", TRUE);
    }
    return G_SOURCE_REMOVE;
}

static void
frame_copy_done(GObject *object, GAsyncResult *result, gpointer data)
{
    (void)object;
    (void)data;
    FrameCopyRequest *request = g_task_get_task_data(G_TASK(result));
    GError *error = NULL;
    GBytes *png = g_task_propagate_pointer(G_TASK(result), &error);
    if (player.playbin != NULL && player.window != NULL &&
        request->serial == player.frame_copy_serial) {
        if (player.frame_copy_notice_id != 0) {
            g_source_remove(player.frame_copy_notice_id);
            player.frame_copy_notice_id = 0;
        }
        player.frame_copy_notice_shown = FALSE;
        g_clear_object(&player.frame_copy_cancel);
        if (png != NULL) {
            GdkClipboard *clipboard = gtk_widget_get_clipboard(player.window);
            GdkContentProvider *provider = gdk_content_provider_new_for_bytes("image/png", png);
            gboolean ok = gdk_clipboard_set_content(clipboard, provider);
            g_object_unref(provider);
            if (ok) {
                video_notice(request->audio_only ? "Cover copied" : "Frame copied", FALSE);
                if (player.notice_id != 0) g_source_remove(player.notice_id);
                player.notice_id = g_timeout_add(1800, hide_notice, NULL);
            } else {
                video_notice(request->audio_only ? "Failed to copy cover"
                                                 : "Failed to copy frame", FALSE);
            }
        } else if (error != NULL && !g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED)) {
            video_notice(error->message, FALSE);
        }
    }
    g_clear_pointer(&png, g_bytes_unref);
    g_clear_error(&error);
}

static void
copy_current_frame(void)
{
    if (player.playbin == NULL || player.window == NULL || player.playlist == NULL ||
        player.current_index >= player.playlist->len || player.status_visible)
        return;
    const char *source_path = g_ptr_array_index(player.playlist, player.current_index);
    if (source_path == NULL || *source_path == '\0')
        return;
    frame_copy_reset();

    gint64 position = player.reload_seek_pending ? player.reload_position_ns : position_hint();
    if (player.trim_active && player.trim_preview_id != 0)
        position = player.trim_preview_target_ns;
    else if (player.seek_preview_in_flight || player.seek_queued)
        position = player.seek_queued ? player.queued_seek_ns : (gint64)(player.issued_seek_seconds * GST_SECOND);
    else if (!player.reload_seek_pending)
        query_position(&position);

    gint64 duration = player.video_duration_ns > 0 ? player.video_duration_ns : player.duration_ns;
    gint64 frame = MAX((gint64)GST_MSECOND, player.frame_duration_ns);
    if (player.trim_applied) {
        gint64 max_pos = MAX(player.applied_start_ns, player.applied_end_ns - frame - GST_MSECOND);
        position = CLAMP(position, player.applied_start_ns, max_pos);
    } else if (player.trim_active) {
        gint64 max_pos = MAX(player.trim_start_ns, player.trim_end_ns - frame - GST_MSECOND);
        position = CLAMP(position, player.trim_start_ns, max_pos);
    } else if (duration > 0) {
        gint64 max_pos = MAX((gint64)0, duration - frame - GST_MSECOND);
        if (player.at_eos || position > max_pos)
            position = max_pos;
    }
    position = MAX((gint64)0, position);

    FrameCopyRequest *request = g_new0(FrameCopyRequest, 1);
    request->path = viewer_ui_safe_path(source_path);
    request->position_ns = position;
    request->frame_duration_ns = frame;
    request->audio_only = player.audio_only;
    request->serial = player.frame_copy_serial;
    if (player.audio_only && player.audio_picture != NULL &&
        gtk_widget_get_visible(player.audio_picture)) {
        GdkPaintable *paintable = gtk_picture_get_paintable(GTK_PICTURE(player.audio_picture));
        if (GDK_IS_TEXTURE(paintable))
            request->fallback_texture = g_object_ref(GDK_TEXTURE(paintable));
    }

    player.frame_copy_cancel = g_cancellable_new();
    player.frame_copy_notice_id = g_timeout_add(250, frame_copy_delayed_notice,
                                                GUINT_TO_POINTER(request->serial));
    GTask *task = g_task_new(NULL, player.frame_copy_cancel, frame_copy_done, NULL);
    g_task_set_task_data(task, request, frame_copy_request_free);
    g_task_run_in_thread(task, frame_copy_worker);
    g_object_unref(task);
}
