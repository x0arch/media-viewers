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
static void trim_apply(void);
static void trim_begin(GtkButton *button, gpointer data);
static void crop_cancel(void);
static void crop_apply(void);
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

static char *
preferences_path(void)
{
    return g_build_filename(g_get_user_config_dir(), "video", "preferences.ini", NULL);
}

static void
load_preferences(void)
{
    player.remember_position = TRUE;
    char *path = preferences_path();
    GKeyFile *settings = g_key_file_new();
    if (g_key_file_load_from_file(settings, path, G_KEY_FILE_NONE, NULL)) {
        player.loop = g_key_file_get_boolean(settings, "Playback", "loop", NULL);
        player.video_loop = player.loop;
        player.audio_loop = g_key_file_get_boolean(settings, "Playback", "audio-loop", NULL);
        player.show_remaining = g_key_file_get_boolean(settings, "Playback", "remaining-time", NULL);
        if (g_key_file_has_key(settings, "Playback", "remember-position", NULL))
            player.remember_position = g_key_file_get_boolean(settings, "Playback", "remember-position", NULL);
        if (g_key_file_has_key(settings, "Playback", "fullscreen", NULL))
            player.fullscreen = g_key_file_get_boolean(settings, "Playback", "fullscreen", NULL);
    }
    g_key_file_unref(settings);
    g_free(path);
}

static void
save_preference(const char *key, gboolean value)
{
    char *path = preferences_path();
    char *directory = g_path_get_dirname(path);
    GKeyFile *settings = g_key_file_new();
    /* Update only the changed preference, preserving another window's choice. */
    g_key_file_load_from_file(settings, path, G_KEY_FILE_KEEP_COMMENTS, NULL);
    g_key_file_set_boolean(settings, "Playback", key, value);
    GError *error = NULL;
    if (g_mkdir_with_parents(directory, 0700) != 0 ||
        !g_key_file_save_to_file(settings, path, &error))
        g_warning("Failed to save Video preferences: %s",
                  error != NULL ? error->message : "failed to create settings directory");
    g_clear_error(&error);
    g_key_file_unref(settings);
    g_free(directory);
    g_free(path);
}

static gint64
visible_duration(void)
{
    return player.trim_applied ? player.applied_end_ns - player.applied_start_ns : player.duration_ns;
}

static gint64
visible_position(gint64 position)
{
    return player.trim_applied ? CLAMP(position - player.applied_start_ns, 0, visible_duration()) : position;
}

static gint64
position_hint(void)
{
    gint64 position = player.last_position_ns;
    if (player.is_playing && player.last_position_time > 0)
        position += (gint64)(MAX((gint64)0, g_get_monotonic_time() - player.last_position_time) *
                            1000.0 * player.applied_rate);
    return MAX((gint64)0, position);
}

static GstPadProbeReturn
filter_stale_rate(GstPad *pad, GstPadProbeInfo *info, gpointer data)
{
    (void)pad; (void)data;
    GstEvent *event = GST_PAD_PROBE_INFO_EVENT(info);
    /* Rate events from the previous segment must not survive a flush. Within
     * one segment earlier requests can still be completing at another sink;
     * dropping them as soon as the next request starts can strand its clock
     * synchronization. Sequence ordering also handles the counter wrapping. */
    if (GST_EVENT_TYPE(event) == GST_EVENT_INSTANT_RATE_CHANGE &&
        gst_util_seqnum_compare(gst_event_get_seqnum(event),
            (guint32)g_atomic_int_get(&player.rate_segment_seqnum)) <= 0)
        return GST_PAD_PROBE_DROP;
    return GST_PAD_PROBE_OK;
}

typedef struct {
    GstSegment segment;
    guint length_size;
} H264Preroll;

static GstPadProbeReturn
skip_nonreference_preroll(GstPad *pad, GstPadProbeInfo *info, gpointer data)
{
    (void)pad;
    H264Preroll *preroll = data;
    if (GST_PAD_PROBE_INFO_TYPE(info) & GST_PAD_PROBE_TYPE_EVENT_DOWNSTREAM) {
        GstEvent *event = GST_PAD_PROBE_INFO_EVENT(info);
        if (GST_EVENT_TYPE(event) == GST_EVENT_SEGMENT) {
            gst_event_copy_segment(event, &preroll->segment);
        } else if (GST_EVENT_TYPE(event) == GST_EVENT_CAPS) {
            GstCaps *caps; gst_event_parse_caps(event, &caps);
            const GstStructure *structure = gst_caps_get_structure(caps, 0);
            const char *format = gst_structure_get_string(structure, "stream-format");
            const GValue *value = gst_structure_get_value(structure, "codec_data");
            preroll->length_size = 0;
            if ((g_strcmp0(format, "avc") == 0 || g_strcmp0(format, "avc3") == 0) && value && GST_VALUE_HOLDS_BUFFER(value)) {
                GstMapInfo map;
                if (gst_buffer_map(gst_value_get_buffer(value), &map, GST_MAP_READ)) {
                    if (map.size > 4 && map.data[0] == 1) preroll->length_size = (map.data[4] & 3) + 1;
                    gst_buffer_unmap(gst_value_get_buffer(value), &map);
                }
            }
        }
        return GST_PAD_PROBE_OK;
    }
    GstBuffer *buffer = GST_PAD_PROBE_INFO_BUFFER(info);
    GstClockTime pts = GST_BUFFER_PTS(buffer), duration = GST_BUFFER_DURATION(buffer);
    if (!preroll->length_size || preroll->segment.format != GST_FORMAT_TIME || preroll->segment.rate <= 0 ||
        !GST_CLOCK_TIME_IS_VALID(pts) || !GST_CLOCK_TIME_IS_VALID(duration) || duration == 0 || duration >= GST_CLOCK_TIME_NONE - pts ||
        pts >= preroll->segment.start || pts + duration > preroll->segment.start || !GST_BUFFER_FLAG_IS_SET(buffer, GST_BUFFER_FLAG_DELTA_UNIT) ||
        GST_BUFFER_FLAG_IS_SET(buffer, GST_BUFFER_FLAG_DISCONT) || GST_BUFFER_FLAG_IS_SET(buffer, GST_BUFFER_FLAG_CORRUPTED))
        return GST_PAD_PROBE_OK;
    GstMapInfo map;
    if (!gst_buffer_map(buffer, &map, GST_MAP_READ)) return GST_PAD_PROBE_OK;
    gboolean nonreference = FALSE, valid = TRUE;
    gsize offset = 0;
    while (offset < map.size) {
        if (map.size - offset < preroll->length_size) { valid = FALSE; break; }
        guint length = 0;
        for (guint i = 0; i < preroll->length_size; i++) length = (length << 8) | map.data[offset++];
        if (!length || length > map.size - offset) { valid = FALSE; break; }
        guint header = map.data[offset], type = header & 31;
        if (type == 1 && !(header & 0xe0)) nonreference = TRUE;
        else if (type != 9 || (header & 0x80)) { valid = FALSE; break; }
        offset += length;
    }
    gst_buffer_unmap(buffer, &map);
    /* Reference pictures and headers must reach NVDEC. A non-reference
     * picture wholly before the requested segment cannot affect its frames. */
    if (valid && nonreference) return GST_PAD_PROBE_DROP;
    return GST_PAD_PROBE_OK;
}

static void
watch_sink_rate_events(GstBin *bin, GstBin *sub_bin, GstElement *element, gpointer data)
{
    (void)bin; (void)sub_bin; (void)data;
    GstElementFactory *factory = gst_element_get_factory(element);
    if (factory && g_str_equal(gst_plugin_feature_get_name(GST_PLUGIN_FEATURE(factory)), "nvh264dec")) {
        GstPad *input = gst_element_get_static_pad(element, "sink");
        H264Preroll *preroll = g_new0(H264Preroll, 1);
        gst_segment_init(&preroll->segment, GST_FORMAT_UNDEFINED);
        gst_pad_add_probe(input, GST_PAD_PROBE_TYPE_BUFFER | GST_PAD_PROBE_TYPE_EVENT_DOWNSTREAM,
                          skip_nonreference_preroll, preroll, g_free);
        gst_object_unref(input);
    }
    if (!GST_OBJECT_FLAG_IS_SET(element, GST_ELEMENT_FLAG_SINK) ||
        g_object_get_data(G_OBJECT(element), "video-rate-probe") != NULL)
        return;
    GstPad *pad = gst_element_get_static_pad(element, "sink");
    if (pad != NULL) {
        gst_pad_add_probe(pad, GST_PAD_PROBE_TYPE_EVENT_DOWNSTREAM, filter_stale_rate, NULL, NULL);
        g_object_set_data(G_OBJECT(element), "video-rate-probe", GINT_TO_POINTER(1));
        gst_object_unref(pad);
    }
}

#include "src/video-output.c"

static double
effective_playback_rate(void)
{
    return player.boost_active ? 2.0 :
        player.audio_only && player.trim_active ? player.audio_edit_speed : player.playback_rate;
}

static void
format_time(gint64 nanoseconds, char out[24])
{
    if (nanoseconds < 0)
        nanoseconds = 0;
    gint64 total = nanoseconds / GST_SECOND;
    gint64 hours = total / 3600;
    gint64 minutes = (total / 60) % 60;
    gint64 seconds = total % 60;
    if (hours > 0) {
        g_snprintf(out,
                   24,
                   "%" G_GINT64_FORMAT ":%02" G_GINT64_FORMAT ":%02" G_GINT64_FORMAT,
                   hours,
                   minutes,
                   seconds);
    } else {
        g_snprintf(out,
                   24,
                   "%02" G_GINT64_FORMAT ":%02" G_GINT64_FORMAT,
                   minutes,
                   seconds);
    }
}

static void
update_duration_label(gint64 position, gint64 duration)
{
    char time[24];
    format_time(player.show_remaining ? MAX((gint64)0, duration - position) : duration, time);
    char text[26];
    g_snprintf(text, sizeof(text), "%s%s", player.show_remaining ? "-" : "", time);
    const char *current_text = gtk_label_get_text(GTK_LABEL(player.duration_label));
    if (current_text == NULL || strcmp(current_text, text) != 0)
        gtk_label_set_text(GTK_LABEL(player.duration_label), text);
}

static gchar *
display_name_for_path(const char *path)
{
    return g_path_get_basename(path);
}

static void
set_cursor_hidden(gboolean hidden)
{
    if (player.window != NULL)
        gtk_widget_set_cursor_from_name(player.window, hidden ? "none" : NULL);
}

static gboolean
popover_is_open(GtkWidget *popover)
{
    return popover != NULL && gtk_widget_get_mapped(popover);
}

static gboolean
hide_controls_cb(gpointer user_data)
{
    (void)user_data;
    player.hide_id = 0;
    if (player.playbin == NULL || !player.controls_visible || player.status_visible)
        return G_SOURCE_REMOVE;
    if (player.audio_only || player.trim_active || player.crop_active || player.seeking)
        return G_SOURCE_REMOVE;
    if (popover_is_open(player.settings_popover) ||
        popover_is_open(player.info.popover) ||
        popover_is_open(player.actions_popover))
        return G_SOURCE_REMOVE;

    viewer_ui_header_set_revealed(&player.header, FALSE);
    gtk_revealer_set_reveal_child(GTK_REVEALER(player.bottom_wrap), FALSE);
    gtk_widget_set_sensitive(player.header.root, FALSE);
    gtk_widget_set_sensitive(player.bottom_wrap, FALSE);
    player.controls_visible = FALSE;
    update_tick_source();
    set_cursor_hidden(TRUE);
    return G_SOURCE_REMOVE;
}

static void
show_controls(void)
{
    if (player.window == NULL || player.status_visible || player.crop_active)
        return;
    viewer_ui_header_set_revealed(&player.header, TRUE);
    gtk_revealer_set_reveal_child(GTK_REVEALER(player.bottom_wrap), TRUE);
    gtk_widget_set_sensitive(player.header.root, TRUE);
    gtk_widget_set_sensitive(player.bottom_wrap, TRUE);
    player.controls_visible = TRUE;
    update_tick_source();
    tick_cb(NULL);
    set_cursor_hidden(FALSE);
    if (player.hide_id != 0)
        g_source_remove(player.hide_id);
    player.hide_id = g_timeout_add(5000, hide_controls_cb, NULL);
}

static void
update_play_icon(gboolean playing)
{
    if (player.play_image == NULL)
        return;
    gtk_image_set_from_icon_name(
        GTK_IMAGE(player.play_image),
        playing ? "media-playback-pause-symbolic" : "media-playback-start-symbolic");
    gtk_widget_set_tooltip_text(player.play_button,
                                playing ? "Pause (Space)"
                                        : "Play (Space)");
    if (player.trim_preview_image != NULL) {
        gtk_image_set_from_icon_name(GTK_IMAGE(player.trim_preview_image),
            playing ? "media-playback-pause-symbolic" : "media-playback-start-symbolic");
        gtk_widget_set_tooltip_text(player.trim_preview_button,
            playing ? "Pause preview (Space)" : "Preview clip (Space)");
    }
}

static void
update_fullscreen_icon(void)
{
    if (player.header.fullscreen_image == NULL)
        return;
    gboolean fullscreen = gtk_window_is_fullscreen(GTK_WINDOW(player.window));
    gtk_image_set_from_icon_name(
        GTK_IMAGE(player.header.fullscreen_image),
        fullscreen ? "view-restore-symbolic" : "view-fullscreen-symbolic");
    gtk_widget_set_tooltip_text(player.header.fullscreen_button,
                                fullscreen ? "Exit fullscreen (F)"
                                           : "Fullscreen (F)");
}

static gint64
frame_position_at(gint64 now)
{
    gint64 elapsed = MAX((gint64)0, now - player.last_position_time);
    /* Normally the backend refreshes the anchor every 100 ms. Do not let a
     * stalled decoder run the timeline far ahead of its last valid sample.
     * A rate worker deliberately suspends queries while playback continues. */
    if (!player.rate_busy) elapsed = MIN(elapsed, (gint64)150000);
    gint64 target = player.last_position_ns + (gint64)(elapsed * 1000.0 * player.applied_rate);
    if (player.visual_position_time > 0 && now >= player.visual_position_time) {
        gint64 step = (gint64)((now - player.visual_position_time) * 1000.0 * player.applied_rate);
        gint64 predicted = player.visual_position_ns + step;
        /* Backend samples and GTK's frame clock do not arrive at the same
         * instant. Correct their small phase error gradually, without moving
         * the playhead backwards at every position query. Explicit seeks
         * reset this clock, so backward seeking and loops remain immediate. */
        gint64 correction = CLAMP(target - predicted, -step / 10, step / 10);
        gint64 position = predicted + correction;
        if (!player.rate_busy && elapsed >= 150000)
            position = MIN(position, target);
        target = MAX(player.visual_position_ns, position);
    }
    player.visual_position_ns = target;
    player.visual_position_time = now;
    return target;
}

static gint64
frame_position(GdkFrameClock *clock)
{
    return frame_position_at(gdk_frame_clock_get_frame_time(clock));
}

static gboolean
progress_frame(GtkWidget *widget, GdkFrameClock *clock, gpointer data)
{
    (void)widget; (void)data;
    if (!player.is_playing || !player.controls_visible || player.status_visible ||
        player.trim_active || player.seeking || player.reload_seek_pending ||
        player.seek_preview_in_flight || player.seek_queued || player.at_eos ||
        player.last_position_time <= 0 || visible_duration() <= 0)
        return G_SOURCE_CONTINUE;

    gint64 position = CLAMP(visible_position(frame_position(clock)), 0, visible_duration());
    player.updating_position = TRUE;
    gtk_range_set_value(GTK_RANGE(player.seek_scale), position / (double)GST_SECOND);
    player.updating_position = FALSE;
    return G_SOURCE_CONTINUE;
}

static void
update_tick_source(void)
{
    gboolean needed = player.playbin != NULL && player.controls_visible &&
                      player.is_playing && !player.status_visible;
    if (!needed)
        player.visual_position_time = 0;
    if (needed && player.tick_id == 0)
        player.tick_id = g_timeout_add(100, tick_cb, NULL);
    else if (!needed && player.tick_id != 0) {
        g_source_remove(player.tick_id);
        player.tick_id = 0;
    }
    /* GTK drives the visible playhead at the monitor's refresh rate for both
     * video and audio. The separate timer still performs only ten backend
     * queries per second, so smooth audio progress adds no query load. */
    gboolean animate = needed && !player.trim_active && player.seek_scale != NULL;
    if (animate && player.progress_tick_id == 0)
        player.progress_tick_id = gtk_widget_add_tick_callback(player.seek_scale, progress_frame, NULL, NULL);
    else if (!animate && player.progress_tick_id != 0) {
        gtk_widget_remove_tick_callback(player.seek_scale, player.progress_tick_id);
        player.progress_tick_id = 0;
    }
}

static gboolean
query_position(gint64 *position)
{
    if (player.rate_busy) return FALSE;
    if (player.playbin == NULL) return FALSE;
    if (player.incomplete_eos) {
        *position = player.last_position_ns;
        return TRUE;
    }
    GstState state, pending;
    GstStateChangeReturn result = gst_element_get_state(player.playbin, &state, &pending, 0);
    if (state < GST_STATE_PAUSED || result == GST_STATE_CHANGE_ASYNC) return FALSE;
    gboolean ready = player.audio_only || g_atomic_int_get(&player.video_segment_ready);
    if (!ready) {
        if (player.video_sink == NULL) return FALSE;
        GstPad *pad = gst_element_get_static_pad(player.video_sink, "sink");
        if (pad == NULL) return FALSE;
        GstEvent *event = gst_pad_get_sticky_event(pad, GST_EVENT_SEGMENT, 0);
        gst_object_unref(pad);
        if (event == NULL) return FALSE;
        const GstSegment *segment = NULL;
        gst_event_parse_segment(event, &segment);
        ready = segment != NULL && segment->format == GST_FORMAT_TIME;
        if (ready) g_atomic_int_set(&player.video_segment_ready, 1);
        gst_event_unref(event);
    }
    gboolean found = ready && gst_element_query_position(player.playbin, GST_FORMAT_TIME, position);
    if (found) {
        player.last_position_ns = *position;
        player.last_position_time = g_get_monotonic_time();
    }
    return found;
}

static gboolean
tick_cb(gpointer user_data)
{
    (void)user_data;
    if (player.playbin == NULL || !player.controls_visible)
        return G_SOURCE_CONTINUE;

    /* The first preroll belongs to the beginning of the reopened file.
     * Keep the existing timeline until the seek to our saved position ends. */
    if (player.reload_seek_pending || player.seek_preview_in_flight) return G_SOURCE_CONTINUE;

    gint64 position = 0;
    gint64 duration = player.duration_ns;
    if (player.video_duration_ns > 0) duration = player.video_duration_ns;
    gboolean have_position = FALSE;
    if (player.rate_busy) {
        /* A non-flushing rate event can wait for a slow streaming pad. Keep
         * the visible timeline moving on the existing clock in that interval
         * without making GTK wait for another GStreamer query. */
        have_position = player.last_position_time > 0;
        position = position_hint();
        position = CLAMP(position, 0, MAX((gint64)0, duration));
    } else have_position = query_position(&position);
    gboolean have_duration = duration > 0 ||
        (!player.rate_busy && gst_element_query_duration(player.playbin, GST_FORMAT_TIME, &duration));
    char text[24];
    if (have_position) {
        format_time(visible_position(position), text);
        const char *current_pos = gtk_label_get_text(GTK_LABEL(player.position_label));
        if (current_pos == NULL || strcmp(current_pos, text) != 0)
            gtk_label_set_text(GTK_LABEL(player.position_label), text);
        if (player.trim_active && !player.seek_preview_in_flight) {
            if (player.audio_only || !player.is_playing || player.trim_drag_handle != 0) {
                player.trim_position_ns = position;
                trim_update_position();
            }
            GstState state = GST_STATE_NULL;
            gst_element_get_state(player.playbin, &state, NULL, 0);
            if (state == GST_STATE_PLAYING &&
                (position >= player.trim_end_ns || position < player.trim_start_ns))
                seek_to_position(player.trim_start_ns);
        }
        if (player.trim_applied && player.is_playing && position >= player.applied_end_ns) {
            if (player.loop) {
                if (player.trim_saved) reload_current_at(player.applied_start_ns, TRUE);
                else seek_to_position(player.applied_start_ns);
            }
            else {
                player.at_eos = TRUE;
                gst_element_set_state(player.playbin, GST_STATE_PAUSED);
                update_play_icon(FALSE);
            }
        }
    }
    if (have_duration && duration > 0) {
        gboolean duration_became_available = player.duration_ns <= 0;
        player.duration_ns = duration;
        update_duration_label(visible_position(position), visible_duration());
        if (duration_became_available)
            update_info();
        if (!player.seeking && !player.seek_preview_in_flight && have_position) {
            player.updating_position = TRUE;
            gtk_range_set_range(GTK_RANGE(player.seek_scale),
                                0.0,
                                (double)visible_duration() / GST_SECOND);
            if (player.progress_tick_id == 0 || player.at_eos)
                gtk_range_set_value(GTK_RANGE(player.seek_scale),
                                    (double)visible_position(position) / GST_SECOND);
            player.updating_position = FALSE;
        }
    }
    return G_SOURCE_CONTINUE;
}

static void
on_duration_clicked(gpointer data)
{
    (void)data;
    player.show_remaining = !player.show_remaining;
    save_preference("remaining-time", player.show_remaining);
    gtk_widget_set_tooltip_text(player.duration_label,
                                player.show_remaining ? "Show total duration"
                                                      : "Show remaining time");
    show_controls();
    tick_cb(NULL);
}

static char *
format_file_created(const char *path)
{
    GFile *file = g_file_new_for_path(path);
    GFileInfo *info = g_file_query_info(file,
                                        G_FILE_ATTRIBUTE_TIME_CREATED,
                                        G_FILE_QUERY_INFO_NONE,
                                        NULL,
                                        NULL);
    g_object_unref(file);
    if (info == NULL ||
        !g_file_info_has_attribute(info, G_FILE_ATTRIBUTE_TIME_CREATED)) {
        g_clear_object(&info);
        return g_strdup("Unavailable");
    }
    guint64 seconds =
        g_file_info_get_attribute_uint64(info, G_FILE_ATTRIBUTE_TIME_CREATED);
    GDateTime *date_time = g_date_time_new_from_unix_local((gint64)seconds);
    g_object_unref(info);
    if (date_time == NULL)
        return g_strdup("Unavailable");
    char *text = g_date_time_format(date_time, "%Y-%m-%d %H:%M");
    g_date_time_unref(date_time);
    return text;
}

static const char *
resolution_class(int width, int height)
{
    int long_side = MAX(width, height);
    int short_side = MIN(width, height);
    if (long_side >= 3800 || short_side >= 2160)
        return "4K";
    if (long_side >= 2500 || short_side >= 1440)
        return "2K";
    if (long_side >= 1900 || short_side >= 1080)
        return "1080p";
    if (long_side >= 1200 || short_side >= 720)
        return "720p";
    if (long_side > 0 && short_side > 0)
        return "SD";
    return NULL;
}

static gboolean
update_video_dimensions(void)
{
    if (player.rate_busy || player.audio_only) return FALSE;
    if (player.video_sink == NULL)
        return FALSE;
    GstPad *pad = gst_element_get_static_pad(player.video_output != NULL ? player.video_output : player.video_sink, "sink");
    if (pad == NULL)
        return FALSE;
    GstCaps *caps = gst_pad_get_current_caps(pad);
    gint64 video_duration = 0;
    if (gst_pad_peer_query_duration(pad, GST_FORMAT_TIME, &video_duration) && video_duration > 0)
        player.video_duration_ns = video_duration;
    gst_object_unref(pad);
    if (caps == NULL)
        return FALSE;
    const GstStructure *structure = gst_caps_get_structure(caps, 0);
    int width = 0;
    int height = 0;
    gboolean valid = gst_structure_get_int(structure, "width", &width) &&
                     gst_structure_get_int(structure, "height", &height);
    if (valid) {
        player.video_width = width;
        player.video_height = height;
        int numerator = 0, denominator = 1;
        if (gst_structure_get_fraction(structure, "framerate", &numerator, &denominator) && numerator > 0)
            player.frame_duration_ns = GST_SECOND * denominator / numerator;
    }
    gst_caps_unref(caps);
    return valid;
}

static void
update_info(void)
{
    if (player.playlist == NULL || player.playlist->len == 0) {
        viewer_ui_info_set(&player.info,
                           "No file open",
                           "Open a file to inspect details",
                           "");
        return;
    }

    const char *path = g_ptr_array_index(player.playlist, player.current_index);
    gchar *base = g_path_get_basename(path);
    const char *dot = strrchr(base, '.');
    gchar *format = dot != NULL && dot[1] != '\0'
                        ? g_ascii_strup(dot + 1, -1)
                        : g_strdup("Unknown");
    GStatBuf stat_info;
    gchar *size = g_stat(path, &stat_info) == 0
                      ? g_format_size_full((guint64)stat_info.st_size,
                                           G_FORMAT_SIZE_IEC_UNITS)
                      : g_strdup("Unknown");
    char *created = format_file_created(path);
    update_video_dimensions();
    int info_w = player.crop_applied ? player.applied_crop_w : player.video_width;
    int info_h = player.crop_applied ? player.applied_crop_h : player.video_height;
    const char *quality = resolution_class(info_w, info_h);
    char *resolution = quality != NULL
                           ? g_strdup_printf("%d × %d (%s)",
                                             info_w,
                                             info_h,
                                             quality)
                           : g_strdup("Detecting…");
    gchar *summary =
        g_strdup_printf("Resolution: %s\nFormat: %s\nSize: %s\nCreated: %s",
                        resolution,
                        format,
                        size,
                        created);
    if (player.audio_only) {
        g_free(summary);
        char *sound = player.audio_sample_rate > 0
            ? g_strdup_printf("%s · %d Hz · %d ch", player.audio_codec ? player.audio_codec : format,
                              player.audio_sample_rate, player.audio_channels)
            : g_strdup("Audio Track");
        summary = g_strdup_printf("Audio: %s\nFormat: %s\nSize: %s\nCreated: %s",
                                  sound, format, size, created);
        g_free(sound);
    }
    viewer_ui_info_set(&player.info, base, summary, path);
    g_free(resolution);
    g_free(created);
    g_free(summary);
    g_free(size);
    g_free(format);
    g_free(base);
}

static void
set_status(const char *title, const char *subtitle, gboolean visible)
{
    player.status_visible = visible;
    if (visible && player.transition_picture != NULL) {
        gtk_picture_set_paintable(GTK_PICTURE(player.transition_picture), NULL);
        gtk_widget_set_opacity(player.video_widget, 1.0);
    }
    g_free(player.last_error_message);
    player.last_error_message = NULL;
    if (visible && (title != NULL || subtitle != NULL)) {
        player.last_error_message = g_strdup(subtitle != NULL && *subtitle != '\0' ? subtitle : title);
    }
    if (title != NULL && *title != '\0') {
        gtk_label_set_text(GTK_LABEL(player.status_title), title);
        gtk_widget_set_visible(player.status_title, TRUE);
    } else {
        gtk_label_set_text(GTK_LABEL(player.status_title), "");
        gtk_widget_set_visible(player.status_title, FALSE);
    }
    gtk_label_set_text(GTK_LABEL(player.status_label), subtitle != NULL ? subtitle : "");
    gtk_widget_set_visible(player.status_box, visible);
    if (player.video_widget != NULL)
        gtk_widget_set_visible(player.video_widget, !visible);
    if (player.audio_view != NULL)
        gtk_widget_set_visible(player.audio_view, !visible && player.audio_only);
    if (player.video_widget != NULL)
        gtk_widget_set_opacity(player.video_widget,
            player.audio_only || player.video_frame_pending || transition_frame_held() ? 0.0 : 1.0);
    if (player.header.root != NULL)
        gtk_widget_set_visible(player.header.root, !visible);
    if (player.bottom_wrap != NULL)
        gtk_widget_set_visible(player.bottom_wrap, !visible);
    if (visible)
        set_cursor_hidden(FALSE);
}

static void
video_trim_heap(void)
{
#ifdef __GLIBC__
    malloc_trim(0);
#endif
}

static gboolean
release_unused_memory(gpointer data)
{
    (void)data;
    /* Decoder setup and reloads leave freed buffers in allocator arenas.
     * Return those pages once playback has settled, outside active edits. */
    if (player.seeking || player.rate_busy || player.trim_saving || player.reload_seek_pending)
        return G_SOURCE_CONTINUE;
    player.memory_cleanup_id = 0;
    video_trim_heap();
    return G_SOURCE_REMOVE;
}

#include "src/video-resume.c"

static void
load_current(void)
{
    if (player.trim_saving)
        return;
    if (player.trim_active)
        trim_cancel();
    if (player.crop_active)
        crop_cancel();
    if (player.playbin == NULL || player.playlist == NULL ||
        player.playlist->len == 0) {
        crop_clear_applied();
        return;
    }
    hold_transition_frame();
    if (!player.force_reload) {
        resume_save();
        player.saved_action = 0;
        gtk_popover_popdown(GTK_POPOVER(player.actions_popover));
    }
    frame_reset();
    if (!player.force_reload)
        frame_copy_reset();
    cancel_hold();
    if (player.incomplete_eos) {
        if (player.notice_id != 0) g_source_remove(player.notice_id);
        player.notice_id = 0;
        gtk_revealer_set_reveal_child(GTK_REVEALER(player.notice_revealer), FALSE);
    }
    player.incomplete_eos = FALSE;
    int saved_source_fd = -1;
    if (player.trim_saved) {
        saved_source_fd = player.trim_source_fd;
        player.trim_source_fd = -1;
        player.trim_saved = FALSE;
    }
    g_atomic_int_inc(&player.media_generation);
    if (player.rate_timer_id != 0) g_source_remove(player.rate_timer_id);
    player.rate_timer_id = 0;
    player.trim_applied = FALSE;
    crop_clear_applied();
    apply_audio_volume();
    player.at_eos = FALSE;
    player.reload_seek_pending = FALSE;
    player.last_position_ns = 0;
    player.last_position_time = 0;
    player.issued_seek_seconds = 0;
    player.visual_position_time = 0;
    g_atomic_int_set(&player.instant_rate_seqnum, GST_SEQNUM_INVALID);
    player.seeking = FALSE;
    player.seeking_touch = FALSE;
    player.trim_seeking = FALSE;
    player.trim_drag_handle = 0;
    player.seek_preview_in_flight = FALSE;
    player.seek_queued = FALSE;
    player.repeat_pending = FALSE;
    if (player.repeat_recovery_id != 0) g_source_remove(player.repeat_recovery_id);
    player.repeat_recovery_id = 0;
    if (player.seek_watchdog_id != 0) g_source_remove(player.seek_watchdog_id);
    player.seek_watchdog_id = 0;
    player.resume_after_seek = FALSE;
    player.seek_resume_pending = FALSE;
    player.duration_ns = 0;
    player.video_duration_ns = 0;
    player.frame_duration_ns = GST_SECOND / 30;
    player.applied_rate = 1.0;
    player.is_playing = FALSE;
    player.video_width = 0;
    player.video_height = 0;
    player.rate_needs_apply = fabs(effective_playback_rate() - 1.0) > 0.001;
    if (player.current_index >= player.playlist->len)
        player.current_index = 0;

    const char *path = g_ptr_array_index(player.playlist, player.current_index);
    gboolean was_audio = player.audio_only;
    gboolean audio = g_strcmp0(player.audio_probed_path, path) == 0
        ? player.audio_probed_only : is_audio_path(path);
    player.video_frame_pending = !audio;
    audio_set_mode(audio);
    gint64 resume_position = resume_prepare(path, player.force_reload);
    char *source = player.trim_source_fd >= 0 ? g_strdup_printf("/proc/self/fd/%d", player.trim_source_fd) : NULL;
    gchar *uri = gst_filename_to_uri(source != NULL ? source : path, NULL);
    g_free(source);
    gchar *title = display_name_for_path(path);
    GstBus *bus = gst_element_get_bus(player.playbin);
    gst_bus_set_flushing(bus, TRUE);
    g_mutex_lock(&rate_mutex);
    g_atomic_int_set(&player.instant_rate_seqnum, GST_SEQNUM_INVALID);
    g_atomic_int_set(&player.rate_segment_seqnum, gst_util_seqnum_next());
    gboolean reloading = player.force_reload;
    gst_element_set_state(player.playbin, player.force_reload || was_audio != audio ? GST_STATE_NULL : GST_STATE_READY);
    if (saved_source_fd >= 0) close(saved_source_fd);
    g_atomic_int_set(&player.video_segment_ready, 0);
    atomic_store_explicit(&player.video_last_end_ns, 0, memory_order_relaxed);
    guint flags = 0;
    g_object_get(player.playbin, "flags", &flags, NULL);
    if (audio) {
        flags &= ~((1u << 0) | (1u << 2) | (1u << 3));
        release_video_output();
    } else {
        flags |= (1u << 0) | (1u << 2);
        ensure_video_output();
    }
    g_object_set(player.playbin, "flags", flags, NULL);
    audio_configure_filter(audio);
    player.force_reload = FALSE;
    gst_bus_set_flushing(bus, FALSE);
    gst_object_unref(bus);
    g_object_set(player.playbin, "uri", uri, NULL);
    player.transition_frame_serial = g_atomic_int_get(&player.rendered_frames);
    /* A reload first prerolls at the beginning of the file, then seeks to
     * the saved position. Keep that temporary frame off screen. */
    if (player.video_sink != NULL)
        g_object_set(player.video_sink, "show-preroll-frame", !reloading, NULL);
    if (resume_position > 0) {
        player.reload_seek_pending = TRUE;
        player.reload_position_ns = resume_position;
        player.reload_playing = TRUE;
    }
    gst_element_set_state(player.playbin, reloading || resume_position > 0 ? GST_STATE_PAUSED : GST_STATE_PLAYING);
    g_mutex_unlock(&rate_mutex);
    gtk_label_set_text(GTK_LABEL(player.header.title_label), title);
    gtk_window_set_title(GTK_WINDOW(player.window), title);
    gtk_widget_set_sensitive(player.header.previous_button, player.current_index > 0);
    gtk_widget_set_sensitive(player.header.next_button, player.current_index + 1 < player.playlist->len);
    if (!reloading && resume_position <= 0) {
        gtk_label_set_text(GTK_LABEL(player.position_label), "00:00");
        update_duration_label(0, 0);
        player.updating_position = TRUE;
        gtk_range_set_range(GTK_RANGE(player.seek_scale), 0, 1);
        gtk_range_set_value(GTK_RANGE(player.seek_scale), 0);
        player.updating_position = FALSE;
    }
    set_status(NULL, NULL, FALSE);
    audio_load_metadata(path);
    update_info();
    show_controls();
    if (player.memory_cleanup_id != 0) g_source_remove(player.memory_cleanup_id);
    player.memory_cleanup_id = g_timeout_add_seconds_full(G_PRIORITY_LOW, 2,
                                                          release_unused_memory, NULL, NULL);
    g_free(title);
    g_free(uri);
}

static void
select_playlist_index(guint index)
{
    if (player.trim_saving) {
        GPtrArray *paths = g_ptr_array_new_with_free_func(g_free);
        g_ptr_array_add(paths, g_strdup(g_ptr_array_index(player.playlist, index)));
        replace_playlist(paths);
        return;
    }
    player.current_index = index;
    load_current();
}

static void
play_next(void)
{
    if (player.trim_active || player.playlist == NULL ||
        player.current_index + 1 >= player.playlist->len)
        return;
    select_playlist_index(player.current_index + 1);
}

static void
play_previous(void)
{
    if (player.trim_active || player.playlist == NULL || player.current_index == 0)
        return;
    select_playlist_index(player.current_index - 1);
}

static void
reload_current_at(gint64 position, gboolean playing)
{
    hold_transition_frame();
    int saved_source_fd = -1;
    if (player.trim_saved) {
        position = visible_position(position);
        player.trim_saved = FALSE;
        player.trim_applied = FALSE;
        saved_source_fd = player.trim_source_fd;
        player.trim_source_fd = -1;
    }
    gboolean applied = player.trim_applied, editing = player.trim_active, saving = player.trim_saving;
    gboolean dragging = player.seeking, touch = player.seeking_touch;
    gboolean trim_dragging = player.trim_seeking;
    int trim_handle = player.trim_drag_handle;
    gboolean resume = player.resume_after_seek, resume_pending = player.seek_resume_pending;
    double upper = gtk_adjustment_get_upper(gtk_range_get_adjustment(GTK_RANGE(player.seek_scale)));
    double selected = gtk_range_get_value(GTK_RANGE(player.seek_scale));
    gint64 start = player.applied_start_ns, end = player.applied_end_ns;
    player.trim_active = FALSE;
    player.trim_saving = FALSE;
    player.force_reload = TRUE;
    load_current();
    if (saved_source_fd >= 0) close(saved_source_fd);
    player.trim_saving = saving;
    player.trim_active = editing;
    player.trim_applied = applied;
    audio_update_fades();
    apply_audio_volume();
    player.seeking = dragging;
    player.seeking_touch = touch;
    player.trim_seeking = trim_dragging;
    player.trim_drag_handle = trim_handle;
    player.resume_after_seek = resume;
    player.seek_resume_pending = resume_pending;
    if (dragging) {
        player.updating_position = TRUE;
        gtk_range_set_range(GTK_RANGE(player.seek_scale), 0, upper);
        gtk_range_set_value(GTK_RANGE(player.seek_scale), selected);
        player.updating_position = FALSE;
        player.pending_seek_seconds = selected;
    }
    player.applied_start_ns = start;
    player.applied_end_ns = end;
    player.reload_position_ns = position;
    player.reload_playing = playing && !dragging;
    player.reload_seek_pending = TRUE;
    player.is_playing = player.reload_playing;
    player.last_position_ns = position;
    player.last_position_time = g_get_monotonic_time();
    if (!playing || dragging) gst_element_set_state(player.playbin, GST_STATE_PAUSED);
    if (editing) {
        gtk_widget_set_sensitive(player.header.previous_button, FALSE);
        gtk_widget_set_sensitive(player.header.next_button, FALSE);
    }
}

static void
toggle_play(void)
{
    frame_reset();
    if (player.playbin == NULL || player.playlist == NULL ||
        player.playlist->len == 0)
        return;
    if (player.seeking) return;
    if (player.reload_seek_pending) {
        /* The decoder must finish its hidden preroll before it can play.
         * A click here changes the intended state, not that temporary pause. */
        player.reload_playing = !player.reload_playing;
        player.is_playing = player.reload_playing;
        update_play_icon(player.reload_playing);
        show_feedback(player.reload_playing ? 1 : 2);
        show_controls();
        return;
    }
    if (player.repeat_pending) {
        player.is_playing = !player.is_playing;
        gst_element_set_state(player.playbin, player.is_playing ? GST_STATE_PLAYING : GST_STATE_PAUSED);
        update_play_icon(player.is_playing);
        update_tick_source();
        show_feedback(player.is_playing ? 1 : 2);
        show_controls();
        return;
    }
    if (player.at_eos) {
        /* An exhausted pipeline may still report PLAYING while a held key
         * or a pending state change completes. Restart before testing state. */
        reload_current_at(player.trim_applied ? player.applied_start_ns : 0, TRUE);
        update_play_icon(TRUE);
        show_feedback(1);
        show_controls();
        return;
    }
    GstState state = GST_STATE_NULL, pending = GST_STATE_VOID_PENDING;
    gst_element_get_state(player.playbin, &state, &pending, 0);
    if (state == GST_STATE_PLAYING || pending == GST_STATE_PLAYING) {
        player.is_playing = FALSE;
        gst_element_set_state(player.playbin, GST_STATE_PAUSED);
        update_play_icon(FALSE);
        show_feedback(2);
    } else {
        player.is_playing = TRUE;
        gst_element_set_state(player.playbin, GST_STATE_PLAYING);
        update_play_icon(TRUE);
        show_feedback(1);
    }
    show_controls();
}

static gboolean
seek_watchdog(gpointer data)
{
    (void)data;
    if (!player.seek_preview_in_flight) {
        player.seek_watchdog_id = 0;
        return G_SOURCE_REMOVE;
    }
    GstState state, pending;
    gst_element_get_state(player.playbin, &state, &pending, 0);
    gint64 elapsed = g_get_monotonic_time() - player.seek_started;
    gint64 position = 0;
    gboolean have_position = elapsed > 250000 && query_position(&position);
    double allowance = state == GST_STATE_PLAYING ? elapsed / 1000000.0 * effective_playback_rate() : 0;
    gboolean near_target = have_position && fabs((double)position / GST_SECOND - player.issued_seek_seconds) < .25 + allowance;
    if ((elapsed > 250000 && pending == GST_STATE_VOID_PENDING && near_target) || elapsed > 3000000) {
        player.seek_watchdog_id = 0;
        complete_seek();
        return G_SOURCE_REMOVE;
    }
    return G_SOURCE_CONTINUE;
}

static gboolean
seek_to_position(gint64 target)
{
    if (!frame_seek_call) frame_reset();
    if (player.playbin == NULL)
        return FALSE;
    gint64 duration = 0;
    duration = player.duration_ns;
    if (duration <= 0 && !player.rate_busy)
        gst_element_query_duration(player.playbin, GST_FORMAT_TIME, &duration);
    gint64 frame = frame_precision ? 0 : MAX((gint64)GST_MSECOND, player.frame_duration_ns);
    gint64 margin = frame_precision ? 1 : GST_MSECOND;
    if (player.trim_active)
        target = CLAMP(target, player.trim_start_ns, MAX(player.trim_start_ns, player.trim_end_ns - frame - margin));
    if (player.trim_applied)
        target = CLAMP(target, player.applied_start_ns, MAX(player.applied_start_ns, player.applied_end_ns - frame - margin));
    target = MAX((gint64)0, target);
    if (duration > 0)
        target = MIN(target, MAX((gint64)0, (player.video_duration_ns > 0 ? player.video_duration_ns : duration) -
                                 frame - margin));
    if (player.reload_seek_pending) {
        player.reload_position_ns = target;
        return TRUE;
    }
    if (player.at_eos) {
        reload_current_at(target, player.is_playing);
        return TRUE;
    }
    if (player.seek_preview_in_flight || player.rate_busy) {
        player.queued_seek_ns = target;
        player.seek_queued = TRUE;
        return TRUE;
    }
    player.at_eos = FALSE;
    g_atomic_int_set(&player.instant_rate_seqnum, GST_SEQNUM_INVALID);
    g_atomic_int_set(&player.rate_segment_seqnum, gst_util_seqnum_next());
    gboolean accepted = gst_element_seek(player.playbin,
                     effective_playback_rate(),
                     GST_FORMAT_TIME,
                     GST_SEEK_FLAG_FLUSH | GST_SEEK_FLAG_ACCURATE,
                     GST_SEEK_TYPE_SET,
                     target,
                     player.trim_active || player.trim_applied ? GST_SEEK_TYPE_SET : GST_SEEK_TYPE_NONE,
                     player.trim_active ? player.trim_end_ns : player.trim_applied ? player.applied_end_ns : (gint64)GST_CLOCK_TIME_NONE);
    if (accepted) {
        player.seek_preview_in_flight = TRUE;
        player.issued_seek_seconds = (double)target / GST_SECOND;
        player.applied_rate = effective_playback_rate();
        player.seek_started = g_get_monotonic_time();
        player.last_position_ns = target;
        player.last_position_time = player.seek_started;
        player.visual_position_time = 0;
        player.seek_watchdog_id = g_timeout_add(50, seek_watchdog, NULL);
    }
    return accepted;
}

static void
complete_seek(void)
{
    player.seek_preview_in_flight = FALSE;
    if (player.seek_watchdog_id != 0) g_source_remove(player.seek_watchdog_id);
    player.seek_watchdog_id = 0;
    if (player.seek_queued) {
        gint64 target = player.queued_seek_ns;
        player.seek_queued = FALSE;
        frame_seek_call = frame_precision;
        seek_to_position(target);
        frame_seek_call = FALSE;
    } else {
        if (player.repeat_pending) {
            player.repeat_pending = FALSE;
            gst_element_set_state(player.playbin,
                player.is_playing && !player.seeking ? GST_STATE_PLAYING : GST_STATE_PAUSED);
        }
        if (player.seek_resume_pending && !player.seeking) {
            player.seek_resume_pending = FALSE;
            gst_element_set_state(player.playbin, GST_STATE_PLAYING);
            update_play_icon(TRUE);
        }
        if (player.rate_needs_apply) apply_effective_rate();
        tick_cb(NULL);
        frame_precision = FALSE;
        frame_next();
    }
}

#include "src/video-step.c"

static void
seek_relative(gint seconds)
{
    frame_reset();
    if (player.playbin == NULL)
        return;
    gint64 position = 0;
    gint64 duration = 0;
    if (player.seek_preview_in_flight || player.seek_queued)
        position = player.seek_queued ? player.queued_seek_ns : (gint64)(player.issued_seek_seconds * GST_SECOND);
    else if (!query_position(&position)) {
        if (player.last_position_time <= 0) return;
        position = position_hint();
    }
    duration = player.duration_ns;
    if (duration <= 0 && !player.rate_busy)
        gst_element_query_duration(player.playbin, GST_FORMAT_TIME, &duration);
    gint64 target = CLAMP(position + (gint64)seconds * GST_SECOND,
                          0,
                          duration > 0 ? duration : G_MAXINT64);
    seek_to_position(target);
    show_feedback(seconds);
    show_controls();
}

#include "src/video-rate.c"

static gboolean
activate_hold(gpointer data)
{
    (void)data;
    player.hold_id = 0;
    if ((!player.mouse_down && !player.space_down) || player.status_visible ||
        player.playbin == NULL || player.playlist == NULL)
        return G_SOURCE_REMOVE;
    GstState state = GST_STATE_NULL;
    GstState pending = GST_STATE_VOID_PENDING;
    gst_element_get_state(player.playbin, &state, &pending, 0);
    player.boost_restore_paused = state != GST_STATE_PLAYING && pending != GST_STATE_PLAYING;
    if (player.at_eos) {
        /* Holding play after the end must reopen the media too. load_current
         * cancels input holds, so restore the physical key/button afterwards. */
        gboolean mouse_down = player.mouse_down, space_down = player.space_down;
        reload_current_at(player.trim_applied ? player.applied_start_ns : 0, TRUE);
        player.mouse_down = mouse_down;
        player.space_down = space_down;
    }
    player.boost_active = TRUE;
    apply_effective_rate();
    gst_element_set_state(player.playbin, GST_STATE_PLAYING);
    gtk_widget_set_visible(player.boost_revealer, TRUE);
    gtk_revealer_set_reveal_child(GTK_REVEALER(player.boost_revealer), TRUE);
    show_controls();
    return G_SOURCE_REMOVE;
}

static void
begin_hold(void)
{
    if (player.hold_id == 0 && !player.boost_active && !player.status_visible && !player.trim_active)
        player.hold_id = g_timeout_add(250, activate_hold, NULL);
}

static void
finish_hold(void)
{
    if (player.hold_id != 0) {
        g_source_remove(player.hold_id);
        player.hold_id = 0;
    }
    if (!player.boost_active)
        return;
    player.boost_active = FALSE;
    player.playback_rate = 1.0;
    gtk_range_set_value(GTK_RANGE(player.speed_scale), 1.0);
    apply_effective_rate();
    if (player.boost_restore_paused) {
        if (player.reload_seek_pending) player.reload_playing = FALSE;
        gst_element_set_state(player.playbin, GST_STATE_PAUSED);
    }
    gtk_revealer_set_reveal_child(GTK_REVEALER(player.boost_revealer), FALSE);
    gtk_widget_set_visible(player.boost_revealer, FALSE);
    show_controls();
}

static void
cancel_hold(void)
{
    player.mouse_down = FALSE;
    player.space_down = FALSE;
    player.ignore_mouse_release = FALSE;
    finish_hold();
}

static void
seek_to_seconds(double seconds)
{
    frame_reset();
    if (player.playbin == NULL)
        return;
    gint64 target = (gint64)llround(MAX(0.0, seconds) * GST_SECOND);
    if (player.trim_applied) target += player.applied_start_ns;
    seek_to_position(target);
}

static void
issue_preview_seek(void)
{
    if (player.playbin == NULL || !player.seeking)
        return;
    seek_to_seconds(player.pending_seek_seconds);
}

static void
toggle_fullscreen(void)
{
    if (gtk_window_is_fullscreen(GTK_WINDOW(player.window)))
        gtk_window_unfullscreen(GTK_WINDOW(player.window));
    else
        gtk_window_fullscreen(GTK_WINDOW(player.window));
}

static void
replace_playlist(GPtrArray *paths)
{
    if (paths == NULL)
        return;
    if (paths->len == 0) {
        g_ptr_array_unref(paths);
        return;
    }
    if (video_startup_pending) {
        g_clear_pointer(&video_startup_paths, g_ptr_array_unref);
        video_startup_paths = paths;
        set_status(NULL, NULL, FALSE);
        return;
    }
    if (player.trim_saving) {
        g_clear_pointer(&player.pending_playlist, g_ptr_array_unref);
        player.pending_playlist = paths;
        trim_cancel();
        return;
    }
    if (player.trim_active)
        trim_cancel();
    if (player.crop_active)
        crop_cancel();
    player.playlist_serial++;
    if (player.playlist != NULL)
        g_ptr_array_unref(player.playlist);
    player.playlist = paths;
    player.current_index = 0;
    load_current();
    if (paths->len == 1)
        scan_video_directory(g_ptr_array_index(paths, 0));
}

static gboolean
is_audio_path(const char *path)
{
    const char *dot = strrchr(path, '.');
    static const char *extensions[] = {".mp3", ".flac", ".m4a", ".m4b", ".aac", ".wav", ".wave",
        ".ogg", ".oga", ".opus", ".aif", ".aiff", ".wma", ".mka", ".ape", ".wv", ".ac3", ".amr", NULL};
    for (guint i = 0; dot != NULL && extensions[i] != NULL; i++)
        if (g_ascii_strcasecmp(dot, extensions[i]) == 0) return TRUE;
    char *type = g_content_type_guess(path, NULL, 0, NULL);
    char *mime = type ? g_content_type_get_mime_type(type) : NULL;
    gboolean audio = mime && g_str_has_prefix(mime, "audio/");
    g_free(mime); g_free(type);
    return audio;
}

static gboolean
is_media_path(const char *path)
{
    if (is_audio_path(path)) return TRUE;
    const char *dot = strrchr(path, '.');
    static const char *extensions[] = {
        ".mp4", ".mkv", ".webm", ".mov", ".avi", ".m4v", ".mpg",
        ".mpeg", ".ts", ".mts", ".m2ts", ".ogv", ".ogg", ".flv", ".wmv",
        ".asf", ".vob", ".3gp", ".3g2", ".mxf", ".f4v", ".m2v", ".divx", NULL};
    for (guint i = 0; dot != NULL && extensions[i] != NULL; i++) {
        if (g_ascii_strcasecmp(dot, extensions[i]) == 0)
            return TRUE;
    }
    gboolean uncertain = FALSE;
    char *content_type = g_content_type_guess(path, NULL, 0, &uncertain);
    /* Telegram cache files may have no extension or end in .partial.
     * Ask GIO to inspect their contents, as the file manager does. Keep
     * the filename-only fast path for known formats during directory scans. */
    if (uncertain) {
        GFile *file = g_file_new_for_path(path);
        GFileInfo *info = g_file_query_info(file, G_FILE_ATTRIBUTE_STANDARD_CONTENT_TYPE,
                                          G_FILE_QUERY_INFO_NONE, NULL, NULL);
        if (info != NULL) {
            const char *detected = g_file_info_get_content_type(info);
            if (detected != NULL) {
                g_free(content_type);
                content_type = g_strdup(detected);
            }
            g_object_unref(info);
        }
        g_object_unref(file);
    }
    char *mime = content_type != NULL ? g_content_type_get_mime_type(content_type) : NULL;
    gboolean video = mime != NULL && g_str_has_prefix(mime, "video/");
    g_free(mime);
    g_free(content_type);
    return video;
}

typedef struct {
    char *path;
    guint serial;
} DirectoryScan;

static void
directory_scan_free(gpointer data)
{
    DirectoryScan *scan = data;
    g_free(scan->path);
    g_free(scan);
}

static void
directory_scan_worker(GTask *task, gpointer object, gpointer data, GCancellable *cancel)
{
    (void)object;
    (void)cancel;
    DirectoryScan *scan = data;
    GPtrArray *paths = g_ptr_array_new_with_free_func(g_free);
    char *directory = g_path_get_dirname(scan->path);
    DIR *d = opendir(directory);
    if (d != NULL) {
        struct dirent *ent;
        while ((ent = readdir(d)) != NULL) {
            if (ent->d_name[0] == '.') continue;
            if (ent->d_type != DT_REG && ent->d_type != DT_UNKNOWN && ent->d_type != DT_LNK) continue;
            char *path = g_build_filename(directory, ent->d_name, NULL);
            gboolean ok = FALSE;
            if (ent->d_type == DT_REG)
                ok = is_media_path(path);
            else if (is_media_path(path) && g_file_test(path, G_FILE_TEST_IS_REGULAR))
                ok = TRUE;
            /* Automatically discovered neighbours stay in the same media kind.
             * Explicitly opening several files may still create a mixed queue. */
            if (ok && is_audio_path(path) != is_audio_path(scan->path)) ok = FALSE;
            if (ok)
                g_ptr_array_add(paths, path);
            else
                g_free(path);
        }
        closedir(d);
    }
    gboolean found = FALSE;
    for (guint i = 0; i < paths->len; i++)
        found |= g_str_equal(scan->path, g_ptr_array_index(paths, i));
    if (!found) g_ptr_array_add(paths, g_strdup(scan->path));
    viewer_ui_sort_paths(paths);
    g_free(directory);
    video_trim_heap();
    g_task_return_pointer(task, paths, (GDestroyNotify)g_ptr_array_unref);
}

static void
directory_scan_done(GObject *object, GAsyncResult *result, gpointer data)
{
    (void)object;
    (void)data;
    DirectoryScan *scan = g_task_get_task_data(G_TASK(result));
    GPtrArray *paths = g_task_propagate_pointer(G_TASK(result), NULL);
    if (player.playbin == NULL || player.playlist_serial != scan->serial) {
        g_ptr_array_unref(paths);
        return;
    }
    for (guint i = 0; i < paths->len; i++) {
        if (g_str_equal(scan->path, g_ptr_array_index(paths, i))) {
            player.current_index = i;
            break;
        }
    }
    g_ptr_array_unref(player.playlist);
    player.playlist = paths;
    gtk_widget_set_sensitive(player.header.previous_button, !player.trim_active && player.current_index > 0);
    gtk_widget_set_sensitive(player.header.next_button, !player.trim_active && player.current_index + 1 < paths->len);
    audio_prefetch_neighbors();
}

static void
scan_video_directory(const char *path)
{
    DirectoryScan *scan = g_new0(DirectoryScan, 1);
    scan->path = g_strdup(path);
    scan->serial = player.playlist_serial;
    GTask *task = g_task_new(player.window, NULL, directory_scan_done, NULL);
    g_task_set_task_data(task, scan, directory_scan_free);
    g_task_run_in_thread(task, directory_scan_worker);
    g_object_unref(task);
}

static void
file_dialog_finished(GObject *source_object,
                     GAsyncResult *result,
                     gpointer user_data)
{
    (void)user_data;
    GError *error = NULL;
    GListModel *files =
        gtk_file_dialog_open_multiple_finish(GTK_FILE_DIALOG(source_object), result, &error);
    player.picker_open = FALSE;
    if (files != NULL) {
        GPtrArray *paths = g_ptr_array_new_with_free_func(g_free);
        guint count = g_list_model_get_n_items(files);
        for (guint i = 0; i < count; i++) {
            GFile *file = g_list_model_get_item(files, i);
            char *path = g_file_get_path(file);
            if (path != NULL && is_media_path(path))
                g_ptr_array_add(paths, path);
            else
                g_free(path);
            g_object_unref(file);
        }
        g_object_unref(files);
        replace_playlist(paths);
    } else if (error != NULL &&
               !g_error_matches(error, GTK_DIALOG_ERROR, GTK_DIALOG_ERROR_DISMISSED) &&
               !g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED)) {
        set_status("Failed to play video", error->message, TRUE);
    }
    g_clear_error(&error);
}

static void
open_dialog(void)
{
    if (player.picker_open)
        return;
    player.picker_open = TRUE;
    if (popover_is_open(player.settings_popover))
        gtk_popover_popdown(GTK_POPOVER(player.settings_popover));
    GtkFileDialog *dialog = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dialog, "Open Video or Track");
    GtkFileFilter *filter = gtk_file_filter_new();
    gtk_file_filter_set_name(filter, "Video and Audio");
    gtk_file_filter_add_mime_type(filter, "video/*");
    gtk_file_filter_add_mime_type(filter, "audio/*");
    GListStore *filters = g_list_store_new(GTK_TYPE_FILE_FILTER);
    g_list_store_append(filters, filter);
    gtk_file_dialog_set_filters(dialog, G_LIST_MODEL(filters));
    gtk_file_dialog_set_default_filter(dialog, filter);
    g_object_unref(filters);
    g_object_unref(filter);
    gtk_file_dialog_open_multiple(dialog,
                                  GTK_WINDOW(player.window),
                                  NULL,
                                  file_dialog_finished,
                                  NULL);
    g_object_unref(dialog);
}

static gboolean
recover_stalled_repeat(gpointer data)
{
    (void)data;
    player.repeat_recovery_id = 0;
    /* Some demuxer/decoder combinations acknowledge a seek from EOS without
     * producing another frame. Reload only after proving that no frame arrived,
     * and never override a user pause or a newer seek. */
    if (player.playbin != NULL && player.is_playing && (player.loop || player.trim_active) &&
        !player.seeking && !player.seek_preview_in_flight && !player.reload_seek_pending &&
        !player.rate_busy && !player.seek_queued &&
        g_atomic_int_get(&player.rendered_frames) == player.repeat_frame_serial)
        reload_current_at(player.trim_active ? player.trim_start_ns :
                          player.trim_applied ? player.applied_start_ns : 0, TRUE);
    return G_SOURCE_REMOVE;
}

static gboolean
stop_incomplete_video(void)
{
    if (player.audio_only || player.trim_active || player.trim_applied) return FALSE;
    gint64 duration = player.video_duration_ns > 0 ? player.video_duration_ns : player.duration_ns;
    gint64 decoded_end = atomic_load_explicit(&player.video_last_end_ns, memory_order_relaxed);
    /* Container duration describes the intended file, even when Telegram's
     * local copy contains only the beginning. Check frames already delivered
     * to the sink; opening a file must not require a separate full scan. */
    if (duration <= 0 || decoded_end <= 0 ||
        duration - decoded_end <= MAX((gint64)GST_SECOND, player.frame_duration_ns * 3))
        return FALSE;
    if (player.seek_queued) {
        gint64 target = player.queued_seek_ns;
        gboolean playing = player.is_playing || player.seek_resume_pending;
        reload_current_at(target, playing);
        return TRUE;
    }
    frame_reset();
    player.incomplete_eos = TRUE;
    player.at_eos = TRUE;
    player.seek_preview_in_flight = FALSE;
    player.seek_resume_pending = FALSE;
    player.resume_after_seek = FALSE;
    player.reload_seek_pending = FALSE;
    player.repeat_pending = FALSE;
    if (player.seek_watchdog_id != 0) g_source_remove(player.seek_watchdog_id);
    player.seek_watchdog_id = 0;
    if (player.repeat_recovery_id != 0) g_source_remove(player.repeat_recovery_id);
    player.repeat_recovery_id = 0;
    gint64 target = (gint64)llround(player.issued_seek_seconds * GST_SECOND);
    player.last_position_ns = target > decoded_end ? target : MAX((gint64)0, decoded_end - player.frame_duration_ns);
    player.last_position_time = g_get_monotonic_time();
    player.visual_position_time = 0;
    gst_element_set_state(player.playbin, GST_STATE_PAUSED);
    update_play_icon(FALSE);
    tick_cb(NULL);
    show_controls();
    video_notice("This part of the video is unavailable. The file may be corrupted or incomplete.", TRUE);
    return TRUE;
}

static gboolean
bus_cb(GstBus *bus, GstMessage *message, gpointer user_data)
{
    (void)bus;
    (void)user_data;
    switch (GST_MESSAGE_TYPE(message)) {
    case GST_MESSAGE_EOS:
        if (stop_incomplete_video()) break;
        if (!player.audio_only && !player.trim_active && !player.trim_applied) {
            player.at_eos = TRUE;
            resume_save();
        }
        if (player.trim_active || player.loop) {
            /* Keep the decoder and audio clock alive across a repeat. A
             * flushing seek keeps the sink's last frame. Taking an offscreen
             * snapshot here stalls GTK on every repeat of a very short clip,
             * especially with a fullscreen 10-bit frame. Only file reloads
             * need the separate transition picture. */
            player.at_eos = FALSE;
            player.repeat_pending = TRUE;
            if (player.repeat_recovery_id != 0) g_source_remove(player.repeat_recovery_id);
            player.repeat_recovery_id = 0;
            player.repeat_frame_serial = g_atomic_int_get(&player.rendered_frames);
            if (!player.audio_only && visible_duration() <= GST_SECOND)
                player.repeat_recovery_id = g_timeout_add(
                    (guint)CLAMP(player.frame_duration_ns / GST_MSECOND * 2, 50, 250),
                    recover_stalled_repeat, NULL);
            if (!seek_to_position(player.trim_active ? player.trim_start_ns :
                                  player.trim_applied ? player.applied_start_ns : 0))
                player.repeat_pending = FALSE;
        } else if (player.trim_applied) {
            player.at_eos = TRUE;
            gst_element_set_state(player.playbin, GST_STATE_PAUSED);
            update_play_icon(FALSE);
            show_controls();
        } else if (player.playlist != NULL && player.current_index + 1 < player.playlist->len) {
            play_next();
        } else {
            player.at_eos = TRUE;
            gst_element_set_state(player.playbin, GST_STATE_PAUSED);
            update_play_icon(FALSE);
            show_controls();
        }
        break;
    case GST_MESSAGE_ERROR: {
        GError *error = NULL;
        gchar *debug = NULL;
        gst_message_parse_error(message, &error, &debug);
        set_status("Failed to play file",
                   error != NULL ? error->message : "Unknown error",
                   TRUE);
        g_warning("GStreamer: %s\n%s",
                  error != NULL ? error->message : "error",
                  debug != NULL ? debug : "");
        g_clear_error(&error);
        g_free(debug);
        break;
    }
    case GST_MESSAGE_STATE_CHANGED:
        if (GST_MESSAGE_SRC(message) == GST_OBJECT(player.playbin)) {
            GstState old_state;
            GstState new_state;
            GstState pending;
            gst_message_parse_state_changed(message,
                                            &old_state,
                                            &new_state,
                                            &pending);
            (void)old_state;
            (void)pending;
            /* NULL/READY/PAUSED during a reload are internal transitions,
             * not a user pause. Do not flash the play button or timeline. */
            if (player.reload_seek_pending || player.repeat_pending) break;
            /* A flushing seek queues an intermediate PAUSED message before
             * playbin restores PLAYING. By delivery time that message can be
             * stale; use the current state/target for the controls. */
            gst_element_get_state(player.playbin, &new_state, &pending, 0);
            if (player.seeking && (new_state == GST_STATE_PLAYING || pending == GST_STATE_PLAYING))
                gst_element_set_state(player.playbin, GST_STATE_PAUSED);
            player.is_playing = !player.seeking &&
                (new_state == GST_STATE_PLAYING || pending == GST_STATE_PLAYING);
            if (g_getenv("VIDEO_RATE_TRACE") != NULL)
                g_printerr("pipeline state %s -> %s pending %s seek=%d rate_busy=%d\n",
                    gst_element_state_get_name(old_state), gst_element_state_get_name(new_state),
                    gst_element_state_get_name(pending), player.seek_preview_in_flight, player.rate_busy);
            update_play_icon(player.is_playing);
            update_tick_source();
            if (new_state == GST_STATE_PLAYING && player.rate_needs_apply)
                apply_effective_rate();
            tick_cb(NULL);
        }
        break;
    case GST_MESSAGE_ASYNC_DONE:
        if (GST_MESSAGE_SRC(message) == GST_OBJECT(player.playbin)) {
            /* Duration is playback state, even when fullscreen controls hide
             * before the first UI tick. Resume must not depend on their visibility. */
            if (player.duration_ns <= 0)
                gst_element_query_duration(player.playbin, GST_FORMAT_TIME, &player.duration_ns);
            audio_detect_streams();
            if (player.seek_preview_in_flight) complete_seek();
            else if (player.reload_seek_pending) {
                /* Only frames from the requested position may replace the
                 * held image, never the initial preroll or its clear event. */
                player.transition_frame_serial = g_atomic_int_get(&player.rendered_frames);
                if (player.video_sink != NULL)
                    g_object_set(player.video_sink, "show-preroll-frame", TRUE, NULL);
                player.reload_seek_pending = FALSE;
                seek_to_position(player.reload_position_ns);
                gboolean playing = player.reload_playing && !player.seeking;
                gst_element_set_state(player.playbin, playing ? GST_STATE_PLAYING : GST_STATE_PAUSED);
                update_play_icon(playing);
            }
            resume_ready = !player.reload_seek_pending && !player.seek_preview_in_flight;
            update_info();
            tick_cb(NULL);
            if (player.rate_needs_apply) {
                apply_effective_rate();
            }
            if (player.saved_action && !player.reload_seek_pending &&
                !player.seek_preview_in_flight && !player.seek_queued && !player.rate_busy) {
                guint action = player.saved_action;
                player.saved_action = 0;
                if (action == 1) trim_begin(NULL, NULL);
                else if (action == 3) crop_begin(NULL, NULL);
            }
            if (!player.benchmark_printed && g_getenv("FIV_BENCHMARK") != NULL) {
                double milliseconds =
                    (g_get_monotonic_time() - player.process_started) / 1000.0;
                g_printerr("video: first frame ready in %.1f ms\n", milliseconds);
                player.benchmark_printed = TRUE;
            }
        }
        break;
    default:
        break;
    }
    return G_SOURCE_CONTINUE;
}

static void on_play_clicked(GtkButton *button, gpointer data)
{
    (void)button;
    (void)data;
    toggle_play();
}

static void on_next_clicked(GtkButton *button, gpointer data)
{
    (void)button;
    (void)data;
    play_next();
}

static void on_previous_clicked(GtkButton *button, gpointer data)
{
    (void)button;
    (void)data;
    play_previous();
}

static void open_action(gpointer data)
{
    (void)data;
    open_dialog();
}

static void on_fullscreen_clicked(GtkButton *button, gpointer data)
{
    (void)button;
    (void)data;
    toggle_fullscreen();
}

static void
begin_seek(void)
{
    if (player.playbin == NULL || player.seeking)
        return;
    GstState state = GST_STATE_NULL;
    GstState pending = GST_STATE_VOID_PENDING;
    gst_element_get_state(player.playbin, &state, &pending, 0);
    player.resume_after_seek = player.seek_resume_pending || state == GST_STATE_PLAYING || pending == GST_STATE_PLAYING;
    player.seek_resume_pending = FALSE;
    player.seeking = TRUE;
    if (player.reload_seek_pending) player.reload_playing = FALSE;
    gst_element_set_state(player.playbin, GST_STATE_PAUSED);
    update_play_icon(FALSE);
    player.pending_seek_seconds =
        gtk_range_get_value(GTK_RANGE(player.seek_scale));
}

static void
finish_seek(void)
{
    if (!player.seeking)
        return;
    double seconds = gtk_range_get_value(GTK_RANGE(player.seek_scale));
    gboolean trim_dragging = player.trim_seeking;
    gint64 trim_target = player.trim_preview_target_ns;
    if (trim_dragging && player.trim_preview_id != 0) {
        g_source_remove(player.trim_preview_id);
        player.trim_preview_id = 0;
    }
    player.seeking = FALSE;
    player.seeking_touch = FALSE;
    player.trim_seeking = FALSE;
    if (trim_dragging) {
        player.trim_drag_handle = 0;
        seek_to_position(trim_target);
    } else {
        seek_to_seconds(seconds);
    }
    if (player.resume_after_seek) {
        if (player.seek_preview_in_flight || player.seek_queued || player.rate_busy || player.reload_seek_pending)
            player.seek_resume_pending = TRUE;
        else {
            gst_element_set_state(player.playbin, GST_STATE_PLAYING);
            update_play_icon(TRUE);
        }
    }
    player.resume_after_seek = FALSE;
    show_controls();
}

static gboolean
on_seek_event(GtkEventControllerLegacy *controller, GdkEvent *event, gpointer data)
{
    (void)controller;
    (void)data;
    GdkEventType type = gdk_event_get_event_type(event);
    if ((type == GDK_BUTTON_PRESS || type == GDK_BUTTON_RELEASE) &&
        gdk_button_event_get_button(event) != GDK_BUTTON_PRIMARY)
        return GDK_EVENT_STOP;
    return GDK_EVENT_PROPAGATE;
}

static double
seek_scale_value_at(double x)
{
    GdkRectangle rect;
    gtk_range_get_range_rect(GTK_RANGE(player.seek_scale), &rect);
    double start = rect.x + 6.0;
    double span = MAX(1.0, rect.width - 12.0);
    double frac = CLAMP((x - start) / span, 0.0, 1.0);
    GtkAdjustment *adj = gtk_range_get_adjustment(GTK_RANGE(player.seek_scale));
    double lower = gtk_adjustment_get_lower(adj);
    double upper = gtk_adjustment_get_upper(adj);
    return lower + frac * (upper - lower);
}

static void
on_seek_drag_begin(GtkGestureDrag *gesture, double x, double y, gpointer data)
{
    (void)y;
    (void)data;
    gtk_gesture_set_state(GTK_GESTURE(gesture), GTK_EVENT_SEQUENCE_CLAIMED);
    begin_seek();
    gtk_range_set_value(GTK_RANGE(player.seek_scale), seek_scale_value_at(x));
}

static void
on_seek_drag_update(GtkGestureDrag *gesture, double dx, double dy, gpointer data)
{
    (void)dy;
    (void)data;
    if (!player.seeking)
        return;
    double sx = 0;
    gtk_gesture_drag_get_start_point(gesture, &sx, NULL);
    gtk_range_set_value(GTK_RANGE(player.seek_scale), seek_scale_value_at(sx + dx));
}

static void
on_seek_drag_end(GtkGestureDrag *gesture, double dx, double dy, gpointer data)
{
    (void)dy;
    (void)data;
    if (!player.seeking)
        return;
    double sx = 0;
    gtk_gesture_drag_get_start_point(gesture, &sx, NULL);
    gtk_range_set_value(GTK_RANGE(player.seek_scale), seek_scale_value_at(sx + dx));
    finish_seek();
}

static void
on_seek_value_changed(GtkRange *range, gpointer data)
{
    (void)data;
    if (player.updating_position)
        return;
    player.pending_seek_seconds = gtk_range_get_value(range);
    char text[24];
    format_time((gint64)llround(player.pending_seek_seconds * GST_SECOND), text);
    const char *current_pos = gtk_label_get_text(GTK_LABEL(player.position_label));
    if (current_pos == NULL || strcmp(current_pos, text) != 0)
        gtk_label_set_text(GTK_LABEL(player.position_label), text);
    if (player.seeking)
        issue_preview_seek();
    else
        seek_to_seconds(player.pending_seek_seconds);
}

static void
apply_audio_volume(void)
{
    if (player.playbin == NULL || player.volume_scale == NULL) return;
    double volume = gtk_range_get_value(GTK_RANGE(player.volume_scale));
    if (player.trim_active || player.trim_applied) volume *= player.trim_volume;
    g_object_set(player.playbin, "volume", volume, NULL);
}

static void
on_volume_changed(GtkRange *range, gpointer data)
{
    (void)data;
    double value = gtk_range_get_value(range);
    if (player.playbin != NULL)
        g_object_set(player.playbin,
                     "mute",
                     value <= 0.001,
                     NULL);
    apply_audio_volume();
    char text[8];
    g_snprintf(text, sizeof(text), "%d%%", (int)lround(value * 100.0));
    gtk_label_set_text(GTK_LABEL(player.volume_value_label), text);
    show_controls();
}

static void
on_speed_changed(GtkRange *range, gpointer data)
{
    (void)data;
    double value = gtk_range_get_value(range);
    value = round(value * 20.0) / 20.0;
    player.playback_rate = CLAMP(value, 0.25, 2.0);
    char text[12];
    const char *format = "%.2f";
    if (fabs(player.playback_rate - round(player.playback_rate)) < 0.001)
        format = "%.0f";
    else if (fabs(player.playback_rate * 2.0 -
                  round(player.playback_rate * 2.0)) < 0.001)
        format = "%.1f";
    g_ascii_formatd(text, sizeof(text), format, player.playback_rate);
    g_strlcat(text, "x", sizeof(text));
    gtk_label_set_text(GTK_LABEL(player.speed_value_label), text);

    if (player.playbin != NULL && player.playlist != NULL)
        apply_effective_rate();
    show_controls();
}

static void
on_loop_changed(GObject *object, GParamSpec *pspec, gpointer data)
{
    (void)pspec;
    (void)data;
    gboolean loop = gtk_switch_get_active(GTK_SWITCH(object));
    if (player.loop == loop) return;
    player.loop = loop;
    if (player.audio_only) player.audio_loop = player.loop;
    else player.video_loop = player.loop;
    save_preference(player.audio_only ? "audio-loop" : "loop", player.loop);
}

static void
on_motion(GtkEventControllerMotion *motion, double x, double y, gpointer data)
{
    (void)motion;
    (void)data;
    gboolean moved = !player.pointer_known ||
                     x != player.pointer_x || y != player.pointer_y;
    player.pointer_known = TRUE;
    player.pointer_x = x;
    player.pointer_y = y;
    if (moved)
        show_controls();
}

static void
on_video_pressed(GtkGestureClick *gesture,
                 int n_press,
                 double x,
                 double y,
                 gpointer data)
{
    (void)gesture;
    (void)x;
    (void)y;
    (void)data;
    if (n_press == 2) {
        player.ignore_mouse_release = TRUE;
        player.mouse_down = FALSE;
        if (!player.space_down)
            finish_hold();
        toggle_fullscreen();
    }
}

static gboolean
on_video_button_event(GtkEventControllerLegacy *controller, GdkEvent *event, gpointer data)
{
    (void)controller;
    (void)data;
    GdkEventType type = gdk_event_get_event_type(event);
    if ((type != GDK_BUTTON_PRESS && type != GDK_BUTTON_RELEASE) ||
        gdk_button_event_get_button(event) != GDK_BUTTON_PRIMARY)
        return GDK_EVENT_PROPAGATE;
    if (type == GDK_BUTTON_PRESS) {
        gtk_widget_grab_focus(player.video_widget);
        player.ignore_mouse_release = FALSE;
        player.mouse_down = TRUE;
        begin_hold();
    } else {
        gboolean held = player.mouse_down;
        gboolean boosted = player.boost_active;
        player.mouse_down = FALSE;
        if (!player.space_down) {
            finish_hold();
            if (held && !boosted && !player.ignore_mouse_release)
                toggle_play();
        }
        player.ignore_mouse_release = FALSE;
    }
    return GDK_EVENT_PROPAGATE;
}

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

static void
show_shortcuts(GtkButton *button, gpointer data)
{
    cancel_hold();
    (void)button; (void)data;
    static const ViewerUiShortcut shortcuts[] = {
        {"Space / K", "Play / pause"},
        {"Hold Space", "Temporarily play at 2x"},
        {"← / →", "Seek 10 seconds (step frame in trim)"},
        {", / .", "Previous / next frame when paused"},
        {"[ / ]", "Set clip start / end"},
        {"Ctrl + ← / →", "Previous / next file"},
        {"0 … 9", "Jump to 0 … 90% of file"},
        {"↑ / ↓", "Volume up / down"},
        {"M", "Mute / unmute"},
        {"F / F11", "Toggle fullscreen"},
        {"Ctrl + O", "Open video or track"},
        {"Ctrl + V", "Open file from clipboard"},
        {"Drag & drop", "Open file in this window"},
        {"Ctrl + C", "Copy frame or cover art"},
        {"Ctrl + Shift + C", "Copy file path"},
        {"Ctrl + L", "Show file in folder"},
        {"Enter / Esc", "Apply / cancel trim or crop"},
        {"Q / Ctrl + W", "Close window"},
        {"F1", "Keyboard shortcuts"},
    };
    gtk_popover_popdown(GTK_POPOVER(player.settings_popover));
    gtk_popover_popdown(GTK_POPOVER(player.info.popover));
    gtk_popover_popdown(GTK_POPOVER(player.actions_popover));
    viewer_ui_show_shortcuts(GTK_WINDOW(player.window), "Video", shortcuts, G_N_ELEMENTS(shortcuts));
}

static gboolean
on_key_pressed(GtkEventControllerKey *controller,
               guint keyval,
               guint keycode,
               GdkModifierType state,
               gpointer data)
{
    (void)controller;
    (void)keycode;
    (void)data;
    keyval = viewer_ui_shortcut_keyval(keyval);
    if (viewer_ui_shortcuts_key(GTK_WINDOW(player.window), keyval, state))
        return GDK_EVENT_STOP;
    if (!player.audio_only && !(state & (GDK_CONTROL_MASK | GDK_ALT_MASK | GDK_SUPER_MASK)) &&
        (keyval == GDK_KEY_comma || keyval == GDK_KEY_period ||
         keyval == GDK_KEY_Cyrillic_be || keyval == GDK_KEY_Cyrillic_BE ||
         keyval == GDK_KEY_Cyrillic_yu || keyval == GDK_KEY_Cyrillic_YU)) {
        frame_step(keyval == GDK_KEY_comma || keyval == GDK_KEY_Cyrillic_be ||
                   keyval == GDK_KEY_Cyrillic_BE ? -1 : 1);
        return GDK_EVENT_STOP;
    }
    if (keyval == GDK_KEY_F1) {
        show_shortcuts(NULL, NULL);
        return GDK_EVENT_STOP;
    }
    if ((state & GDK_CONTROL_MASK) && (keyval == GDK_KEY_v || keyval == GDK_KEY_V)) {
        viewer_ui_paste(player.window);
        return GDK_EVENT_STOP;
    }
    if ((state & GDK_CONTROL_MASK) && (keyval == GDK_KEY_l || keyval == GDK_KEY_L)) {
        viewer_ui_info_reveal_file(&player.info);
        return GDK_EVENT_STOP;
    }
    if ((state & GDK_CONTROL_MASK) && !(state & (GDK_ALT_MASK | GDK_SUPER_MASK)) &&
        (keyval == GDK_KEY_c || keyval == GDK_KEY_C)) {
        if (state & GDK_SHIFT_MASK) {
            if (player.playlist != NULL && player.current_index < player.playlist->len) {
                gdk_clipboard_set_text(gtk_widget_get_clipboard(player.window),
                                       g_ptr_array_index(player.playlist, player.current_index));
                on_path_copied(NULL);
            }
        } else {
            copy_current_frame();
        }
        return GDK_EVENT_STOP;
    }
    if (keyval == GDK_KEY_Escape && popover_is_open(player.actions_popover)) {
        gtk_popover_popdown(GTK_POPOVER(player.actions_popover));
        return GDK_EVENT_STOP;
    }
    if (player.trim_saving && keyval == GDK_KEY_Escape) {
        g_cancellable_cancel(player.trim_cancel_save);
        return GDK_EVENT_STOP;
    }
    if (player.crop_active) {
        if (keyval == GDK_KEY_space) {
            toggle_play();
            return GDK_EVENT_STOP;
        }
        if ((keyval == GDK_KEY_Return || keyval == GDK_KEY_KP_Enter) ||
            ((state & GDK_CONTROL_MASK) && (keyval == GDK_KEY_s || keyval == GDK_KEY_S))) {
            crop_apply();
            return GDK_EVENT_STOP;
        }
        if (keyval == GDK_KEY_Escape) {
            crop_cancel();
            return GDK_EVENT_STOP;
        }
        return GDK_EVENT_STOP;
    }
    if (player.trim_active && (keyval == GDK_KEY_Return || keyval == GDK_KEY_KP_Enter)) {
        trim_apply();
        return GDK_EVENT_STOP;
    }
    if (player.trim_active && keyval == GDK_KEY_Escape) {
        trim_cancel();
        return GDK_EVENT_STOP;
    }
    if (player.trim_active && !player.audio_only &&
        !(state & (GDK_CONTROL_MASK | GDK_ALT_MASK | GDK_SUPER_MASK))) {
        if (keyval == GDK_KEY_Left || keyval == GDK_KEY_Right) {
            if (player.is_playing) {
                gst_element_set_state(player.playbin, GST_STATE_PAUSED);
                update_play_icon(FALSE);
            }
            frame_step(keyval == GDK_KEY_Left ? -1 : 1);
            return GDK_EVENT_STOP;
        }
        if (keyval == GDK_KEY_bracketleft || keyval == GDK_KEY_Cyrillic_ha ||
            keyval == GDK_KEY_bracketright || keyval == GDK_KEY_Cyrillic_hardsign) {
            gint64 minimum = MIN((gint64)(100 * GST_MSECOND), player.duration_ns);
            gint64 pos = CLAMP(player.trim_position_ns, 0, player.duration_ns);
            if (keyval == GDK_KEY_bracketleft || keyval == GDK_KEY_Cyrillic_ha)
                player.trim_start_ns = CLAMP(pos, 0, player.trim_end_ns - minimum);
            else
                player.trim_end_ns = CLAMP(pos, player.trim_start_ns + minimum, player.duration_ns);
            trim_update();
            show_controls();
            return GDK_EVENT_STOP;
        }
    }
    int digit = keyval >= GDK_KEY_0 && keyval <= GDK_KEY_9 ? (int)(keyval - GDK_KEY_0) :
                keyval >= GDK_KEY_KP_0 && keyval <= GDK_KEY_KP_9 ? (int)(keyval - GDK_KEY_KP_0) : -1;
    if (digit >= 0 && player.duration_ns > 0 &&
        !popover_is_open(player.settings_popover) && !popover_is_open(player.info.popover) &&
        !popover_is_open(player.actions_popover)) {
        seek_to_seconds((double)(visible_duration() / 10 * digit) / GST_SECOND);
        show_controls();
        return GDK_EVENT_STOP;
    }
    switch (keyval) {
    case GDK_KEY_space:
        if (player.status_visible || popover_is_open(player.settings_popover) ||
            popover_is_open(player.info.popover) || popover_is_open(player.actions_popover))
            return GDK_EVENT_PROPAGATE;
        if (!player.space_down) {
            player.space_down = TRUE;
            begin_hold();
        }
        return GDK_EVENT_STOP;
    case GDK_KEY_k:
    case GDK_KEY_K:
        toggle_play();
        return GDK_EVENT_STOP;
    case GDK_KEY_Left:
        if (state & GDK_CONTROL_MASK)
            play_previous();
        else
            seek_relative(-10);
        return GDK_EVENT_STOP;
    case GDK_KEY_Right:
        if (state & GDK_CONTROL_MASK)
            play_next();
        else
            seek_relative(10);
        return GDK_EVENT_STOP;
    case GDK_KEY_Up: {
        double volume = gtk_range_get_value(GTK_RANGE(player.volume_scale));
        gtk_range_set_value(GTK_RANGE(player.volume_scale),
                            MIN(1.0, volume + 0.05));
        return GDK_EVENT_STOP;
    }
    case GDK_KEY_Down: {
        double volume = gtk_range_get_value(GTK_RANGE(player.volume_scale));
        gtk_range_set_value(GTK_RANGE(player.volume_scale),
                            MAX(0.0, volume - 0.05));
        return GDK_EVENT_STOP;
    }
    case GDK_KEY_m:
    case GDK_KEY_M: {
        gboolean muted = FALSE;
        g_object_get(player.playbin, "mute", &muted, NULL);
        g_object_set(player.playbin, "mute", !muted, NULL);
        show_controls();
        return GDK_EVENT_STOP;
    }
    case GDK_KEY_f:
    case GDK_KEY_F:
    case GDK_KEY_F11:
        toggle_fullscreen();
        return GDK_EVENT_STOP;
    case GDK_KEY_o:
    case GDK_KEY_O:
        open_dialog();
        return GDK_EVENT_STOP;
    case GDK_KEY_q:
    case GDK_KEY_Q:
        if (!(state & GDK_ALT_MASK)) {
            gtk_window_close(GTK_WINDOW(player.window));
            return GDK_EVENT_STOP;
        }
        return GDK_EVENT_PROPAGATE;
    case GDK_KEY_w:
    case GDK_KEY_W:
        if (state & GDK_CONTROL_MASK) {
            gtk_window_close(GTK_WINDOW(player.window));
            return GDK_EVENT_STOP;
        }
        return GDK_EVENT_PROPAGATE;
    case GDK_KEY_Escape:
        if (gtk_window_is_fullscreen(GTK_WINDOW(player.window)))
            gtk_window_unfullscreen(GTK_WINDOW(player.window));
        else
            gtk_window_close(GTK_WINDOW(player.window));
        return GDK_EVENT_STOP;
    default:
        return GDK_EVENT_PROPAGATE;
    }
}

static void
on_key_released(GtkEventControllerKey *controller, guint keyval,
                 guint keycode, GdkModifierType state, gpointer data)
{
    (void)controller;
    (void)keycode;
    (void)state;
    (void)data;
    if (keyval != GDK_KEY_space || !player.space_down)
        return;
    gboolean boosted = player.boost_active;
    player.space_down = FALSE;
    if (!player.mouse_down) {
        finish_hold();
        if (!boosted)
            toggle_play();
    }
}

static gboolean
on_hold_key_pressed(GtkEventControllerKey *controller, guint keyval,
                     guint keycode, GdkModifierType state, gpointer data)
{
    if (viewer_ui_shortcuts_visible(GTK_WINDOW(player.window)))
        return GDK_EVENT_PROPAGATE;
    keyval = viewer_ui_shortcut_keyval(keyval);
    GtkWidget *focus = gtk_window_get_focus(GTK_WINDOW(player.window));
    if (player.audio_only && player.trim_active && focus &&
        ((player.audio_edit_options && (focus == player.audio_edit_options || gtk_widget_is_ancestor(focus, player.audio_edit_options))) ||
         (player.audio_speed_popover && (focus == player.audio_speed_popover || gtk_widget_is_ancestor(focus, player.audio_speed_popover)))))
        return GDK_EVENT_PROPAGATE;
    if (player.trim_active && focus != NULL &&
        (focus == player.trim_volume_scale || gtk_widget_is_ancestor(focus, player.trim_volume_scale)) &&
        !(state & (GDK_CONTROL_MASK | GDK_ALT_MASK)) &&
        (keyval == GDK_KEY_Left || keyval == GDK_KEY_Right ||
         keyval == GDK_KEY_Up || keyval == GDK_KEY_Down ||
         keyval == GDK_KEY_Home || keyval == GDK_KEY_End ||
         keyval == GDK_KEY_Page_Up || keyval == GDK_KEY_Page_Down))
        return GDK_EVENT_PROPAGATE;
    gboolean file_shortcut = (state & GDK_CONTROL_MASK) &&
        !(state & (GDK_ALT_MASK | GDK_SUPER_MASK)) &&
        ((keyval == GDK_KEY_v || keyval == GDK_KEY_V) ||
         (keyval == GDK_KEY_l || keyval == GDK_KEY_L) ||
         (keyval == GDK_KEY_c || keyval == GDK_KEY_C));
    if (keyval == GDK_KEY_F1 || file_shortcut ||
        player.trim_active || player.crop_active || keyval == GDK_KEY_space ||
        ((!popover_is_open(player.settings_popover) && !popover_is_open(player.info.popover) &&
          !popover_is_open(player.actions_popover)) &&
         (keyval == GDK_KEY_Left || keyval == GDK_KEY_Right ||
          (keyval >= GDK_KEY_0 && keyval <= GDK_KEY_9) ||
          (keyval >= GDK_KEY_KP_0 && keyval <= GDK_KEY_KP_9))))
        return on_key_pressed(controller, keyval, keycode, state, data);
    return GDK_EVENT_PROPAGATE;
}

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

static GtkWidget *
make_settings_popover(GtkWidget *menu_button)
{
    GtkWidget *popover = gtk_popover_new();
    viewer_ui_watch_popover_focus(popover);
    gtk_widget_add_css_class(popover, "viewer-popover");
    gtk_popover_set_position(GTK_POPOVER(popover), GTK_POS_TOP);
    gtk_popover_set_autohide(GTK_POPOVER(popover), TRUE);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_size_request(box, 304, -1);
    gtk_widget_set_margin_top(box, 14);
    gtk_widget_set_margin_bottom(box, 14);
    gtk_widget_set_margin_start(box, 14);
    gtk_widget_set_margin_end(box, 14);
    GtkWidget *heading = gtk_label_new("Settings");
    gtk_label_set_xalign(GTK_LABEL(heading), 0.0f);
    gtk_widget_add_css_class(heading, "viewer-settings-heading");

    GtkWidget *playback_title = gtk_label_new("PLAYBACK");
    gtk_label_set_xalign(GTK_LABEL(playback_title), 0.0f);
    gtk_widget_add_css_class(playback_title, "viewer-section-title");
    GtkWidget *loop_group = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    gtk_widget_add_css_class(loop_group, "viewer-settings-group");
    GtkWidget *loop_text = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    GtkWidget *loop_label = gtk_label_new("Repeat video");
    player.loop_label = loop_label;
    GtkWidget *loop_detail = gtk_label_new("Restart when playback finishes");
    gtk_label_set_xalign(GTK_LABEL(loop_label), 0.0f);
    gtk_label_set_xalign(GTK_LABEL(loop_detail), 0.0f);
    gtk_widget_set_hexpand(loop_text, TRUE);
    gtk_widget_add_css_class(loop_label, "viewer-settings-label");
    gtk_widget_add_css_class(loop_detail, "viewer-settings-detail");
    gtk_box_append(GTK_BOX(loop_text), loop_label);
    gtk_box_append(GTK_BOX(loop_text), loop_detail);
    player.loop_switch = gtk_switch_new();
    gtk_switch_set_active(GTK_SWITCH(player.loop_switch), player.loop);
    gtk_widget_set_valign(player.loop_switch, GTK_ALIGN_CENTER);
    g_signal_connect(player.loop_switch,
                     "notify::active",
                     G_CALLBACK(on_loop_changed),
                     NULL);
    gtk_box_append(GTK_BOX(loop_group), loop_text);
    gtk_box_append(GTK_BOX(loop_group), player.loop_switch);

    GtkWidget *speed_group = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_add_css_class(speed_group, "viewer-settings-group");
    GtkWidget *speed_icon =
        gtk_image_new_from_icon_name("media-playback-start-symbolic");
    GtkWidget *speed_label = gtk_label_new("Speed");
    gtk_image_set_pixel_size(GTK_IMAGE(speed_icon), 16);
    gtk_widget_set_valign(speed_icon, GTK_ALIGN_CENTER);
    gtk_label_set_xalign(GTK_LABEL(speed_label), 0.0f);
    gtk_widget_add_css_class(speed_label, "viewer-settings-label");
    player.speed_scale =
        gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, 0.25, 2.0, 0.05);
    gtk_scale_set_draw_value(GTK_SCALE(player.speed_scale), FALSE);
    gtk_range_set_value(GTK_RANGE(player.speed_scale), 1.0);
    gtk_widget_set_hexpand(player.speed_scale, TRUE);
    gtk_widget_set_size_request(player.speed_scale, 108, -1);
    gtk_widget_add_css_class(player.speed_scale, "viewer-scale");
    player.speed_value_label = gtk_label_new("1x");
    gtk_widget_set_size_request(player.speed_value_label, 38, -1);
    gtk_label_set_xalign(GTK_LABEL(player.speed_value_label), 1.0f);
    gtk_widget_add_css_class(player.speed_value_label, "viewer-volume-value");
    g_signal_connect(player.speed_scale,
                     "value-changed",
                     G_CALLBACK(on_speed_changed),
                     NULL);
    gtk_box_append(GTK_BOX(speed_group), speed_icon);
    gtk_box_append(GTK_BOX(speed_group), speed_label);
    gtk_box_append(GTK_BOX(speed_group), player.speed_scale);
    gtk_box_append(GTK_BOX(speed_group), player.speed_value_label);

    GtkWidget *sound_title = gtk_label_new("AUDIO");
    gtk_label_set_xalign(GTK_LABEL(sound_title), 0.0f);
    gtk_widget_add_css_class(sound_title, "viewer-section-title");
    GtkWidget *volume_group = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_add_css_class(volume_group, "viewer-settings-group");
    GtkWidget *volume_icon = gtk_image_new_from_icon_name("audio-volume-high-symbolic");
    GtkWidget *volume_label = gtk_label_new("Volume");
    player.volume_value_label = gtk_label_new("100%");
    gtk_image_set_pixel_size(GTK_IMAGE(volume_icon), 17);
    gtk_widget_set_valign(volume_icon, GTK_ALIGN_CENTER);
    gtk_label_set_xalign(GTK_LABEL(volume_label), 0.0f);
    gtk_widget_add_css_class(volume_label, "viewer-settings-label");
    gtk_widget_add_css_class(player.volume_value_label, "viewer-volume-value");
    player.volume_scale =
        gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, 0.0, 1.0, 0.01);
    gtk_scale_set_draw_value(GTK_SCALE(player.volume_scale), FALSE);
    gtk_range_set_value(GTK_RANGE(player.volume_scale), 1.0);
    gtk_widget_set_hexpand(player.volume_scale, TRUE);
    gtk_widget_set_size_request(player.volume_scale, 92, -1);
    gtk_widget_add_css_class(player.volume_scale, "viewer-scale");
    g_signal_connect(player.volume_scale,
                     "value-changed",
                     G_CALLBACK(on_volume_changed),
                     NULL);
    gtk_widget_set_size_request(player.volume_value_label, 34, -1);
    gtk_label_set_xalign(GTK_LABEL(player.volume_value_label), 1.0f);
    gtk_box_append(GTK_BOX(volume_group), volume_icon);
    gtk_box_append(GTK_BOX(volume_group), volume_label);
    gtk_box_append(GTK_BOX(volume_group), player.volume_scale);
    gtk_box_append(GTK_BOX(volume_group), player.volume_value_label);

    gtk_box_append(GTK_BOX(box), heading);
    gtk_box_append(GTK_BOX(box), playback_title);
    gtk_box_append(GTK_BOX(box), loop_group);
    gtk_box_append(GTK_BOX(box), speed_group);
    gtk_box_append(GTK_BOX(box), sound_title);
    gtk_box_append(GTK_BOX(box), volume_group);
    GtkWidget *trim = viewer_ui_action_button("edit-cut-symbolic", "Trim video", FALSE);
    player.trim_action = trim;
    player.trim_action_label = gtk_widget_get_last_child(gtk_button_get_child(GTK_BUTTON(trim)));
    g_signal_connect(trim, "clicked", G_CALLBACK(trim_begin), NULL);
    gtk_box_append(GTK_BOX(box), trim);
    player.audio_settings_cover = viewer_ui_action_button("insert-image-symbolic", "Change cover art", FALSE);
    g_signal_connect(player.audio_settings_cover, "clicked", G_CALLBACK(audio_choose_cover), NULL);
    gtk_widget_set_visible(player.audio_settings_cover, FALSE);
    gtk_box_append(GTK_BOX(box), player.audio_settings_cover);
    gtk_popover_set_child(GTK_POPOVER(popover), box);
    gtk_menu_button_set_popover(GTK_MENU_BUTTON(menu_button), popover);
    return popover;
}

static GtkWidget *
make_actions_popover(GtkWidget *info_button)
{
    GtkWidget *popover = gtk_popover_new();
    g_object_ref_sink(popover);
    gtk_widget_add_css_class(popover, "viewer-popover");
    gtk_popover_set_position(GTK_POPOVER(popover), GTK_POS_BOTTOM);
    gtk_popover_set_autohide(GTK_POPOVER(popover), TRUE);
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_size_request(box, 292, -1);
    gtk_widget_set_margin_top(box, 14);
    gtk_widget_set_margin_bottom(box, 14);
    gtk_widget_set_margin_start(box, 14);
    gtk_widget_set_margin_end(box, 14);
    GtkWidget *heading = gtk_label_new("Video Actions");
    player.actions_heading = heading;
    gtk_label_set_xalign(GTK_LABEL(heading), 0.0f);
    gtk_widget_add_css_class(heading, "viewer-settings-heading");
    gtk_box_append(GTK_BOX(box), heading);
    GtkWidget *remember_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    GtkWidget *remember_label = gtk_label_new("Remember position");
    gtk_label_set_xalign(GTK_LABEL(remember_label), 0.0f);
    gtk_widget_set_hexpand(remember_label, TRUE);
    player.remember_switch = gtk_switch_new();
    gtk_widget_set_valign(player.remember_switch, GTK_ALIGN_CENTER);
    gtk_switch_set_active(GTK_SWITCH(player.remember_switch), player.remember_position);
    gtk_accessible_update_property(GTK_ACCESSIBLE(player.remember_switch),
        GTK_ACCESSIBLE_PROPERTY_LABEL, "Remember video playback position", -1);
    g_signal_connect(player.remember_switch, "notify::active", G_CALLBACK(on_remember_changed), NULL);
    gtk_box_append(GTK_BOX(remember_row), remember_label);
    gtk_box_append(GTK_BOX(remember_row), player.remember_switch);
    gtk_box_append(GTK_BOX(box), remember_row);
    GtkWidget *shortcuts = viewer_ui_action_button("preferences-desktop-keyboard-shortcuts-symbolic",
                                                  "Keyboard Shortcuts", FALSE);
    gtk_widget_set_tooltip_text(shortcuts, "Keyboard Shortcuts (F1)");
    g_signal_connect(shortcuts, "clicked", G_CALLBACK(show_shortcuts), NULL);
    gtk_box_append(GTK_BOX(box), shortcuts);
    GtkWidget *crop = viewer_ui_action_button("image-crop-symbolic", "Crop", FALSE);
    player.crop_button = crop;
    g_signal_connect(crop, "clicked", G_CALLBACK(crop_begin), NULL);
    gtk_box_append(GTK_BOX(box), crop);
    player.actions_menu = box;
    gtk_popover_set_child(GTK_POPOVER(popover), box);
    viewer_ui_popover_attach(popover, info_button);
    g_signal_connect(popover, "closed", G_CALLBACK(on_popover_closed), NULL);
    return popover;
}

static GtkWidget *
build_header(void)
{
    viewer_ui_header_init(&player.header, "Video");
    viewer_ui_info_popover_init(&player.info, player.header.info_button);
    g_object_ref(player.info.popover);
    g_signal_connect(player.info.popover,
                     "closed",
                     G_CALLBACK(on_popover_closed),
                     NULL);
    player.actions_popover = make_actions_popover(player.header.info_button);
    GtkEventController *info_events = gtk_event_controller_legacy_new();
    gtk_event_controller_set_propagation_phase(info_events, GTK_PHASE_CAPTURE);
    g_signal_connect(info_events, "event", G_CALLBACK(on_info_button_event), NULL);
    gtk_widget_add_controller(player.header.info_button, info_events);
    g_signal_connect(player.header.fullscreen_button,
                     "clicked",
                     G_CALLBACK(on_fullscreen_clicked),
                     NULL);
    g_signal_connect(player.header.previous_button,
                     "clicked",
                     G_CALLBACK(on_previous_clicked),
                     NULL);
    g_signal_connect(player.header.next_button,
                     "clicked",
                     G_CALLBACK(on_next_clicked),
                     NULL);
    gtk_widget_set_sensitive(player.header.previous_button, FALSE);
    gtk_widget_set_sensitive(player.header.next_button, FALSE);
    g_signal_connect(player.header.info_button,
                     "clicked",
                     G_CALLBACK(on_info_button_clicked),
                     NULL);
    return player.header.root;
}

static GtkWidget *
build_bottombar(void)
{
    GtkWidget *wrap = gtk_revealer_new();
    gtk_revealer_set_transition_type(GTK_REVEALER(wrap),
                                     GTK_REVEALER_TRANSITION_TYPE_CROSSFADE);
    gtk_revealer_set_transition_duration(GTK_REVEALER(wrap), 180);
    gtk_revealer_set_reveal_child(GTK_REVEALER(wrap), TRUE);
    gtk_widget_set_halign(wrap, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(wrap, GTK_ALIGN_END);
    gtk_widget_set_overflow(wrap, GTK_OVERFLOW_VISIBLE);
    gtk_widget_add_css_class(wrap, "viewer-controls-wrap");
    player.bottom_bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_add_css_class(player.bottom_bar, "viewer-controls");
    gtk_widget_set_overflow(player.bottom_bar, GTK_OVERFLOW_VISIBLE);
    gtk_widget_set_margin_top(player.bottom_bar, 22);
    gtk_widget_set_margin_bottom(player.bottom_bar, 14);
    gtk_widget_set_margin_start(player.bottom_bar, 22);
    gtk_widget_set_margin_end(player.bottom_bar, 22);
    gtk_widget_set_size_request(player.bottom_bar, 500, -1);
    player.play_button =
        viewer_ui_icon_button("media-playback-start-symbolic",
                              "Play (Space)");
    player.play_image = gtk_button_get_child(GTK_BUTTON(player.play_button));
    player.position_label = gtk_label_new("00:00");
    player.duration_label = viewer_ui_action_label_new("00:00", on_duration_clicked, NULL);
    gtk_widget_remove_css_class(player.duration_label, "viewer-open-action");
    gtk_widget_set_tooltip_text(player.duration_label, player.show_remaining ?
                                "Show total duration" : "Show remaining time");
    gtk_widget_add_css_class(player.position_label, "viewer-time");
    gtk_widget_add_css_class(player.duration_label, "viewer-time");
    gtk_widget_set_size_request(player.position_label, 40, -1);
    gtk_widget_set_size_request(player.duration_label, 40, -1);
    gtk_widget_set_valign(player.position_label, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(player.duration_label, GTK_ALIGN_CENTER);
    gtk_label_set_xalign(GTK_LABEL(player.position_label), 0.0f);
    gtk_label_set_xalign(GTK_LABEL(player.duration_label), 1.0f);
    player.seek_scale =
        gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, 0, 1, 0.001);
    gtk_scale_set_draw_value(GTK_SCALE(player.seek_scale), FALSE);
    gtk_range_set_round_digits(GTK_RANGE(player.seek_scale), -1);
    gtk_range_set_increments(GTK_RANGE(player.seek_scale), 0.001, 1.0);
    gtk_widget_set_hexpand(player.seek_scale, TRUE);
    gtk_widget_add_css_class(player.seek_scale, "viewer-scale");
    player.menu_button =
        viewer_ui_icon_menu_button("view-more-symbolic", "More");
    player.settings_popover = make_settings_popover(player.menu_button);
    g_object_ref(player.settings_popover);
    g_signal_connect(player.settings_popover,
                     "closed",
                     G_CALLBACK(on_popover_closed),
                     NULL);
    g_signal_connect(player.play_button,
                     "clicked",
                     G_CALLBACK(on_play_clicked),
                     NULL);
    g_signal_connect(player.seek_scale,
                     "value-changed",
                     G_CALLBACK(on_seek_value_changed),
                     NULL);
    GtkGesture *seek_drag = gtk_gesture_drag_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(seek_drag), GDK_BUTTON_PRIMARY);
    gtk_event_controller_set_propagation_phase(GTK_EVENT_CONTROLLER(seek_drag), GTK_PHASE_CAPTURE);
    g_signal_connect(seek_drag, "drag-begin", G_CALLBACK(on_seek_drag_begin), NULL);
    g_signal_connect(seek_drag, "drag-update", G_CALLBACK(on_seek_drag_update), NULL);
    g_signal_connect(seek_drag, "drag-end", G_CALLBACK(on_seek_drag_end), NULL);
    gtk_widget_add_controller(player.seek_scale, GTK_EVENT_CONTROLLER(seek_drag));
    GtkEventController *seek_events = gtk_event_controller_legacy_new();
    gtk_event_controller_set_propagation_phase(seek_events, GTK_PHASE_CAPTURE);
    g_signal_connect(seek_events, "event", G_CALLBACK(on_seek_event), NULL);
    gtk_widget_add_controller(player.seek_scale, seek_events);
    gtk_box_append(GTK_BOX(player.bottom_bar), player.play_button);
    gtk_box_append(GTK_BOX(player.bottom_bar), player.position_label);
    gtk_box_append(GTK_BOX(player.bottom_bar), player.seek_scale);
    gtk_box_append(GTK_BOX(player.bottom_bar), player.duration_label);
    gtk_box_append(GTK_BOX(player.bottom_bar), player.menu_button);
    GtkWidget *content = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_box_append(GTK_BOX(content), player.bottom_bar);
    player.trim_bar = build_trim_bar();
    gtk_box_append(GTK_BOX(content), player.trim_bar);
    gtk_revealer_set_child(GTK_REVEALER(wrap), content);
    return wrap;
}

static GstPadProbeReturn
count_video_frame(GstPad *pad, GstPadProbeInfo *info, gpointer data)
{
    (void)pad; (void)data;
    if (GST_PAD_PROBE_INFO_TYPE(info) & GST_PAD_PROBE_TYPE_EVENT_DOWNSTREAM) {
        GstEvent *event = GST_PAD_PROBE_INFO_EVENT(info);
        if (GST_EVENT_TYPE(event) == GST_EVENT_STREAM_START) {
            gst_segment_init(&player.video_segment, GST_FORMAT_UNDEFINED);
            g_atomic_int_set(&player.video_segment_ready, 0);
            atomic_store_explicit(&player.video_last_end_ns, 0, memory_order_relaxed);
        } else if (GST_EVENT_TYPE(event) == GST_EVENT_SEGMENT) {
            const GstSegment *segment = NULL;
            gst_event_parse_segment(event, &segment);
            gst_segment_copy_into(segment, &player.video_segment);
            if (segment != NULL && segment->format == GST_FORMAT_TIME)
                g_atomic_int_set(&player.video_segment_ready, 1);
        }
    } else if (GST_PAD_PROBE_INFO_TYPE(info) & GST_PAD_PROBE_TYPE_BUFFER) {
        g_atomic_int_inc(&player.rendered_frames);
        GstBuffer *buffer = GST_PAD_PROBE_INFO_BUFFER(info);
        GstClockTime timestamp = GST_BUFFER_PTS(buffer);
        if (GST_CLOCK_TIME_IS_VALID(timestamp) && player.video_segment.format == GST_FORMAT_TIME) {
            GstClockTime duration = GST_BUFFER_DURATION(buffer);
            GstClockTime end = timestamp;
            if (GST_CLOCK_TIME_IS_VALID(duration) && duration < GST_CLOCK_TIME_NONE - timestamp)
                end += duration;
            GstClockTime position = gst_segment_to_stream_time(&player.video_segment, GST_FORMAT_TIME, end);
            if (!GST_CLOCK_TIME_IS_VALID(position))
                position = gst_segment_to_stream_time(&player.video_segment, GST_FORMAT_TIME, timestamp);
            if (GST_CLOCK_TIME_IS_VALID(position) && position <= G_MAXINT64)
                atomic_store_explicit(&player.video_last_end_ns, (gint64)position, memory_order_relaxed);
        }
    }
    return GST_PAD_PROBE_OK;
}

static GskRenderNode *
snapshot_video_frame(GdkPaintable *paintable, int width, int height)
{
    GtkSnapshot *snapshot = gtk_snapshot_new();
    gdk_paintable_snapshot(paintable, GDK_SNAPSHOT(snapshot), width, height);
    return gtk_snapshot_free_to_node(snapshot);
}

static gboolean
render_node_has_texture(GskRenderNode *node)
{
    switch (gsk_render_node_get_node_type(node)) {
    case GSK_TEXTURE_NODE:
    case GSK_TEXTURE_SCALE_NODE:
        return TRUE;
    case GSK_CONTAINER_NODE:
        for (guint i = 0; i < gsk_container_node_get_n_children(node); i++)
            if (render_node_has_texture(gsk_container_node_get_child(node, i))) return TRUE;
        return FALSE;
    case GSK_TRANSFORM_NODE:
        return render_node_has_texture(gsk_transform_node_get_child(node));
    case GSK_CLIP_NODE:
        return render_node_has_texture(gsk_clip_node_get_child(node));
    case GSK_ROUNDED_CLIP_NODE:
        return render_node_has_texture(gsk_rounded_clip_node_get_child(node));
    case GSK_OPACITY_NODE:
        return render_node_has_texture(gsk_opacity_node_get_child(node));
    case GSK_COLOR_MATRIX_NODE:
        return render_node_has_texture(gsk_color_matrix_node_get_child(node));
#if GTK_CHECK_VERSION(4, 20, 0)
    case GSK_COMPONENT_TRANSFER_NODE:
        return render_node_has_texture(gsk_component_transfer_node_get_child(node));
#endif
    case GSK_BLUR_NODE:
        return render_node_has_texture(gsk_blur_node_get_child(node));
    case GSK_CROSS_FADE_NODE:
        return render_node_has_texture(gsk_cross_fade_node_get_start_child(node)) ||
               render_node_has_texture(gsk_cross_fade_node_get_end_child(node));
    case GSK_DEBUG_NODE:
        return render_node_has_texture(gsk_debug_node_get_child(node));
    default:
        return FALSE;
    }
}

static void
on_video_frame_changed(GdkPaintable *paintable, gpointer data)
{
    (void)data;
    if ((!player.video_frame_pending && !transition_frame_held()) ||
        player.reload_seek_pending ||
        g_atomic_int_get(&player.rendered_frames) == player.transition_frame_serial)
        return;
    GskRenderNode *node = snapshot_video_frame(paintable, 32, 18);
    if (node == NULL) return;
    /* gtk4paintablesink also invalidates when it clears its frame. Its solid
     * background is a render node, but it is not a replacement video frame. */
    gboolean empty = !render_node_has_texture(node);
    gsk_render_node_unref(node);
    if (empty) return;
    player.video_frame_pending = FALSE;
    gtk_widget_set_opacity(player.video_widget, 1.0);
    gtk_picture_set_paintable(GTK_PICTURE(player.transition_picture), NULL);
}

static gboolean
transition_frame_held(void)
{
    return player.transition_picture != NULL &&
        gtk_picture_get_paintable(GTK_PICTURE(player.transition_picture)) != NULL;
}

static void
hold_transition_frame(void)
{
    if (player.audio_only || player.transition_picture == NULL || !gtk_widget_get_mapped(player.video_widget) ||
        transition_frame_held())
        return;
    GdkPaintable *paintable = gtk_picture_get_paintable(GTK_PICTURE(player.video_widget));
    if (paintable == NULL) return;
    int width = gdk_paintable_get_intrinsic_width(paintable);
    int height = gdk_paintable_get_intrinsic_height(paintable);
    if (width <= 0 || height <= 0) return;
    GskRenderNode *node = snapshot_video_frame(paintable, width, height);
    if (node == NULL) return;
    if (!render_node_has_texture(node)) {
        gsk_render_node_unref(node);
        return;
    }
    /* Retain the existing frame's render node and texture. Rendering a new
     * texture here copies the image and synchronizes GTK with the GPU. */
    GtkSnapshot *snapshot = gtk_snapshot_new();
    gtk_snapshot_append_node(snapshot, node);
    graphene_size_t size = GRAPHENE_SIZE_INIT(width, height);
    GdkPaintable *image = gtk_snapshot_free_to_paintable(snapshot, &size);
    gsk_render_node_unref(node);
    player.transition_frame_serial = g_atomic_int_get(&player.rendered_frames);
    gtk_picture_set_paintable(GTK_PICTURE(player.transition_picture), image);
    /* Keep the sink mapped and receiving frames, but prevent its temporary
     * opaque black clear from showing through the transparent held margins. */
    gtk_widget_set_opacity(player.video_widget, 0.0);
    g_object_unref(image);
}

static void
ensure_video_output(void)
{
    if (player.video_sink != NULL || player.playbin == NULL) return;
    prepare_video_acceleration_async();
    GstElement *sink = gst_element_factory_make("gtk4paintablesink", "videosink");
    if (sink == NULL)
        return;
    gst_object_ref_sink(sink);
    GdkPaintable *paintable = NULL;
    g_object_get(sink, "paintable", &paintable, NULL);
    if (paintable == NULL) {
        gst_object_unref(sink);
        return;
    }
    /* The sink's empty paintable clears to opaque black before preroll.
     * Keep it mapped for GL setup, but reveal it only after a real frame. */
    player.video_frame_pending = TRUE;
    gtk_widget_set_opacity(player.video_widget, 0.0);
    gtk_picture_set_paintable(GTK_PICTURE(player.video_widget), paintable);
    g_object_set(sink, "enable-last-sample", FALSE, "sync", TRUE, NULL);
    player.video_sink = gst_object_ref(sink);
    GstPad *pad = gst_element_get_static_pad(sink, "sink");
    gst_pad_add_probe(pad, GST_PAD_PROBE_TYPE_BUFFER | GST_PAD_PROBE_TYPE_EVENT_DOWNSTREAM,
                      count_video_frame, NULL, NULL);
    gst_object_unref(pad);
    g_signal_connect(paintable, "invalidate-contents", G_CALLBACK(on_video_frame_changed), NULL);
    g_object_unref(paintable);
    connect_video_output(sink);
    gst_object_unref(sink);
    finish_video_acceleration();
    /* The window may already have received its only resize while the cold
     * registry was loading. Apply that size to the newly created sink now. */
    on_window_size_changed(NULL, NULL, NULL);
}

static void
release_video_output(void)
{
    if (player.video_sink == NULL) return;
    crop_clear_applied();
    gtk_picture_set_paintable(GTK_PICTURE(player.video_widget), NULL);
    g_object_set(player.playbin, "video-sink", NULL, NULL);
    g_clear_object(&player.video_size_filter);
    g_clear_object(&player.video_output);
    gst_element_set_state(player.video_sink, GST_STATE_NULL);
    g_clear_object(&player.video_sink);
    player.output_limit_width = player.output_limit_height = 0;
}

static GtkWidget *
build_status(void)
{
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_add_css_class(box, "viewer-status");
    gtk_widget_set_halign(box, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(box, GTK_ALIGN_CENTER);
    GtkWidget *icon = gtk_image_new_from_icon_name("video-x-generic-symbolic");
    gtk_widget_add_css_class(icon, "viewer-status-icon");
    gtk_image_set_pixel_size(GTK_IMAGE(icon), 40);
    gtk_widget_set_size_request(icon, 82, 82);
    gtk_widget_set_halign(icon, GTK_ALIGN_CENTER);
    gtk_widget_set_margin_bottom(icon, 8);

    player.status_title = gtk_label_new("");
    gtk_label_set_wrap(GTK_LABEL(player.status_title), TRUE);
    gtk_label_set_wrap_mode(GTK_LABEL(player.status_title), PANGO_WRAP_WORD_CHAR);
    gtk_label_set_justify(GTK_LABEL(player.status_title), GTK_JUSTIFY_CENTER);
    gtk_label_set_max_width_chars(GTK_LABEL(player.status_title), 32);
    gtk_widget_add_css_class(player.status_title, "viewer-empty-title");
    gtk_widget_add_css_class(player.status_title, "viewer-status-title");
    gtk_widget_set_visible(player.status_title, FALSE);

    GtkGesture *title_click = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(title_click), GDK_BUTTON_PRIMARY);
    g_signal_connect(title_click, "pressed", G_CALLBACK(on_status_title_clicked), NULL);
    gtk_widget_add_controller(player.status_title, GTK_EVENT_CONTROLLER(title_click));

    player.status_label =
        gtk_label_new("Drag a video or track here, paste with Ctrl+V, or choose a file");
    gtk_widget_add_css_class(player.status_label, "viewer-status-label");
    gtk_label_set_justify(GTK_LABEL(player.status_label), GTK_JUSTIFY_CENTER);
    gtk_label_set_wrap(GTK_LABEL(player.status_label), TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(player.status_label), 44);
    player.status_open_button =
        viewer_ui_action_label_new("Open File…", open_action, NULL);
    gtk_widget_set_margin_top(player.status_open_button, 14);
    gtk_box_append(GTK_BOX(box), icon);
    gtk_box_append(GTK_BOX(box), player.status_title);
    gtk_box_append(GTK_BOX(box), player.status_label);
    gtk_box_append(GTK_BOX(box), player.status_open_button);
    return box;
}

static void
install_css(void)
{
    viewer_ui_install_css();
    static const char css[] =
        ".viewer-controls {"
        "  padding: 2px 7px;"
        "  min-height: 34px;"
        "  border-radius: 19px;"
        "}"
        "scale.viewer-scale, scale.viewer-scale.fine-tune,"
        "scale.viewer-scale.horizontal, scale.viewer-scale.horizontal.fine-tune {"
        "  padding: 6px 6px;"
        "  min-height: 16px;"
        "  margin: 0;"
        "}"
        "scale.viewer-scale.fine-tune trough, scale.viewer-scale.fine-tune highlight {"
        "  min-height: 4px;"
        "  margin: 0;"
        "}"
        "scale.viewer-scale.fine-tune slider {"
        "  min-width: 12px;"
        "  min-height: 12px;"
        "  margin: -5px;"
        "}";

    GtkCssProvider *provider = gtk_css_provider_new();
    gtk_css_provider_load_from_string(provider, css);
    gtk_style_context_add_provider_for_display(
        gdk_display_get_default(),
        GTK_STYLE_PROVIDER(provider),
        GTK_STYLE_PROVIDER_PRIORITY_USER + 10);
    g_object_unref(provider);
}

static void
create_playback(void)
{
    /* playbin3/decodebin3 can acknowledge an EOS seek on a very short clip
     * without delivering its next frame. playbin preserves the same sink,
     * hardware decoding and controls, with a stable repeat/seek path. */
    player.playbin = gst_element_factory_make("playbin", "player");
    if (player.playbin == NULL)
        player.playbin = gst_element_factory_make("playbin3", "player");
    if (player.playbin != NULL)
        gst_object_ref_sink(player.playbin);
    if (player.playbin != NULL) {
        g_signal_connect(player.playbin, "deep-element-added", G_CALLBACK(watch_sink_rate_events), NULL);
        guint flags = 0;
        g_object_get(player.playbin, "flags", &flags, NULL);
        /* No color controls are exposed. Keep automatic conversion and
         * deinterlacing, but omit the unused software color-balance filter. */
        flags &= ~((1u << 10) | (1u << 4));
        flags |= (1u << 6);
        g_object_set(player.playbin, "flags", flags, NULL);
        GstBus *bus = gst_element_get_bus(player.playbin);
        player.bus_watch_id = gst_bus_add_watch(bus, bus_cb, NULL);
        gst_object_unref(bus);
    }
    finish_video_acceleration();
    apply_audio_volume();
}

static gboolean
complete_video_startup(gpointer data)
{
    (void)data;
    if (!g_atomic_int_get(&video_startup_done)) return G_SOURCE_CONTINUE;
    video_startup_poll = 0;
    video_startup_pending = FALSE;
    create_playback();
    if (video_startup_paths != NULL)
        replace_playlist(g_steal_pointer(&video_startup_paths));
    return G_SOURCE_REMOVE;
}

static void
complete_video_startup_idle(gpointer data)
{
    (void)data;
    if (!video_startup_pending || player.window == NULL || g_atomic_int_get(&video_startup_cancelled))
        return;
    if (video_startup_poll != 0) {
        g_source_remove(video_startup_poll);
        video_startup_poll = 0;
    }
    complete_video_startup(NULL);
}

static void
on_startup_window_map(GtkWidget *widget, gpointer data)
{
    (void)widget;
    (void)data;
    static gboolean reported;
    if (!reported) startup_mark("window mapped");
    reported = TRUE;
}

static void
create_window(void)
{
    if (player.window != NULL)
        return;
    load_preferences();
    player.playback_rate = 1.0;
    install_css();
    player.window = gtk_application_window_new(player.application);
    g_signal_connect(player.window, "map", G_CALLBACK(on_startup_window_map), NULL);
    /* GTK closes the window before application shutdown. Retain its children
     * until shutdown has finished using the playback controls. */
    g_object_ref(player.window);
    gtk_window_set_default_size(GTK_WINDOW(player.window), player.initial_audio_window ? 840 : 1280, 720);
    gtk_window_set_title(GTK_WINDOW(player.window), "Video");
    gtk_window_set_decorated(GTK_WINDOW(player.window), g_getenv("VIEWER_BORDERLESS") == NULL);
    g_signal_connect(player.window,
                     "notify::fullscreened",
                     G_CALLBACK(on_fullscreen_changed),
                     NULL);
    viewer_ui_watch_focus_loss(player.window, on_window_focus_lost, NULL);
    g_signal_connect(player.window, "notify::is-active", G_CALLBACK(on_window_active_changed), NULL);
    g_signal_connect(player.window, "notify::surface", G_CALLBACK(on_window_surface_changed), NULL);
    player.overlay = gtk_overlay_new();
    gtk_widget_add_css_class(player.overlay, "viewer-root");
    gtk_window_set_child(GTK_WINDOW(player.window), player.overlay);
    player.video_widget = gtk_picture_new();
    gtk_picture_set_content_fit(GTK_PICTURE(player.video_widget), GTK_CONTENT_FIT_CONTAIN);
    gtk_picture_set_can_shrink(GTK_PICTURE(player.video_widget), TRUE);
    gtk_widget_set_hexpand(player.video_widget, TRUE);
    gtk_widget_set_vexpand(player.video_widget, TRUE);
    gtk_widget_add_css_class(player.video_widget, "viewer-surface");
    gtk_overlay_set_child(GTK_OVERLAY(player.overlay), player.video_widget);
    player.transition_picture = gtk_picture_new();
    /* Cover the whole video area, including the letterbox/pillarbox margins.
     * On reload the sink loses its intrinsic size and briefly paints black
     * across its widget, outside the rectangle covered by the held frame. */
    gtk_widget_add_css_class(player.transition_picture, "viewer-surface");
    gtk_picture_set_content_fit(GTK_PICTURE(player.transition_picture), GTK_CONTENT_FIT_CONTAIN);
    gtk_widget_set_hexpand(player.transition_picture, TRUE);
    gtk_widget_set_vexpand(player.transition_picture, TRUE);
    gtk_widget_set_can_target(player.transition_picture, FALSE);
    /* Keep the empty overlay allocated, so a resize can show the retained
     * frame immediately without waiting for another layout pass. */
    gtk_overlay_add_overlay(GTK_OVERLAY(player.overlay), player.transition_picture);
    player.audio_view = build_audio_view();
    gtk_overlay_add_overlay(GTK_OVERLAY(player.overlay), player.audio_view);
    GtkWidget *layout_observer = gtk_drawing_area_new();
    gtk_widget_set_hexpand(layout_observer, TRUE);
    gtk_widget_set_vexpand(layout_observer, TRUE);
    gtk_widget_set_can_target(layout_observer, FALSE);
    g_signal_connect(layout_observer, "resize", G_CALLBACK(on_layout_resized), NULL);
    gtk_overlay_add_overlay(GTK_OVERLAY(player.overlay), layout_observer);
    GtkWidget *header = build_header();
    player.bottom_wrap = build_bottombar();
    player.status_box = build_status();
    gtk_overlay_add_overlay(GTK_OVERLAY(player.overlay), header);
    gtk_overlay_add_overlay(GTK_OVERLAY(player.overlay), player.bottom_wrap);
    gtk_overlay_add_overlay(GTK_OVERLAY(player.overlay), player.status_box);
    player.feedback_area = gtk_drawing_area_new();
    gtk_widget_set_hexpand(player.feedback_area, TRUE);
    gtk_widget_set_vexpand(player.feedback_area, TRUE);
    gtk_widget_set_can_target(player.feedback_area, FALSE);
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(player.feedback_area), feedback_draw, NULL, NULL);
    gtk_widget_set_visible(player.feedback_area, FALSE);
    gtk_overlay_add_overlay(GTK_OVERLAY(player.overlay), player.feedback_area);
    player.notice_revealer = gtk_revealer_new();
    gtk_revealer_set_transition_type(GTK_REVEALER(player.notice_revealer), GTK_REVEALER_TRANSITION_TYPE_CROSSFADE);
    gtk_widget_set_halign(player.notice_revealer, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(player.notice_revealer, GTK_ALIGN_START);
    gtk_widget_set_margin_top(player.notice_revealer, 74);
    gtk_widget_set_can_target(player.notice_revealer, FALSE);
    player.notice_label = gtk_label_new("");
    gtk_label_set_wrap(GTK_LABEL(player.notice_label), TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(player.notice_label), 64);
    gtk_widget_add_css_class(player.notice_label, "viewer-toast");
    gtk_revealer_set_child(GTK_REVEALER(player.notice_revealer), player.notice_label);
    gtk_overlay_add_overlay(GTK_OVERLAY(player.overlay), player.notice_revealer);
    player.boost_revealer = gtk_revealer_new();
    gtk_widget_set_visible(player.boost_revealer, FALSE);
    gtk_revealer_set_transition_type(GTK_REVEALER(player.boost_revealer), GTK_REVEALER_TRANSITION_TYPE_CROSSFADE);
    gtk_revealer_set_transition_duration(GTK_REVEALER(player.boost_revealer), 100);
    gtk_widget_set_halign(player.boost_revealer, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(player.boost_revealer, GTK_ALIGN_START);
    gtk_widget_set_margin_top(player.boost_revealer, 72);
    gtk_widget_set_can_target(player.boost_revealer, FALSE);
    GtkWidget *boost_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 5);
    gtk_widget_add_css_class(boost_box, "viewer-boost");
    GtkWidget *boost_text = gtk_label_new("2x");
    GtkWidget *boost_icon = gtk_image_new_from_icon_name("media-seek-forward-symbolic");
    gtk_image_set_pixel_size(GTK_IMAGE(boost_icon), 12);
    gtk_box_append(GTK_BOX(boost_box), boost_text);
    gtk_box_append(GTK_BOX(boost_box), boost_icon);
    gtk_revealer_set_child(GTK_REVEALER(player.boost_revealer), boost_box);
    gtk_overlay_add_overlay(GTK_OVERLAY(player.overlay), player.boost_revealer);
    gtk_widget_set_focusable(player.video_widget, TRUE);

    GtkEventController *motion = gtk_event_controller_motion_new();
    gtk_event_controller_set_propagation_phase(motion, GTK_PHASE_CAPTURE);
    g_signal_connect(motion, "motion", G_CALLBACK(on_motion), NULL);
    gtk_widget_add_controller(player.overlay, motion);
    GtkGesture *video_click = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(video_click), GDK_BUTTON_PRIMARY);
    g_signal_connect(video_click, "pressed", G_CALLBACK(on_video_pressed), NULL);
    gtk_widget_add_controller(player.video_widget, GTK_EVENT_CONTROLLER(video_click));
    GtkEventController *video_buttons = gtk_event_controller_legacy_new();
    gtk_event_controller_set_propagation_phase(video_buttons, GTK_PHASE_CAPTURE);
    g_signal_connect(video_buttons, "event", G_CALLBACK(on_video_button_event), NULL);
    gtk_widget_add_controller(player.video_widget, video_buttons);
    GtkEventController *keys = gtk_event_controller_key_new();
    g_signal_connect(keys, "key-pressed", G_CALLBACK(on_key_pressed), NULL);
    gtk_widget_add_controller(player.window, keys);
    GtkEventController *hold_keys = gtk_event_controller_key_new();
    gtk_event_controller_set_propagation_phase(hold_keys, GTK_PHASE_CAPTURE);
    g_signal_connect(hold_keys, "key-pressed", G_CALLBACK(on_hold_key_pressed), NULL);
    g_signal_connect(hold_keys, "key-released", G_CALLBACK(on_key_released), NULL);
    gtk_widget_add_controller(player.window, hold_keys);
    viewer_ui_info_on_path_copied(&player.info, on_path_copied, NULL);
    GtkEventController *seek_release = gtk_event_controller_legacy_new();
    gtk_event_controller_set_propagation_phase(seek_release, GTK_PHASE_CAPTURE);
    g_signal_connect(seek_release, "event", G_CALLBACK(on_window_seek_release), NULL);
    gtk_widget_add_controller(player.window, seek_release);
    viewer_ui_install_file_input(player.window, video_input_files, NULL, video_input_message, NULL);
    resume_update_timer();
    player.controls_visible = TRUE;
    if (!player.initial_audio_window) {
        gtk_window_maximize(GTK_WINDOW(player.window));
        if (player.fullscreen)
            gtk_window_fullscreen(GTK_WINDOW(player.window));
    }
    set_status(NULL, "Drag a video or track here, paste with Ctrl+V, or choose a file", TRUE);
    if (video_startup_pending && g_atomic_int_get(&video_startup_done))
        complete_video_startup(NULL);
    else if (video_startup_pending)
        video_startup_poll = g_timeout_add(10, complete_video_startup, NULL);
    else
        create_playback();
}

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
