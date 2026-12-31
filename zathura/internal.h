/* SPDX-License-Identifier: Zlib */

#ifndef INTERNAL_H
#define INTERNAL_H

#include "zathura.h"
#include "plugin.h"

/**
 * Zathura password dialog
 */
typedef struct zathura_password_dialog_info_s {
  char* path;         /**< Path to the file */
  char* uri;          /**< URI to the file */
  int page_number;    /**< Page to open */
  bool retry;         /**< The previous password was wrong */
  zathura_t* zathura; /**< Zathura session */
} zathura_password_dialog_info_t;

void zathura_password_dialog_info_free(zathura_password_dialog_info_t* dialog);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(zathura_password_dialog_info_t, zathura_password_dialog_info_free)

struct zathura_document_information_entry_s {
  zathura_document_information_type_t type; /**< Type of the information */
  char* value;                              /**< Value */
};

/**
 * Returns the associated plugin
 *
 * @param document The document
 * @return The plugin or NULL
 */
const zathura_plugin_t* zathura_document_get_plugin(zathura_document_t* document);

/* Locks/unlocks the document while its plugin parses, draws or searches a page. */
void zathura_document_lock(zathura_document_t* document);
bool zathura_document_trylock(zathura_document_t* document);
void zathura_document_unlock(zathura_document_t* document);

/* Parses the page with its plugin on first use, taking the document lock internally. */
bool zathura_page_load(zathura_page_t* page, zathura_error_t* error);

/* Returns true once the page has been parsed by its plugin. */
bool zathura_page_is_loaded(zathura_page_t* page);

#endif // INTERNAL_H
