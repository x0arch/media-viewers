#pragma once

#include <gtk/gtk.h>

#define VIEWER_UI_BACKGROUND "#454545"

/* Call before GTK initializes its display. */
void viewer_ui_configure_renderer(void);
char *viewer_ui_safe_path(const char *path);

typedef struct {
    GtkWidget *root;
    GtkWidget *bar;
    GtkWidget *fullscreen_button;
    GtkWidget *fullscreen_image;
    GtkWidget *previous_button;
    GtkWidget *title_label;
    GtkWidget *next_button;
    GtkWidget *info_button;
} ViewerUiHeader;

typedef struct {
    GtkWidget *popover;
    GtkWidget *box;
    GtkWidget *title_label;
    GtkWidget *summary_label;
    GtkWidget *path_label;
    GtkWidget *folder_button;
} ViewerUiInfoPopover;

typedef struct {
    const char *keys;
    const char *description;
} ViewerUiShortcut;

typedef void (*ViewerUiActivateFunc)(gpointer user_data);
typedef gboolean (*ViewerUiOpenFilesFunc)(GFile **files, guint count, gpointer data);
typedef gboolean (*ViewerUiOpenTextureFunc)(GdkTexture *texture, gpointer data);
typedef void (*ViewerUiMessageFunc)(const char *message, gpointer data);

void viewer_ui_install_file_input(GtkWidget *window, ViewerUiOpenFilesFunc open_files,
                                  ViewerUiOpenTextureFunc open_texture,
                                  ViewerUiMessageFunc message, gpointer data);
void viewer_ui_paste(GtkWidget *window);

void viewer_ui_watch_focus_loss(GtkWidget *window,
                                ViewerUiActivateFunc callback,
                                gpointer user_data);

void viewer_ui_install_css(void);
guint viewer_ui_shortcut_keyval(guint keyval);
void viewer_ui_sort_paths(GPtrArray *paths);
void viewer_ui_info_reveal_file(ViewerUiInfoPopover *info);
void viewer_ui_show_shortcuts(GtkWindow *parent, const char *application,
                              const ViewerUiShortcut *shortcuts, gsize count);
gboolean viewer_ui_shortcuts_visible(GtkWindow *parent);
gboolean viewer_ui_shortcuts_key(GtkWindow *parent, guint keyval, GdkModifierType state);
GtkWidget *viewer_ui_icon_button(const char *icon_name, const char *tooltip);
GtkWidget *viewer_ui_icon_menu_button(const char *icon_name, const char *tooltip);
void viewer_ui_popover_attach(GtkWidget *popover, GtkWidget *anchor);
void viewer_ui_watch_popover_focus(GtkWidget *popover);
GtkWidget *viewer_ui_action_button(const char *icon_name,
                                   const char *text,
                                   gboolean danger);
GtkWidget *viewer_ui_action_label_new(const char *text,
                                      ViewerUiActivateFunc activate,
                                      gpointer user_data);

void viewer_ui_header_init(ViewerUiHeader *header, const char *title);
void viewer_ui_header_set_revealed(ViewerUiHeader *header, gboolean revealed);
void viewer_ui_header_fit_width(ViewerUiHeader *header, int window_width);

void viewer_ui_info_popover_init(ViewerUiInfoPopover *info,
                                 GtkWidget *menu_button);
void viewer_ui_info_set(ViewerUiInfoPopover *info,
                        const char *title,
                        const char *summary,
                        const char *path);
void viewer_ui_info_on_path_copied(ViewerUiInfoPopover *info,
                                  ViewerUiActivateFunc callback,
                                  gpointer user_data);

