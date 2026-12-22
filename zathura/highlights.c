/* SPDX-License-Identifier: Zlib */

#include "highlights.h"

#include <girara-gtk/session.h>
#include <girara-gtk/settings.h>
#include <girara/datastructures.h>
#include <girara/log.h>
#include <girara/utils.h>
#include <string.h>

#include "database.h"
#include "utils.h"

zathura_highlight_t* zathura_highlight_new(const gchar* id, unsigned int page, girara_list_t* rectangles, GdkRGBA color,
                                           gchar* text) {
  g_return_val_if_fail(rectangles != NULL, NULL);

  zathura_highlight_t* highlight = g_try_malloc0(sizeof(zathura_highlight_t));
  if (highlight == NULL) {
    girara_list_free(rectangles);
    g_free(text);
    return NULL;
  }

  highlight->id         = id != NULL ? g_strdup(id) : g_uuid_string_random();
  highlight->page       = page;
  highlight->rectangles = rectangles;
  highlight->color      = color;
  highlight->text       = text;
  highlight->created    = g_get_real_time();

  return highlight;
}

void zathura_highlight_free(void* data) {
  if (data != NULL) {
    zathura_highlight_t* highlight = data;
    g_free(highlight->id);
    g_free(highlight->text);
    girara_list_free(highlight->rectangles);
    g_free(highlight);
  }
}

bool zathura_highlight_add(zathura_t* zathura, zathura_highlight_t* highlight) {
  g_return_val_if_fail(zathura != NULL && zathura->highlights.highlights != NULL, false);
  g_return_val_if_fail(highlight != NULL && girara_list_size(highlight->rectangles) != 0, false);

  girara_list_append(zathura->highlights.highlights, highlight);
  return true;
}

zathura_highlight_t* zathura_highlight_get(zathura_t* zathura, const gchar* id) {
  g_return_val_if_fail(zathura && zathura->highlights.highlights, NULL);
  g_return_val_if_fail(id != NULL && *id != '\0', NULL);

  zathura_highlight_t* highlight = NULL;
  for (size_t idx = 0; idx != girara_list_size(zathura->highlights.highlights); ++idx) {
    zathura_highlight_t* it = girara_list_nth(zathura->highlights.highlights, idx);
    if (g_str_has_prefix(it->id, id) == TRUE) {
      if (highlight != NULL) {
        /* more than one highlight matches this prefix; refuse instead of
         * guessing which one the caller meant */
        girara_warning("Ambiguous highlight id prefix: %s", id);
        return NULL;
      }
      highlight = it;
    }
  }

  return highlight;
}

bool zathura_highlight_remove(zathura_t* zathura, zathura_highlight_t* highlight) {
  g_return_val_if_fail(zathura && zathura->highlights.highlights, false);
  g_return_val_if_fail(highlight != NULL, false);

  if (girara_list_position(zathura->highlights.highlights, highlight) == -1) {
    return false;
  }

  girara_list_remove(zathura->highlights.highlights, highlight);
  return true;
}

girara_list_t* zathura_highlight_get_for_page(zathura_t* zathura, unsigned int page) {
  g_return_val_if_fail(zathura && zathura->highlights.highlights, NULL);

  girara_list_t* list = girara_list_new();
  if (list == NULL) {
    return NULL;
  }

  for (size_t idx = 0; idx != girara_list_size(zathura->highlights.highlights); ++idx) {
    zathura_highlight_t* highlight = girara_list_nth(zathura->highlights.highlights, idx);
    if (highlight->page == page) {
      girara_list_append(list, highlight);
    }
  }

  return list;
}

bool zathura_highlights_init(zathura_t* zathura) {
  if (!zathura) {
    return false;
  }

  zathura->highlights.highlights   = girara_list_new_with_free(zathura_highlight_free);
  zathura->highlights.palette      = g_array_new(FALSE, FALSE, sizeof(GdkRGBA));
  zathura->highlights.custom.alpha = -1.0;
  zathura->highlights.active       = 0;

  g_autofree char* palette = NULL;
  girara_setting_get(zathura->ui.session, "highlight-palette", &palette);
  if (zathura_highlights_set_palette(zathura, palette) == false) {
    girara_warning("Invalid highlight-palette, using the default palette.");
    zathura_highlights_set_palette(zathura, ZATHURA_HIGHLIGHT_PALETTE_DEFAULT);
  }

  return zathura->highlights.highlights != NULL;
}

bool zathura_highlights_set_palette(zathura_t* zathura, const char* palette) {
  g_return_val_if_fail(zathura != NULL && zathura->highlights.palette != NULL, false);
  if (palette == NULL) {
    return false;
  }

  g_autoptr(GArray) colors = g_array_new(FALSE, FALSE, sizeof(GdkRGBA));
  g_auto(GStrv) tokens     = g_strsplit(palette, ":", -1);
  for (GStrv token = tokens; *token != NULL; ++token) {
    g_strstrip(*token);
    GdkRGBA color;
    if (**token == '\0') {
      continue;
    }
    if (parse_color(&color, *token) == false) {
      girara_warning("Invalid color in highlight-palette: %s", *token);
      continue;
    }
    g_array_append_val(colors, color);
  }

  if (colors->len == 0) {
    return false;
  }

  g_array_unref(zathura->highlights.palette);
  zathura->highlights.palette = g_steal_pointer(&colors);
  zathura->highlights.active  = 0;

  return true;
}

GdkRGBA zathura_highlight_get_active_color(zathura_t* zathura) {
  g_return_val_if_fail(zathura != NULL && zathura->highlights.palette != NULL, ((GdkRGBA){0}));

  if (zathura->highlights.active < zathura->highlights.palette->len) {
    return g_array_index(zathura->highlights.palette, GdkRGBA, zathura->highlights.active);
  }
  return zathura->highlights.custom;
}

void zathura_highlight_cycle_color(zathura_t* zathura) {
  g_return_if_fail(zathura != NULL && zathura->highlights.palette != NULL);

  const bool has_custom      = zathura->highlights.custom.alpha >= 0.0;
  const unsigned int slots   = zathura->highlights.palette->len + (has_custom ? 1 : 0);
  zathura->highlights.active = (zathura->highlights.active + 1) % slots;
}

void zathura_highlight_set_custom_color(zathura_t* zathura, GdkRGBA color) {
  g_return_if_fail(zathura != NULL && zathura->highlights.palette != NULL);

  zathura->highlights.custom = color;
  zathura->highlights.active = zathura->highlights.palette->len;
}

bool zathura_highlights_load(zathura_t* zathura, const gchar* file) {
  g_return_val_if_fail(zathura && zathura->database, false);
  g_return_val_if_fail(file, false);

  girara_list_clear(zathura->highlights.highlights);
  return zathura_db_load_highlights(zathura->database, file, zathura->highlights.highlights);
}

void zathura_highlights_free(zathura_t* zathura) {
  if (zathura) {
    girara_list_free(zathura->highlights.highlights);
    zathura->highlights.highlights = NULL;
    if (zathura->highlights.palette != NULL) {
      g_array_unref(zathura->highlights.palette);
      zathura->highlights.palette = NULL;
    }
  }
}
