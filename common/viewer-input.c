/* Shared file-manager drop and clipboard handling. Included by viewer-ui.c. */
typedef struct {
    ViewerUiOpenFilesFunc files;
    ViewerUiOpenTextureFunc texture;
    ViewerUiMessageFunc message;
    gpointer data;
    guint serial;
} FileInput;

typedef struct {
    GWeakRef window;
    GdkDrop *drop;
    GInputStream *stream;
    GByteArray *bytes;
    guint serial;
} InputRead;

static const char *input_mimes[] = {
    "text/uri-list", "x-special/gnome-copied-files",
    "text/plain;charset=utf-8", "text/plain", NULL
};

static void
input_finish(InputRead *read, const GValue *value, const char *text)
{
    GtkWidget *window = g_weak_ref_get(&read->window);
    FileInput *input = window != NULL ? g_object_get_data(G_OBJECT(window), "viewer-file-input") : NULL;
    gboolean accepted = FALSE;
    if (input != NULL && input->serial == read->serial && gtk_widget_get_mapped(window)) {
        GPtrArray *files = g_ptr_array_new_with_free_func(g_object_unref);
        if (value != NULL && G_VALUE_HOLDS(value, GDK_TYPE_FILE_LIST)) {
            GdkFileList *list = g_value_get_boxed(value);
            for (GSList *it = list != NULL ? gdk_file_list_get_files(list) : NULL; it; it = it->next)
                g_ptr_array_add(files, g_object_ref(it->data));
        } else if (value != NULL && G_VALUE_HOLDS(value, G_TYPE_FILE)) {
            if (g_value_get_object(value) != NULL)
                g_ptr_array_add(files, g_value_dup_object(value));
        } else if (value != NULL && G_VALUE_HOLDS(value, GDK_TYPE_TEXTURE)) {
            if (input->texture != NULL && g_value_get_object(value) != NULL)
                accepted = input->texture(g_value_get_object(value), input->data);
        } else {
            if (value != NULL && G_VALUE_HOLDS_STRING(value)) text = g_value_get_string(value);
            char **lines = g_strsplit(text != NULL ? text : "", "\n", -1);
            for (guint i = 0; lines[i] != NULL; i++) {
                char *line = g_strstrip(lines[i]);
                /* GNOME's copy/cut marker is metadata, never an instruction to move. */
                if (*line == '\0' || *line == '#' || g_str_equal(line, "copy") || g_str_equal(line, "cut"))
                    continue;
                if (g_str_has_prefix(line, "file://"))
                    g_ptr_array_add(files, g_file_new_for_uri(line));
                else if (g_path_is_absolute(line))
                    g_ptr_array_add(files, g_file_new_for_path(line));
            }
            g_strfreev(lines);
        }
        if (files->len > 0)
            accepted = input->files((GFile **)files->pdata, files->len, input->data);
        g_ptr_array_unref(files);
        if (!accepted && read->drop == NULL && input->message != NULL)
            input->message("No compatible image or file in clipboard", input->data);
    }
    if (read->drop != NULL) {
        GdkDragAction actions = gdk_drop_get_actions(read->drop);
        GdkDragAction chosen = (actions & GDK_ACTION_COPY) ? GDK_ACTION_COPY :
                               ((actions & GDK_ACTION_MOVE) ? GDK_ACTION_MOVE : GDK_ACTION_COPY);
        gdk_drop_finish(read->drop, accepted ? chosen : 0);
    }
    g_clear_object(&read->drop);
    g_clear_object(&read->stream);
    g_clear_pointer(&read->bytes, g_byte_array_unref);
    g_clear_object(&window);
    g_weak_ref_clear(&read->window);
    g_free(read);
}

static void input_read_chunk(GObject *object, GAsyncResult *result, gpointer data);

static void
input_stream_ready(GObject *object, GAsyncResult *result, gpointer data)
{
    InputRead *read = data;
    read->stream = read->drop != NULL
        ? gdk_drop_read_finish(GDK_DROP(object), result, NULL, NULL)
        : gdk_clipboard_read_finish(GDK_CLIPBOARD(object), result, NULL, NULL);
    if (read->stream == NULL) {
        input_finish(read, NULL, NULL);
        return;
    }
    read->bytes = g_byte_array_new();
    g_input_stream_read_bytes_async(read->stream, 65536, G_PRIORITY_DEFAULT, NULL, input_read_chunk, read);
}

static void
input_read_chunk(GObject *object, GAsyncResult *result, gpointer data)
{
    InputRead *read = data;
    GBytes *chunk = g_input_stream_read_bytes_finish(G_INPUT_STREAM(object), result, NULL);
    if (chunk == NULL) {
        input_finish(read, NULL, NULL);
        return;
    }
    gsize size;
    const guint8 *bytes = g_bytes_get_data(chunk, &size);
    if (read->bytes->len + size > 1024 * 1024) {
        g_bytes_unref(chunk);
        input_finish(read, NULL, NULL);
        return;
    }
    g_byte_array_append(read->bytes, bytes, size);
    g_bytes_unref(chunk);
    if (size == 0) {
        g_byte_array_append(read->bytes, (const guint8 *)"", 1);
        input_finish(read, NULL, (const char *)read->bytes->data);
    } else {
        g_input_stream_read_bytes_async(read->stream, 65536, G_PRIORITY_DEFAULT, NULL, input_read_chunk, read);
    }
}

static void
input_value_ready(GObject *object, GAsyncResult *result, gpointer data)
{
    InputRead *read = data;
    const GValue *value = read->drop != NULL
        ? gdk_drop_read_value_finish(GDK_DROP(object), result, NULL)
        : gdk_clipboard_read_value_finish(GDK_CLIPBOARD(object), result, NULL);
    input_finish(read, value, NULL);
}

static void
input_read(GtkWidget *window, GdkDrop *drop)
{
    FileInput *input = g_object_get_data(G_OBJECT(window), "viewer-file-input");
    if (input == NULL) return;
    GdkClipboard *clipboard = gtk_widget_get_clipboard(window);
    GdkContentFormats *formats = drop != NULL ? gdk_drop_get_formats(drop) : gdk_clipboard_get_formats(clipboard);
    GdkContentFormats *types = gdk_content_formats_union_deserialize_gtypes(gdk_content_formats_ref(formats));
    InputRead *read = g_new0(InputRead, 1);
    g_weak_ref_init(&read->window, window);
    read->drop = drop != NULL ? g_object_ref(drop) : NULL;
    read->serial = ++input->serial;
    GType type = G_TYPE_INVALID;
    gboolean file_mime = gdk_content_formats_contain_mime_type(formats, input_mimes[0]) ||
                         gdk_content_formats_contain_mime_type(formats, input_mimes[1]);
    if (!file_mime) {
        if (gdk_content_formats_contain_gtype(types, GDK_TYPE_FILE_LIST)) type = GDK_TYPE_FILE_LIST;
        else if (gdk_content_formats_contain_gtype(types, G_TYPE_FILE)) type = G_TYPE_FILE;
        else if (input->texture != NULL && gdk_content_formats_contain_gtype(types, GDK_TYPE_TEXTURE)) type = GDK_TYPE_TEXTURE;
        else if (gdk_content_formats_contain_gtype(types, G_TYPE_STRING)) type = G_TYPE_STRING;
    }
    gdk_content_formats_unref(types);
    if (type != G_TYPE_INVALID) {
        if (drop != NULL) gdk_drop_read_value_async(drop, type, G_PRIORITY_DEFAULT, NULL, input_value_ready, read);
        else gdk_clipboard_read_value_async(clipboard, type, G_PRIORITY_DEFAULT, NULL, input_value_ready, read);
    } else {
        if (drop != NULL) gdk_drop_read_async(drop, input_mimes, G_PRIORITY_DEFAULT, NULL, input_stream_ready, read);
        else gdk_clipboard_read_async(clipboard, input_mimes, G_PRIORITY_DEFAULT, NULL, input_stream_ready, read);
    }
}

static gboolean
input_accept(GtkDropTargetAsync *target, GdkDrop *drop, gpointer data)
{
    (void)target; (void)drop; (void)data;
    return TRUE;
}

static GdkDragAction
input_motion(GtkDropTargetAsync *target, GdkDrop *drop, double x, double y, gpointer data)
{
    (void)target; (void)x; (void)y; (void)data;
    GdkDragAction actions = gdk_drop_get_actions(drop);
    if (actions & GDK_ACTION_COPY) return GDK_ACTION_COPY;
    if (actions & GDK_ACTION_MOVE) return GDK_ACTION_MOVE;
    return actions ? actions : GDK_ACTION_COPY;
}

static GdkDragAction
input_enter(GtkDropTargetAsync *target, GdkDrop *drop, double x, double y, gpointer data)
{
    return input_motion(target, drop, x, y, data);
}

static gboolean
input_drop(GtkDropTargetAsync *target, GdkDrop *drop, double x, double y, gpointer data)
{
    (void)target; (void)x; (void)y;
    input_read(data, drop);
    return TRUE;
}

void
viewer_ui_install_file_input(GtkWidget *window, ViewerUiOpenFilesFunc open_files,
                              ViewerUiOpenTextureFunc open_texture,
                              ViewerUiMessageFunc message, gpointer data)
{
    FileInput *input = g_new0(FileInput, 1);
    *input = (FileInput){open_files, open_texture, message, data, 0};
    g_object_set_data_full(G_OBJECT(window), "viewer-file-input", input, g_free);
    GdkContentFormatsBuilder *builder = gdk_content_formats_builder_new();
    for (guint i = 0; input_mimes[i] != NULL; i++)
        gdk_content_formats_builder_add_mime_type(builder, input_mimes[i]);
    gdk_content_formats_builder_add_gtype(builder, GDK_TYPE_FILE_LIST);
    gdk_content_formats_builder_add_gtype(builder, G_TYPE_FILE);
    gdk_content_formats_builder_add_gtype(builder, G_TYPE_STRING);
    if (open_texture != NULL) gdk_content_formats_builder_add_gtype(builder, GDK_TYPE_TEXTURE);
    GdkContentFormats *formats = gdk_content_formats_builder_free_to_formats(builder);
    formats = gdk_content_formats_union_deserialize_mime_types(formats);
    GtkDropTargetAsync *target = gtk_drop_target_async_new(formats, GDK_ACTION_COPY | GDK_ACTION_MOVE);
    gtk_event_controller_set_propagation_phase(GTK_EVENT_CONTROLLER(target), GTK_PHASE_CAPTURE);
    gtk_event_controller_set_propagation_limit(GTK_EVENT_CONTROLLER(target), GTK_LIMIT_NONE);
    g_signal_connect(target, "accept", G_CALLBACK(input_accept), window);
    g_signal_connect(target, "drag-enter", G_CALLBACK(input_enter), window);
    g_signal_connect(target, "drag-motion", G_CALLBACK(input_motion), window);
    g_signal_connect(target, "drop", G_CALLBACK(input_drop), window);
    gtk_widget_add_controller(window, GTK_EVENT_CONTROLLER(target));
}

void
viewer_ui_paste(GtkWidget *window)
{
    input_read(window, NULL);
}
