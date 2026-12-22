/* SPDX-License-Identifier: Zlib */

#include "database.h"

G_DEFINE_INTERFACE(ZathuraDatabase, zathura_database, G_TYPE_OBJECT)

static void zathura_database_default_init(ZathuraDatabaseInterface* GIRARA_UNUSED(iface)) {}

bool zathura_db_add_bookmark(zathura_database_t* db, const char* file, zathura_bookmark_t* bookmark) {
  g_return_val_if_fail(ZATHURA_IS_DATABASE(db) && file != NULL && bookmark != NULL, false);

  return ZATHURA_DATABASE_GET_INTERFACE(db)->add_bookmark(db, file, bookmark);
}

bool zathura_db_remove_bookmark(zathura_database_t* db, const char* file, const char* id) {
  g_return_val_if_fail(ZATHURA_IS_DATABASE(db) && file != NULL && id != NULL, false);

  return ZATHURA_DATABASE_GET_INTERFACE(db)->remove_bookmark(db, file, id);
}

bool zathura_db_load_bookmarks(zathura_database_t* db, const char* file, girara_list_t* target_list) {
  g_return_val_if_fail(ZATHURA_IS_DATABASE(db) && file && target_list, false);

  return ZATHURA_DATABASE_GET_INTERFACE(db)->load_bookmarks(db, file, target_list);
}

bool zathura_db_add_highlight(zathura_database_t* db, const char* file, zathura_highlight_t* highlight) {
  g_return_val_if_fail(ZATHURA_IS_DATABASE(db) && file != NULL && highlight != NULL, false);

  return ZATHURA_DATABASE_GET_INTERFACE(db)->add_highlight(db, file, highlight);
}

bool zathura_db_remove_highlight(zathura_database_t* db, const char* file, const char* id) {
  g_return_val_if_fail(ZATHURA_IS_DATABASE(db) && file != NULL && id != NULL, false);

  return ZATHURA_DATABASE_GET_INTERFACE(db)->remove_highlight(db, file, id);
}

bool zathura_db_load_highlights(zathura_database_t* db, const char* file, girara_list_t* target_list) {
  g_return_val_if_fail(ZATHURA_IS_DATABASE(db) && file != NULL && target_list != NULL, false);

  return ZATHURA_DATABASE_GET_INTERFACE(db)->load_highlights(db, file, target_list);
}

girara_list_t* zathura_db_load_jumplist(zathura_database_t* db, const char* file) {
  g_return_val_if_fail(ZATHURA_IS_DATABASE(db) && file != NULL, NULL);

  return ZATHURA_DATABASE_GET_INTERFACE(db)->load_jumplist(db, file);
}

bool zathura_db_save_jumplist(zathura_database_t* db, const char* file, girara_list_t* jumplist) {
  g_return_val_if_fail(ZATHURA_IS_DATABASE(db) && file != NULL && jumplist != NULL, NULL);

  return ZATHURA_DATABASE_GET_INTERFACE(db)->save_jumplist(db, file, jumplist);
}

bool zathura_db_set_fileinfo(zathura_database_t* db, const char* file, const uint8_t* hash,
                             zathura_fileinfo_t* file_info) {
  g_return_val_if_fail(ZATHURA_IS_DATABASE(db) && file != NULL && file_info != NULL, false);

  return ZATHURA_DATABASE_GET_INTERFACE(db)->set_fileinfo(db, file, hash, file_info);
}

bool zathura_db_get_fileinfo(zathura_database_t* db, const char* file, const uint8_t* hash,
                             zathura_fileinfo_t* file_info) {
  g_return_val_if_fail(ZATHURA_IS_DATABASE(db) && file != NULL && file_info != NULL, false);

  return ZATHURA_DATABASE_GET_INTERFACE(db)->get_fileinfo(db, file, hash, file_info);
}

girara_list_t* zathura_db_get_recent_files(zathura_database_t* db, int max, const char* basepath) {
  g_return_val_if_fail(ZATHURA_IS_DATABASE(db), NULL);

  return ZATHURA_DATABASE_GET_INTERFACE(db)->get_recent_files(db, max, basepath);
}

girara_list_t* zathura_db_load_quickmarks(ZathuraDatabase* db, const char* file) {
  g_return_val_if_fail(ZATHURA_IS_DATABASE(db) && file, NULL);

  return ZATHURA_DATABASE_GET_INTERFACE(db)->load_quickmarks(db, file);
}

bool zathura_db_save_quickmarks(ZathuraDatabase* db, const char* file, girara_list_t* quickmarks) {
  g_return_val_if_fail(ZATHURA_IS_DATABASE(db) && file && quickmarks, false);

  return ZATHURA_DATABASE_GET_INTERFACE(db)->save_quickmarks(db, file, quickmarks);
}

bool zathura_db_supports_hash_queries(zathura_database_t* db) {
  g_return_val_if_fail(ZATHURA_IS_DATABASE(db), false);

  return ZATHURA_DATABASE_GET_INTERFACE(db)->supports_hash_queries(db);
}
