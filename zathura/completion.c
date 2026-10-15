/* SPDX-License-Identifier: Zlib */

#include "completion.h"

#include <girara-gtk/completion.h>
#include <girara-gtk/session.h>
#include <girara-gtk/settings.h>
#include <girara/datastructures.h>
#include <girara/log.h>
#include <girara/utils.h>
#include <glib/gi18n.h>
#include <libgen.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "bookmarks.h"
#include "document.h"
#include "document-widget.h"
#include "highlights.h"
#include "utils.h"
#include "page.h"
#include "database.h"
#include "render.h"
#include "zathura.h"

static int compare_case_insensitive(const void* data1, const void* data2) {
  const char* str1 = data1;
  const char* str2 = data2;

  g_autofree char* ustr1 = g_utf8_casefold(str1, -1);
  g_autofree char* ustr2 = g_utf8_casefold(str2, -1);
  return g_utf8_collate(ustr1, ustr2);
}

static girara_list_t* list_files(zathura_t* zathura, const char* current_path, const char* current_file,
                                 size_t current_file_length, bool is_dir, bool check_file_ext) {
  if (zathura == NULL || zathura->ui.session == NULL || current_path == NULL) {
    return NULL;
  }

  girara_debug("checking files in %s", current_path);

  /* read directory */
  g_autoptr(GDir) dir = g_dir_open(current_path, 0, NULL);
  if (dir == NULL) {
    return NULL;
  }

  g_autoptr(girara_list_t) res = girara_sorted_list_new_with_free(compare_case_insensitive, g_free);

  bool show_hidden = false;
  girara_setting_get(zathura->ui.session, "show-hidden", &show_hidden);
  bool show_directories = true;
  girara_setting_get(zathura->ui.session, "show-directories", &show_directories);

  /* read files */
  const char* name = NULL;
  while ((name = g_dir_read_name(dir)) != NULL) {
    g_autofree char* e_name = g_filename_display_name(name);
    if (e_name == NULL) {
      return NULL;
    }

    if (show_hidden == false && e_name[0] == '.') {
      continue;
    }

    const size_t e_length = strlen(e_name);
    if ((current_file_length > e_length) || strncmp(current_file, e_name, current_file_length)) {
      continue;
    }

    const char* tmp = "/";
    if (is_dir == true || g_strcmp0(current_path, "/") == 0) {
      tmp = "";
    }

    g_autofree char* full_path = g_strdup_printf("%s%s%s", current_path, tmp, e_name);

    if (g_file_test(full_path, G_FILE_TEST_IS_DIR) == true) {
      if (show_directories == false) {
        girara_debug("ignoring %s (directory)", full_path);
        continue;
      }
      girara_debug("adding %s (directory)", full_path);
      girara_list_append(res, full_path);
      full_path = NULL;
    } else if (check_file_ext == false || file_valid_extension(zathura, full_path) == true) {
      girara_debug("adding %s (file)", full_path);
      girara_list_append(res, full_path);
      full_path = NULL;
    } else {
      girara_debug("ignoring %s (file)", full_path);
    }
  }

  if (girara_list_size(res) == 1) {
    char* path = girara_list_nth(res, 0);
    if (g_file_test(path, G_FILE_TEST_IS_DIR) == true) {
      girara_debug("changing to directory %s", path);
      char* newpath = g_strdup_printf("%s/", path);
      girara_list_clear(res);
      girara_list_append(res, newpath);
    }
  }

  return g_steal_pointer(&res);
}

static void group_add_element(void* data, void* userdata) {
  const char* element              = data;
  girara_completion_group_t* group = userdata;

  girara_completion_group_add_element(group, element, NULL);
}

static girara_completion_t* list_files_for_cc(zathura_t* zathura, const char* input, bool check_file_ext,
                                              int show_recent) {
  g_autoptr(girara_completion_t) completion  = girara_completion_init();
  g_autoptr(girara_completion_group_t) group = girara_completion_group_create(_("Files"));

  if (completion == NULL || group == NULL) {
    return NULL;
  }

  g_autofree gchar* path = girara_fix_path(input);
  if (path == NULL) {
    return NULL;
  }

  /* If the path does not begin with a slash we update the path with the current
   * working directory */
  if (strlen(path) == 0 || path[0] != '/') {
    g_autofree char* cwd = g_get_current_dir();
    if (cwd == NULL) {
      return NULL;
    }

    char* tmp_path = g_strdup_printf("%s/%s", cwd, path);
    if (tmp_path == NULL) {
      return NULL;
    }

    g_free(path);
    path = tmp_path;
  }

  /* Append a slash if the given argument is a directory */
  bool is_dir = path[strlen(path) - 1] == '/';
  if ((g_file_test(path, G_FILE_TEST_IS_DIR)) && is_dir == false) {
    char* tmp_path = g_strdup_printf("%s/", path);
    g_free(path);
    path   = tmp_path;
    is_dir = true;
  }

  /* get current path */
  g_autofree gchar* current_path = is_dir ? g_strdup(path) : g_path_get_dirname(path);

  /* get current file */
  gchar* current_file              = is_dir ? "" : basename(path);
  const size_t current_file_length = strlen(current_file);

  /* read directory */
  if (g_file_test(current_path, G_FILE_TEST_IS_DIR)) {
    g_autoptr(girara_list_t) names =
        list_files(zathura, current_path, current_file, current_file_length, is_dir, check_file_ext);
    if (names == NULL) {
      return NULL;
    }

    girara_list_foreach(names, group_add_element, group);
  }

  if (show_recent > 0) {
    g_autoptr(girara_list_t) recent_files = zathura_db_get_recent_files(zathura->database, show_recent, path);
    if (recent_files == NULL) {
      return NULL;
    }

    if (girara_list_size(recent_files) != 0) {
      g_autoptr(girara_completion_group_t) history_group = girara_completion_group_create(_("Recent files"));
      if (history_group == NULL) {
        return NULL;
      }

      girara_list_foreach(recent_files, group_add_element, history_group);
      girara_completion_add_group(completion, g_steal_pointer(&history_group));
    }
  }

  girara_completion_add_group(completion, g_steal_pointer(&group));

  return g_steal_pointer(&completion);
}

girara_completion_t* cc_open(girara_session_t* session, const char* input) {
  g_return_val_if_fail(session != NULL, NULL);
  g_return_val_if_fail(session->global.data != NULL, NULL);
  zathura_t* zathura = session->global.data;

  int show_recent = 0;
  girara_setting_get(zathura->ui.session, "show-recent", &show_recent);

  return list_files_for_cc(zathura, input, true, show_recent);
}

girara_completion_t* cc_write(girara_session_t* session, const char* input) {
  g_return_val_if_fail(session != NULL, NULL);
  g_return_val_if_fail(session->global.data != NULL, NULL);
  zathura_t* zathura = session->global.data;

  return list_files_for_cc(zathura, input, false, false);
}

girara_completion_t* cc_bookmarks(girara_session_t* session, const char* input) {
  if (input == NULL) {
    return NULL;
  }

  g_return_val_if_fail(session != NULL, NULL);
  g_return_val_if_fail(session->global.data != NULL, NULL);
  zathura_t* zathura = session->global.data;

  g_autoptr(girara_completion_t) completion  = girara_completion_init();
  g_autoptr(girara_completion_group_t) group = girara_completion_group_create(_("Bookmarks"));

  if (completion == NULL || group == NULL) {
    return NULL;
  }

  const size_t input_length = strlen(input);
  for (size_t idx = 0; idx != girara_list_size(zathura->bookmarks.bookmarks); ++idx) {
    zathura_bookmark_t* bookmark = girara_list_nth(zathura->bookmarks.bookmarks, idx);
    if (input_length <= strlen(bookmark->id) && !strncmp(input, bookmark->id, input_length)) {
      g_autofree gchar* paged = g_strdup_printf(_("Page %u"), bookmark->page);
      girara_completion_group_add_element(group, bookmark->id, paged);
    }
  }

  girara_completion_add_group(completion, g_steal_pointer(&group));
  return g_steal_pointer(&completion);
}

girara_completion_t* cc_highlights(girara_session_t* session, const char* input) {
  if (input == NULL) {
    return NULL;
  }

  g_return_val_if_fail(session != NULL, NULL);
  g_return_val_if_fail(session->global.data != NULL, NULL);
  zathura_t* zathura = session->global.data;

  g_autoptr(girara_completion_t) completion  = girara_completion_init();
  g_autoptr(girara_completion_group_t) group = girara_completion_group_create(_("Highlights"));

  if (completion == NULL || group == NULL) {
    return NULL;
  }

  const unsigned int current_page = zathura_document_widget_get_current_page_number(zathura->ui.document_widget);

  const size_t input_length = strlen(input);
  for (size_t idx = 0; idx != girara_list_size(zathura->highlights.highlights); ++idx) {
    zathura_highlight_t* highlight = girara_list_nth(zathura->highlights.highlights, idx);
    if (highlight->page != current_page)
      continue;
    if (input_length <= strlen(highlight->id) && !strncmp(input, highlight->id, input_length)) {
      g_autofree gchar* id = g_strdup_printf(_("%.8s"), highlight->id);
      g_autofree gchar* escaped_text = (highlight->text != NULL ? g_markup_escape_text(highlight->text, -1) : g_strdup(""));
      girara_completion_group_add_element(group, id, escaped_text);
    }
  }

  girara_completion_add_group(completion, g_steal_pointer(&group));
  return g_steal_pointer(&completion);
}

girara_completion_t* cc_export(girara_session_t* session, const char* input) {
  g_return_val_if_fail(session != NULL, NULL);
  g_return_val_if_fail(session->global.data != NULL, NULL);
  zathura_t* zathura           = session->global.data;
  zathura_document_t* document = zathura_get_document(zathura);

  if (input == NULL || document == NULL) {
    return NULL;
  }

  g_autoptr(girara_completion_t) completion = girara_completion_init();
  if (completion == NULL) {
    return NULL;
  }

  /* add attachments */
  const size_t input_length            = strlen(input);
  zathura_error_t attachment_error     = ZATHURA_ERROR_OK;
  bool added_attachment                = false;
  g_autoptr(girara_list_t) attachments = zathura_document_attachments_get(document, &attachment_error);
  if (attachments != NULL) {
    g_autoptr(girara_completion_group_t) attachment_group = girara_completion_group_create(_("Attachments"));
    if (attachment_group == NULL) {
      return NULL;
    }

    for (size_t idx = 0; idx != girara_list_size(attachments); ++idx) {
      const char* attachment = girara_list_nth(attachments, idx);
      if (input_length <= strlen(attachment) && !strncmp(input, attachment, input_length)) {
        g_autofree char* attachment_string = g_strdup_printf("attachment-%s", attachment);
        girara_completion_group_add_element(attachment_group, attachment_string, NULL);
        added_attachment = true;
      }
    }

    girara_completion_add_group(completion, g_steal_pointer(&attachment_group));
  }

  /* add images */
  g_autoptr(girara_completion_group_t) image_group = girara_completion_group_create(_("Images"));
  if (image_group == NULL) {
    return NULL;
  }

  bool added_image                   = false;
  const unsigned int number_of_pages = zathura_document_get_number_of_pages(document);
  zathura_error_t image_error        = ZATHURA_ERROR_OK;
  for (unsigned int page_id = 0; page_id < number_of_pages; page_id++) {
    zathura_page_t* page = zathura_document_get_page(document, page_id);
    if (page == NULL) {
      continue;
    }

    g_autoptr(girara_list_t) images = zathura_page_images_get(page, &image_error);
    if (images != NULL) {
      for (size_t idx = 0; idx != girara_list_size(images); ++idx) {
        g_autofree char* image_string = g_strdup_printf("image-p%u-%zu", page_id + 1, idx + 1);
        girara_completion_group_add_element(image_group, image_string, NULL);

        added_image = true;
      }
    } else if (image_error == ZATHURA_ERROR_NOT_IMPLEMENTED) {
      break;
    }
  }

  if (attachment_error == ZATHURA_ERROR_NOT_IMPLEMENTED && image_error == ZATHURA_ERROR_NOT_IMPLEMENTED) {
    girara_notify(session, GIRARA_WARNING, _("Plugin does not support exporting attachments and images."));
    return NULL;
  }

  if (added_image == true) {
    girara_completion_add_group(completion, g_steal_pointer(&image_group));
  }

  if (added_image == false && added_attachment == false) {
    girara_notify(session, GIRARA_INFO, _("Document contains no images or attachments"));
  }

  return g_steal_pointer(&completion);
}
