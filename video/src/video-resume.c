/* One small record per local file; editing/replacing the media invalidates it. */
static char *resume_media_path;
static GStatBuf resume_media_stat;
static guint resume_timer;
static gboolean resume_ready;

static char *resume_record_path(const char *path)
{
    char *canonical = g_canonicalize_filename(path, NULL);
    char *hash = g_compute_checksum_for_string(G_CHECKSUM_SHA256, canonical, -1);
    char *name = g_strconcat(hash, ".ini", NULL);
    char *record = g_build_filename(g_get_user_state_dir(), "video", "positions", name, NULL);
    g_free(canonical); g_free(hash); g_free(name);
    return record;
}

static gboolean resume_same_file(const GStatBuf *a, const GStatBuf *b)
{
    return a->st_size == b->st_size && a->st_mtim.tv_sec == b->st_mtim.tv_sec &&
           a->st_mtim.tv_nsec == b->st_mtim.tv_nsec && a->st_ino == b->st_ino && a->st_dev == b->st_dev;
}

static void resume_save(void)
{
    if (player.audio_only || !player.remember_position || !resume_media_path || !resume_ready || player.trim_active || player.trim_saving ||
        (player.trim_applied && !player.trim_saved) || player.reload_seek_pending || player.status_visible || player.incomplete_eos)
        return;
    GStatBuf current;
    if (g_stat(resume_media_path, &current) || !resume_same_file(&current, &resume_media_stat)) return;
    gint64 duration = visible_duration(), position = 0;
    if (player.seek_queued) position = player.queued_seek_ns;
    else if (player.seek_preview_in_flight) position = (gint64)(player.issued_seek_seconds * GST_SECOND);
    else if (!query_position(&position)) {
        if (!player.last_position_time) return;
        position = player.last_position_ns;
    }
    position = visible_position(position);
    /* Unknown duration/position during a state change must not erase a good
     * checkpoint. Short clips and the last seconds are valid checkpoints. */
    if (duration <= 0 || position < 0) return;
    char *path = resume_record_path(resume_media_path);
    if (player.at_eos) {
        g_remove(path);
        g_free(path);
        return;
    }
    GKeyFile *record = g_key_file_new();
    g_key_file_set_int64(record, "Position", "nanoseconds", MIN(position, duration - 1));
    g_key_file_set_int64(record, "Position", "duration", duration);
    g_key_file_set_int64(record, "Position", "size", current.st_size);
    g_key_file_set_int64(record, "Position", "mtime", current.st_mtim.tv_sec);
    g_key_file_set_int64(record, "Position", "mtime-ns", current.st_mtim.tv_nsec);
    g_key_file_set_uint64(record, "Position", "inode", current.st_ino);
    g_key_file_set_uint64(record, "Position", "device", current.st_dev);
    char *directory = g_path_get_dirname(path);
    GError *error = NULL;
    gsize length = 0;
    char *contents = g_key_file_to_data(record, &length, NULL);
    if (g_mkdir_with_parents(directory, 0700) != 0 ||
        !g_file_set_contents_full(path, contents, length,
            G_FILE_SET_CONTENTS_CONSISTENT | G_FILE_SET_CONTENTS_DURABLE, 0600, &error))
        g_warning("Failed to save playback position: %s", error ? error->message : g_strerror(errno));
    g_clear_error(&error);
    g_free(contents);
    g_free(directory); g_free(path); g_key_file_unref(record);
}

static gint64 resume_prepare(const char *media, gboolean reload)
{
    g_free(resume_media_path);
    resume_media_path = g_strdup(media);
    resume_ready = FALSE;
    if (g_stat(media, &resume_media_stat)) return 0;
    if (reload || player.audio_only || !player.remember_position) return 0;
    char *path = resume_record_path(media);
    GKeyFile *record = g_key_file_new();
    gint64 position = 0;
    if (g_key_file_load_from_file(record, path, G_KEY_FILE_NONE, NULL)) {
        GStatBuf saved = {0};
        saved.st_size = g_key_file_get_int64(record, "Position", "size", NULL);
        saved.st_mtim.tv_sec = g_key_file_get_int64(record, "Position", "mtime", NULL);
        saved.st_mtim.tv_nsec = g_key_file_get_int64(record, "Position", "mtime-ns", NULL);
        saved.st_ino = g_key_file_get_uint64(record, "Position", "inode", NULL);
        saved.st_dev = g_key_file_get_uint64(record, "Position", "device", NULL);
        gint64 candidate = g_key_file_get_int64(record, "Position", "nanoseconds", NULL);
        gint64 duration = g_key_file_get_int64(record, "Position", "duration", NULL);
        /* Device/inode can change after a remount or copying an unchanged
         * file back. Size and precise mtime remain its persistent identity. */
        if (saved.st_size == resume_media_stat.st_size &&
            saved.st_mtim.tv_sec == resume_media_stat.st_mtim.tv_sec &&
            saved.st_mtim.tv_nsec == resume_media_stat.st_mtim.tv_nsec &&
            duration > 0 && candidate >= 0 && candidate < duration)
            position = candidate;
        else g_remove(path);
    }
    g_free(path); g_key_file_unref(record);
    return position;
}

static gboolean resume_periodic(gpointer data)
{
    (void)data;
    resume_save();
    return G_SOURCE_CONTINUE;
}

static void resume_update_timer(void)
{
    if (player.remember_position && !player.audio_only && !resume_timer)
        resume_timer = g_timeout_add_seconds(5, resume_periodic, NULL);
    else if ((!player.remember_position || player.audio_only) && resume_timer) {
        g_source_remove(resume_timer);
        resume_timer = 0;
    }
}

static void on_remember_changed(GObject *object, GParamSpec *spec, gpointer data)
{
    (void)spec; (void)data;
    player.remember_position = gtk_switch_get_active(GTK_SWITCH(object));
    save_preference("remember-position", player.remember_position);
    resume_update_timer();
    if (player.remember_position) resume_save();
}
