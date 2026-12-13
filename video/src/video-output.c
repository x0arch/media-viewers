static GThread *video_acceleration_thread;
static gboolean video_startup_pending;
static gint video_startup_done;
static gint video_startup_cancelled;
static guint video_startup_poll;
static GPtrArray *video_startup_paths;
static gboolean video_acceleration_prepared;

static void
startup_mark(const char *stage)
{
    if (g_getenv("FIV_BENCHMARK") != NULL)
        g_printerr("video: %s in %.1f ms\n", stage,
            (g_get_monotonic_time() - player.process_started) / 1000.0);
}

static gpointer
prepare_video_acceleration(gpointer data)
{
    (void)data;
    /* Loading NVCodec and creating the CUDA context are independent of GTK.
     * A standalone transform uses GStreamer's normal device selection and
     * publishes a context that the playback pipeline can share. */
    GstElement *upload = gst_element_factory_make("cudaupload", NULL);
    if (upload == NULL)
        return NULL;
    gst_object_ref_sink(upload);
    GstContext *context = NULL;
    if (gst_element_set_state(upload, GST_STATE_PAUSED) != GST_STATE_CHANGE_FAILURE)
        context = gst_element_get_context(upload, "gst.cuda.context");
    gst_element_set_state(upload, GST_STATE_NULL);
    gst_object_unref(upload);
    return context;
}

static void
prepare_video_acceleration_async(void)
{
    if (g_getenv("VIDEO_DISABLE_CUDA") == NULL && video_acceleration_thread == NULL &&
        !video_acceleration_prepared)
        video_acceleration_thread = g_thread_try_new("video-accel",
            prepare_video_acceleration, NULL, NULL);
}

static gpointer
prepare_video_startup(gpointer data)
{
    /* Registry rebuilding can probe hundreds of plugins on a cache miss.
     * It must not precede GTK startup or block the window's event loop. */
    gst_init(NULL, NULL);
    startup_mark("registry ready");
    GstContext *context = GPOINTER_TO_INT(data) && !g_atomic_int_get(&video_startup_cancelled) ?
        prepare_video_acceleration(NULL) : NULL;
    g_atomic_int_set(&video_startup_done, TRUE);
    if (!g_atomic_int_get(&video_startup_cancelled))
        g_idle_add_once(complete_video_startup_idle, NULL);
    return context;
}

static void
prepare_video_startup_async(int *argc, char ***argv)
{
    gboolean accelerate = *argc > 1 && !is_audio_path((*argv)[1]) &&
        g_getenv("VIDEO_DISABLE_CUDA") == NULL;
    /* Let GStreamer consume its own command-line options without allowing a
     * worker to mutate argv while GApplication is reading it. */
    for (int i = 1; i < *argc; i++) {
        if (g_str_has_prefix((*argv)[i], "--gst-") ||
            g_str_equal((*argv)[i], "--help-gst") || g_str_equal((*argv)[i], "--help-all")) {
            gst_init(argc, argv);
            if (accelerate) prepare_video_acceleration_async();
            return;
        }
    }
    video_acceleration_thread = g_thread_try_new("video-startup", prepare_video_startup,
        GINT_TO_POINTER(accelerate), NULL);
    if (video_acceleration_thread != NULL) {
        video_startup_pending = TRUE;
    } else {
        gst_init(argc, argv);
        if (accelerate) prepare_video_acceleration_async();
    }
}

static void
finish_video_acceleration(void)
{
    if (video_acceleration_thread == NULL)
        return;
    GstContext *context = g_thread_join(video_acceleration_thread);
    video_acceleration_thread = NULL;
    if (context != NULL) {
        if (player.playbin != NULL) {
            gst_element_set_context(player.playbin, context);
            video_acceleration_prepared = TRUE;
        }
        gst_context_unref(context);
    }
}

static void
limit_video_output(int width, int height)
{
    width = MAX(2, width / 2 * 2);
    height = MAX(2, height / 2 * 2);
    if (player.video_size_filter == NULL ||
        (width == player.output_limit_width && height == player.output_limit_height))
        return;
    GstCaps *caps = gst_caps_new_simple("video/x-raw",
            "width", GST_TYPE_INT_RANGE, 1, width,
            "height", GST_TYPE_INT_RANGE, 1, height,
            "pixel-aspect-ratio", GST_TYPE_FRACTION, 1, 1, NULL);
    gst_caps_set_features(caps, 0, gst_caps_features_new("memory:CUDAMemory", NULL));
    g_object_set(player.video_size_filter, "caps", caps, NULL);
    gst_caps_unref(caps);
    player.output_limit_width = width;
    player.output_limit_height = height;
}

static void
connect_video_output(GstElement *sink)
{
    if (g_getenv("VIDEO_DISABLE_CUDA") != NULL) {
        g_object_set(player.playbin, "video-sink", sink, NULL);
        return;
    }
    GstElement *upload = gst_element_factory_make("cudaupload", NULL);
    GstElement *scale = gst_element_factory_make("cudascale", NULL);
    GstElement *filter = gst_element_factory_make("capsfilter", NULL);
    GstElement *download = gst_element_factory_make("cudadownload", NULL);
    if (upload == NULL || scale == NULL || filter == NULL || download == NULL) {
        if (upload != NULL) gst_object_unref(upload);
        if (scale != NULL) gst_object_unref(scale);
        if (filter != NULL) gst_object_unref(filter);
        if (download != NULL) gst_object_unref(download);
        g_object_set(player.playbin, "video-sink", sink, NULL);
        return;
    }
    /* Keep the scaled frame on the GPU when GTK shares a GL context. Without
     * this conversion, caps negotiation picks system-memory NV12 and every
     * fullscreen frame is copied to RAM and uploaded again by GTK. */
    GdkPaintable *paintable = NULL;
    GdkGLContext *context = NULL;
    g_object_get(sink, "paintable", &paintable, NULL);
    if (paintable != NULL)
        g_object_get(paintable, "gl-context", &context, NULL);
    GstElement *convert = context != NULL ? gst_element_factory_make("glcolorconvert", NULL) : NULL;
    GstElement *gl_upload = context != NULL ? gst_element_factory_make("glupload", NULL) : NULL;
    if (convert == NULL || gl_upload == NULL) {
        gst_clear_object(&convert);
        gst_clear_object(&gl_upload);
    }
    g_clear_object(&context);
    g_clear_object(&paintable);
    GstElement *output = gst_bin_new("video-output");
    gst_object_ref_sink(output);
    gst_bin_add_many(GST_BIN(output), upload, scale, filter, download, sink, NULL);
    if (convert != NULL)
        gst_bin_add_many(GST_BIN(output), gl_upload, convert, NULL);
    gboolean linked = gst_element_link_many(upload, scale, filter, download, NULL);
    if (linked && convert != NULL) {
        /* glupload also finalizes CUDA's GL pixel-buffer transfers. Passing
         * those buffers straight to glcolorconvert cannot map their textures. */
        GstCaps *gl_caps = gst_caps_from_string("video/x-raw(memory:GLMemory),format=RGBA,texture-target=2D");
        linked = gst_element_link_many(download, gl_upload, convert, NULL) &&
                 gst_element_link_filtered(convert, sink, gl_caps);
        gst_caps_unref(gl_caps);
    } else if (linked) {
        linked = gst_element_link(download, sink);
    }
    if (!linked) {
        gst_object_unref(output);
        g_object_set(player.playbin, "video-sink", sink, NULL);
        return;
    }
    GstPad *input = gst_element_get_static_pad(upload, "sink");
    gst_element_add_pad(output, gst_ghost_pad_new("sink", input));
    gst_object_unref(input);
    player.video_output = gst_object_ref(output);
    player.video_size_filter = gst_object_ref(filter);
    limit_video_output(1280, 720);
    g_object_set(player.playbin, "video-sink", output, NULL);
    gst_object_unref(output);
}
