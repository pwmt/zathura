/* SPDX-License-Identifier: Zlib */

#ifndef CALLBACKS_H
#define CALLBACKS_H

#include <gtk/gtk.h>
#include <girara-gtk/inputbar.h>

#include "internal.h"
#include "document.h"
#include "zathura.h"
#include "page-widget.h"

/**
 * Quits the current zathura session
 *
 * @param widget The gtk window of zathura
 * @param zathura Correspondending zathura session
 */
void cb_destroy(GtkWidget* widget, zathura_t* zathura);

/**
 * Window close request: the first request is refused with a warning if the
 * document has unsaved annotations, a second one closes the window.
 *
 * @param window The window
 * @param zathura The zathura session
 * @return true if the window must stay open
 */
gboolean cb_close_request(GtkWindow* window, zathura_t* zathura);

/**
 * This function gets called when the buffer of girara changes
 *
 * @param session The girara session
 */
void cb_buffer_changed(girara_session_t* session);

/** Update application page selection and the statusbar after document scrolling. */
void cb_document_widget_position_changed(ZathuraDocumentWidget* widget, zathura_t* zathura);

/**
 * This function gets called when the program need to refresh the document view.
 *
 * It adjusts the value of the scrollbars, triggering a redraw in the new
 * position.
 *
 * @param view The view GtkWidget
 * @param data The zathura instance
 */
void cb_refresh_view(GtkWidget* view, gpointer data);

/**
 * This function gets called when the display scale changes.
 *
 * It records the new value and triggers a re-rendering of the document.
 *
 * @param object Unused
 * @param pspec Unused
 * @param data The zathura instance
 */
void cb_scale_factor(GObject* object, GParamSpec* pspec, gpointer data);

/**
 * Called when the view is set up on screen. Makes the scale handler run when
 * the display scale changes.
 *
 * @param widget The view widget
 * @param data The zathura instance
 */
void cb_view_realized(GtkWidget* widget, gpointer data);

/**
 * Called when the window enters or leaves a monitor. Updates the PPI, which
 * differs between monitors.
 *
 * @param surface Unused
 * @param monitor Unused
 * @param data The zathura instance
 */
void cb_surface_monitor(GdkSurface* surface, GdkMonitor* monitor, gpointer data);

/**
 * This function gets called when the monitor configuration changes (e.g.
 * a monitor is plugged in or unplugged).
 *
 * It re-evaluates the view PPI to keep rendering accurate.
 *
 * @param model The GListModel of monitors
 * @param position The position of the first changed monitor
 * @param removed The number of removed monitors
 * @param added The number of added monitors
 * @param data The zathura instance
 */
void cb_monitors_changed(GListModel* model, guint position, guint removed, guint added, gpointer data);

/**
 * This function gets called when the value of the "pages-per-row"
 * variable changes
 *
 * @param session The current girara session
 * @param name The name of the row
 * @param type The settings type
 * @param value The value
 * @param data Custom data
 */
void cb_page_layout_value_changed(girara_session_t* session, const char* name, girara_setting_type_t type,
                                  const void* value, void* data);

/**
 * Called when an index element is activated (e.g.: double click)
 *
 * @param view The index list view
 * @param position Row position within the selection model
 * @param data Zathura session
 */
void cb_index_row_activated(GtkListView* view, guint position, void* data);

/**
 * Called when input has been passed to the sc_follow dialog
 *
 * @param entry The dialog inputbar
 * @param session The girara session
 * @return true if no error occurred and the event has been handled
 */
gboolean cb_sc_follow(GiraraDialog* inputbar, const char* input, void* session);

/**
 * Called when input has been passed to the sc_display_link dialog
 *
 * @param entry The dialog inputbar
 * @param session The girara session
 * @return true if no error occurred and the event has been handled
 */
gboolean cb_sc_display_link(GiraraDialog* inputbar, const char* input, void* session);

/**
 * Called when input has been passed to the sc_copy_link dialog
 *
 * @param entry The dialog inputbar
 * @param session The girara session
 * @return true if no error occurred and the event has been handled
 */
gboolean cb_sc_copy_link(GiraraDialog* inputbar, const char* input, void* session);

/**
 * Emitted when file has been changed
 *
 * @param monitor The file monitor
 * @param session The girara session
 */
void cb_file_monitor(ZathuraFileMonitor* monitor, girara_session_t* session);

/**
 * Callback to read new password for file that should be opened
 *
 * @param entry The password entry
 * @param dialog The dialog information
 * @return true if input has been handled
 */
gboolean cb_password_dialog(GiraraDialog* inputbar, const char* input, void* dialog);

gboolean document_open_password_dialog(gpointer data);

/**
 * Emitted when the 'recolor' setting is changed
 *
 * @param session Girara session
 * @param name Name of the setting ("recolor")
 * @param type Type of the setting (BOOLEAN)
 * @param value New value
 * @param data Custom data
 */
void cb_setting_recolor_change(girara_session_t* session, const char* name, girara_setting_type_t type,
                               const void* value, void* data);

/**
 * Emitted when the 'recolor-keephue' setting is changed
 *
 * @param session Girara session
 * @param name Name of the setting ("recolor")
 * @param type Type of the setting (BOOLEAN)
 * @param value New value
 * @param data Custom data
 */
void cb_setting_recolor_keep_hue_change(girara_session_t* session, const char* name, girara_setting_type_t type,
                                        const void* value, void* data);

/**
 * Emitted when the 'recolor-reverse-video' setting is changed
 *
 * @param session Girara session
 * @param name Name of the setting ("recolor")
 * @param type Type of the setting (BOOLEAN)
 * @param value New value
 * @param data Custom data
 */
void cb_setting_recolor_keep_reverse_video_change(girara_session_t* session, const char* name,
                                                  girara_setting_type_t type, const void* value, void* data);

/**
 * Unknown command handler which is used to handle the strict numeric goto
 * command
 *
 * @param session The girara session
 * @param input The command input
 * @return true if the input has been handled
 */
bool cb_unknown_command(girara_session_t* session, const char* input);

/**
 * Emitted when text has been selected in the page widget
 *
 * @param page page view widget
 * @param text selected text
 * @param data user data
 */
void cb_page_widget_text_selected(ZathuraPageWidget* page, const char* text, void* data);

void cb_page_widget_image_selected(ZathuraPageWidget* page, GdkTexture* texture, void* data);

void cb_page_widget_scaled_button_release(ZathuraPageWidget* page, scaled_button_release_event_t* event, void* data);

/**
 * Called when the pointer enters a link. Shows the pointer cursor and prepares
 * the tooltip that previews the link's target.
 *
 * @param page page view widget
 * @param link link under the pointer
 * @param data The zathura instance
 */
void cb_page_widget_enter_link(ZathuraPageWidget* page, zathura_link_t* link, void* data);

/**
 * Called when the pointer leaves a link. Restores the cursor and drops the
 * link's tooltip.
 *
 * @param page page view widget
 * @param data The zathura instance
 */
void cb_page_widget_leave_link(ZathuraPageWidget* page, void* data);

/**
 * Called when a page widget received a new rendering. Renders the preview of
 * the hovered link again, since zoom or recolor changes outdate it, or once its
 * target page has been rendered if it was busy before.
 *
 * @param page page view widget
 * @param data The zathura instance
 */
void cb_page_widget_rendered(ZathuraPageWidget* page, void* data);

/**
 * Shows the tooltip of the link under the pointer, if one is ready.
 *
 * @param widget page view widget
 * @param x x coordinate of the pointer in widget coordinates
 * @param y y coordinate of the pointer in widget coordinates
 * @param keyboard_mode true if the tooltip was triggered with the keyboard
 * @param tooltip the tooltip to fill
 * @param data The zathura instance
 * @return true if the tooltip should be shown
 */
gboolean cb_page_widget_query_tooltip(GtkWidget* widget, int x, int y, gboolean keyboard_mode, GtkTooltip* tooltip,
                                      void* data);

void cb_gesture_zoom_begin(GtkGesture* self, GdkEventSequence* sequence, void* data);

void cb_gesture_zoom_scale_changed(GtkGestureZoom* self, gdouble scale, void* data);

/**
 * Open the file dropped onto the view
 *
 * @param self The GtkDropTarget that received the drop
 * @param value The dropped data
 * @param data The zathura instance
 */
gboolean cb_drop_file(GtkDropTarget* self, const GValue* value, double x, double y, void* data);

/**
 * Clean up after the inputbar has been hidden.
 */
void cb_hide_inputbar(GtkWidget* widget, gpointer data);

/** Restores the adjustment mode when leaving a permanently visible inputbar. */
void cb_inputbar_focus_leave(GtkEventControllerFocus* controller, gpointer data);

/**
 * Clears all highlighted links when the inputbar gets closed
 *
 * @param GtkWidget* Inputbar widget
 * @param data The zathura instance
 */
void cb_hide_links(GtkWidget* widget, gpointer data);

#endif // CALLBACKS_H
