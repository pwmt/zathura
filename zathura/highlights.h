/* SPDX-License-Identifier: Zlib */

#ifndef HIGHLIGHTS_H
#define HIGHLIGHTS_H

#include <stdbool.h>
#include "zathura.h"

struct zathura_highlight_s {
  gchar* id;                 /**< Unique identifier */
  unsigned int page;         /**< Page index (0-based) the highlight belongs to */
  girara_list_t* rectangles; /**< List of zathura_rectangle_t*, one per line of highlighted text */
  GdkRGBA color;             /**< Fill color */
  gchar* text;               /**< Plain text covered by the highlight, cached at creation time */
  gint64 created;            /**< Creation time (microseconds since the epoch) */
};

typedef struct zathura_highlight_s zathura_highlight_t;

/**
 * Default value of the highlight-palette setting: yellow, green and red
 */
#define ZATHURA_HIGHLIGHT_PALETTE_DEFAULT "#fbf719:#5de23c:#f72f35"

/**
 * Create a new highlight. Takes ownership of \p rectangles and \p text.
 *
 * @param id The highlight's id, or NULL to generate a new unique id.
 * @param page The page the highlight belongs to (0-based).
 * @param rectangles List of zathura_rectangle_t* covered by the highlight.
 * @param color The highlight's color.
 * @param text The text covered by the highlight (may be NULL).
 * @return the highlight instance or NULL on failure.
 */
zathura_highlight_t* zathura_highlight_new(const gchar* id, unsigned int page, girara_list_t* rectangles, GdkRGBA color,
                                           gchar* text);

/**
 * Free a highlight.
 *
 * @param highlight The highlight (zathura_highlight_t*), may be NULL.
 */
void zathura_highlight_free(void* highlight);

/**
 * Add a highlight to the list of highlights. Takes ownership of \p highlight.
 *
 * @param zathura The zathura instance.
 * @param highlight The highlight.
 * @return true on success, false otherwise
 */
bool zathura_highlight_add(zathura_t* zathura, zathura_highlight_t* highlight);

/**
 * Find a highlight by its id.
 * @param zathura The zathura instance.
 * @param id The highlight's id (or an unambiguous prefix of it).
 * @return The highlight, or NULL if no highlight or more than one matches.
 */
zathura_highlight_t* zathura_highlight_get(zathura_t* zathura, const gchar* id);

/**
 * Remove a highlight from the list of highlights and free it.
 * @param zathura The zathura instance.
 * @param highlight The highlight.
 * @return true on success, false otherwise
 */
bool zathura_highlight_remove(zathura_t* zathura, zathura_highlight_t* highlight);

/**
 * Get the list of highlights that belong to the given page.
 * @param zathura The zathura instance.
 * @param page The page (0-based).
 * @return A new (non-owning) list of zathura_highlight_t* or NULL on failure.
 */
girara_list_t* zathura_highlight_get_for_page(zathura_t* zathura, unsigned int page);

/**
 * Initialize highlight system
 * @param zathura The zathura instance.
 */
bool zathura_highlights_init(zathura_t* zathura);

/**
 * Load highlights for a specific file.
 * @param zathura The zathura instance.
 * @param file The file.
 * @return true on success, false otherwise
 */
bool zathura_highlights_load(zathura_t* zathura, const gchar* file);

/**
 * Free highlight system
 * @param zathura The zathura instance.
 */
void zathura_highlights_free(zathura_t* zathura);

/**
 * Set the palette of highlight colors.
 * @param zathura The zathura instance.
 * @param palette Colon-separated list of colors, e.g. "#fbf719:#5de23c".
 * @return true if at least one color was parsed; otherwise the palette is left unchanged.
 */
bool zathura_highlights_set_palette(zathura_t* zathura, const char* palette);

/**
 * Get the currently active highlight color.
 * @param zathura The zathura instance.
 * @return The active color.
 */
GdkRGBA zathura_highlight_get_active_color(zathura_t* zathura);

/**
 * Cycle the active highlight color forward through the palette, followed by
 * the color last given to :highlight, if any.
 * @param zathura The zathura instance.
 */
void zathura_highlight_cycle_color(zathura_t* zathura);

/**
 * Set the custom color, used for colors that are not part of the palette,
 * and make it the active color.
 * @param zathura The zathura instance.
 * @param color The color.
 */
void zathura_highlight_set_custom_color(zathura_t* zathura, GdkRGBA color);

#endif // HIGHLIGHTS_H
