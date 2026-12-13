/* Shared export worker: encoding, validation, atomic publication, and temporary files. */
#include <glib-unix.h>
#include <signal.h>

static gboolean export_job_write(TrimSave *save, GError **error)
{
    GKeyFile *job = g_key_file_new();
    g_key_file_set_string(job, "export", "path", save->path);
    g_key_file_set_boolean(job, "export", "copy", save->copy);
    g_key_file_set_int64(job, "export", "start", save->start_ns);
    g_key_file_set_int64(job, "export", "end", save->end_ns);
    g_key_file_set_double(job, "export", "volume", save->volume);
    if (save->crop_w > 0 && save->crop_h > 0) {
        g_key_file_set_integer(job, "export", "crop-x", save->crop_x);
        g_key_file_set_integer(job, "export", "crop-y", save->crop_y);
        g_key_file_set_integer(job, "export", "crop-w", save->crop_w);
        g_key_file_set_integer(job, "export", "crop-h", save->crop_h);
    }
    g_key_file_set_uint64(job, "export", "size", save->original.st_size);
    g_key_file_set_uint64(job, "export", "inode", save->original.st_ino);
    g_key_file_set_uint64(job, "export", "device", save->original.st_dev);
    g_key_file_set_uint64(job, "export", "mode", save->original.st_mode);
    g_key_file_set_int64(job, "export", "mtime", save->original.st_mtim.tv_sec);
    g_key_file_set_int64(job, "export", "mtime-ns", save->original.st_mtim.tv_nsec);
    char *path = g_build_filename(save->directory, ".export.ini", NULL);
    gboolean ok = g_key_file_save_to_file(job, path, error);
    g_free(path); g_key_file_unref(job);
    return ok;
}

static gboolean export_job_read(TrimSave *save, GError **error)
{
    GKeyFile *job = g_key_file_new();
    char *path = g_build_filename(save->directory, ".export.ini", NULL);
    gboolean ok = g_key_file_load_from_file(job, path, G_KEY_FILE_NONE, error);
    g_free(path);
    if (!ok) { g_key_file_unref(job); return FALSE; }
#define READ(member, getter, key) do { \
    save->member = getter(job, "export", key, error); \
    if (*error) { ok = FALSE; goto done; } \
} while (0)
    READ(path, g_key_file_get_string, "path");
    READ(copy, g_key_file_get_boolean, "copy");
    READ(end_ns, g_key_file_get_int64, "end");
    save->volume = 1;
    if (g_key_file_has_key(job, "export", "start", NULL))
        READ(start_ns, g_key_file_get_int64, "start");
    if (g_key_file_has_key(job, "export", "volume", NULL))
        READ(volume, g_key_file_get_double, "volume");
    if (g_key_file_has_key(job, "export", "crop-w", NULL)) {
        READ(crop_x, g_key_file_get_integer, "crop-x");
        READ(crop_y, g_key_file_get_integer, "crop-y");
        READ(crop_w, g_key_file_get_integer, "crop-w");
        READ(crop_h, g_key_file_get_integer, "crop-h");
    }
    READ(original.st_size, g_key_file_get_uint64, "size");
    READ(original.st_ino, g_key_file_get_uint64, "inode");
    READ(original.st_dev, g_key_file_get_uint64, "device");
    READ(original.st_mode, g_key_file_get_uint64, "mode");
    READ(original.st_mtim.tv_sec, g_key_file_get_int64, "mtime");
    READ(original.st_mtim.tv_nsec, g_key_file_get_int64, "mtime-ns");
#undef READ
    if (!g_path_is_absolute(save->path) || save->start_ns < 0 || save->end_ns <= save->start_ns ||
        !isfinite(save->volume) || save->volume < 0 || save->volume > 1.5 ||
        (save->crop_w != 0 && (save->crop_x < 0 || save->crop_y < 0 || save->crop_w < 16 || save->crop_h < 16 ||
            (save->crop_x & 1) || (save->crop_y & 1) || (save->crop_w & 1) || (save->crop_h & 1))) ||
        save->copy) {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "Invalid video save job");
        ok = FALSE; goto done;
    }
    char *base = g_path_get_basename(save->path);
    save->output = g_build_filename(save->directory, base, NULL);
    save->evidence = g_build_filename(save->directory, "source-frames.rgb", NULL);
    g_free(base);
done:
    g_key_file_unref(job);
    return ok;
}

static void export_job_detach(gpointer data)
{
    (void)data;
    /* Only async-signal-safe operations are allowed between fork and exec. */
    struct sigaction action = {0};
    action.sa_handler = SIG_IGN;
    sigemptyset(&action.sa_mask);
    if (setsid() < 0 || sigaction(SIGHUP, &action, NULL) < 0 ||
        sigaction(SIGPIPE, &action, NULL) < 0) _exit(127);
}

static gboolean export_job_start(TrimSave *save, GError **error)
{
    if (!export_job_write(save, error)) return FALSE;
    GSubprocessLauncher *launcher = g_subprocess_launcher_new(
        G_SUBPROCESS_FLAGS_STDOUT_SILENCE | G_SUBPROCESS_FLAGS_STDERR_PIPE);
    g_subprocess_launcher_set_child_setup(launcher, export_job_detach, NULL, NULL);
    save->export_process = g_subprocess_launcher_spawn(launcher, error,
        "/proc/self/exe", "--export-job", save->directory, NULL);
    g_object_unref(launcher);
    save->worker_owns_files = save->export_process != NULL;
    return save->worker_owns_files;
}

static void export_job_cancelled(GCancellable *cancel, gpointer data)
{
    (void)cancel;
    TrimSave *save = data;
    /* A marker also handles Escape before the worker has finished starting. */
    char *path = g_build_filename(save->directory, ".cancel", NULL);
    g_file_set_contents(path, "", 0, NULL);
    g_free(path);
}

static void export_job_wait(GTask *task, gpointer object, gpointer data, GCancellable *cancel)
{
    (void)object;
    TrimSave *save = data;
    GError *error = NULL;
    char *messages = NULL;
    gulong cancelled = g_cancellable_connect(cancel, G_CALLBACK(export_job_cancelled), save, NULL);
    /* Closing GTK only drops this observer; it must never kill the worker. */
    gboolean ok = g_subprocess_communicate_utf8(save->export_process, NULL, NULL, NULL, &messages, &error);
    if (cancelled) g_cancellable_disconnect(cancel, cancelled);
    /* Reclaim cleanup only after exit, including failure before worker setup. */
    if (g_subprocess_wait(save->export_process, NULL, NULL)) save->worker_owns_files = FALSE;
    if (ok && !g_subprocess_get_successful(save->export_process)) {
        gboolean stopped = g_subprocess_get_if_exited(save->export_process) &&
            g_subprocess_get_exit_status(save->export_process) == 2;
        g_set_error_literal(&error, G_IO_ERROR, stopped ? G_IO_ERROR_CANCELLED : G_IO_ERROR_FAILED,
            messages && *messages ? g_strstrip(messages) : "Failed to save video");
    }
    g_free(messages);
    if (error) g_task_return_error(task, error); else g_task_return_boolean(task, TRUE);
}

typedef struct {
    GMainLoop *loop;
    GCancellable *cancel;
    char *cancel_path;
    int status;
} ExportJob;

static gboolean export_job_poll(gpointer data)
{
    ExportJob *job = data;
    if (g_file_test(job->cancel_path, G_FILE_TEST_EXISTS)) g_cancellable_cancel(job->cancel);
    return G_SOURCE_CONTINUE;
}

static gboolean export_job_signal(gpointer data)
{
    g_cancellable_cancel(data);
    return G_SOURCE_CONTINUE;
}

static void export_job_done(GObject *object, GAsyncResult *result, gpointer data)
{
    (void)object;
    ExportJob *job = data;
    GError *error = NULL;
    if (!g_task_propagate_boolean(G_TASK(result), &error)) {
        job->status = g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED) ? 2 : 1;
        g_printerr("%s\n", error->message);
        g_clear_error(&error);
    }
    g_main_loop_quit(job->loop);
}

static int export_job_main(const char *directory)
{
    TrimSave *save = g_new0(TrimSave, 1);
    save->directory = g_strdup(directory);
    GError *error = NULL;
    if (!export_job_read(save, &error)) {
        g_printerr("%s\n", error->message);
        g_clear_error(&error); trim_save_free(save);
        return 1;
    }
    ExportJob job = {g_main_loop_new(NULL, FALSE), g_cancellable_new(),
                     g_build_filename(directory, ".cancel", NULL), 0};
    guint poll = g_timeout_add(50, export_job_poll, &job);
    guint term = g_unix_signal_add(SIGTERM, export_job_signal, job.cancel);
    guint interrupt = g_unix_signal_add(SIGINT, export_job_signal, job.cancel);
    export_job_poll(&job);
    GTask *task = g_task_new(NULL, job.cancel, export_job_done, &job);
    g_task_set_return_on_cancel(task, FALSE); g_task_set_check_cancellable(task, FALSE);
    g_task_set_task_data(task, save, NULL);
    g_task_run_in_thread(task, trim_save_worker);
    g_main_loop_run(job.loop);
    g_source_remove(poll); g_source_remove(term); g_source_remove(interrupt);
    g_object_unref(task);
    trim_save_free(save);
    g_free(job.cancel_path); g_object_unref(job.cancel); g_main_loop_unref(job.loop);
    return job.status;
}
