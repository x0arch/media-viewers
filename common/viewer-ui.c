#include "viewer-ui.h"

#include <string.h>

#include "viewer-input.c"

void
viewer_ui_configure_renderer(void)
{
    const char *renderer = g_getenv("GSK_RENDERER");
    if (g_strcmp0(renderer, "gl") != 0 && g_strcmp0(renderer, "opengl") != 0 &&
        g_strcmp0(renderer, "cairo") != 0)
        return;
    /* An explicitly selected GL/Cairo renderer does not use Vulkan. Avoid
     * initializing a second graphics device and its driver allocations.
     * Leave automatic selection, Vulkan and explicit GDK overrides intact. */
    if (g_getenv("GDK_DISABLE") == NULL)
        g_setenv("GDK_DISABLE", "vulkan", FALSE);
}

char *
viewer_ui_safe_path(const char *path)
{
    if (path == NULL || *path == '\0')
        return NULL;
    char *canonical = g_canonicalize_filename(path, NULL);
    if (canonical != NULL && canonical[0] != '-' && strchr(canonical, ':') == NULL)
        return canonical;
    g_free(canonical);
    /* Canonical paths starting with '-' are practically impossible on POSIX,
     * but keep a defensive './' fallback if a virtual path ever starts with '-'. */
    if (path[0] == '-')
        return g_strconcat("./", path, NULL);
    return g_strdup(path);
}

static int
fast_natural_cmp(const char *a, const char *b)
{
    while (*a && *b) {
        if (g_ascii_isdigit(*a) && g_ascii_isdigit(*b)) {
            while (*a == '0') a++;
            while (*b == '0') b++;
            const char *da = a, *db = b;
            while (g_ascii_isdigit(*a)) a++;
            while (g_ascii_isdigit(*b)) b++;
            ptrdiff_t la = a - da, lb = b - db;
            if (la != lb) return (la > lb) - (la < lb);
            int cmp = strncmp(da, db, (size_t)la);
            if (cmp != 0) return cmp;
        } else {
            unsigned char ca = (unsigned char)g_ascii_tolower(*a);
            unsigned char cb = (unsigned char)g_ascii_tolower(*b);
            if (ca != cb) return (int)ca - (int)cb;
            a++;
            b++;
        }
    }
    return (int)(unsigned char)*a - (int)(unsigned char)*b;
}

static gint
compare_sorted_paths(gconstpointer a, gconstpointer b)
{
    const char *pa = *(const char *const *)a;
    const char *pb = *(const char *const *)b;
    const char *na = strrchr(pa, '/');
    const char *nb = strrchr(pb, '/');
    na = na ? na + 1 : pa;
    nb = nb ? nb + 1 : pb;
    int res = fast_natural_cmp(na, nb);
    return res != 0 ? res : strcmp(na, nb);
}

void
viewer_ui_sort_paths(GPtrArray *paths)
{
    if (paths->len < 2) return;
    g_ptr_array_sort(paths, compare_sorted_paths);
}

typedef struct {
    ViewerUiActivateFunc activate;
    gpointer user_data;
} ActionBinding;

static void
folder_opened(GObject *object, GAsyncResult *result, gpointer data)
{
    GtkWindow *parent = data;
    GError *error = NULL;
    if (!gtk_file_launcher_open_containing_folder_finish(GTK_FILE_LAUNCHER(object), result, &error) &&
        !g_error_matches(error, GTK_DIALOG_ERROR, GTK_DIALOG_ERROR_DISMISSED) &&
        !g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED) &&
        gtk_widget_get_mapped(GTK_WIDGET(parent))) {
        GtkAlertDialog *alert = gtk_alert_dialog_new("Failed to open folder");
        gtk_alert_dialog_set_detail(alert, error != NULL ? error->message : "Please try again");
        gtk_alert_dialog_show(alert, parent);
        g_object_unref(alert);
    }
    g_clear_error(&error);
    g_object_unref(parent);
}

void
viewer_ui_info_reveal_file(ViewerUiInfoPopover *info)
{
    const char *path = g_object_get_data(G_OBJECT(info->path_label), "viewer-ui-path");
    GtkRoot *root = gtk_widget_get_root(info->popover);
    if (path == NULL || *path == '\0' || !GTK_IS_WINDOW(root)) return;
    GFile *file = g_file_new_for_path(path);
    GtkFileLauncher *launcher = gtk_file_launcher_new(file);
    gtk_popover_popdown(GTK_POPOVER(info->popover));
    gtk_file_launcher_open_containing_folder(launcher, GTK_WINDOW(root), NULL,
                                              folder_opened, g_object_ref(root));
    g_object_unref(launcher);
    g_object_unref(file);
}

static void
folder_clicked(GtkButton *button, gpointer data)
{
    (void)button;
    viewer_ui_info_reveal_file(data);
}

static void
shortcuts_close(GtkWindow *parent)
{
    GtkWidget *sheet = g_object_get_data(G_OBJECT(parent), "viewer-shortcuts-sheet");
    if (sheet) gtk_widget_set_visible(sheet, FALSE);
    GtkWidget *content = gtk_window_get_child(parent);
    if (GTK_IS_OVERLAY(content))
        gtk_widget_grab_focus(gtk_overlay_get_child(GTK_OVERLAY(content)));
}

gboolean
viewer_ui_shortcuts_visible(GtkWindow *parent)
{
    GtkWidget *sheet = g_object_get_data(G_OBJECT(parent), "viewer-shortcuts-sheet");
    return sheet != NULL && gtk_widget_get_visible(sheet);
}

gboolean
viewer_ui_shortcuts_key(GtkWindow *parent, guint keyval, GdkModifierType state)
{
    if (!viewer_ui_shortcuts_visible(parent)) return FALSE;
    if (keyval == GDK_KEY_Escape || keyval == GDK_KEY_F1)
        shortcuts_close(parent);
    else if (keyval == GDK_KEY_Tab || keyval == GDK_KEY_ISO_Left_Tab) {
        GtkWidget *sheet = g_object_get_data(G_OBJECT(parent), "viewer-shortcuts-sheet");
        GtkDirectionType direction = state & GDK_SHIFT_MASK ? GTK_DIR_TAB_BACKWARD : GTK_DIR_TAB_FORWARD;
        if (!gtk_widget_child_focus(sheet, direction)) {
            GtkWidget *card = gtk_widget_get_last_child(sheet);
            gtk_widget_grab_focus(gtk_widget_get_last_child(gtk_widget_get_first_child(card)));
        }
    }
    return TRUE;
}

static gboolean
shortcuts_key(GtkEventControllerKey *controller, guint keyval, guint keycode,
               GdkModifierType state, gpointer data)
{
    (void)controller; (void)keycode;
    if (keyval == GDK_KEY_Tab || keyval == GDK_KEY_ISO_Left_Tab ||
        keyval == GDK_KEY_Escape || keyval == GDK_KEY_F1)
        return viewer_ui_shortcuts_key(data, keyval, state);
    return FALSE;
}

static gboolean
shortcuts_position(GtkOverlay *overlay, GtkWidget *child, GdkRectangle *rect, gpointer card)
{
    if (child != card) return FALSE;
    int w = gtk_widget_get_width(GTK_WIDGET(overlay));
    int h = gtk_widget_get_height(GTK_WIDGET(overlay));
    rect->width = MIN(520, MAX(1, w - 24));
    rect->height = MIN(510, MAX(1, h - 24));
    rect->x = (w - rect->width) / 2;
    rect->y = (h - rect->height) / 2;
    return TRUE;
}

void
viewer_ui_show_shortcuts(GtkWindow *parent, const char *application,
                         const ViewerUiShortcut *shortcuts, gsize count)
{
    (void)application;
    GtkWidget *existing = g_object_get_data(G_OBJECT(parent), "viewer-shortcuts-sheet");
    if (existing != NULL) {
        gtk_widget_set_visible(existing, TRUE);
        gtk_widget_child_focus(existing, GTK_DIR_TAB_FORWARD);
        return;
    }
    GtkWidget *overlay = gtk_window_get_child(parent);
    g_return_if_fail(GTK_IS_OVERLAY(overlay));
    /* A child sheet follows the viewing area even on Wayland compositors that
     * center transient top-level windows on the monitor instead of the parent. */
    GtkWidget *sheet = gtk_overlay_new();
    gtk_widget_set_hexpand(sheet, TRUE);
    gtk_widget_set_vexpand(sheet, TRUE);
    GtkWidget *shade = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(shade, "viewer-modal-shade");
    gtk_overlay_set_child(GTK_OVERLAY(sheet), shade);
    gtk_overlay_add_overlay(GTK_OVERLAY(overlay), sheet);
    g_object_set_data(G_OBJECT(parent), "viewer-shortcuts-sheet", sheet);
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 14);
    GtkWidget *header = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    GtkWidget *label = gtk_label_new("Keyboard Shortcuts");
    gtk_label_set_xalign(GTK_LABEL(label), 0);
    gtk_widget_set_hexpand(label, TRUE);
    gtk_widget_add_css_class(label, "viewer-settings-heading");
    GtkWidget *close = viewer_ui_icon_button("window-close-symbolic", "Close (Esc)");
    g_signal_connect_swapped(close, "clicked", G_CALLBACK(shortcuts_close), parent);
    gtk_box_append(GTK_BOX(header), label);
    gtk_box_append(GTK_BOX(header), close);
    gtk_box_append(GTK_BOX(box), header);
    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_widget_set_vexpand(scroll, TRUE);
    GtkWidget *grid = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(grid), 10);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 18);
    for (gsize i = 0; i < count; i++) {
        GtkWidget *keys = gtk_label_new(shortcuts[i].keys);
        gtk_label_set_xalign(GTK_LABEL(keys), 0);
        gtk_widget_set_halign(keys, GTK_ALIGN_START);
        gtk_widget_set_valign(keys, GTK_ALIGN_CENTER);
        gtk_widget_add_css_class(keys, "viewer-shortcut-key");
        GtkWidget *description = gtk_label_new(shortcuts[i].description);
        gtk_label_set_xalign(GTK_LABEL(description), 0);
        gtk_label_set_wrap(GTK_LABEL(description), TRUE);
        gtk_label_set_max_width_chars(GTK_LABEL(description), 32);
        gtk_widget_set_hexpand(description, TRUE);
        gtk_grid_attach(GTK_GRID(grid), keys, 0, (int)i, 1, 1);
        gtk_grid_attach(GTK_GRID(grid), description, 1, (int)i, 1, 1);
    }
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), grid);
    gtk_box_append(GTK_BOX(box), scroll);
    gtk_overlay_add_overlay(GTK_OVERLAY(sheet), box);
    gtk_widget_add_css_class(box, "viewer-shortcuts");
    g_signal_connect(sheet, "get-child-position", G_CALLBACK(shortcuts_position), box);
    GtkEventController *keys = gtk_event_controller_key_new();
    gtk_event_controller_set_propagation_phase(keys, GTK_PHASE_CAPTURE);
    g_signal_connect(keys, "key-pressed", G_CALLBACK(shortcuts_key), parent);
    gtk_widget_add_controller(sheet, keys);
    gtk_widget_grab_focus(close);
}

static gboolean
focus_loss_idle(gpointer data)
{
    GtkEventControllerFocus *focus = data;
    GtkWidget *window =
        gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(focus));
    ActionBinding *binding =
        g_object_get_data(G_OBJECT(focus), "viewer-ui-focus-binding");
    if (window != NULL && gtk_widget_get_mapped(window) &&
        !gtk_event_controller_focus_contains_focus(focus) &&
        binding->activate != NULL)
        binding->activate(binding->user_data);
    return G_SOURCE_REMOVE;
}

static void
focus_leave(GtkEventControllerFocus *focus, gpointer data)
{
    (void)data;
    /* A popover is a descendant even when it has a separate native surface.
     * Check after GTK finishes transferring focus inside the same window. */
    g_idle_add_full(G_PRIORITY_DEFAULT_IDLE,
                   focus_loss_idle,
                   g_object_ref(focus),
                   g_object_unref);
}

void
viewer_ui_watch_focus_loss(GtkWidget *window,
                          ViewerUiActivateFunc callback,
                          gpointer user_data)
{
    GtkEventController *focus = gtk_event_controller_focus_new();
    ActionBinding *binding = g_new0(ActionBinding, 1);
    binding->activate = callback;
    binding->user_data = user_data;
    g_object_set_data_full(G_OBJECT(focus), "viewer-ui-focus-binding", binding, g_free);
    g_signal_connect(focus, "leave", G_CALLBACK(focus_leave), NULL);
    gtk_widget_add_controller(window, focus);
}

static void
popover_anchor_unrealized(GtkWidget *anchor, gpointer data)
{
    GtkWidget *popover = data;
    if (gtk_widget_get_parent(popover) == anchor)
        gtk_widget_unparent(popover);
}

static gboolean
popover_focus_loss_idle(gpointer data)
{
    GtkEventController *controller = data;
    GtkWidget *popover = gtk_event_controller_get_widget(controller);
    if (popover != NULL && gtk_widget_get_mapped(popover) &&
        g_object_get_data(G_OBJECT(controller), "viewer-ui-native-focus") == NULL)
        gtk_popover_popdown(GTK_POPOVER(popover));
    return G_SOURCE_REMOVE;
}

static gboolean
popover_focus_event(GtkEventControllerLegacy *controller,
                    GdkEvent *event,
                    gpointer data)
{
    (void)data;
    GtkWidget *popover =
        gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(controller));
    if (gdk_event_get_event_type(event) == GDK_FOCUS_CHANGE &&
        gtk_native_get_surface(GTK_NATIVE(popover)) == gdk_event_get_surface(event)) {
        gboolean focused = gdk_focus_event_get_in(event);
        g_object_set_data(G_OBJECT(controller),
                          "viewer-ui-native-focus",
                          GINT_TO_POINTER(focused));
        if (!focused)
            g_idle_add_full(G_PRIORITY_DEFAULT_IDLE,
                           popover_focus_loss_idle,
                           g_object_ref(controller),
                           g_object_unref);
    }
    return GDK_EVENT_PROPAGATE;
}

void
viewer_ui_watch_popover_focus(GtkWidget *popover)
{
    if (g_object_get_data(G_OBJECT(popover), "viewer-ui-focus-watched") != NULL)
        return;
    GtkEventController *events = gtk_event_controller_legacy_new();
    gtk_event_controller_set_propagation_phase(events, GTK_PHASE_CAPTURE);
    g_signal_connect(events, "event", G_CALLBACK(popover_focus_event), NULL);
    gtk_widget_add_controller(popover, events);
    g_object_set_data(G_OBJECT(popover), "viewer-ui-focus-watched", GINT_TO_POINTER(1));
}

void
viewer_ui_popover_attach(GtkWidget *popover, GtkWidget *anchor)
{
    viewer_ui_watch_popover_focus(popover);
    gtk_widget_set_parent(popover, anchor);
    if (g_object_get_data(G_OBJECT(popover), "viewer-ui-popover-anchor") != anchor) {
        g_signal_connect_object(anchor,
                                "unrealize",
                                G_CALLBACK(popover_anchor_unrealized),
                                popover,
                                0);
        g_object_set_data(G_OBJECT(popover), "viewer-ui-popover-anchor", anchor);
    }
}

static void
path_label_released(GtkGestureClick *gesture,
                    int n_press,
                    double x,
                    double y,
                    gpointer user_data)
{
    (void)n_press;
    (void)x;
    (void)y;
    (void)user_data;
    GtkWidget *label =
        gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(gesture));
    const char *path = g_object_get_data(G_OBJECT(label), "viewer-ui-path");
    if (path == NULL || *path == '\0')
        return;

    gdk_clipboard_set_text(gtk_widget_get_clipboard(label), path);
    ActionBinding *binding = g_object_get_data(G_OBJECT(label), "viewer-ui-path-copied");
    if (binding != NULL && binding->activate != NULL)
        binding->activate(binding->user_data);
}

void
viewer_ui_info_on_path_copied(ViewerUiInfoPopover *info,
                              ViewerUiActivateFunc callback,
                              gpointer user_data)
{
    ActionBinding *binding = g_new0(ActionBinding, 1);
    binding->activate = callback;
    binding->user_data = user_data;
    g_object_set_data_full(G_OBJECT(info->path_label), "viewer-ui-path-copied", binding, g_free);
}

static void
action_binding_free(gpointer data)
{
    g_free(data);
}

static void
action_label_pressed(GtkGestureClick *gesture,
                     int n_press,
                     double x,
                     double y,
                     gpointer user_data)
{
    (void)n_press;
    (void)x;
    (void)y;
    (void)user_data;
    GtkWidget *widget = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(gesture));
    gtk_widget_add_css_class(widget, "active");
}

static void
action_label_released(GtkGestureClick *gesture,
                      int n_press,
                      double x,
                      double y,
                      gpointer user_data)
{
    (void)n_press;
    (void)x;
    (void)y;
    ActionBinding *binding = user_data;
    GtkWidget *widget = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(gesture));
    gtk_widget_remove_css_class(widget, "active");
    if (binding->activate != NULL)
        binding->activate(binding->user_data);
}

static void
action_label_enter(GtkEventControllerMotion *motion,
                   double x,
                   double y,
                   gpointer user_data)
{
    (void)x;
    (void)y;
    (void)user_data;
    GtkWidget *widget = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(motion));
    gtk_widget_add_css_class(widget, "hover");
}

static void
action_label_leave(GtkEventControllerMotion *motion, gpointer user_data)
{
    (void)user_data;
    GtkWidget *widget = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(motion));
    gtk_widget_remove_css_class(widget, "hover");
    gtk_widget_remove_css_class(widget, "active");
}

static gboolean
action_label_key_pressed(GtkEventControllerKey *controller,
                         guint keyval,
                         guint keycode,
                         GdkModifierType state,
                         gpointer user_data)
{
    (void)controller;
    (void)keycode;
    (void)state;
    ActionBinding *binding = user_data;
    if (keyval != GDK_KEY_Return && keyval != GDK_KEY_KP_Enter &&
        keyval != GDK_KEY_space)
        return GDK_EVENT_PROPAGATE;

    if (binding->activate != NULL)
        binding->activate(binding->user_data);
    return GDK_EVENT_STOP;
}

void
viewer_ui_install_css(void)
{
    static gboolean installed = FALSE;
    if (installed)
        return;
    installed = TRUE;

    static const char css_base[] =
        "@define-color viewer_control_bg #2d2d2d;"
        "@define-color viewer_text #dedede;"
        "@define-color viewer_muted #a4a4a4;"
        "@define-color viewer_bright #f2f2f2;"
        "@define-color viewer_window_bg #181818;"
        "@define-color viewer_window_inactive_bg #141414;"
        "window {"
        "  background-color: @viewer_window_bg;"
        "  background-image: none;"
        "}"
        "window:backdrop { background-color: @viewer_window_inactive_bg; }"
        "window.transparent-bg, window.transparent-bg:backdrop { background-color: transparent; }"
        ".viewer-root, .viewer-surface { background: transparent; }"
        "window { font: 12px 'Inter', system-ui, 'Cantarell', 'Noto Sans', sans-serif; }"
        ".viewer-header-wrap, .viewer-controls-wrap {"
        "  transition: opacity 180ms ease-out;"
        "}"
        ".viewer-header-wrap.hidden, .viewer-controls-wrap.hidden { opacity: 0; }"
        ".viewer-header, .viewer-controls {"
        "  background-color: @viewer_control_bg;"
        "  background-image: none;"
        "  border: 1px solid rgba(255,255,255,.16);"
        "  box-shadow: none;"
        "}"
        ".viewer-header {"
        "  border-radius: 18px;"
        "  padding: 2px 7px;"
        "  min-height: 34px;"
        "}"
        ".viewer-controls {"
        "  border-radius: 18px;"
        "  padding: 5px 12px;"
        "  min-height: 36px;"
        "}"
        ".viewer-title {"
        "  color: @viewer_text;"
        "  font: 600 12px 'Inter', system-ui, 'Cantarell', 'Noto Sans', sans-serif;"
        "  padding: 0 8px;"
        "}"
        "button.viewer-button, menubutton.viewer-button > button {"
        "  min-width: 32px;"
        "  min-height: 32px;"
        "  padding: 0;"
        "  border: 0;"
        "  border-radius: 999px;"
        "  color: @viewer_text;"
        "  background: transparent;"
        "  box-shadow: none;"
        "}"
        "button.viewer-button:hover, menubutton.viewer-button > button:hover {"
        "  background: rgba(255,255,255,.12);"
        "}"
        "button.viewer-button:active, menubutton.viewer-button > button:active {"
        "  background: rgba(255,255,255,.17);"
        "}"
        "button.viewer-button:disabled, menubutton.viewer-button:disabled, button.viewer-action:disabled { opacity: .28; }"
        ".viewer-time {"
        "  color: #c8c8c8;"
        "  font: 600 11px 'Inter', system-ui, 'Cantarell', 'Noto Sans', sans-serif;"
        "  font-feature-settings: 'tnum';"
        "}"
        ".viewer-scale trough {"
        "  min-height: 4px;"
        "  border: 0;"
        "  border-radius: 999px;"
        "  background: rgba(255,255,255,.20);"
        "}"
        ".viewer-scale highlight {"
        "  min-height: 4px;"
        "  border: 0;"
        "  border-radius: 999px;"
        "  background: @viewer_text;"
        "}"
        ".viewer-scale slider {"
        "  min-width: 12px;"
        "  min-height: 12px;"
        "  margin: -5px;"
        "  border: 0;"
        "  border-radius: 999px;"
        "  background: @viewer_text;"
        "  box-shadow: none;"
        "}"
        "popover.viewer-popover > contents {"
        "  color: @viewer_text;"
        "  background-color: @viewer_control_bg;"
        "  background-image: none;"
        "  border: 1px solid rgba(255,255,255,.16);"
        "  border-radius: 18px;"
        "  box-shadow: none;"
        "}"
        "popover.viewer-popover > arrow {"
        "  background: @viewer_control_bg;"
        "  border-color: rgba(255,255,255,.10);"
        "  box-shadow: none;"
        "}";
    static const char css_components_a[] =
        ".viewer-shortcuts { background: @viewer_control_bg; color: @viewer_text; border-radius: 18px; padding: 18px 20px; }"
        ".viewer-modal-shade { background: rgba(0,0,0,.28); }"
        ".viewer-shortcut-key { background: rgba(255,255,255,.07); color: @viewer_bright;"
        "  border-radius: 6px; padding: 4px 8px; font: 11px monospace; }"
        ".viewer-boost { color: @viewer_bright; background: @viewer_control_bg;"
        "  border-radius: 999px; padding: 5px 10px;"
        "  font: 600 11px 'Inter', system-ui, 'Cantarell', 'Noto Sans', sans-serif;"
        "  box-shadow: none; }"
        ".viewer-info-title { color: @viewer_bright; font: 600 13px 'Inter', system-ui, 'Cantarell', 'Noto Sans', sans-serif; }"
        ".viewer-info-summary { color: @viewer_muted; font: 500 11px 'Inter', system-ui, 'Cantarell', 'Noto Sans', sans-serif; }"
        ".viewer-info-path {"
        "  color: @viewer_muted;"
        "  font: 500 11px 'Inter', system-ui, 'Cantarell', 'Noto Sans', sans-serif;"
        "  padding: 5px 7px;"
        "  margin: -5px -7px;"
        "  border-radius: 8px;"
        "}"
        ".viewer-section-title { color: @viewer_muted; font: 600 10px 'Inter', system-ui, 'Cantarell', 'Noto Sans', sans-serif; }"
        ".viewer-settings-heading { color: @viewer_bright; font: 600 14px 'Inter', system-ui, 'Cantarell', 'Noto Sans', sans-serif; }"
        ".viewer-settings-group {"
        "  padding: 8px 9px;"
        "  border-radius: 10px;"
        "  background: rgba(255,255,255,.06);"
        "}"
        ".viewer-settings-label { color: @viewer_text; font: 600 12px 'Inter', system-ui, 'Cantarell', 'Noto Sans', sans-serif; }"
        ".viewer-settings-detail { color: @viewer_muted; font: 500 11px 'Inter', system-ui, 'Cantarell', 'Noto Sans', sans-serif; }"
        ".viewer-volume-value { color: #bdbdbd; font: 600 11px 'Inter', system-ui, 'Cantarell', 'Noto Sans', sans-serif; }"
        "button.viewer-action {"
        "  padding: 9px 10px;"
        "  border: 0;"
        "  border-radius: 10px;"
        "  color: @viewer_text;"
        "  background: rgba(255,255,255,.06);"
        "  box-shadow: none;"
        "  font: 600 12px 'Inter', system-ui, 'Cantarell', 'Noto Sans', sans-serif;"
        "}"
        "button.viewer-action:hover { background: rgba(255,255,255,.12); }"
        "button.viewer-action:active { background: rgba(255,255,255,.16); }"
        "button.viewer-action.selected { background: rgba(255,255,255,.16); }"
        ".viewer-crop-toolbar {"
        "  background: @viewer_control_bg; border: 1px solid rgba(255,255,255,.16);"
        "  border-radius: 18px; padding: 6px 8px;"
        "  box-shadow: none; }"
        ".viewer-crop-toolbar separator {"
        "  background: rgba(255,255,255,.12); min-width: 1px;"
        "  margin: 7px 3px; }"
        "button.viewer-crop-preset {"
        "  color: @viewer_text; background: transparent; border: 0; box-shadow: none;"
        "  border-radius: 10px; min-height: 32px; padding: 2px 10px;"
        "  font: 600 12px 'Inter', system-ui, 'Cantarell', 'Noto Sans', sans-serif; }"
        "button.viewer-crop-preset:hover { background: rgba(255,255,255,.08); }"
        "button.viewer-crop-preset.selected { color: #fff; background: rgba(255,255,255,.16); }"
        "button.viewer-crop-apply { color: @viewer_bright; background: rgba(255,255,255,.16); }"
        "button.viewer-crop-apply:hover { background: rgba(255,255,255,.20); }";
    static const char css_components_b[] =
        ".viewer-crop-size { color: #c8c8c8; font: 600 12px 'Inter', system-ui, 'Cantarell', 'Noto Sans', sans-serif;"
        "  font-feature-settings: 'tnum'; background: @viewer_control_bg; border-radius: 999px;"
        "  padding: 6px 12px; }"
        "button.viewer-action.danger { color: #eeeeee; }"
        ".viewer-toast {"
        "  padding: 9px 15px;"
        "  border-radius: 999px;"
        "  color: white;"
        "  background: @viewer_control_bg;"
        "  box-shadow: none;"
        "}"
        ".viewer-status { padding: 24px; background: transparent; }"
        ".viewer-status-icon {"
        "  min-width: 82px;"
        "  min-height: 82px;"
        "  border-radius: 999px;"
        "  color: #eeeeee;"
        "  background: #444444;"
        "}"
        ".viewer-status-title { color: @viewer_text; font: 600 16px 'Inter', system-ui, 'Cantarell', 'Noto Sans', sans-serif; }"
        ".viewer-status-label { color: @viewer_muted; font: 500 13px 'Inter', system-ui, 'Cantarell', 'Noto Sans', sans-serif; }"
        "label.viewer-open-action {"
        "  min-width: 276px;"
        "  min-height: 44px;"
        "  padding: 0;"
        "  border: 0;"
        "  border-radius: 999px;"
        "  color: @viewer_bright;"
        "  background-color: rgba(255,255,255,.16);"
        "  background-image: none;"
        "  box-shadow: none;"
        "  font: 700 13px 'Inter', system-ui, 'Cantarell', 'Noto Sans', sans-serif;"
        "}"
        "label.viewer-open-action.hover { background-color: rgba(255,255,255,.20); }"
        "label.viewer-open-action.active { background-color: rgba(255,255,255,.24); }";

    GtkCssProvider *provider = gtk_css_provider_new();
    char *css = g_strconcat(css_base, css_components_a, css_components_b, NULL);
    gtk_css_provider_load_from_string(provider, css);
    g_free(css);
    gtk_style_context_add_provider_for_display(
        gdk_display_get_default(),
        GTK_STYLE_PROVIDER(provider),
        GTK_STYLE_PROVIDER_PRIORITY_USER + 1);
    g_object_unref(provider);
}

GtkWidget *
viewer_ui_icon_button(const char *icon_name, const char *tooltip)
{
    GtkWidget *button = gtk_button_new_from_icon_name(icon_name);
    gtk_button_set_has_frame(GTK_BUTTON(button), FALSE);
    gtk_widget_add_css_class(button, "viewer-button");
    gtk_widget_set_size_request(button, 32, 32);
    gtk_widget_set_halign(button, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(button, GTK_ALIGN_CENTER);
    gtk_widget_set_tooltip_text(button, tooltip);
    return button;
}

GtkWidget *
viewer_ui_icon_menu_button(const char *icon_name, const char *tooltip)
{
    GtkWidget *button = gtk_menu_button_new();
    gtk_menu_button_set_icon_name(GTK_MENU_BUTTON(button), icon_name);
    gtk_widget_add_css_class(button, "viewer-button");
    gtk_widget_set_size_request(button, 32, 32);
    gtk_widget_set_halign(button, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(button, GTK_ALIGN_CENTER);
    gtk_widget_set_tooltip_text(button, tooltip);
    return button;
}

GtkWidget *
viewer_ui_action_button(const char *icon_name,
                        const char *text,
                        gboolean danger)
{
    GtkWidget *button = gtk_button_new();
    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    GtkWidget *icon = gtk_image_new_from_icon_name(icon_name);
    GtkWidget *label = gtk_label_new(text);
    gtk_image_set_pixel_size(GTK_IMAGE(icon), 17);
    gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
    gtk_widget_set_hexpand(label, TRUE);
    gtk_box_append(GTK_BOX(row), icon);
    gtk_box_append(GTK_BOX(row), label);
    gtk_button_set_child(GTK_BUTTON(button), row);
    gtk_widget_add_css_class(button, "viewer-action");
    if (danger)
        gtk_widget_add_css_class(button, "danger");
    return button;
}

GtkWidget *
viewer_ui_action_label_new(const char *text,
                           ViewerUiActivateFunc activate,
                           gpointer user_data)
{
    GtkWidget *label = gtk_label_new(text);
    gtk_widget_add_css_class(label, "viewer-open-action");
    gtk_widget_set_halign(label, GTK_ALIGN_CENTER);
    gtk_widget_set_focusable(label, TRUE);
    gtk_widget_set_cursor_from_name(label, "pointer");

    ActionBinding *binding = g_new0(ActionBinding, 1);
    binding->activate = activate;
    binding->user_data = user_data;
    g_object_set_data_full(G_OBJECT(label),
                           "viewer-ui-action-binding",
                           binding,
                           action_binding_free);

    GtkGesture *click = gtk_gesture_click_new();
    g_signal_connect(click, "pressed", G_CALLBACK(action_label_pressed), binding);
    g_signal_connect(click, "released", G_CALLBACK(action_label_released), binding);
    gtk_widget_add_controller(label, GTK_EVENT_CONTROLLER(click));

    GtkEventController *motion = gtk_event_controller_motion_new();
    g_signal_connect(motion, "enter", G_CALLBACK(action_label_enter), binding);
    g_signal_connect(motion, "leave", G_CALLBACK(action_label_leave), binding);
    gtk_widget_add_controller(label, motion);

    GtkEventController *keys = gtk_event_controller_key_new();
    g_signal_connect(keys, "key-pressed", G_CALLBACK(action_label_key_pressed), binding);
    gtk_widget_add_controller(label, keys);
    return label;
}

void
viewer_ui_header_init(ViewerUiHeader *header, const char *title)
{
    memset(header, 0, sizeof(*header));

    header->root = gtk_revealer_new();
    gtk_revealer_set_transition_type(GTK_REVEALER(header->root),
                                     GTK_REVEALER_TRANSITION_TYPE_CROSSFADE);
    gtk_revealer_set_transition_duration(GTK_REVEALER(header->root), 160);
    gtk_widget_add_css_class(header->root, "viewer-header-wrap");
    gtk_widget_set_halign(header->root, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(header->root, GTK_ALIGN_START);
    gtk_widget_set_overflow(header->root, GTK_OVERFLOW_VISIBLE);

    header->bar = gtk_center_box_new();
    gtk_widget_add_css_class(header->bar, "viewer-header");
    gtk_widget_set_overflow(header->bar, GTK_OVERFLOW_VISIBLE);
    gtk_widget_set_margin_top(header->bar, 14);
    gtk_widget_set_margin_bottom(header->bar, 22);
    gtk_widget_set_margin_start(header->bar, 22);
    gtk_widget_set_margin_end(header->bar, 22);
    gtk_widget_set_size_request(header->bar, 500, -1);

    GtkWidget *start = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 3);
    GtkWidget *end = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 3);
    header->fullscreen_button =
        viewer_ui_icon_button("view-fullscreen-symbolic", "Fullscreen (F)");
    header->fullscreen_image = gtk_button_get_child(GTK_BUTTON(header->fullscreen_button));
    header->previous_button =
        viewer_ui_icon_button("media-skip-backward-symbolic", "Previous (Ctrl+←)");
    header->next_button =
        viewer_ui_icon_button("media-skip-forward-symbolic", "Next (Ctrl+→)");
    header->info_button =
        viewer_ui_icon_button("dialog-information-symbolic", "File Info");
    gtk_accessible_update_property(GTK_ACCESSIBLE(header->info_button),
                                    GTK_ACCESSIBLE_PROPERTY_LABEL,
                                    "File Info",
                                    -1);

    header->title_label = gtk_label_new(title);
    gtk_label_set_ellipsize(GTK_LABEL(header->title_label), PANGO_ELLIPSIZE_MIDDLE);
    gtk_label_set_max_width_chars(GTK_LABEL(header->title_label), 52);
    gtk_widget_add_css_class(header->title_label, "viewer-title");

    gtk_box_append(GTK_BOX(start), header->fullscreen_button);
    gtk_box_append(GTK_BOX(start), header->previous_button);
    gtk_box_append(GTK_BOX(end), header->next_button);
    gtk_box_append(GTK_BOX(end), header->info_button);
    gtk_center_box_set_start_widget(GTK_CENTER_BOX(header->bar), start);
    gtk_center_box_set_center_widget(GTK_CENTER_BOX(header->bar), header->title_label);
    gtk_center_box_set_end_widget(GTK_CENTER_BOX(header->bar), end);
    gtk_revealer_set_child(GTK_REVEALER(header->root), header->bar);
    gtk_revealer_set_reveal_child(GTK_REVEALER(header->root), TRUE);
}

void
viewer_ui_header_set_revealed(ViewerUiHeader *header, gboolean revealed)
{
    gtk_revealer_set_reveal_child(GTK_REVEALER(header->root), revealed);
}

void
viewer_ui_header_fit_width(ViewerUiHeader *header, int window_width)
{
    int margin = window_width < 500 ? 8 : 14;
    int shadow_margin = window_width < 500 ? 12 : 22;
    int available = MAX(160, window_width - shadow_margin * 2);
    gtk_widget_set_margin_top(header->bar, margin);
    gtk_widget_set_margin_start(header->bar, shadow_margin);
    gtk_widget_set_margin_end(header->bar, shadow_margin);
    gtk_widget_set_size_request(header->bar, MIN(500, available), -1);
}

void
viewer_ui_info_popover_init(ViewerUiInfoPopover *info, GtkWidget *menu_button)
{
    memset(info, 0, sizeof(*info));
    info->popover = gtk_popover_new();
    gtk_widget_add_css_class(info->popover, "viewer-popover");
    gtk_popover_set_position(GTK_POPOVER(info->popover), GTK_POS_BOTTOM);
    gtk_popover_set_autohide(GTK_POPOVER(info->popover), TRUE);
    gtk_popover_set_has_arrow(GTK_POPOVER(info->popover), TRUE);

    info->box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_size_request(info->box, 286, -1);
    gtk_widget_set_margin_top(info->box, 14);
    gtk_widget_set_margin_bottom(info->box, 14);
    gtk_widget_set_margin_start(info->box, 14);
    gtk_widget_set_margin_end(info->box, 14);

    info->title_label = gtk_label_new("No file opened");
    gtk_label_set_xalign(GTK_LABEL(info->title_label), 0.0f);
    gtk_label_set_wrap(GTK_LABEL(info->title_label), FALSE);
    gtk_label_set_ellipsize(GTK_LABEL(info->title_label), PANGO_ELLIPSIZE_MIDDLE);
    gtk_label_set_width_chars(GTK_LABEL(info->title_label), 36);
    gtk_label_set_max_width_chars(GTK_LABEL(info->title_label), 36);
    gtk_widget_add_css_class(info->title_label, "viewer-info-title");

    GtkWidget *details_title = gtk_label_new("FILE DETAILS");
    gtk_label_set_xalign(GTK_LABEL(details_title), 0.0f);
    gtk_widget_set_margin_top(details_title, 3);
    gtk_widget_add_css_class(details_title, "viewer-section-title");

    info->summary_label = gtk_label_new("Open a file to inspect its details");
    gtk_label_set_xalign(GTK_LABEL(info->summary_label), 0.0f);
    gtk_label_set_wrap(GTK_LABEL(info->summary_label), TRUE);
    gtk_label_set_wrap_mode(GTK_LABEL(info->summary_label), PANGO_WRAP_WORD_CHAR);
    gtk_label_set_max_width_chars(GTK_LABEL(info->summary_label), 36);
    gtk_widget_add_css_class(info->summary_label, "viewer-info-summary");

    GtkWidget *location_title = gtk_label_new("LOCATION");
    gtk_label_set_xalign(GTK_LABEL(location_title), 0.0f);
    gtk_widget_set_margin_top(location_title, 3);
    gtk_widget_add_css_class(location_title, "viewer-section-title");

    info->path_label = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(info->path_label), 0.0f);
    gtk_label_set_ellipsize(GTK_LABEL(info->path_label), PANGO_ELLIPSIZE_MIDDLE);
    gtk_label_set_max_width_chars(GTK_LABEL(info->path_label), 36);
    gtk_label_set_selectable(GTK_LABEL(info->path_label), FALSE);
    gtk_widget_add_css_class(info->path_label, "viewer-info-path");

    GtkGesture *path_click = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(path_click), GDK_BUTTON_PRIMARY);
    g_signal_connect(path_click, "released", G_CALLBACK(path_label_released), NULL);
    gtk_widget_add_controller(info->path_label, GTK_EVENT_CONTROLLER(path_click));

    gtk_box_append(GTK_BOX(info->box), info->title_label);
    gtk_box_append(GTK_BOX(info->box), details_title);
    gtk_box_append(GTK_BOX(info->box), info->summary_label);
    gtk_box_append(GTK_BOX(info->box), location_title);
    gtk_box_append(GTK_BOX(info->box), info->path_label);
    info->folder_button = viewer_ui_action_button("folder-open-symbolic", "Show in Folder", FALSE);
    gtk_widget_set_tooltip_text(info->folder_button, "Show file in folder (Ctrl+L)");
    gtk_widget_set_sensitive(info->folder_button, FALSE);
    g_signal_connect(info->folder_button, "clicked", G_CALLBACK(folder_clicked), info);
    gtk_box_append(GTK_BOX(info->box), info->folder_button);
    gtk_popover_set_child(GTK_POPOVER(info->popover), info->box);
    viewer_ui_popover_attach(info->popover, menu_button);
}

void
viewer_ui_info_set(ViewerUiInfoPopover *info,
                   const char *title,
                   const char *summary,
                   const char *path)
{
    gtk_label_set_text(GTK_LABEL(info->title_label), title != NULL ? title : "No file opened");
    gtk_label_set_text(GTK_LABEL(info->summary_label),
                       summary != NULL ? summary : "Open a file to inspect its details");
    gtk_label_set_text(GTK_LABEL(info->path_label), path != NULL ? path : "");
    gtk_widget_set_sensitive(info->folder_button, path != NULL && *path != '\0');
    g_object_set_data_full(G_OBJECT(info->path_label),
                           "viewer-ui-path",
                           path != NULL ? g_strdup(path) : NULL,
                           g_free);
}
guint
viewer_ui_shortcut_keyval(guint keyval)
{
    gunichar character = gdk_keyval_to_unicode(gdk_keyval_to_lower(keyval));
    if (character < 0x0430 || character > 0x044f)
        return keyval;

    /* Direct O(1) lookup for Cyrillic layout letters U+0430..U+044F */
    static const guint8 latin_for_cyrillic[32] = {
        GDK_KEY_f, GDK_KEY_comma, GDK_KEY_d, GDK_KEY_u, GDK_KEY_l, GDK_KEY_t,
        0,         GDK_KEY_p,     GDK_KEY_b, GDK_KEY_q, GDK_KEY_r, GDK_KEY_k,
        GDK_KEY_v, GDK_KEY_y,     GDK_KEY_j, GDK_KEY_g, GDK_KEY_h, GDK_KEY_c,
        GDK_KEY_n, GDK_KEY_e,     GDK_KEY_a, 0,         GDK_KEY_w, GDK_KEY_x,
        GDK_KEY_i, GDK_KEY_o,     0,         GDK_KEY_s, GDK_KEY_m, 0,
        GDK_KEY_period, GDK_KEY_z
    };
    guint mapped = latin_for_cyrillic[character - 0x0430];
    return (mapped != 0 && mapped >= GDK_KEY_a && mapped <= GDK_KEY_z) ? mapped : keyval;
}

