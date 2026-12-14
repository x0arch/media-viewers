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
