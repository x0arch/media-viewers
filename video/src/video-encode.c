/* Encode off the GTK thread, then verify before replacing the source. */
typedef struct {
    char *codec, *pixel_format;
    double duration, frame_seconds;
    int width, height, rotation;
} TrimProbe;
static double trim_frame_mean(GBytes *bytes);

static void
trim_process_cancelled(GCancellable *cancel, gpointer data)
{
    (void)cancel;
    g_subprocess_force_exit(G_SUBPROCESS(data));
}

static gboolean
trim_run(const char *const *args, GCancellable *cancel, GBytes **output, GError **error)
{
    GSubprocessFlags flags = G_SUBPROCESS_FLAGS_STDERR_PIPE |
        (output != NULL ? G_SUBPROCESS_FLAGS_STDOUT_PIPE : G_SUBPROCESS_FLAGS_STDOUT_SILENCE);
    GSubprocess *process = g_subprocess_newv(args, flags, error);
    if (process == NULL) return FALSE;
    gulong cancelled = g_cancellable_connect(cancel, G_CALLBACK(trim_process_cancelled),
                                             g_object_ref(process), g_object_unref);
    GBytes *messages = NULL;
    gboolean complete = g_subprocess_communicate(process, NULL, cancel, output, &messages, error);
    if (!complete) {
        g_subprocess_force_exit(process);
        g_subprocess_wait(process, NULL, NULL);
    } else if (!g_subprocess_get_successful(process)) {
        gsize length = 0;
        const char *message = messages != NULL ? g_bytes_get_data(messages, &length) : "";
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                    "Failed to process video: %.*s", (int)MIN(length, 700), message);
        complete = FALSE;
    }
    g_clear_pointer(&messages, g_bytes_unref);
    if (cancelled != 0) g_cancellable_disconnect(cancel, cancelled);
    g_object_unref(process);
    return complete;
}

static gboolean
trim_probe(const char *path, TrimProbe *probe, GCancellable *cancel, GError **error)
{
    char *safe_path = viewer_ui_safe_path(path);
    const char *args[] = {"ffprobe", "-v", "error", "-select_streams", "v:0",
        "-show_entries", "stream=codec_name,pix_fmt,width,height,avg_frame_rate:stream_side_data=rotation:format=duration",
        "-of", "default=noprint_wrappers=1", safe_path, NULL};
    GBytes *bytes = NULL;
    gboolean success = trim_run(args, cancel, &bytes, error);
    g_free(safe_path);
    if (success) {
        gsize length = 0;
        const char *raw = g_bytes_get_data(bytes, &length);
        char *text = g_strndup(raw, length);
        char **lines = g_strsplit(text, "\n", -1);
        probe->frame_seconds = 1.0 / 30;
        for (guint i = 0; lines[i] != NULL; i++) {
            char *equal = strchr(lines[i], '=');
            if (equal == NULL) continue;
            *equal++ = '\0';
            if (g_str_equal(lines[i], "codec_name")) probe->codec = g_strdup(equal);
            else if (g_str_equal(lines[i], "pix_fmt")) probe->pixel_format = g_strdup(equal);
            else if (g_str_equal(lines[i], "width")) probe->width = atoi(equal);
            else if (g_str_equal(lines[i], "height")) probe->height = atoi(equal);
            else if (g_str_equal(lines[i], "rotation")) probe->rotation = atoi(equal);
            else if (g_str_equal(lines[i], "duration")) probe->duration = g_ascii_strtod(equal, NULL);
            else if (g_str_equal(lines[i], "avg_frame_rate")) {
                char *denominator = strchr(equal, '/');
                double numerator = g_ascii_strtod(equal, NULL);
                double divisor = denominator != NULL ? g_ascii_strtod(denominator + 1, NULL) : 1;
                if (numerator > 0 && divisor > 0) probe->frame_seconds = divisor / numerator;
            }
        }
        g_strfreev(lines); g_free(text);
        if (probe->width <= 0 || probe->height <= 0 || probe->duration <= 0) {
            g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "Output contains no valid video stream");
            success = FALSE;
        }
    }
    g_clear_pointer(&bytes, g_bytes_unref);
    return success;
}

static void
trim_probe_clear(TrimProbe *probe)
{
    g_free(probe->codec); g_free(probe->pixel_format);
}

static gboolean
trim_encode(TrimSave *save, const char *codec, GCancellable *cancel, GError **error)
{
    gboolean gpu = g_str_has_suffix(codec, "_nvenc");
    gboolean direct_gpu = gpu && save->direct_gpu;
    char start[G_ASCII_DTOSTR_BUF_SIZE], duration[G_ASCII_DTOSTR_BUF_SIZE], interval[G_ASCII_DTOSTR_BUF_SIZE], threads[12];
    g_ascii_dtostr(start, sizeof(start), (double)save->start_ns / GST_SECOND);
    g_ascii_dtostr(duration, sizeof(duration), (double)(save->end_ns - save->start_ns) / GST_SECOND);
    g_ascii_dtostr(interval, sizeof(interval), (double)(save->end_ns - save->start_ns) / GST_SECOND / 2.5);
    /* Keep full-size frames on the GPU from decode through encode. Only the
     * three tiny audit images need to cross back into system memory. */
    char *filters = NULL;
    if (save->crop_w > 0 && save->crop_h > 0) {
        filters = g_strdup_printf("[0:v]crop=%d:%d:%d:%d,split=2[edit][audit];[audit]trim=duration=%s,"
            "select='isnan(prev_selected_t)+gte(t-prev_selected_t,%s)',scale=64:36,format=rgb24[audit_frames]",
            save->crop_w, save->crop_h, save->crop_x, save->crop_y, duration, interval);
    } else {
        filters = g_strdup_printf("[0:v]split=2[edit][audit];[audit]trim=duration=%s,"
            "select='isnan(prev_selected_t)+gte(t-prev_selected_t,%s)',%s[audit_frames]", duration, interval,
            direct_gpu ? "scale_cuda=64:36:format=nv12,hwdownload,format=nv12,format=rgb24" : "scale=64:36,format=rgb24");
    }
    g_snprintf(threads, sizeof(threads), "%u", MIN(8u, g_get_num_processors()));
    char gain[G_ASCII_DTOSTR_BUF_SIZE];
    g_ascii_dtostr(gain, sizeof(gain), CLAMP(save->volume, 0, 1.5));
    char *audio_filter = g_strdup_printf("volume=%s", gain);
    const char *dot = strrchr(save->path, '.');
    char *extension = g_ascii_strdown(dot != NULL ? dot : "", -1);
    const char *audio_codec = "aac";
    if (g_str_equal(extension, ".webm")) audio_codec = "libopus";
    else if (g_str_equal(extension, ".ogv") || g_str_equal(extension, ".ogg")) audio_codec = "libvorbis";
    else if (g_str_equal(extension, ".wmv") || g_str_equal(extension, ".asf")) audio_codec = "wmav2";
    else if (g_str_equal(extension, ".avi")) audio_codec = "libmp3lame";
    else if (g_str_equal(extension, ".mpg") || g_str_equal(extension, ".mpeg") ||
             g_str_equal(extension, ".vob") || g_str_equal(extension, ".m2v")) audio_codec = "mp2";
    const char *args[96]; guint n = 0;
#define ARG(value) args[n++] = value
    ARG("ffmpeg"); ARG("-hide_banner"); ARG("-loglevel"); ARG("error");
    ARG("-nostdin"); ARG("-y"); ARG("-xerror");
    ARG("-threads"); ARG(threads);
    if (gpu) {
        ARG("-hwaccel"); ARG("cuda");
        if (direct_gpu) { ARG("-hwaccel_output_format"); ARG("cuda"); }
    }
    ARG("-ss"); ARG(start);
    ARG("-i"); ARG(save->path);
    ARG("-filter_complex_threads"); ARG("2"); ARG("-filter_complex"); ARG(filters);
    /* Discard audio preroll left by the input seek. Otherwise Matroska moves
     * the entire video forward to accommodate negative copied audio packets. */
    ARG("-ss"); ARG("0"); ARG("-t"); ARG(duration);
    ARG("-map"); ARG("[edit]"); ARG("-map"); ARG("0:a?");
    ARG("-map"); ARG("0:s?"); ARG("-map_metadata"); ARG("0"); ARG("-map_chapters"); ARG("-1");
    ARG("-c:v"); ARG(codec);
    if (fabs(save->volume - 1.0) < .0001) {
        ARG("-c:a"); ARG("copy");
    } else {
        ARG("-filter:a"); ARG(audio_filter);
        ARG("-c:a"); ARG(audio_codec); ARG("-b:a"); ARG("192k");
    }
    ARG("-c:s"); ARG("copy");
    ARG("-threads"); ARG(threads);
    ARG("-force_key_frames"); ARG("expr:gte(t,n_forced*1)");
    if (gpu) {
        ARG("-preset"); ARG("p3"); ARG("-tune"); ARG("hq"); ARG("-rc"); ARG("vbr");
        ARG("-cq"); ARG("18"); ARG("-b:v"); ARG("0"); ARG("-bf"); ARG("0");
        ARG("-forced-idr"); ARG("1");
        if (!direct_gpu && g_str_equal(codec, "h264_nvenc")) { ARG("-pix_fmt"); ARG("yuv420p"); }
    } else if (g_str_equal(codec, "libx264") || g_str_equal(codec, "libx265")) {
        ARG("-preset"); ARG("veryfast"); ARG("-crf"); ARG("18");
        if (g_str_equal(codec, "libx265")) { ARG("-x265-params"); ARG("pools=4:frame-threads=2"); }
    } else if (g_str_equal(codec, "libvpx-vp9")) {
        ARG("-deadline"); ARG("realtime"); ARG("-cpu-used"); ARG("5"); ARG("-row-mt"); ARG("1");
        ARG("-crf"); ARG("24"); ARG("-b:v"); ARG("0");
    } else { ARG("-q:v"); ARG(g_str_equal(codec, "libtheora") ? "8" : "2"); }
    ARG(save->output);
    ARG("-map"); ARG("[audit_frames]"); ARG("-an"); ARG("-fps_mode"); ARG("passthrough");
    ARG("-frames:v"); ARG("3"); ARG("-pix_fmt"); ARG("rgb24");
    ARG("-f"); ARG("rawvideo"); ARG(save->evidence); args[n] = NULL;
#undef ARG
    gint64 started = g_get_monotonic_time();
    gboolean success = trim_run(args, cancel, NULL, error);
    if (g_getenv("VIDEO_TRIM_TRACE") != NULL)
        g_printerr("trim encode %s: %.3f s\n", codec, (g_get_monotonic_time() - started) / 1000000.0);
    g_free(filters);
    g_free(audio_filter);
    g_free(extension);
    return success;
}

static gboolean
trim_read_samples(const char *path, double offsets[3], gboolean gpu,
                  GBytes **frames, GCancellable *cancel, GError **error)
{
    char *safe_path = viewer_ui_safe_path(path);
    char times[3][G_ASCII_DTOSTR_BUF_SIZE];
    const char *args[100]; guint n = 0;
#define ARG(value) args[n++] = value
    ARG("ffmpeg"); ARG("-v"); ARG("error"); ARG("-nostdin"); ARG("-xerror");
    if (gpu) { ARG("-init_hw_device"); ARG("cuda=verify:0"); ARG("-filter_hw_device"); ARG("verify"); }
    for (int i = 0; i < 3; i++) {
        if (gpu) {
            ARG("-hwaccel"); ARG("cuda"); ARG("-hwaccel_device"); ARG("verify");
            ARG("-hwaccel_output_format"); ARG("cuda");
        }
        ARG("-threads"); ARG("2");
        g_ascii_dtostr(times[i], sizeof(times[i]), MAX(0, offsets[i]));
        ARG("-ss"); ARG(times[i]); ARG("-i"); ARG(safe_path);
    }
    GString *filters = g_string_new(NULL);
    for (int i = 0; i < 3; i++)
        g_string_append_printf(filters, "[%d:v]trim=end_frame=1,%s,setpts=PTS-STARTPTS[v%d];", i,
            gpu ? "scale_cuda=64:36:format=nv12,hwdownload,format=nv12,format=rgb24" : "scale=64:36,format=rgb24", i);
    g_string_append(filters, "[v0][v1][v2]concat=n=3:v=1:a=0[frames]");
    ARG("-filter_complex_threads"); ARG("3"); ARG("-filter_complex"); ARG(filters->str);
    ARG("-map"); ARG("[frames]"); ARG("-an"); ARG("-fps_mode"); ARG("passthrough");
    ARG("-frames:v"); ARG("3"); ARG("-pix_fmt"); ARG("rgb24"); ARG("-threads"); ARG("1");
    ARG("-f"); ARG("rawvideo"); ARG("pipe:1"); args[n] = NULL;
#undef ARG
    gboolean success = trim_run(args, cancel, frames, error);
    g_free(safe_path);
    g_string_free(filters, TRUE);
    if (success && g_bytes_get_size(*frames) != 64 * 36 * 3 * 3) {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "Failed to read output frames");
        success = FALSE;
    }
    return success;
}

static gboolean
trim_samples(const char *path, double offsets[3], gboolean gpu, GBytes **frames, GCancellable *cancel, GError **error)
{
    if (gpu && g_getenv("VIDEO_TRIM_DISABLE_HW") == NULL) {
        GError *gpu_error = NULL;
        if (trim_read_samples(path, offsets, TRUE, frames, cancel, &gpu_error) && trim_frame_mean(*frames) >= 1)
            return TRUE;
        if (g_getenv("VIDEO_TRIM_TRACE") != NULL && gpu_error != NULL)
            g_printerr("trim GPU sample fallback: %s\n", gpu_error->message);
        g_clear_pointer(frames, g_bytes_unref); g_clear_error(&gpu_error);
        if (g_cancellable_set_error_if_cancelled(cancel, error)) return FALSE;
    }
    return trim_read_samples(path, offsets, FALSE, frames, cancel, error);
}

static double
trim_frame_mean(GBytes *bytes)
{
    gsize length = 0; const guint8 *pixels = g_bytes_get_data(bytes, &length);
    guint64 sum = 0;
    for (gsize i = 0; i < length; i++) sum += pixels[i];
    return (double)sum / MAX((gsize)1, length);
}

static gboolean
trim_validate(TrimSave *save, TrimProbe *source, GCancellable *cancel, GError **error)
{
    TrimProbe output = {0};
    gboolean valid = trim_probe(save->output, &output, cancel, error);
    double duration = (double)(save->end_ns - save->start_ns) / GST_SECOND;
    if (g_getenv("VIDEO_TRIM_TRACE") != NULL)
        g_printerr("trim validate: %.3f–%.3f, expected %.3f, actual %.3f\n",
            (double)save->start_ns / GST_SECOND, (double)save->end_ns / GST_SECOND, duration, output.duration);
    if (valid && fabs(output.duration - duration) > MAX(.12, source->frame_seconds * 3)) {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "Output duration does not match selected range");
        valid = FALSE;
    }
    gboolean rotated = abs(source->rotation % 180) == 90;
    int expected_w = save->crop_w > 0 ? save->crop_w : (rotated ? source->height : source->width);
    int expected_h = save->crop_h > 0 ? save->crop_h : (rotated ? source->width : source->height);
    if (valid && (output.width != expected_w || output.height != expected_h)) {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "Output resolution does not match source video");
        valid = FALSE;
    }
    gboolean output_black = TRUE, source_nonblack = FALSE;
    char *source_frames = NULL; gsize source_length = 0;
    if (valid) {
        valid = save->evidence != NULL && g_file_get_contents(save->evidence, &source_frames, &source_length, error);
        if (valid && (source_length < 64 * 36 * 3 || source_length > 64 * 36 * 3 * 3 ||
                      source_length % (64 * 36 * 3) != 0)) {
            g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "Failed to verify source frames");
            valid = FALSE;
        }
        if (valid) {
            for (gsize i = 0; i < source_length; i += 64 * 36 * 3) {
                GBytes *evidence = g_bytes_new_static(source_frames + i, 64 * 36 * 3);
                source_nonblack |= trim_frame_mean(evidence) > 5;
                g_bytes_unref(evidence);
            }
        }
    }
    double offsets[3];
    for (int i = 0; i < 3; i++) {
        double offset = duration * i * .4;
        offset = floor(offset / source->frame_seconds) * source->frame_seconds;
        offset = MIN(offset, MAX(0, duration - source->frame_seconds * 1.5));
        offsets[i] = offset;
    }
    GBytes *samples = NULL;
    if (valid) valid = trim_samples(save->output, offsets, save->verify_gpu, &samples, cancel, error);
    if (valid) {
        for (int i = 0; i < 3; i++) {
            GBytes *frame = g_bytes_new_from_bytes(samples, i * 64 * 36 * 3, 64 * 36 * 3);
            output_black &= trim_frame_mean(frame) < 1;
            g_bytes_unref(frame);
        }
    }
    g_clear_pointer(&samples, g_bytes_unref);
    /* A black hardware decode must not be accepted as proof of a black source. */
    if (valid && output_black && !source_nonblack) {
        double original_offsets[3];
        for (int i = 0; i < 3; i++) original_offsets[i] = (double)save->start_ns / GST_SECOND + offsets[i];
        GBytes *original = NULL;
        valid = trim_read_samples(save->path, original_offsets, FALSE, &original, cancel, error);
        if (valid) source_nonblack = trim_frame_mean(original) > 5;
        g_clear_pointer(&original, g_bytes_unref);
    }
    g_free(source_frames);
    if (valid && output_black && source_nonblack) {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                            "Encoded output contains black frames; original video kept");
        valid = FALSE;
    }
    trim_probe_clear(&output);
    return valid;
}

static gboolean
trim_encode_and_validate(TrimSave *save, GCancellable *cancel, GError **error)
{
    TrimProbe source = {0};
    if (!trim_probe(save->path, &source, cancel, error)) { trim_probe_clear(&source); return FALSE; }
    save->source_width = abs(source.rotation % 180) == 90 ? source.height : source.width;
    save->source_height = abs(source.rotation % 180) == 90 ? source.width : source.height;
    const char *dot = strrchr(save->path, '.');
    char *ext = g_ascii_strdown(dot != NULL ? dot : "", -1);
    gboolean high_depth = source.pixel_format != NULL &&
        (strstr(source.pixel_format, "10") != NULL || strstr(source.pixel_format, "12") != NULL);
    gboolean hevc = high_depth || g_strcmp0(source.codec, "hevc") == 0;
    /* Software autorotation and uncommon chroma formats still use the
     * compatible download/filter/upload path, with the existing CPU fallback. */
    save->direct_gpu = save->crop_w == 0 && source.rotation % 360 == 0 &&
        (g_strcmp0(source.pixel_format, "yuv420p") == 0 ||
         g_strcmp0(source.pixel_format, "yuv420p10le") == 0) &&
        (g_strcmp0(source.codec, "h264") == 0 || g_strcmp0(source.codec, "hevc") == 0 ||
         g_strcmp0(source.codec, "vp9") == 0 || g_strcmp0(source.codec, "av1") == 0);
    const char *cpu = hevc ? "libx265" : "libx264", *hardware = hevc ? "hevc_nvenc" : "h264_nvenc";
    if (g_str_equal(ext, ".webm")) { cpu = "libvpx-vp9"; hardware = NULL; }
    else if (g_str_equal(ext, ".ogv") || g_str_equal(ext, ".ogg")) { cpu = "libtheora"; hardware = NULL; }
    else if (g_str_equal(ext, ".wmv") || g_str_equal(ext, ".asf")) { cpu = "wmv2"; hardware = NULL; }
    else if (g_str_equal(ext, ".mpeg") || g_str_equal(ext, ".mpg") || g_str_equal(ext, ".vob") ||
             g_str_equal(ext, ".m2v") || g_str_equal(ext, ".mxf")) { cpu = "mpeg2video"; hardware = NULL; }
    if (g_getenv("VIDEO_TRIM_DISABLE_HW") != NULL) hardware = NULL;
    gboolean success = FALSE;
    double work = source.width * (double)source.height * ((double)(save->end_ns - save->start_ns) / GST_SECOND) /
                  MAX(.001, source.frame_seconds);
    gboolean prefer_gpu = hardware != NULL && (work >= 500000000 || g_getenv("VIDEO_TRIM_FORCE_HW") != NULL);
    const char *used = prefer_gpu ? hardware : cpu;
    const char *fallback = prefer_gpu ? cpu : hardware;
    gint64 started = g_get_monotonic_time();
    /* For three HD samples, CPU decoding avoids starting three CUDA decoders
     * and uses much less RAM. Keep GPU verification for larger frames. */
    gboolean large_frames = source.width * (double)source.height >= 3000000;
    save->verify_gpu = prefer_gpu && large_frames;
    success = trim_encode(save, used, cancel, error) && trim_validate(save, &source, cancel, error);
    if (!success && !g_cancellable_is_cancelled(cancel) && fallback != NULL) {
        g_clear_error(error);
        used = fallback;
        save->verify_gpu = large_frames && g_str_has_suffix(used, "_nvenc");
        success = trim_encode(save, used, cancel, error) && trim_validate(save, &source, cancel, error);
    }
    if (success) g_message("trim: %s, encoding and validation %.3f seconds", used,
                            (g_get_monotonic_time() - started) / 1000000.0);
    if (!success && error != NULL && *error == NULL && !g_cancellable_set_error_if_cancelled(cancel, error))
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED, "Failed to verify saved video");
    g_free(ext); trim_probe_clear(&source);
    return success;
}
