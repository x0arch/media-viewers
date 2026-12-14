#define _GNU_SOURCE 1
#define _DEFAULT_SOURCE 1
#define _POSIX_C_SOURCE 200809L
#include <dirent.h>
#include <gtk/gtk.h>
#include <gst/gst.h>
#include <gst/base/gstbasetransform.h>
#include <gst/controller/controller.h>
#ifdef __GLIBC__
#include <malloc.h>
#endif
#include <glib/gstdio.h>

#include <math.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <signal.h>
#include <stdatomic.h>

#include "viewer-ui.h"

#define APP_ID "io.github.x0arch.Video"

typedef struct {
    GtkApplication *application;
    GtkWidget *window;
    GtkWidget *overlay;
    GtkWidget *video_widget;
    GtkWidget *transition_picture;
    gboolean audio_only, audio_editable, audio_cover_editable, initial_audio_window;
    GtkWidget *audio_view, *audio_art, *audio_picture, *audio_placeholder;
    GtkWidget *audio_details, *audio_title, *audio_subtitle;
    GtkWidget *audio_settings_cover;
    GtkWidget *audio_edit_options, *audio_speed_scale, *audio_speed_label;
    GtkWidget *audio_trim_speed_button, *audio_speed_popover;
    GtkWidget *audio_fade_in, *audio_fade_out;
    GstElement *audio_fade_filter;
    GstControlSource *audio_fade_control;
    gboolean audio_loop, video_loop;
    GtkWidget *trim_action, *trim_action_label, *loop_label, *actions_heading, *crop_button;
    GCancellable *audio_metadata_cancel;
    guint audio_metadata_serial;
    char *audio_codec, *audio_probed_path;
    gboolean audio_probed_only;
    int audio_sample_rate, audio_channels;
    double audio_edit_speed, audio_original_rate;
    ViewerUiHeader header;
    ViewerUiInfoPopover info;
    GtkWidget *bottom_wrap;
    GtkWidget *bottom_bar;
    GtkWidget *trim_bar;
    GtkWidget *trim_timeline;
    GtkWidget *trim_start_label;
    GtkWidget *trim_end_label;
    GtkWidget *trim_duration_label;
    GtkWidget *trim_volume_scale;
    GtkWidget *trim_volume_label;
    GtkWidget *trim_volume_popover;
    GtkWidget *trim_volume_button;
    double trim_volume;
    GtkWidget *notice_revealer;
    GtkWidget *notice_label;
    GtkWidget *play_button;
    GtkWidget *play_image;
    GtkWidget *menu_button;
    GtkWidget *position_label;
    GtkWidget *duration_label;
    GtkWidget *seek_scale;
    GtkWidget *volume_scale;
    GtkWidget *volume_value_label;
    GtkWidget *speed_scale;
    GtkWidget *speed_value_label;
    GtkWidget *settings_popover;
    GtkWidget *actions_popover;
    GtkWidget *actions_menu;
    gboolean info_control_click;
    GtkWidget *loop_switch;
    GtkWidget *remember_switch;
    GtkWidget *status_box;
    GtkWidget *status_title;
    GtkWidget *status_label;
    GtkWidget *status_open_button;
    char *last_error_message;
    GtkWidget *boost_revealer;
    GstElement *playbin;
    GstElement *video_sink;
    GstElement *video_output;
    GstElement *video_size_filter;
    int output_limit_width, output_limit_height;
    int layout_width, layout_height;
    GPtrArray *playlist;
    GPtrArray *pending_playlist;
    guint current_index;
    guint tick_id;
    guint progress_tick_id;
    guint hide_id;
    guint bus_watch_id;
    guint memory_cleanup_id;
    gint rendered_frames;
    gint video_segment_ready;
    GstSegment video_segment;
    _Atomic gint64 video_last_end_ns;
    gint transition_frame_serial;
    gboolean video_frame_pending;
    guint hold_id;
    guint playlist_serial;
    guint notice_id;
    guint seek_watchdog_id;
    guint repeat_recovery_id;
    guint focus_refresh_idle;
    GdkToplevel *toplevel;
    gulong toplevel_state_id;
    gboolean surface_suspended;
    gint repeat_frame_serial;
    GCancellable *frame_copy_cancel;
    guint frame_copy_serial;
    guint frame_copy_notice_id;
    gboolean frame_copy_notice_shown;
    double pending_seek_seconds;
    double issued_seek_seconds;
    gint64 duration_ns;
    gint64 video_duration_ns;
    gint64 frame_duration_ns;
    gint64 seek_started;
    gint64 queued_seek_ns;
    gint64 last_position_ns, last_position_time;
    gint64 visual_position_ns, visual_position_time;
    int video_width;
    int video_height;
    double playback_rate;
    double applied_rate;
    gint instant_rate_seqnum;
    gint rate_segment_seqnum;
    gboolean seek_queued;
    gboolean repeat_pending;
    gboolean seeking_touch;
    gboolean force_reload;
    gboolean seeking;
    gboolean updating_position;
    gboolean seek_preview_in_flight;
    gboolean resume_after_seek;
    gboolean seek_resume_pending;
    gboolean loop;
    gboolean show_remaining;
    gboolean remember_position;
    gboolean fullscreen;
    gboolean space_down;
    gboolean mouse_down;
    gboolean ignore_mouse_release;
    gboolean boost_active;
    gboolean boost_restore_paused;
    gboolean controls_visible;
    gboolean is_playing;
    gboolean status_visible;
    gboolean picker_open;
    gboolean rate_needs_apply;
    gboolean rate_busy;
    guint rate_timer_id;
    gint media_generation;
    gboolean at_eos;
    gboolean incomplete_eos;
    gboolean reload_seek_pending;
    gint64 reload_position_ns;
    gboolean reload_playing;
    gboolean trim_applied;
    gboolean trim_saved;
    guint saved_action;
    int trim_source_fd;
    gint64 applied_start_ns, applied_end_ns;
    guint trim_tick_id;
    gboolean pointer_known;
    double pointer_x;
    double pointer_y;
    gint64 process_started;
    gboolean benchmark_printed;
    gboolean trim_active;
    gboolean trim_saving;
    gboolean save_in_background;
    gboolean trim_was_playing;
    gboolean trim_seeking;
    int trim_drag_handle;
    double trim_hover_x;
    gint64 trim_start_ns, trim_end_ns, trim_position_ns, trim_original_position_ns;
    gint64 trim_drag_start_ns, trim_drag_end_ns;
    char *trim_path;
    GCancellable *trim_cancel_save;
    guint trim_preview_id;
    gint64 trim_preview_target_ns;
    GtkWidget *trim_preview_button;
    GtkWidget *trim_apply_button;
    GtkWidget *trim_preview_image;
    cairo_surface_t *trim_strip;
    GCancellable *trim_thumbnail_cancel;
    guint trim_thumbnail_serial;
    GtkWidget *feedback_area;
    guint feedback_tick_id;
    gint64 feedback_started;
    int feedback_kind;
    GStatBuf trim_stat;
    GtkWidget *crop_overlay, *crop_toolbar, *crop_size_label, *crop_presets[4];
    GdkPaintable *crop_paintable;
    gboolean crop_active, crop_was_playing, crop_saving;
    gboolean crop_applied, crop_focused, crop_outside_hidden;
    int applied_crop_x, applied_crop_y, applied_crop_w, applied_crop_h;
    double crop_x, crop_y, crop_w, crop_h, crop_ratio;
    double crop_drag_x, crop_drag_y, crop_drag_w, crop_drag_h;
    double crop_drag_dx, crop_drag_dy;
    double crop_view_scale, crop_view_pan_x, crop_view_pan_y;
    double crop_view_from_scale, crop_view_from_x, crop_view_from_y;
    double crop_view_to_scale, crop_view_to_x, crop_view_to_y;
    gint64 crop_view_started;
    guint crop_settle_timeout, crop_view_tick;
    int crop_drag_handle;
} Player;

static Player player = {.trim_source_fd = -1};

static void open_dialog(void);
static void update_info(void);
static void show_controls(void);
static void cancel_hold(void);
static gboolean seek_to_position(gint64 target);
static void finish_seek(void);
static void trim_cancel(void);
static void trim_apply(gboolean copy);
static void trim_begin(GtkButton *button, gpointer data);
static void crop_cancel(void);
static void crop_apply(gboolean copy);
static void crop_begin(GtkButton *button, gpointer data);
static void crop_clear_applied(void);
static void crop_layout(void);
static void complete_video_startup_idle(gpointer data);
static GtkWidget *build_trim_bar(void);
static gboolean is_media_path(const char *path);
static void scan_video_directory(const char *path);
static void show_feedback(int kind);
static gboolean tick_cb(gpointer user_data);
static void update_tick_source(void);
static void trim_update(void);
static void trim_update_position(void);
static void apply_effective_rate(void);
static void complete_seek(void);
static gboolean query_position(gint64 *position);
static gint64 position_hint(void);
static void replace_playlist(GPtrArray *paths);
static GMutex rate_mutex;
static void hold_transition_frame(void);
static gboolean transition_frame_held(void);
static void reload_current_at(gint64 position, gboolean playing);
static void on_path_copied(gpointer data);
static void copy_current_frame(void);
static void frame_copy_reset(void);
static void apply_audio_volume(void);
static void video_notice(const char *text, gboolean persistent);
static void frame_reset(void);
static void frame_next(void);
static gboolean frame_seek_call, frame_precision;
static gboolean is_audio_path(const char *path);
static void audio_load_metadata(const char *path);
static void audio_prefetch_neighbors(void);
static void audio_configure_filter(gboolean audio);
static void audio_update_fades(void);
static void audio_set_mode(gboolean audio);
static void audio_layout(void);
static GtkWidget *build_audio_view(void);
static GtkWidget *build_audio_edit_options(void);
static GtkWidget *build_audio_speed_button(void);
static void audio_choose_cover(GtkButton *button, gpointer data);
static void audio_shutdown(void);
static void ensure_video_output(void);
static void release_video_output(void);
static void audio_detect_streams(void);

#include "src/video-preferences.c"
#include "src/video-clock.c"
#include "src/video-output.c"
#include "src/video-timeline.c"
#include "src/video-info.c"
#include "src/video-resume.c"
#include "src/video-load.c"
#include "src/video-playback.c"
#include "src/video-playlist.c"
#include "src/video-bus.c"
#include "src/video-controls.c"
#include "src/video-window-events.c"
#include "src/video-keys.c"

static void
add_path_if_media(GPtrArray *paths, GFile *file)
{
    char *path = g_file_get_path(file);
    if (path != NULL && is_media_path(path))
        g_ptr_array_add(paths, path);
    else
        g_free(path);
}

static gboolean
video_input_files(GFile **files, guint count, gpointer data)
{
    (void)data;
    GPtrArray *paths = g_ptr_array_new_with_free_func(g_free);
    for (guint i = 0; i < count; i++) {
        if (g_file_query_file_type(files[i], G_FILE_QUERY_INFO_NONE, NULL) == G_FILE_TYPE_REGULAR)
            add_path_if_media(paths, files[i]);
    }
    if (paths->len == 0) {
        g_ptr_array_unref(paths);
        return FALSE;
    }
    replace_playlist(paths);
    return TRUE;
}

#include "src/video-feedback.c"
#include "src/video-thumbnails.c"
#include "src/video-trim.c"
#include "src/video-crop.c"
#include "src/video-export-job.c"
#include "src/video-audio.c"

static void
video_input_message(const char *message, gpointer data)
{
    (void)message; (void)data;
    video_notice("Clipboard does not contain a supported media file", FALSE);
    if (player.notice_id != 0) g_source_remove(player.notice_id);
    player.notice_id = g_timeout_add(1800, hide_notice, NULL);
}

static void
on_path_copied(gpointer data)
{
    (void)data;
    video_notice("Path copied", FALSE);
    if (player.notice_id != 0) g_source_remove(player.notice_id);
    player.notice_id = g_timeout_add(1800, hide_notice, NULL);
}

#include "src/video-frame-copy.c"

static void
on_status_title_clicked(GtkGestureClick *gesture, int n_press, double x, double y, gpointer user_data)
{
    (void)gesture;
    (void)n_press;
    (void)x;
    (void)y;
    (void)user_data;
    if (player.last_error_message != NULL && *player.last_error_message != '\0') {
        GdkClipboard *clipboard = gtk_widget_get_clipboard(player.status_title);
        gdk_clipboard_set_text(clipboard, player.last_error_message);
        video_notice("Error copied to clipboard", FALSE);
        if (player.notice_id != 0)
            g_source_remove(player.notice_id);
        player.notice_id = g_timeout_add(1800, hide_notice, NULL);
    }
}

static gboolean
on_window_seek_release(GtkEventControllerLegacy *controller, GdkEvent *event, gpointer data)
{
    (void)controller; (void)data;
    GdkEventType type = gdk_event_get_event_type(event);
    if ((type == GDK_BUTTON_RELEASE && gdk_button_event_get_button(event) == GDK_BUTTON_PRIMARY) ||
        type == GDK_TOUCH_END || type == GDK_TOUCH_CANCEL)
        finish_seek();
    return GDK_EVENT_PROPAGATE;
}

#include "src/video-toolbar.c"
#include "src/video-frames.c"
#include "src/video-window.c"

static void
on_activate(GtkApplication *application, gpointer data)
{
    (void)data;
    player.application = application;
    create_window();
    gtk_window_present(GTK_WINDOW(player.window));
}

static void
on_open(GtkApplication *application,
        GFile **files,
        gint n_files,
        const gchar *hint,
        gpointer data)
{
    (void)hint;
    (void)data;
    player.application = application;
    if (!player.window && n_files > 0) {
        char *path = g_file_get_path(files[0]);
        player.initial_audio_window = path && is_audio_path(path);
        g_free(path);
    }
    create_window();
    GPtrArray *paths = g_ptr_array_new_with_free_func(g_free);
    for (gint i = 0; i < n_files; i++)
        add_path_if_media(paths, files[i]);
    if (paths->len > 0) {
        set_status(NULL, NULL, FALSE);
        replace_playlist(paths);
    } else {
        g_ptr_array_unref(paths);
        set_status("Failed to play file", "File not found or unsupported format", TRUE);
    }
    gtk_window_present(GTK_WINDOW(player.window));
}

static void
on_shutdown(GApplication *application, gpointer data)
{
    (void)application;
    (void)data;
    gint64 video_release_after = 0;
    /* Deliver the unmap before decoder/GL teardown can block this thread. */
    if (player.window != NULL) {
        gtk_widget_set_visible(player.window, FALSE);
        gdk_display_flush(gtk_widget_get_display(player.window));
    }
    if (player.playbin != NULL && player.video_sink != NULL &&
        video_acceleration_prepared && !player.audio_only) {
        /* Stop sound now, but keep GPU resources through the compositor's
         * close animation. NVIDIA teardown otherwise stalls adjacent windows. */
        g_mutex_lock(&rate_mutex);
        gst_element_set_state(player.playbin, GST_STATE_PAUSED);
        g_mutex_unlock(&rate_mutex);
        video_release_after = g_get_monotonic_time() + 600000;
    }
    g_atomic_int_set(&video_startup_cancelled, TRUE);
    if (video_startup_poll) g_source_remove(video_startup_poll);
    video_startup_poll = 0;
    g_clear_pointer(&video_startup_paths, g_ptr_array_unref);
    resume_save();
    crop_clear_applied();
    frame_reset();
    frame_copy_reset();
    audio_shutdown();
    if (resume_timer) g_source_remove(resume_timer);
    resume_timer = 0;
    g_clear_pointer(&resume_media_path, g_free);
    g_clear_pointer(&player.last_error_message, g_free);
    g_atomic_int_inc(&player.media_generation);
    player.playlist_serial++;
    if (player.memory_cleanup_id != 0) g_source_remove(player.memory_cleanup_id);
    player.memory_cleanup_id = 0;
    if (player.rate_timer_id != 0) g_source_remove(player.rate_timer_id);
    player.rate_timer_id = 0;
    if (player.trim_tick_id != 0) gtk_widget_remove_tick_callback(player.trim_timeline, player.trim_tick_id);
    player.trim_tick_id = 0;
    if (player.progress_tick_id != 0) gtk_widget_remove_tick_callback(player.seek_scale, player.progress_tick_id);
    player.progress_tick_id = 0;
    if (player.trim_cancel_save != NULL && !player.save_in_background) g_cancellable_cancel(player.trim_cancel_save);
    if (player.trim_preview_id != 0) g_source_remove(player.trim_preview_id);
    if (player.trim_thumbnail_cancel != NULL) g_cancellable_cancel(player.trim_thumbnail_cancel);
    g_clear_pointer(&player.trim_strip, cairo_surface_destroy);
    if (player.feedback_tick_id != 0) gtk_widget_remove_tick_callback(player.feedback_area, player.feedback_tick_id);
    if (player.notice_id != 0) g_source_remove(player.notice_id);
    if (player.seek_watchdog_id != 0) g_source_remove(player.seek_watchdog_id);
    player.seek_watchdog_id = 0;
    if (player.repeat_recovery_id != 0) g_source_remove(player.repeat_recovery_id);
    player.repeat_recovery_id = 0;
    if (player.focus_refresh_idle != 0) g_source_remove(player.focus_refresh_idle);
    player.focus_refresh_idle = 0;
    if (player.toplevel != NULL) {
        if (player.toplevel_state_id != 0) {
            g_signal_handler_disconnect(player.toplevel, player.toplevel_state_id);
            player.toplevel_state_id = 0;
        }
        player.toplevel = NULL;
    }
    g_clear_pointer(&player.pending_playlist, g_ptr_array_unref);
    if (player.hide_id != 0)
        g_source_remove(player.hide_id);
    if (player.tick_id != 0)
        g_source_remove(player.tick_id);
    if (player.bus_watch_id != 0)
        g_source_remove(player.bus_watch_id);
    if (player.hold_id != 0)
        g_source_remove(player.hold_id);
    player.hold_id = 0;
    player.hide_id = 0;
    player.tick_id = 0;
    player.bus_watch_id = 0;
    GstElement *playbin = player.playbin;
    GstElement *video_sink = player.video_sink;
    player.playbin = NULL;
    player.video_sink = NULL;
    g_clear_object(&player.video_size_filter);
    if (playbin != NULL) {
        gint64 delay = video_release_after - g_get_monotonic_time();
        if (delay > 0) g_usleep((gulong)delay);
        g_mutex_lock(&rate_mutex);
        gst_element_set_state(playbin, GST_STATE_NULL);
        g_object_set(playbin, "video-sink", NULL, NULL);
        gst_object_unref(playbin);
        g_mutex_unlock(&rate_mutex);
    }
    g_clear_object(&player.video_output);
    if (video_sink != NULL) {
        gst_element_set_state(video_sink, GST_STATE_NULL);
        /* Keep the last sink until process exit. Releasing its shared GL
         * resources here makes NVIDIA block shutdown for about 100 ms.
         * Playback is stopped, and process exit releases the GPU resources. */
    }
    if (player.trim_source_fd >= 0) close(player.trim_source_fd);
    player.trim_source_fd = -1;
    if (player.playlist != NULL) {
        g_ptr_array_unref(player.playlist);
        player.playlist = NULL;
    }
    /* Drain cancelled in-process work. Detached video export workers own
     * their temporary files and continue after GTK exits. */
    gint64 deadline = g_get_monotonic_time() + 2 * G_USEC_PER_SEC;
    while (((player.trim_saving && !player.save_in_background) || player.rate_busy) && g_get_monotonic_time() < deadline) {
        g_main_context_iteration(NULL, FALSE);
        g_usleep(1000);
    }
}

int
main(int argc, char **argv)
{
    if (argc >= 2 && g_str_equal(argv[1], "--export-job")) {
        if (argc != 3) return 1;
        return export_job_main(argv[2]);
    }
    player.process_started = g_get_monotonic_time();
    /* A static cover needs no GL/Vulkan renderer or CUDA context. */
    if (argc > 1 && is_audio_path(argv[1]) && g_getenv("VIDEO_AUDIO_GPU") == NULL)
        g_setenv("GSK_RENDERER", "cairo", TRUE);
    const char *renderer = g_getenv("GSK_RENDERER");
    if (renderer == NULL || *renderer == '\0' ||
        g_ascii_strcasecmp(renderer, "gl") == 0 ||
        g_ascii_strcasecmp(renderer, "opengl") == 0 ||
        g_ascii_strcasecmp(renderer, "ngl") == 0) {
        /* Partial redraws can lose a paused video frame or cover on Wayland/GL
         * after unfocus/suspend. Redraw each requested frame in full. */
        const char *debug = g_getenv("GSK_DEBUG");
        if (debug == NULL || strstr(debug, "full-redraw") == NULL) {
            char *flags = (debug && *debug) ? g_strjoin(",", "full-redraw", debug, NULL)
                                            : g_strdup("full-redraw");
            g_setenv("GSK_DEBUG", flags, TRUE);
            g_free(flags);
        }
    }
    viewer_ui_configure_renderer();
    /* Keep the session bus initialized while registry discovery can spawn
     * its scanner. GApplication reuses this same connection. */
    GDBusConnection *startup_bus = g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, NULL);
    prepare_video_startup_async(&argc, &argv);
    g_set_prgname("video");
    g_set_application_name("Video");
    GtkApplication *application =
        gtk_application_new(APP_ID,
                            G_APPLICATION_HANDLES_OPEN | G_APPLICATION_NON_UNIQUE);
    g_signal_connect(application, "activate", G_CALLBACK(on_activate), NULL);
    g_signal_connect(application, "open", G_CALLBACK(on_open), NULL);
    g_signal_connect(application, "shutdown", G_CALLBACK(on_shutdown), NULL);
    gchar *joined_path = NULL;
    gint run_argc = argc;
    gchar **run_argv = argv;
    gchar *single_argv[3] = {argv[0], NULL, NULL};
    if (argc > 2) {
        joined_path = g_strjoinv(" ", argv + 1);
        if (g_file_test(joined_path, G_FILE_TEST_IS_REGULAR)) {
            single_argv[1] = joined_path;
            run_argc = 2;
            run_argv = single_argv;
        }
    }
    int status =
        g_application_run(G_APPLICATION(application), run_argc, run_argv);
    finish_video_acceleration();
    g_free(joined_path);
    g_clear_object(&player.window);
    g_object_unref(application);
    g_clear_object(&startup_bus);
    return status;
}
