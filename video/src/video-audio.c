/* Static music view and short-lived metadata/export jobs. No video sink is
 * created for audio; the existing playback clock and transport are shared. */
typedef struct {
    char *path, *directory, *cover;
    guint serial;
    GKeyFile *info;
    GdkPixbuf *picture;
    GStatBuf stat;
} AudioMetadata;

/* Only the current track and a few neighbours live in memory. All cache access
 * is on the GTK thread; workers own separate requests until completion. */
static GQueue audio_metadata_cache = G_QUEUE_INIT;
static GCancellable *audio_prefetch_cancel;
static char *audio_prefetch_path;
static char *audio_displayed_path;

static char *audio_helper(void)
{
    const char *override = g_getenv("VIDEO_AUDIO_HELPER");
    if (override && *override) return g_strdup(override);
    char *exe = g_file_read_link("/proc/self/exe", NULL);
    if (exe) {
        char *dir = g_path_get_dirname(exe);
        g_free(exe);
        char *repo_helper = g_build_filename(dir, "tools", "video-audio.py", NULL);
        if (g_file_test(repo_helper, G_FILE_TEST_IS_EXECUTABLE)) { g_free(dir); return repo_helper; }
        g_free(repo_helper);
        char *sib_helper = g_build_filename(dir, "video-audio", NULL);
        g_free(dir);
        if (g_file_test(sib_helper, G_FILE_TEST_IS_EXECUTABLE)) return sib_helper;
        g_free(sib_helper);
    }
#ifdef VIDEO_LIBEXECDIR
    char *installed = g_build_filename(VIDEO_LIBEXECDIR, "video-audio", NULL);
    if (g_file_test(installed, G_FILE_TEST_IS_EXECUTABLE)) return installed;
    g_free(installed);
#endif
    return g_build_filename(g_get_home_dir(), ".local", "libexec", "video-audio", NULL);
}

static void audio_process_cancelled(GCancellable *cancel, gpointer data)
{
    (void)cancel;
    /* The helper forwards termination to its FFmpeg child before exiting. */
    g_subprocess_send_signal(G_SUBPROCESS(data), SIGTERM);
}

static gboolean audio_run(const char *const *args, GCancellable *cancel, GBytes **output, GError **error)
{
    if (g_cancellable_set_error_if_cancelled(cancel, error)) return FALSE;
    GSubprocess *process = g_subprocess_newv(args, G_SUBPROCESS_FLAGS_STDERR_PIPE |
        (output ? G_SUBPROCESS_FLAGS_STDOUT_PIPE : G_SUBPROCESS_FLAGS_STDOUT_SILENCE), error);
    if (!process) return FALSE;
    gulong id = g_cancellable_connect(cancel, G_CALLBACK(audio_process_cancelled), g_object_ref(process), g_object_unref);
    GBytes *messages = NULL;
    gboolean ok = g_subprocess_communicate(process, NULL, NULL, output, &messages, error);
    if (id) g_cancellable_disconnect(cancel, id);
    if (ok && g_cancellable_set_error_if_cancelled(cancel, error)) ok = FALSE;
    if (ok && !g_subprocess_get_successful(process)) {
        gsize size = 0;
        const char *raw = messages ? g_bytes_get_data(messages, &size) : "";
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED, "Failed to process track: %.*s", (int)MIN(size, 900), raw);
        ok = FALSE;
    }
    g_clear_pointer(&messages, g_bytes_unref);
    g_object_unref(process);
    return ok;
}

static void audio_metadata_free(gpointer data)
{
    AudioMetadata *request = data;
    if (request->cover) g_remove(request->cover);
    if (request->directory) g_rmdir(request->directory);
    g_clear_pointer(&request->info, g_key_file_unref);
    g_clear_object(&request->picture);
    g_free(request->path); g_free(request->cover); g_free(request->directory); g_free(request);
}

static void audio_metadata_worker(GTask *task, gpointer object, gpointer data, GCancellable *cancel)
{
    (void)object;
    AudioMetadata *request = data;
    GError *error = NULL;
    if (g_stat(request->path, &request->stat) != 0) {
        g_task_return_new_error(task, G_IO_ERROR, G_IO_ERROR_NOT_FOUND, "Track unavailable");
        return;
    }
    request->directory = g_dir_make_tmp("video-cover-XXXXXX", &error);
    if (!request->directory) { g_task_return_error(task, error); return; }
    g_chmod(request->directory, 0700);
    request->cover = g_build_filename(request->directory, "cover.jpg", NULL);
    char *helper = audio_helper();
    const char *args[] = {helper, "inspect", request->path, request->cover, NULL};
    GBytes *bytes = NULL;
    gboolean ok = audio_run(args, cancel, &bytes, &error);
    if (ok) {
        gsize size = 0;
        const char *text = g_bytes_get_data(bytes, &size);
        request->info = g_key_file_new();
        ok = g_key_file_load_from_data(request->info, text, size, G_KEY_FILE_NONE, &error);
        if (ok && g_key_file_get_boolean(request->info, "Audio", "cover", NULL))
            request->picture = gdk_pixbuf_new_from_file_at_scale(request->cover, 512, 512, TRUE, NULL);
    }
    g_clear_pointer(&bytes, g_bytes_unref); g_free(helper);
    if (ok) g_task_return_boolean(task, TRUE);
    else g_task_return_error(task, error);
}

static void audio_set_actions_sensitive(void)
{
    gboolean idle = !player.trim_active && !player.trim_saving;
    gtk_widget_set_sensitive(player.audio_settings_cover, idle && player.audio_cover_editable);
    gtk_widget_set_sensitive(player.trim_action, idle && (!player.audio_only || player.audio_editable));
}

static AudioMetadata *audio_cached_metadata(const char *path)
{
    GStatBuf current;
    if (g_stat(path, &current)) return NULL;
    for (GList *link = audio_metadata_cache.head; link; link = link->next) {
        AudioMetadata *item = link->data;
        if (!g_str_equal(item->path, path)) continue;
        if (!resume_same_file(&item->stat, &current)) {
            g_queue_delete_link(&audio_metadata_cache, link);
            audio_metadata_free(item);
            return NULL;
        }
        g_queue_unlink(&audio_metadata_cache, link);
        g_queue_push_head_link(&audio_metadata_cache, link);
        return item;
    }
    return NULL;
}

static void audio_cache_metadata(AudioMetadata *request)
{
    for (GList *link = audio_metadata_cache.head; link; link = link->next) {
        AudioMetadata *item = link->data;
        if (!g_str_equal(item->path, request->path)) continue;
        g_queue_delete_link(&audio_metadata_cache, link);
        audio_metadata_free(item);
        break;
    }
    AudioMetadata *item = g_new0(AudioMetadata, 1);
    item->path = g_strdup(request->path);
    item->stat = request->stat;
    item->info = g_key_file_ref(request->info);
    if (request->picture) item->picture = g_object_ref(request->picture);
    g_queue_push_head(&audio_metadata_cache, item);
    while (audio_metadata_cache.length > 5)
        audio_metadata_free(g_queue_pop_tail(&audio_metadata_cache));
}

static void audio_apply_metadata(AudioMetadata *request)
{
    gboolean audio = g_key_file_get_boolean(request->info, "Audio", "audio", NULL);
    if (!audio) {
        g_free(player.audio_probed_path);
        player.audio_probed_path = g_strdup(request->path);
        player.audio_probed_only = FALSE;
        reload_current_at(position_hint(), player.is_playing || player.duration_ns == 0);
        return;
    }
    g_free(audio_displayed_path);
    audio_displayed_path = g_strdup(request->path);
    char *title = g_key_file_get_string(request->info, "Audio", "title", NULL);
    char *artist = g_key_file_get_string(request->info, "Audio", "artist", NULL);
    char *album = g_key_file_get_string(request->info, "Audio", "album", NULL);
    if (title && *title) {
        gtk_label_set_text(GTK_LABEL(player.audio_title), title);
    } else {
        char *fallback = g_path_get_basename(request->path);
        char *dot = strrchr(fallback, '.');
        if (dot && dot != fallback) *dot = '\0';
        gtk_label_set_text(GTK_LABEL(player.audio_title), fallback);
        g_free(fallback);
    }
    char *subtitle = artist && *artist && album && *album ? g_strdup_printf("%s · %s", artist, album) :
                     artist && *artist ? g_strdup(artist) : album && *album ? g_strdup(album) : g_strdup("Audio Track");
    gtk_label_set_text(GTK_LABEL(player.audio_subtitle), subtitle);
    g_free(subtitle); g_free(title); g_free(artist); g_free(album);
    g_free(player.audio_codec);
    player.audio_codec = g_key_file_get_string(request->info, "Audio", "codec", NULL);
    player.audio_sample_rate = g_key_file_get_integer(request->info, "Audio", "sample-rate", NULL);
    player.audio_channels = g_key_file_get_integer(request->info, "Audio", "channels", NULL);
    player.audio_editable = g_key_file_get_boolean(request->info, "Audio", "editable", NULL);
    player.audio_cover_editable = g_key_file_get_boolean(request->info, "Audio", "cover-editable", NULL);
    GdkTexture *texture = NULL;
    if (request->picture) {
        GBytes *pixels = gdk_pixbuf_read_pixel_bytes(request->picture);
        texture = gdk_memory_texture_new(gdk_pixbuf_get_width(request->picture), gdk_pixbuf_get_height(request->picture),
            gdk_pixbuf_get_has_alpha(request->picture) ? GDK_MEMORY_R8G8B8A8 : GDK_MEMORY_R8G8B8,
            pixels, gdk_pixbuf_get_rowstride(request->picture));
        g_bytes_unref(pixels);
    }
    gtk_picture_set_paintable(GTK_PICTURE(player.audio_picture), texture ? GDK_PAINTABLE(texture) : NULL);
    g_clear_object(&texture);
    gtk_widget_set_visible(player.audio_placeholder, request->picture == NULL);
    gtk_widget_set_visible(player.audio_picture, request->picture != NULL);
    audio_set_actions_sensitive();
    update_info();
}

static gboolean audio_metadata_current(AudioMetadata *request)
{
    GStatBuf current;
    return player.playbin && player.audio_only && player.playlist && player.playlist->len &&
        g_str_equal(request->path, g_ptr_array_index(player.playlist, player.current_index)) &&
        g_stat(request->path, &current) == 0 && resume_same_file(&request->stat, &current);
}

static void audio_metadata_done(GObject *object, GAsyncResult *result, gpointer data)
{
    (void)object; (void)data;
    AudioMetadata *request = g_task_get_task_data(G_TASK(result));
    GError *error = NULL;
    gboolean ok = g_task_propagate_boolean(G_TASK(result), &error);
    if (player.playbin && request->serial == player.audio_metadata_serial) {
        if (ok && audio_metadata_current(request)) {
            audio_cache_metadata(request);
            audio_apply_metadata(request);
            audio_prefetch_neighbors();
        } else if (!ok && !g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
            video_notice(error ? error->message : "Failed to read track metadata", FALSE);
    }
    g_clear_error(&error);
}

static void audio_prefetch_done(GObject *object, GAsyncResult *result, gpointer data)
{
    (void)object; (void)data;
    AudioMetadata *request = g_task_get_task_data(G_TASK(result));
    gboolean ok = g_task_propagate_boolean(G_TASK(result), NULL);
    /* Shutdown or a newer job must not revive an old prefetch chain. */
    if (g_task_get_cancellable(G_TASK(result)) != audio_prefetch_cancel) return;
    g_clear_object(&audio_prefetch_cancel);
    g_clear_pointer(&audio_prefetch_path, g_free);
    if (!player.playbin) return;
    if (ok) {
        audio_cache_metadata(request);
        if (audio_metadata_current(request)) audio_apply_metadata(request);
        else if (player.audio_only && player.playlist && player.playlist->len &&
                 g_str_equal(request->path, g_ptr_array_index(player.playlist, player.current_index)))
            audio_load_metadata(request->path);
        audio_prefetch_neighbors();
    }
}

static void audio_prefetch_neighbors(void)
{
    if (!player.playbin || !player.audio_only || !player.playlist || audio_prefetch_cancel) return;
    const int offsets[] = {1, -1};
    for (guint i = 0; i < G_N_ELEMENTS(offsets); i++) {
        int index = (int)player.current_index + offsets[i];
        if (index < 0 || index >= (int)player.playlist->len) continue;
        const char *path = g_ptr_array_index(player.playlist, index);
        if (!is_audio_path(path) || audio_cached_metadata(path)) continue;
        audio_prefetch_cancel = g_cancellable_new();
        audio_prefetch_path = g_strdup(path);
        AudioMetadata *request = g_new0(AudioMetadata, 1);
        request->path = g_strdup(path);
        GTask *task = g_task_new(NULL, audio_prefetch_cancel, audio_prefetch_done, NULL);
        g_task_set_priority(task, G_PRIORITY_LOW);
        g_task_set_task_data(task, request, audio_metadata_free);
        g_task_run_in_thread(task, audio_metadata_worker);
        g_object_unref(task);
        break;
    }
}

static void audio_load_metadata(const char *path)
{
    if (player.audio_metadata_cancel) g_cancellable_cancel(player.audio_metadata_cancel);
    g_clear_object(&player.audio_metadata_cancel);
    player.audio_metadata_serial++;
    gboolean keep_display = player.audio_only && audio_displayed_path != NULL &&
                            g_str_equal(audio_displayed_path, path);
    if (!keep_display) {
        g_clear_pointer(&player.audio_codec, g_free);
        player.audio_sample_rate = player.audio_channels = 0;
    }
    player.audio_editable = player.audio_cover_editable = FALSE;
    AudioMetadata *cached = player.audio_only ? audio_cached_metadata(path) : NULL;
    if (cached) {
        audio_apply_metadata(cached);
        audio_prefetch_neighbors();
        return;
    }
    if (!keep_display) {
        g_clear_pointer(&audio_displayed_path, g_free);
        gtk_picture_set_paintable(GTK_PICTURE(player.audio_picture), NULL);
        gtk_widget_set_visible(player.audio_picture, FALSE);
        gtk_widget_set_visible(player.audio_placeholder, TRUE);
    }
    audio_set_actions_sensitive();
    if (!player.audio_only) return;
    if (!keep_display) {
        audio_displayed_path = g_strdup(path);
        char *title = g_path_get_basename(path);
        char *dot = strrchr(title, '.');
        if (dot && dot != title) *dot = '\0';
        gtk_label_set_text(GTK_LABEL(player.audio_title), title);
        gtk_label_set_text(GTK_LABEL(player.audio_subtitle), "Audio Track");
        g_free(title);
    }
    if (g_strcmp0(audio_prefetch_path, path) == 0) return;
    player.audio_metadata_cancel = g_cancellable_new();
    AudioMetadata *request = g_new0(AudioMetadata, 1);
    request->path = g_strdup(path);
    request->serial = player.audio_metadata_serial;
    GTask *task = g_task_new(NULL, player.audio_metadata_cancel, audio_metadata_done, NULL);
    g_task_set_task_data(task, request, audio_metadata_free);
    g_task_run_in_thread(task, audio_metadata_worker);
    g_object_unref(task);
}

static void audio_set_mode(gboolean audio)
{
    gboolean changed = player.audio_only != audio;
    player.audio_only = audio;
    gtk_widget_set_visible(player.transition_picture, !audio);
    player.loop = audio ? player.audio_loop : player.video_loop;
    gtk_switch_set_active(GTK_SWITCH(player.loop_switch), player.loop);
    gtk_widget_set_visible(gtk_widget_get_parent(player.remember_switch), !audio);
    resume_update_timer();
    if (audio && changed) {
        /* On Hyprland an unnecessary post-map unset request can itself leave
         * a tiled window in the client-maximized state. Initial audio windows
         * are already windowed, so only request a state change when needed. */
        if (gtk_window_is_fullscreen(GTK_WINDOW(player.window)))
            gtk_window_unfullscreen(GTK_WINDOW(player.window));
        if (gtk_window_is_maximized(GTK_WINDOW(player.window)))
            gtk_window_unmaximize(GTK_WINDOW(player.window));
        if (changed) gtk_window_set_default_size(GTK_WINDOW(player.window), 840, 720);
    } else if (changed && !audio) {
        gtk_window_maximize(GTK_WINDOW(player.window));
        if (player.fullscreen) gtk_window_fullscreen(GTK_WINDOW(player.window));
    }
    gtk_widget_set_visible(player.audio_view, audio && !player.status_visible);
    gtk_widget_set_opacity(player.video_widget,
        audio || player.video_frame_pending || transition_frame_held() ? 0 : 1);
    if (player.crop_button) gtk_widget_set_visible(player.crop_button, !audio);
    gtk_widget_set_visible(player.audio_settings_cover, audio);
    gtk_label_set_text(GTK_LABEL(player.trim_action_label), audio ? "Edit track" : "Trim video");
    gtk_label_set_text(GTK_LABEL(player.loop_label), audio ? "Repeat track" : "Repeat video");
    gtk_label_set_text(GTK_LABEL(player.actions_heading), audio ? "Track Actions" : "Video Actions");
    if (audio) {
        gtk_picture_set_paintable(GTK_PICTURE(player.transition_picture), NULL);
    } else {
        g_clear_pointer(&audio_displayed_path, g_free);
    }
    audio_layout();
}

static gboolean audio_detected_reload(gpointer data)
{
    (void)data;
    if (player.playbin && player.playlist && player.playlist->len &&
        g_strcmp0(player.audio_probed_path, g_ptr_array_index(player.playlist, player.current_index)) == 0)
        reload_current_at(position_hint(), player.is_playing || player.duration_ns == 0);
    return G_SOURCE_REMOVE;
}

static void audio_detect_streams(void)
{
    if (player.audio_only || !player.playlist || !player.playlist->len) return;
    const char *path = g_ptr_array_index(player.playlist, player.current_index);
    if (g_strcmp0(player.audio_probed_path, path) == 0) return;
    gint video = 0, audio = 0;
    g_object_get(player.playbin, "n-video", &video, "n-audio", &audio, NULL);
    if (!video && audio) {
        g_free(player.audio_probed_path);
        player.audio_probed_path = g_strdup(path);
        player.audio_probed_only = TRUE;
        g_idle_add(audio_detected_reload, NULL);
    }
}

static void audio_layout(void)
{
    if (!player.audio_view || !player.audio_only) return;
    int width = gtk_widget_get_width(player.overlay), height = gtk_widget_get_height(player.overlay);
    if (width <= 0 || height <= 0) return;
    int reserve = player.trim_active ? 360 : 300;
    int size = MAX(48, MIN(400, MIN(width - 64, height - reserve)));
    gtk_widget_set_size_request(player.audio_art, size, size);
    gtk_widget_set_size_request(player.audio_details, MAX(64, MIN(480, width - 40)), -1);
    gtk_widget_set_margin_top(player.audio_details, (height + size) / 2 + 20);
    gtk_widget_set_visible(player.audio_details, height >= 340);
    audio_set_actions_sensitive();
}

static void audio_placeholder_draw(GtkDrawingArea *area, cairo_t *cr, int width, int height, gpointer data)
{
    (void)area; (void)data;
    double size = MIN(width, height), x = width / 2.0, y = height / 2.0;
    cairo_set_source_rgb(cr, .10, .10, .10);
    cairo_arc(cr, x, y, size * .35, 0, 2 * G_PI); cairo_fill(cr);
    cairo_set_line_width(cr, MAX(1, size / 400.0));
    for (int i = 0; i < 10; i++) {
        cairo_set_source_rgba(cr, 1, 1, 1, i % 3 == 0 ? .11 : .045);
        cairo_arc(cr, x, y, size * (.20 + i * .016), 0, 2 * G_PI); cairo_stroke(cr);
    }
    cairo_set_source_rgb(cr, .68, .68, .68);
    cairo_arc(cr, x, y, size * .13, 0, 2 * G_PI); cairo_fill(cr);
    cairo_set_source_rgb(cr, .18, .18, .18);
    cairo_arc(cr, x, y, size * .027, 0, 2 * G_PI); cairo_fill(cr);
    cairo_set_source_rgba(cr, 1, 1, 1, .16);
    cairo_arc(cr, x, y, size * .355, 0, 2 * G_PI); cairo_stroke(cr);
}

static GtkWidget *build_audio_view(void)
{
    static const char css[] =
        ".video-audio-art { background: linear-gradient(145deg, #303030, #202020); border-radius: 20px; border: 1px solid rgba(255,255,255,.12); }"
        ".video-audio-title { color: #eee; font-size: 22px; font-weight: 650; }"
        ".video-audio-subtitle { color: #aaa; font-size: 13px; }"
        ".video-audio-options { padding: 0 12px 12px; color: #ddd; }"
        ".video-audio-options spinbutton { color: #eee; background: rgba(255,255,255,.06); border-radius: 9px; }";
    GtkCssProvider *provider = gtk_css_provider_new();
    gtk_css_provider_load_from_string(provider, css);
    gtk_style_context_add_provider_for_display(gdk_display_get_default(), GTK_STYLE_PROVIDER(provider), GTK_STYLE_PROVIDER_PRIORITY_USER + 11);
    g_object_unref(provider);
    GtkWidget *view = gtk_overlay_new();
    gtk_widget_set_hexpand(view, TRUE); gtk_widget_set_vexpand(view, TRUE);
    GtkWidget *background = gtk_drawing_area_new();
    gtk_widget_set_hexpand(background, TRUE); gtk_widget_set_vexpand(background, TRUE);
    gtk_overlay_set_child(GTK_OVERLAY(view), background);
    GtkGesture *click = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(click), GDK_BUTTON_PRIMARY);
    g_signal_connect(click, "pressed", G_CALLBACK(on_video_pressed), NULL);
    gtk_widget_add_controller(background, GTK_EVENT_CONTROLLER(click));
    GtkEventController *buttons = gtk_event_controller_legacy_new();
    gtk_event_controller_set_propagation_phase(buttons, GTK_PHASE_CAPTURE);
    g_signal_connect(buttons, "event", G_CALLBACK(on_video_button_event), NULL);
    gtk_widget_add_controller(background, buttons);
    player.audio_art = gtk_overlay_new();
    gtk_widget_set_halign(player.audio_art, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(player.audio_art, GTK_ALIGN_CENTER);
    gtk_widget_set_overflow(player.audio_art, GTK_OVERFLOW_HIDDEN);
    gtk_widget_add_css_class(player.audio_art, "video-audio-art");
    gtk_widget_set_can_target(player.audio_art, FALSE);
    player.audio_placeholder = gtk_drawing_area_new();
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(player.audio_placeholder), audio_placeholder_draw, NULL, NULL);
    gtk_widget_set_hexpand(player.audio_placeholder, TRUE); gtk_widget_set_vexpand(player.audio_placeholder, TRUE);
    gtk_overlay_set_child(GTK_OVERLAY(player.audio_art), player.audio_placeholder);
    player.audio_picture = gtk_picture_new();
    gtk_picture_set_content_fit(GTK_PICTURE(player.audio_picture), GTK_CONTENT_FIT_CONTAIN);
    gtk_picture_set_can_shrink(GTK_PICTURE(player.audio_picture), TRUE);
    gtk_widget_set_hexpand(player.audio_picture, TRUE); gtk_widget_set_vexpand(player.audio_picture, TRUE);
    gtk_overlay_add_overlay(GTK_OVERLAY(player.audio_art), player.audio_picture);
    gtk_overlay_add_overlay(GTK_OVERLAY(view), player.audio_art);
    player.audio_details = gtk_box_new(GTK_ORIENTATION_VERTICAL, 7);
    gtk_widget_set_halign(player.audio_details, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(player.audio_details, GTK_ALIGN_START);
    player.audio_title = gtk_label_new("");
    player.audio_subtitle = gtk_label_new("");
    gtk_widget_add_css_class(player.audio_title, "video-audio-title");
    gtk_widget_add_css_class(player.audio_subtitle, "video-audio-subtitle");
    gtk_label_set_ellipsize(GTK_LABEL(player.audio_title), PANGO_ELLIPSIZE_END);
    gtk_label_set_ellipsize(GTK_LABEL(player.audio_subtitle), PANGO_ELLIPSIZE_END);
    gtk_label_set_max_width_chars(GTK_LABEL(player.audio_title), 38);
    gtk_label_set_max_width_chars(GTK_LABEL(player.audio_subtitle), 54);
    gtk_box_append(GTK_BOX(player.audio_details), player.audio_title);
    gtk_box_append(GTK_BOX(player.audio_details), player.audio_subtitle);
    gtk_overlay_add_overlay(GTK_OVERLAY(view), player.audio_details);
    gtk_widget_set_visible(view, FALSE);
    return view;
}

static void audio_update_fades(void)
{
    if (!player.audio_fade_filter || !player.audio_fade_control) return;
    gboolean active = player.audio_only && player.trim_active && player.audio_fade_in && player.audio_fade_out;
    double in = active ? gtk_spin_button_get_value(GTK_SPIN_BUTTON(player.audio_fade_in)) : 0;
    double out = active ? gtk_spin_button_get_value(GTK_SPIN_BUTTON(player.audio_fade_out)) : 0;
    active = active && (in > 0 || out > 0);
    gst_object_set_control_binding_disabled(GST_OBJECT(player.audio_fade_filter), "volume", !active);
    if (!active) {
        g_object_set(player.audio_fade_filter, "volume", 1.0, NULL);
        return;
    }
    GstTimedValueControlSource *source = GST_TIMED_VALUE_CONTROL_SOURCE(player.audio_fade_control);
    gst_timed_value_control_source_unset_all(source);
    /* The filter sees source timestamps before the sink changes speed/pitch.
     * Fade lengths in the UI are seconds in the resulting (retimed) audio. */
    guint64 start = player.trim_start_ns, end = MAX(player.trim_start_ns + 1, player.trim_end_ns);
    double scale = MAX(.25, player.audio_edit_speed) * GST_SECOND;
    double total = (in + out) * scale;
    double fit = total > end - start ? (end - start) / total : 1.0;
    guint64 rise_end = start + (guint64)(in * scale * fit);
    guint64 fall_start = end - (guint64)(out * scale * fit);
    gst_timed_value_control_source_set(source, 0, in > 0 ? 0 : 1);
    gst_timed_value_control_source_set(source, start, in > 0 ? 0 : 1);
    gst_timed_value_control_source_set(source, rise_end, 1);
    gst_timed_value_control_source_set(source, fall_start, 1);
    gst_timed_value_control_source_set(source, end, out > 0 ? 0 : 1);
}

static void audio_configure_filter(gboolean audio)
{
    if (audio && !player.audio_fade_filter) {
        player.audio_fade_filter = gst_element_factory_make("volume", "audio-editor-fades");
        if (!player.audio_fade_filter) return;
        gst_object_ref_sink(player.audio_fade_filter);
        player.audio_fade_control = gst_interpolation_control_source_new();
        g_object_set(player.audio_fade_control, "mode", GST_INTERPOLATION_MODE_LINEAR, NULL);
        GstControlBinding *binding = gst_direct_control_binding_new_absolute(
            GST_OBJECT(player.audio_fade_filter), "volume", player.audio_fade_control);
        gst_object_add_control_binding(GST_OBJECT(player.audio_fade_filter), binding);
    }
    g_object_set(player.playbin, "audio-filter", audio ? player.audio_fade_filter : NULL, NULL);
    audio_update_fades();
}

static void audio_fade_changed(GtkSpinButton *spin, gpointer data)
{
    (void)spin; (void)data;
    audio_update_fades();
}

static void audio_edit_speed_changed(GtkRange *range, gpointer data)
{
    (void)data;
    player.audio_edit_speed = round(gtk_range_get_value(range) * 20) / 20.0;
    char value[24];
    g_ascii_formatd(value, sizeof(value), "%.2f", player.audio_edit_speed);
    g_strlcat(value, "×", sizeof(value));
    gtk_label_set_text(GTK_LABEL(player.audio_speed_label), value);
    audio_update_fades();
    if (player.trim_active && player.audio_only) apply_effective_rate();
}

static GtkWidget *build_audio_speed_button(void)
{
    GtkWidget *button = viewer_ui_icon_menu_button("speedometer-symbolic", "Track speed & pitch");
    gtk_widget_set_tooltip_text(button, "Track speed & pitch · play / pause — Space");
    gtk_accessible_update_property(GTK_ACCESSIBLE(button), GTK_ACCESSIBLE_PROPERTY_LABEL, "Track speed & pitch", -1);
    GtkWidget *options = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_add_css_class(options, "video-audio-options");
    gtk_widget_set_margin_top(options, 12);
    GtkWidget *heading = gtk_label_new("Speed & Pitch");
    gtk_widget_add_css_class(heading, "viewer-settings-heading");
    gtk_box_append(GTK_BOX(options), heading);
    GtkWidget *speed = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    player.audio_speed_scale = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, .25, 2, .05);
    gtk_scale_set_draw_value(GTK_SCALE(player.audio_speed_scale), FALSE);
    gtk_range_set_value(GTK_RANGE(player.audio_speed_scale), 1);
    gtk_scale_add_mark(GTK_SCALE(player.audio_speed_scale), 1, GTK_POS_BOTTOM, NULL);
    gtk_widget_add_css_class(player.audio_speed_scale, "viewer-scale");
    gtk_widget_set_hexpand(player.audio_speed_scale, TRUE);
    gtk_widget_set_size_request(player.audio_speed_scale, 210, -1);
    player.audio_speed_label = gtk_label_new("1.00×");
    gtk_label_set_width_chars(GTK_LABEL(player.audio_speed_label), 6);
    g_signal_connect(player.audio_speed_scale, "value-changed", G_CALLBACK(audio_edit_speed_changed), NULL);
    gtk_box_append(GTK_BOX(speed), player.audio_speed_scale);
    gtk_box_append(GTK_BOX(speed), player.audio_speed_label);
    gtk_box_append(GTK_BOX(options), speed);
    player.audio_speed_popover = gtk_popover_new();
    gtk_widget_add_css_class(player.audio_speed_popover, "viewer-popover");
    gtk_popover_set_position(GTK_POPOVER(player.audio_speed_popover), GTK_POS_TOP);
    gtk_popover_set_child(GTK_POPOVER(player.audio_speed_popover), options);
    viewer_ui_watch_popover_focus(player.audio_speed_popover);
    gtk_menu_button_set_popover(GTK_MENU_BUTTON(button), player.audio_speed_popover);
    return button;
}

static GtkWidget *build_audio_edit_options(void)
{
    GtkWidget *options = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_add_css_class(options, "video-audio-options");
    for (int i = 0; i < 2; i++) {
        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        GtkWidget *label = gtk_label_new(i == 0 ? "Fade in, s" : "Fade out, s");
        gtk_label_set_xalign(GTK_LABEL(label), 0);
        gtk_widget_set_hexpand(label, TRUE);
        GtkWidget *spin = gtk_spin_button_new_with_range(0, 10, .1);
        gtk_spin_button_set_digits(GTK_SPIN_BUTTON(spin), 1);
        gtk_widget_set_tooltip_text(spin, "Preview and save · 0 disables");
        gtk_accessible_update_property(GTK_ACCESSIBLE(spin), GTK_ACCESSIBLE_PROPERTY_LABEL,
                                        i == 0 ? "Fade in seconds" : "Fade out seconds", -1);
        g_signal_connect(spin, "value-changed", G_CALLBACK(audio_fade_changed), NULL);
        if (i == 0) player.audio_fade_in = spin; else player.audio_fade_out = spin;
        gtk_box_append(GTK_BOX(row), label); gtk_box_append(GTK_BOX(row), spin);
        gtk_box_append(GTK_BOX(options), row);
    }
    return options;
}

static gboolean audio_encode(TrimSave *save, GCancellable *cancel, GError **error)
{
    char *helper = audio_helper();
    gboolean ok;
    if (save->cover_change) {
        const char *args[] = {helper, "cover", save->path, save->output, save->cover_source, NULL};
        ok = audio_run(args, cancel, NULL, error);
    } else {
        char start[G_ASCII_DTOSTR_BUF_SIZE], end[G_ASCII_DTOSTR_BUF_SIZE], speed[G_ASCII_DTOSTR_BUF_SIZE];
        char volume[G_ASCII_DTOSTR_BUF_SIZE], fade_in[G_ASCII_DTOSTR_BUF_SIZE], fade_out[G_ASCII_DTOSTR_BUF_SIZE];
        g_ascii_dtostr(start, sizeof(start), (double)save->start_ns / GST_SECOND);
        g_ascii_dtostr(end, sizeof(end), (double)save->end_ns / GST_SECOND);
        g_ascii_dtostr(speed, sizeof(speed), save->speed);
        g_ascii_dtostr(volume, sizeof(volume), save->volume);
        g_ascii_dtostr(fade_in, sizeof(fade_in), save->fade_in);
        g_ascii_dtostr(fade_out, sizeof(fade_out), save->fade_out);
        const char *args[] = {helper, "edit", save->path, save->output, "--start", start, "--end", end,
            "--speed", speed, "--volume", volume, "--fade-in", fade_in, "--fade-out", fade_out, NULL};
        ok = audio_run(args, cancel, NULL, error);
    }
    g_free(helper);
    return ok;
}

static gboolean audio_commit_copy(TrimSave *save, GError **error)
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
    if (!ok) g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED, "Failed to save track copy");
    g_free(directory); g_free(base); g_free(extension);
    return ok;
}

static TrimSave *audio_new_save(const char *path, const GStatBuf *original)
{
    TrimSave *save = g_new0(TrimSave, 1);
    /* Preserve symbolic links: replace the real file, not the link. */
    save->path = realpath(path, NULL);
    save->audio = TRUE;
    if (!save->path || g_stat(save->path, &save->original) != 0) {
        video_notice("Failed to open source track", FALSE); trim_save_free(save); return NULL;
    }
    if (original) save->original = *original;
    char *directory = g_path_get_dirname(save->path), *base = g_path_get_basename(save->path);
    save->directory = g_build_filename(directory, ".video-audio-XXXXXX", NULL);
    if (!g_mkdtemp(save->directory)) {
        video_notice("Failed to create temporary directory beside track", FALSE);
        trim_save_free(save); save = NULL;
    } else {
        g_chmod(save->directory, 0700);
        save->output = g_build_filename(save->directory, base, NULL);
    }
    g_free(directory); g_free(base);
    return save;
}

static void audio_save_done(GObject *object, GAsyncResult *result, gpointer data)
{
    (void)object; (void)data;
    TrimSave *save = g_task_get_task_data(G_TASK(result));
    GError *error = NULL;
    gboolean ok = g_task_propagate_boolean(G_TASK(result), &error);
    player.trim_saving = FALSE;
    g_clear_object(&player.trim_cancel_save);
    int fd = -1;
    if (!(save->cover_change && player.trim_saved)) {
        fd = player.trim_source_fd;
        player.trim_source_fd = -1;
    }
    if (player.playbin != NULL) {
        gint64 position = player.reload_seek_pending ? player.reload_position_ns : position_hint();
        if (player.seek_preview_in_flight)
            position = player.seek_queued ? player.queued_seek_ns : (gint64)(player.issued_seek_seconds * GST_SECOND);
        else if (!player.reload_seek_pending) query_position(&position);
        gboolean playing = player.is_playing;
        if (ok) {
            if (save->cover_change) {
                /* The decoder owns the old file descriptor. Atomic replacement
                 * changes tags/art only; keep its clock and buffered audio. */
                audio_load_metadata(g_ptr_array_index(player.playlist, player.current_index));
            } else if (player.trim_applied) {
                gint64 relative = player.at_eos ? 0 : visible_position(position);
                if (playing && !player.at_eos && player.pending_playlist == NULL) {
                    /* The decoder still owns the original inode. Keep its audio
                     * and clock running; reopen the saved file on the next edit/reload. */
                    player.trim_saved = TRUE;
                    player.trim_source_fd = fd;
                    fd = -1;
                    update_info();
                } else {
                    player.trim_applied = FALSE;
                    reload_current_at(relative, playing);
                }
            } else {
                position = (gint64)(MAX((gint64)0, position - save->start_ns) / save->speed);
                player.playback_rate = 1;
                gtk_range_set_value(GTK_RANGE(player.speed_scale), 1);
                if (save->copy && save->destination) {
                    char *old_path = g_ptr_array_index(player.playlist, player.current_index);
                    if (g_strcmp0(audio_displayed_path, old_path) == 0) {
                        g_free(audio_displayed_path);
                        audio_displayed_path = g_strdup(save->destination);
                    }
                    g_free(old_path);
                    g_ptr_array_index(player.playlist, player.current_index) = g_strdup(save->destination);
                    player.playlist_serial++;
                }
                reload_current_at(position, playing);
            }
            video_notice(save->cover_change ? "Cover saved in track" :
                         save->copy ? "Track copy saved" : "Track saved", FALSE);
        } else {
            if (player.trim_applied) {
                player.trim_applied = FALSE;
                reload_current_at(position, playing);
                tick_cb(NULL);
            }
            video_notice(g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED) ? "Save cancelled" :
                         error ? error->message : "Failed to save track", FALSE);
        }
        audio_set_actions_sensitive();
        if (player.pending_playlist) {
            GPtrArray *paths = player.pending_playlist; player.pending_playlist = NULL; replace_playlist(paths);
        }
    }
    if (fd >= 0) close(fd);
    g_clear_error(&error);
}

static void audio_start_save(TrimSave *save)
{
    if (player.trim_source_fd < 0) {
        player.trim_source_fd = open(save->path, O_RDONLY | O_CLOEXEC);
        if (player.trim_source_fd < 0) {
            video_notice("Failed to open source track", FALSE); trim_save_free(save); return;
        }
    }
    gboolean seamless = player.trim_active && !save->cover_change && !save->copy &&
        fabs(save->speed - 1.0) < 0.001 &&
        fabs(player.audio_original_rate - 1.0) < 0.001 &&
        save->fade_in <= 0.0 && save->fade_out <= 0.0;
    player.trim_saving = TRUE;
    player.trim_cancel_save = g_cancellable_new();
    if (player.trim_active) {
        gboolean playing = player.is_playing || player.seek_resume_pending ||
            (player.trim_seeking && player.resume_after_seek);
        if (seamless) {
            player.trim_applied = TRUE;
            player.applied_start_ns = save->start_ns;
            player.applied_end_ns = save->end_ns;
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
        } else {
            gint64 position = player.trim_position_ns;
            trim_leave();
            seek_to_position(position);
            gst_element_set_state(player.playbin, playing ? GST_STATE_PLAYING : GST_STATE_PAUSED);
            update_play_icon(playing);
        }
    }
    audio_set_actions_sensitive();
    video_notice(save->cover_change ? "Saving cover…" : "Saving track…", TRUE);
    GTask *task = g_task_new(NULL, player.trim_cancel_save, audio_save_done, NULL);
    g_task_set_return_on_cancel(task, FALSE); g_task_set_check_cancellable(task, FALSE);
    g_task_set_task_data(task, save, trim_save_free);
    g_task_run_in_thread(task, trim_save_worker); g_object_unref(task);
}

static void audio_apply(gboolean copy)
{
    if (!player.audio_only || !player.trim_active || player.trim_saving) return;
    double fade_in = gtk_spin_button_get_value(GTK_SPIN_BUTTON(player.audio_fade_in));
    double fade_out = gtk_spin_button_get_value(GTK_SPIN_BUTTON(player.audio_fade_out));
    double duration = (double)(player.trim_end_ns - player.trim_start_ns) / GST_SECOND / player.audio_edit_speed;
    if (fade_in + fade_out > duration) {
        video_notice("Combined fade in and fade out exceed clip length", FALSE); return;
    }
    TrimSave *save = audio_new_save(player.trim_path, &player.trim_stat);
    if (!save) return;
    save->start_ns = player.trim_start_ns; save->end_ns = player.trim_end_ns;
    save->speed = player.audio_edit_speed; save->volume = player.trim_volume;
    save->fade_in = fade_in; save->fade_out = fade_out; save->copy = copy;
    audio_start_save(save);
}

typedef struct { char *path; gint generation; GStatBuf original; } AudioCoverChoice;

static void audio_cover_chosen(GObject *object, GAsyncResult *result, gpointer data)
{
    AudioCoverChoice *choice = data;
    GError *error = NULL;
    GFile *file = gtk_file_dialog_open_finish(GTK_FILE_DIALOG(object), result, &error);
    player.picker_open = FALSE;
    if (player.playbin && file && player.audio_only && !player.trim_saving &&
        choice->generation == g_atomic_int_get(&player.media_generation)) {
        char *path = g_file_get_path(file);
        if (path) {
            TrimSave *save = audio_new_save(choice->path, &choice->original);
            if (save) { save->cover_change = TRUE; save->cover_source = path; audio_start_save(save); }
            else g_free(path);
        } else video_notice("Choose a local cover image file", FALSE);
    }
    if (player.playbin && error && !g_error_matches(error, GTK_DIALOG_ERROR, GTK_DIALOG_ERROR_DISMISSED))
        video_notice(error->message, FALSE);
    g_clear_error(&error); g_clear_object(&file); g_free(choice->path); g_free(choice);
}

static void audio_choose_cover(GtkButton *button, gpointer data)
{
    (void)button; (void)data;
    if (!player.audio_only || !player.audio_cover_editable || player.picker_open || player.trim_saving || player.trim_active) return;
    AudioCoverChoice *choice = g_new0(AudioCoverChoice, 1);
    choice->path = g_strdup(g_ptr_array_index(player.playlist, player.current_index));
    choice->generation = g_atomic_int_get(&player.media_generation);
    if (g_stat(choice->path, &choice->original) != 0) { g_free(choice->path); g_free(choice); return; }
    player.picker_open = TRUE;
    gtk_popover_popdown(GTK_POPOVER(player.settings_popover));
    GtkFileDialog *dialog = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dialog, "Choose Track Cover");
    GtkFileFilter *filter = gtk_file_filter_new();
    gtk_file_filter_set_name(filter, "Images");
    gtk_file_filter_add_mime_type(filter, "image/jpeg");
    gtk_file_filter_add_mime_type(filter, "image/png");
    gtk_file_filter_add_mime_type(filter, "image/webp");
    GListStore *filters = g_list_store_new(GTK_TYPE_FILE_FILTER);
    g_list_store_append(filters, filter);
    gtk_file_dialog_set_filters(dialog, G_LIST_MODEL(filters));
    gtk_file_dialog_set_default_filter(dialog, filter);
    gtk_file_dialog_open(dialog, GTK_WINDOW(player.window), NULL, audio_cover_chosen, choice);
    g_object_unref(filters); g_object_unref(filter); g_object_unref(dialog);
}

static void audio_shutdown(void)
{
    if (audio_prefetch_cancel) g_cancellable_cancel(audio_prefetch_cancel);
    g_clear_object(&audio_prefetch_cancel);
    g_clear_pointer(&audio_prefetch_path, g_free);
    g_queue_clear_full(&audio_metadata_cache, audio_metadata_free);
    g_clear_object(&player.audio_fade_control);
    g_clear_object(&player.audio_fade_filter);
    if (player.audio_metadata_cancel) g_cancellable_cancel(player.audio_metadata_cancel);
    g_clear_object(&player.audio_metadata_cancel);
    player.audio_metadata_serial++;
    g_clear_pointer(&player.audio_codec, g_free);
    g_clear_pointer(&player.audio_probed_path, g_free);
    g_clear_pointer(&audio_displayed_path, g_free);
    if (player.audio_picture) gtk_picture_set_paintable(GTK_PICTURE(player.audio_picture), NULL);
}
