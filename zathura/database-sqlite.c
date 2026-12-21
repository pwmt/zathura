/* SPDX-License-Identifier: Zlib */

#include "database-sqlite.h"

#include <sqlite3.h>
#include <girara/utils.h>
#include <girara/datastructures.h>
#include <girara/input-history.h>
#include <string.h>
#include <strings.h>

#include "utils.h"

G_DEFINE_AUTOPTR_CLEANUP_FUNC(sqlite3_stmt, sqlite3_finalize)

/* version of the database layout */
#define DATABASE_VERSION 5

static char* sqlite3_column_text_dup(sqlite3_stmt* stmt, int col) {
  return g_strdup((const char*)sqlite3_column_text(stmt, col));
}

static void zathura_database_interface_init(ZathuraDatabaseInterface* iface);
static void io_interface_init(GiraraInputHistoryIOInterface* iface);

typedef struct zathura_sqldatabase_private_s {
  sqlite3* session;
} ZathuraSQLDatabasePrivate;

G_DEFINE_TYPE_WITH_CODE(ZathuraSQLDatabase, zathura_sqldatabase, G_TYPE_OBJECT,
                        G_IMPLEMENT_INTERFACE(ZATHURA_TYPE_DATABASE, zathura_database_interface_init)
                            G_IMPLEMENT_INTERFACE(GIRARA_TYPE_INPUT_HISTORY_IO, io_interface_init)
                                G_ADD_PRIVATE(ZathuraSQLDatabase))

enum {
  PROP_0,
  PROP_PATH,
};

zathura_database_t* zathura_sqldatabase_new(const char* path) {
  g_return_val_if_fail(path != NULL && strlen(path) != 0, NULL);

#ifndef SQLITE_OMIT_COMPILEOPTION_DIAGS
  if (sqlite3_compileoption_used("SQLITE_OMIT_AUTOINCREMENT") == 1) {
    girara_error("sqlite3 built without support for AUTOINCREMENT; cannot create database schemes");
    return NULL;
  }
  if (sqlite3_compileoption_used("SQLITE_OMIT_ALTERTABLE") == 1) {
    girara_error("sqlite3 built without support for ALTER; cannot handle database updates");
    return NULL;
  }
  if (sqlite3_compileoption_used("SQLITE_OMIT_SCHEMA_VERSION_PRAGMAS") == 1) {
    girara_error("sqlite3 built without support for user_version; cannot handle database updates");
    return NULL;
  }
#endif

  zathura_database_t* db          = g_object_new(ZATHURA_TYPE_SQLDATABASE, "path", path, NULL);
  ZathuraSQLDatabasePrivate* priv = zathura_sqldatabase_get_instance_private(ZATHURA_SQLDATABASE(db));
  if (priv->session == NULL) {
    g_object_unref(G_OBJECT(db));
    return NULL;
  }

  return db;
}

static void sqlite_finalize(GObject* object) {
  ZathuraSQLDatabase* db          = ZATHURA_SQLDATABASE(object);
  ZathuraSQLDatabasePrivate* priv = zathura_sqldatabase_get_instance_private(db);
  if (priv->session) {
    sqlite3_exec(priv->session, "VACUUM;", NULL, 0, NULL);
    sqlite3_close(priv->session);
  }

  G_OBJECT_CLASS(zathura_sqldatabase_parent_class)->finalize(object);
}

static sqlite3_stmt* prepare_statement(sqlite3* session, const char* statement) {
  if (session == NULL || statement == NULL) {
    return NULL;
  }

  const char* pz_tail             = NULL;
  g_autoptr(sqlite3_stmt) pp_stmt = NULL;

  if (sqlite3_prepare_v2(session, statement, -1, &pp_stmt, &pz_tail) != SQLITE_OK) {
    girara_error("Failed to prepare query: %s - %s", statement, sqlite3_errmsg(session));
    return NULL;
  } else if (pz_tail && *pz_tail != '\0') {
    girara_error("Unused portion of statement: %s", pz_tail);
    return NULL;
  }

  return g_steal_pointer(&pp_stmt);
}

static int sqlite_get_user_version(sqlite3* session) {
  g_autoptr(sqlite3_stmt) stmt = prepare_statement(session, "PRAGMA user_version;");
  if (stmt == NULL) {
    return -1;
  }

  int version = -1;
  if (sqlite3_step(stmt) == SQLITE_ROW) {
    version = sqlite3_column_int(stmt, 0);
  }
  return version;
}

static bool check_column(sqlite3* session, const char* table, const char* col, bool* res) {
  /* we can't actually bind the argument with sqlite3_bind_text because
   * sqlite3_prepare_v2 fails with "PRAGMA table_info(?);" */
  char* query = sqlite3_mprintf("PRAGMA table_info(%Q);", table);
  if (query == NULL) {
    return false;
  }

  g_autoptr(sqlite3_stmt) stmt = prepare_statement(session, query);
  if (stmt == NULL) {
    sqlite3_free(query);
    return false;
  }

  *res = false;

  while (sqlite3_step(stmt) == SQLITE_ROW) {
    if (g_strcmp0((const char*)sqlite3_column_text(stmt, 1), col) == 0) {
      *res = true;
      break;
    }
  }

  if (*res == false) {
    girara_debug("Column '%s' in table '%s' NOT found.", col, table);
  }

  sqlite3_free(query);

  return true;
}

static bool check_column_type(sqlite3* session, const char* table, const char* col, const char* type, bool* res) {
  /* we can't actually bind the argument with sqlite3_bind_text because
   * sqlite3_prepare_v2 fails with "PRAGMA table_info(?);" */
  char* query = sqlite3_mprintf("PRAGMA table_info(%Q);", table);
  if (query == NULL) {
    return false;
  }

  g_autoptr(sqlite3_stmt) stmt = prepare_statement(session, query);
  if (stmt == NULL) {
    sqlite3_free(query);
    return false;
  }

  *res = false;

  while (sqlite3_step(stmt) == SQLITE_ROW) {
    if (g_strcmp0((const char*)sqlite3_column_text(stmt, 1), col) == 0 &&
        g_strcmp0((const char*)sqlite3_column_text(stmt, 2), type) == 0) {
      *res = true;
      break;
    }
  }

  if (*res == false) {
    girara_debug("Column '%s' in table '%s' has wrong type.", col, table);
  }

  sqlite3_free(query);

  return true;
}

static void sqlite_db_check_layout(sqlite3* session, const int database_version, const bool new_db) {
  /* create bookmarks table */
  static const char SQL_BOOKMARK_INIT[] = "CREATE TABLE IF NOT EXISTS bookmarks ("
                                          "file TEXT,"
                                          "id TEXT,"
                                          "page INTEGER,"
                                          "hadj_ratio FLOAT,"
                                          "vadj_ratio FLOAT,"
                                          "PRIMARY KEY(file, id));";

  /* create jumplist table */
  static const char SQL_JUMPLIST_INIT[] = "CREATE TABLE IF NOT EXISTS jumplist ("
                                          "id INTEGER PRIMARY KEY AUTOINCREMENT,"
                                          "file TEXT,"
                                          "page INTEGER,"
                                          "hadj_ratio FLOAT,"
                                          "vadj_ratio FLOAT"
                                          ");";

  /* create fileinfo table */
  static const char SQL_FILEINFO_INIT[] = "CREATE TABLE IF NOT EXISTS fileinfo ("
                                          "file TEXT PRIMARY KEY,"
                                          "page INTEGER,"
                                          "offset INTEGER,"
                                          "zoom FLOAT,"
                                          "rotation INTEGER,"
                                          "pages_per_row INTEGER,"
                                          "first_page_column TEXT,"
                                          "position_x FLOAT,"
                                          "position_y FLOAT,"
                                          "time TIMESTAMP,"
                                          "page_right_to_left INTEGER,"
                                          "hash BLOB,"
                                          "adjust_mode INTEGER"
                                          ");";

  /* create history table */
  static const char SQL_HISTORY_INIT[] = "CREATE TABLE IF NOT EXISTS history ("
                                         "time TIMESTAMP,"
                                         "line TEXT,"
                                         "PRIMARY KEY(line));";

  /* crate quickmarks table */
  static const char QUICKMARKS_INIT[] = "CREATE TABLE IF NOT EXISTS quickmarks (file TEXT, key INTEGER, x FLOAT, y "
                                        "FLOAT, page INTEGER, zoom FLOAT, PRIMARY KEY(file, key));";

  /* create highlights table */
  static const char SQL_HIGHLIGHT_INIT[] = "CREATE TABLE IF NOT EXISTS highlights ("
                                           "file TEXT,"
                                           "id TEXT,"
                                           "page INTEGER,"
                                           "color TEXT,"
                                           "text TEXT,"
                                           "created TIMESTAMP,"
                                           "PRIMARY KEY(file, id));";

  /* create highlight_rects table */
  static const char SQL_HIGHLIGHT_RECT_INIT[] = "CREATE TABLE IF NOT EXISTS highlight_rects ("
                                                "file TEXT,"
                                                "highlight_id TEXT,"
                                                "x1 FLOAT,"
                                                "y1 FLOAT,"
                                                "x2 FLOAT,"
                                                "y2 FLOAT);";

  static const char* ALL_INIT[] = {SQL_BOOKMARK_INIT, SQL_JUMPLIST_INIT,  SQL_FILEINFO_INIT,      SQL_HISTORY_INIT,
                                   QUICKMARKS_INIT,   SQL_HIGHLIGHT_INIT, SQL_HIGHLIGHT_RECT_INIT};

  /* update fileinfo table (part 1) */
  static const char SQL_FILEINFO_ALTER[] = "ALTER TABLE fileinfo ADD COLUMN pages_per_row INTEGER;"
                                           "ALTER TABLE fileinfo ADD COLUMN position_x FLOAT;"
                                           "ALTER TABLE fileinfo ADD COLUMN position_y FLOAT;";

  /* update fileinfo table (part 2) */
  static const char SQL_FILEINFO_ALTER2[] = "ALTER TABLE fileinfo ADD COLUMN first_page_column TEXT;";

  /* update fileinfo table (part 3) */
  static const char SQL_FILEINFO_ALTER3[] = "ALTER TABLE fileinfo ADD COLUMN time TIMESTAMP;";

  /* update fileinfo table (part 4) */
  static const char SQL_FILEINFO_ALTER4[] = "ALTER TABLE fileinfo ADD COLUMN zoom FLOAT;";

  /* update fileinfo table (part 5) */
  static const char SQL_FILEINFO_ALTER5[] = "ALTER TABLE fileinfo ADD COLUMN page_right_to_left INTEGER;";

  /* update fileinfo table (part 6) */
  static const char SQL_FILEINFO_ALTER6[] = "ALTER TABLE fileinfo ADD COLUMN hash BLOB;";

  /* update fileinfo table (part 7) */
  static const char SQL_FILEINFO_ALTER7[] = "ALTER TABLE fileinfo DROP COLUMN sha256;"
                                            "ALTER TABLE fileinfo ADD COLUMN hash BLOB;";

  /* update bookmark table */
  static const char SQL_BOOKMARK_ALTER[] = "ALTER TABLE bookmarks ADD COLUMN hadj_ratio FLOAT;"
                                           "ALTER TABLE bookmarks ADD COLUMN vadj_ratio FLOAT;";

  /* create tables if they don't exist */
  for (size_t s = 0; s < LENGTH(ALL_INIT); ++s) {
    if (sqlite3_exec(session, ALL_INIT[s], NULL, 0, NULL) != SQLITE_OK) {
      girara_error("Failed to initialize database");
      return;
    }
  }
  if (new_db == true) {
    /* set version if initializing a new database */
    sqlite3_exec(session, "PRAGMA user_version = " G_STRINGIFY(DATABASE_VERSION) ";", NULL, 0, NULL);
    return;
  }

  bool all_updates_ok = true;
  if (database_version < 1) {
    /* check existing tables for missing columns */
    bool res1, ret1;
    ret1 = check_column(session, "fileinfo", "pages_per_row", &res1);

    if (ret1 == true && res1 == false) {
      if (sqlite3_exec(session, SQL_FILEINFO_ALTER, NULL, 0, NULL) != SQLITE_OK) {
        girara_warning("failed to update database table layout (version %d): pages_per_row, position_x, position_y",
                       database_version);
        all_updates_ok = false;
      }
    }

    ret1 = check_column(session, "fileinfo", "first_page_column", &res1);

    if (ret1 == true && res1 == false) {
      if (sqlite3_exec(session, SQL_FILEINFO_ALTER2, NULL, 0, NULL) != SQLITE_OK) {
        girara_warning("failed to update database table layout (version %d): first_page_column", database_version);
        all_updates_ok = false;
      }
    }

    ret1 = check_column(session, "fileinfo", "time", &res1);

    if (ret1 == true && res1 == false) {
      if (sqlite3_exec(session, SQL_FILEINFO_ALTER3, NULL, 0, NULL) != SQLITE_OK) {
        girara_warning("failed to update database table layout (version %d): time", database_version);
        all_updates_ok = false;
      }
    }

    ret1 = check_column(session, "fileinfo", "zoom", &res1);

    if (ret1 == true && res1 == false) {
      if (sqlite3_exec(session, SQL_FILEINFO_ALTER4, NULL, 0, NULL) != SQLITE_OK) {
        girara_warning("failed to update database table layout (version %d): zoom", database_version);
        all_updates_ok = false;
      }
    }

    ret1 = check_column(session, "fileinfo", "page_right_to_left", &res1);

    if (ret1 == true && res1 == false) {
      if (sqlite3_exec(session, SQL_FILEINFO_ALTER5, NULL, 0, NULL) != SQLITE_OK) {
        girara_warning("failed to update database table layout (version %d): pages_right_to_left", database_version);
        all_updates_ok = false;
      }
    }

    ret1 = check_column(session, "bookmarks", "hadj_ratio", &res1);

    if (ret1 == true && res1 == false) {
      if (sqlite3_exec(session, SQL_BOOKMARK_ALTER, NULL, 0, NULL) != SQLITE_OK) {
        girara_warning("failed to update database table layout (version %d): hadj_ratio, vadj_ratio", database_version);
        all_updates_ok = false;
      }
    }

    /* check existing tables for correct column types */
    ret1 = check_column_type(session, "fileinfo", "first_page_column", "TEXT", &res1);

    if (ret1 == true && res1 == false) {
      /* prepare transaction */
      static const char tx_begin[] = "BEGIN TRANSACTION;"
                                     "ALTER TABLE fileinfo RENAME TO tmp;";
      static const char tx_end[]   = "INSERT INTO fileinfo SELECT * FROM tmp;"
                                     "DROP TABLE tmp;"
                                     "COMMIT;";

      /* assemble transaction */
      char transaction[sizeof(tx_begin) + sizeof(SQL_FILEINFO_INIT) + sizeof(tx_end) - 2] = {'\0'};
      g_strlcat(transaction, tx_begin, sizeof(transaction));
      g_strlcat(transaction, SQL_FILEINFO_INIT, sizeof(transaction));
      g_strlcat(transaction, tx_end, sizeof(transaction));

      if (sqlite3_exec(session, transaction, NULL, 0, NULL) != SQLITE_OK) {
        girara_warning("failed to update database table layout (version %d): first_page_column", database_version);
        all_updates_ok = false;
      }
    }
  }
  if (database_version < 2) {
    if (sqlite3_exec(session, SQL_FILEINFO_ALTER6, NULL, 0, NULL) != SQLITE_OK) {
      girara_warning("failed to update database table layout (version %d): hash", database_version);
      all_updates_ok = false;
    }
  }
  if (database_version < 4 && database_version >= 2) {
    if (sqlite3_exec(session, SQL_FILEINFO_ALTER7, NULL, 0, NULL) != SQLITE_OK) {
      girara_warning("failed to update database table layout (version %d): hash", database_version);
      all_updates_ok = false;
    }
  }
  /* version 5 only added the new highlights/highlight_rects tables, created
   * unconditionally above via ALL_INIT, so no versioned ALTER is needed here.
   * A future schema change to those tables (e.g. adding a column) will need
   * its own guarded `database_version < N` block like the ones above. */

  /* update database version if all updates were successful */
  if (all_updates_ok == true) {
    sqlite3_exec(session, "PRAGMA user_version = " G_STRINGIFY(DATABASE_VERSION) ";", NULL, 0, NULL);
  }
}

static void sqlite_db_init(ZathuraSQLDatabase* db, const char* path) {
  ZathuraSQLDatabasePrivate* priv = zathura_sqldatabase_get_instance_private(db);

  const bool db_exists = g_file_test(path, G_FILE_TEST_EXISTS);
  sqlite3* session     = NULL;
  if (sqlite3_open(path, &session) != SQLITE_OK) {
    girara_error("Could not open database: %s\n", path);
    return;
  }

  /* Set busy timeout to 1s. */
  sqlite3_busy_timeout(session, 1000);

  const int database_version = sqlite_get_user_version(session);
  if (database_version == -1) {
    girara_error("Failed to query database version.");
    sqlite3_close(session);
    return;
  }

  girara_debug("database version: %d (current: %d)", database_version, DATABASE_VERSION);
  if (database_version < DATABASE_VERSION) {
    girara_debug("old database table layout detected; updating ...");
    sqlite_db_check_layout(session, database_version, !db_exists);
  }

  priv->session = session;
}

static void sqlite_set_property(GObject* object, guint prop_id, const GValue* value, GParamSpec* pspec) {
  ZathuraSQLDatabase* db          = ZATHURA_SQLDATABASE(object);
  ZathuraSQLDatabasePrivate* priv = zathura_sqldatabase_get_instance_private(db);

  switch (prop_id) {
  case PROP_PATH:
    g_return_if_fail(priv->session == NULL);
    sqlite_db_init(db, g_value_get_string(value));
    break;
  default:
    G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
  }
}

static bool sqlite_add_bookmark(zathura_database_t* db, const char* file, zathura_bookmark_t* bookmark) {
  ZathuraSQLDatabase* sqldb       = ZATHURA_SQLDATABASE(db);
  ZathuraSQLDatabasePrivate* priv = zathura_sqldatabase_get_instance_private(sqldb);

  static const char SQL_BOOKMARK_ADD[] =
      "REPLACE INTO bookmarks (file, id, page, hadj_ratio, vadj_ratio) VALUES (?, ?, ?, ?, ?);";

  g_autoptr(sqlite3_stmt) stmt = prepare_statement(priv->session, SQL_BOOKMARK_ADD);
  if (stmt == NULL) {
    return false;
  }

  if (sqlite3_bind_text(stmt, 1, file, -1, NULL) != SQLITE_OK ||
      sqlite3_bind_text(stmt, 2, bookmark->id, -1, NULL) != SQLITE_OK ||
      sqlite3_bind_int(stmt, 3, bookmark->page) != SQLITE_OK ||
      sqlite3_bind_double(stmt, 4, bookmark->x) != SQLITE_OK ||
      sqlite3_bind_double(stmt, 5, bookmark->y) != SQLITE_OK) {
    girara_error("Failed to bind arguments.");
    return false;
  }

  return (sqlite3_step(stmt) == SQLITE_DONE) ? true : false;
}

static bool sqlite_remove_bookmark(zathura_database_t* db, const char* file, const char* id) {
  ZathuraSQLDatabase* sqldb       = ZATHURA_SQLDATABASE(db);
  ZathuraSQLDatabasePrivate* priv = zathura_sqldatabase_get_instance_private(sqldb);

  static const char SQL_BOOKMARK_ADD[] = "DELETE FROM bookmarks WHERE file = ? AND id = ?;";

  g_autoptr(sqlite3_stmt) stmt = prepare_statement(priv->session, SQL_BOOKMARK_ADD);
  if (stmt == NULL) {
    return false;
  }

  if (sqlite3_bind_text(stmt, 1, file, -1, NULL) != SQLITE_OK ||
      sqlite3_bind_text(stmt, 2, id, -1, NULL) != SQLITE_OK) {
    girara_error("Failed to bind arguments.");
    return false;
  }

  return (sqlite3_step(stmt) == SQLITE_DONE) ? true : false;
}

static bool sqlite_load_bookmarks(zathura_database_t* db, const char* file, girara_list_t* target_list) {
  ZathuraSQLDatabase* sqldb       = ZATHURA_SQLDATABASE(db);
  ZathuraSQLDatabasePrivate* priv = zathura_sqldatabase_get_instance_private(sqldb);

  static const char SQL_BOOKMARK_SELECT[] = "SELECT id, page, hadj_ratio, vadj_ratio FROM bookmarks WHERE file = ?;";

  g_autoptr(sqlite3_stmt) stmt = prepare_statement(priv->session, SQL_BOOKMARK_SELECT);
  if (stmt == NULL) {
    return false;
  }

  if (sqlite3_bind_text(stmt, 1, file, -1, NULL) != SQLITE_OK) {
    girara_error("Failed to bind arguments.");
    return false;
  }

  while (sqlite3_step(stmt) == SQLITE_ROW) {
    zathura_bookmark_t* bookmark = g_try_malloc0(sizeof(zathura_bookmark_t));
    if (bookmark == NULL) {
      continue;
    }

    bookmark->id   = sqlite3_column_text_dup(stmt, 0);
    bookmark->page = sqlite3_column_int(stmt, 1);
    bookmark->x    = sqlite3_column_double(stmt, 2);
    bookmark->y    = sqlite3_column_double(stmt, 3);
    bookmark->x    = MAX(DBL_MIN, bookmark->x);
    bookmark->y    = MAX(DBL_MIN, bookmark->y);

    girara_list_append(target_list, bookmark);
  }

  return true;
}

/* a failed COMMIT leaves the transaction open, so roll it back */
static bool sqlite_commit(sqlite3* session) {
  if (sqlite3_exec(session, "COMMIT;", NULL, 0, NULL) == SQLITE_OK) {
    return true;
  }

  sqlite3_exec(session, "ROLLBACK;", NULL, 0, NULL);
  return false;
}

static bool sqlite_add_highlight(zathura_database_t* db, const char* file, zathura_highlight_t* highlight) {
  ZathuraSQLDatabase* sqldb       = ZATHURA_SQLDATABASE(db);
  ZathuraSQLDatabasePrivate* priv = zathura_sqldatabase_get_instance_private(sqldb);

  static const char SQL_HIGHLIGHT_ADD[] =
      "REPLACE INTO highlights (file, id, page, color, text, created) VALUES (?, ?, ?, ?, ?, DATETIME('now'));";
  static const char SQL_HIGHLIGHT_RECT_DELETE[] = "DELETE FROM highlight_rects WHERE file = ? AND highlight_id = ?;";
  static const char SQL_HIGHLIGHT_RECT_ADD[] =
      "INSERT INTO highlight_rects (file, highlight_id, x1, y1, x2, y2) VALUES (?, ?, ?, ?, ?, ?);";

  if (sqlite3_exec(priv->session, "BEGIN;", NULL, 0, NULL) != SQLITE_OK) {
    return false;
  }

  g_autofree char* color = gdk_rgba_to_string(&highlight->color);

  g_autoptr(sqlite3_stmt) stmt = prepare_statement(priv->session, SQL_HIGHLIGHT_ADD);
  if (stmt == NULL || sqlite3_bind_text(stmt, 1, file, -1, NULL) != SQLITE_OK ||
      sqlite3_bind_text(stmt, 2, highlight->id, -1, NULL) != SQLITE_OK ||
      sqlite3_bind_int(stmt, 3, highlight->page) != SQLITE_OK ||
      sqlite3_bind_text(stmt, 4, color, -1, NULL) != SQLITE_OK ||
      sqlite3_bind_text(stmt, 5, highlight->text, -1, NULL) != SQLITE_OK || sqlite3_step(stmt) != SQLITE_DONE) {
    girara_error("Failed to add highlight.");
    sqlite3_exec(priv->session, "ROLLBACK;", NULL, 0, NULL);
    return false;
  }

  g_autoptr(sqlite3_stmt) del_stmt = prepare_statement(priv->session, SQL_HIGHLIGHT_RECT_DELETE);
  if (del_stmt == NULL || sqlite3_bind_text(del_stmt, 1, file, -1, NULL) != SQLITE_OK ||
      sqlite3_bind_text(del_stmt, 2, highlight->id, -1, NULL) != SQLITE_OK || sqlite3_step(del_stmt) != SQLITE_DONE) {
    girara_error("Failed to clear old highlight rectangles.");
    sqlite3_exec(priv->session, "ROLLBACK;", NULL, 0, NULL);
    return false;
  }

  bool status = true;
  for (size_t idx = 0; idx != girara_list_size(highlight->rectangles) && status; ++idx) {
    zathura_rectangle_t* rect         = girara_list_nth(highlight->rectangles, idx);
    g_autoptr(sqlite3_stmt) rect_stmt = prepare_statement(priv->session, SQL_HIGHLIGHT_RECT_ADD);
    if (rect_stmt == NULL || sqlite3_bind_text(rect_stmt, 1, file, -1, NULL) != SQLITE_OK ||
        sqlite3_bind_text(rect_stmt, 2, highlight->id, -1, NULL) != SQLITE_OK ||
        sqlite3_bind_double(rect_stmt, 3, rect->x1) != SQLITE_OK ||
        sqlite3_bind_double(rect_stmt, 4, rect->y1) != SQLITE_OK ||
        sqlite3_bind_double(rect_stmt, 5, rect->x2) != SQLITE_OK ||
        sqlite3_bind_double(rect_stmt, 6, rect->y2) != SQLITE_OK || sqlite3_step(rect_stmt) != SQLITE_DONE) {
      girara_error("Failed to add highlight rectangle.");
      status = false;
    }
  }

  if (status == false) {
    sqlite3_exec(priv->session, "ROLLBACK;", NULL, 0, NULL);
    return false;
  }

  sqlite3_exec(priv->session, "COMMIT;", NULL, 0, NULL);
  return true;
}

static bool sqlite_remove_highlight(zathura_database_t* db, const char* file, const char* id) {
  ZathuraSQLDatabase* sqldb       = ZATHURA_SQLDATABASE(db);
  ZathuraSQLDatabasePrivate* priv = zathura_sqldatabase_get_instance_private(sqldb);

  static const char SQL_HIGHLIGHT_DELETE[]      = "DELETE FROM highlights WHERE file = ? AND id = ?;";
  static const char SQL_HIGHLIGHT_RECT_DELETE[] = "DELETE FROM highlight_rects WHERE file = ? AND highlight_id = ?;";

  g_autoptr(sqlite3_stmt) stmt = prepare_statement(priv->session, SQL_HIGHLIGHT_DELETE);
  if (stmt == NULL || sqlite3_bind_text(stmt, 1, file, -1, NULL) != SQLITE_OK ||
      sqlite3_bind_text(stmt, 2, id, -1, NULL) != SQLITE_OK || sqlite3_step(stmt) != SQLITE_DONE) {
    return false;
  }

  g_autoptr(sqlite3_stmt) rect_stmt = prepare_statement(priv->session, SQL_HIGHLIGHT_RECT_DELETE);
  if (rect_stmt == NULL || sqlite3_bind_text(rect_stmt, 1, file, -1, NULL) != SQLITE_OK ||
      sqlite3_bind_text(rect_stmt, 2, id, -1, NULL) != SQLITE_OK || sqlite3_step(rect_stmt) != SQLITE_DONE) {
    return false;
  }

  return true;
}

static void sqlite_discard_highlight(zathura_highlight_t* highlight) {
  girara_warning("Discarding highlight %s: no rectangles.", highlight->id);
  g_free(highlight->id);
  g_free(highlight->text);
  girara_list_free(highlight->rectangles);
  g_free(highlight);
}

static bool sqlite_load_highlights(zathura_database_t* db, const char* file, girara_list_t* target_list) {
  ZathuraSQLDatabase* sqldb       = ZATHURA_SQLDATABASE(db);
  ZathuraSQLDatabasePrivate* priv = zathura_sqldatabase_get_instance_private(sqldb);

  /* single query (highlights left-joined with their rectangles, ordered so
   * that one highlight's rectangles are contiguous) instead of one extra
   * round trip per highlight */
  static const char SQL_HIGHLIGHT_SELECT[] =
      "SELECT h.id, h.page, h.color, h.text, r.x1, r.y1, r.x2, r.y2 FROM highlights h "
      "LEFT JOIN highlight_rects r ON r.file = h.file AND r.highlight_id = h.id "
      "WHERE h.file = ? ORDER BY h.id, r.rowid;";

  g_autoptr(sqlite3_stmt) stmt = prepare_statement(priv->session, SQL_HIGHLIGHT_SELECT);
  if (stmt == NULL) {
    return false;
  }

  if (sqlite3_bind_text(stmt, 1, file, -1, NULL) != SQLITE_OK) {
    girara_error("Failed to bind arguments.");
    return false;
  }

  zathura_highlight_t* highlight = NULL;
  int res                        = SQLITE_DONE;
  while ((res = sqlite3_step(stmt)) == SQLITE_ROW) {
    const char* id = (const char*)sqlite3_column_text(stmt, 0);

    if (highlight == NULL || g_strcmp0(highlight->id, id) != 0) {
      if (highlight != NULL) {
        if (girara_list_size(highlight->rectangles) == 0) {
          sqlite_discard_highlight(highlight);
        } else {
          girara_list_append(target_list, highlight);
        }
      }

      highlight = g_try_malloc0(sizeof(zathura_highlight_t));
      if (highlight == NULL) {
        continue;
      }

      highlight->id            = g_strdup(id);
      highlight->page          = sqlite3_column_int(stmt, 1);
      const char* color_string = (const char*)sqlite3_column_text(stmt, 2);
      if (color_string == NULL || parse_color(&highlight->color, color_string) == false) {
        girara_warning("Failed to parse color for highlight %s.", highlight->id);
      }
      highlight->text       = sqlite3_column_text_dup(stmt, 3);
      highlight->rectangles = girara_list_new_with_free(g_free);
    }

    if (sqlite3_column_type(stmt, 4) != SQLITE_NULL) {
      zathura_rectangle_t* rect = g_try_malloc0(sizeof(zathura_rectangle_t));
      if (rect != NULL) {
        rect->x1 = sqlite3_column_double(stmt, 4);
        rect->y1 = sqlite3_column_double(stmt, 5);
        rect->x2 = sqlite3_column_double(stmt, 6);
        rect->y2 = sqlite3_column_double(stmt, 7);
        girara_list_append(highlight->rectangles, rect);
      }
    }
  }

  if (highlight != NULL) {
    if (girara_list_size(highlight->rectangles) == 0) {
      sqlite_discard_highlight(highlight);
    } else {
      girara_list_append(target_list, highlight);
    }
  }

  return res == SQLITE_DONE;
}

static bool sqlite_save_jumplist(zathura_database_t* db, const char* file, girara_list_t* jumplist) {
  g_return_val_if_fail(db != NULL && file != NULL && jumplist != NULL, false);

  static const char SQL_INSERT_JUMP[] =
      "INSERT INTO jumplist (file, page, hadj_ratio, vadj_ratio) VALUES (?, ?, ?, ?);";
  static const char SQL_REMOVE_JUMPLIST[] = "DELETE FROM jumplist WHERE file = ?;";

  if (girara_list_size(jumplist) == 0) {
    return true;
  }

  ZathuraSQLDatabase* sqldb       = ZATHURA_SQLDATABASE(db);
  ZathuraSQLDatabasePrivate* priv = zathura_sqldatabase_get_instance_private(sqldb);

  if (sqlite3_exec(priv->session, "BEGIN;", NULL, 0, NULL) != SQLITE_OK) {
    return false;
  }

  g_autoptr(sqlite3_stmt) stmt = prepare_statement(priv->session, SQL_REMOVE_JUMPLIST);

  if (stmt == NULL) {
    sqlite3_exec(priv->session, "ROLLBACK;", NULL, 0, NULL);
    return false;
  }

  if (sqlite3_bind_text(stmt, 1, file, -1, NULL) != SQLITE_OK) {
    sqlite3_exec(priv->session, "ROLLBACK;", NULL, 0, NULL);
    girara_error("Failed to bind arguments.");
    return false;
  }

  if (sqlite3_step(stmt) != SQLITE_DONE) {
    sqlite3_exec(priv->session, "ROLLBACK;", NULL, 0, NULL);
    return false;
  }

  bool status = true;
  for (size_t idx = 0; idx != girara_list_size(jumplist) && status; ++idx) {
    zathura_jump_t* jump               = girara_list_nth(jumplist, idx);
    g_autoptr(sqlite3_stmt) inner_stmt = prepare_statement(priv->session, SQL_INSERT_JUMP);
    if (inner_stmt == NULL) {
      status = false;
      break;
    }

    if (sqlite3_bind_text(inner_stmt, 1, file, -1, NULL) != SQLITE_OK ||
        sqlite3_bind_int(inner_stmt, 2, jump->page) != SQLITE_OK ||
        sqlite3_bind_double(inner_stmt, 3, jump->x) != SQLITE_OK ||
        sqlite3_bind_double(inner_stmt, 4, jump->y) != SQLITE_OK) {
      girara_error("Failed to bind arguments.");
      status = false;
      break;
    }

    if (sqlite3_step(inner_stmt) != SQLITE_DONE) {
      status = false;
    }
  }

  if (status == false) {
    sqlite3_exec(priv->session, "ROLLBACK;", NULL, 0, NULL);
    return false;
  } else {
    return sqlite_commit(priv->session);
  }
}

static girara_list_t* sqlite_load_jumplist(zathura_database_t* db, const char* file) {
  g_return_val_if_fail(db != NULL && file != NULL, NULL);

  static const char SQL_GET_JUMPLIST[] =
      "SELECT hadj_ratio, vadj_ratio, page FROM jumplist WHERE file = ? ORDER BY id ASC;";

  ZathuraSQLDatabase* sqldb       = ZATHURA_SQLDATABASE(db);
  ZathuraSQLDatabasePrivate* priv = zathura_sqldatabase_get_instance_private(sqldb);

  g_autoptr(sqlite3_stmt) stmt = prepare_statement(priv->session, SQL_GET_JUMPLIST);
  if (stmt == NULL) {
    return NULL;
  }

  if (sqlite3_bind_text(stmt, 1, file, -1, NULL) != SQLITE_OK) {
    girara_error("Failed to bind arguments.");

    return NULL;
  }

  girara_list_t* jumplist = girara_list_new_with_free(g_free);
  if (jumplist == NULL) {
    return NULL;
  }

  int res = 0;
  while ((res = sqlite3_step(stmt)) == SQLITE_ROW) {
    zathura_jump_t* jump = g_try_malloc0(sizeof(zathura_jump_t));
    if (jump == NULL) {
      continue;
    }

    jump->x    = sqlite3_column_double(stmt, 0);
    jump->y    = sqlite3_column_double(stmt, 1);
    jump->page = sqlite3_column_int(stmt, 2);
    girara_list_append(jumplist, jump);
  }

  if (res != SQLITE_DONE) {
    girara_list_free(jumplist);

    return NULL;
  }

  return jumplist;
}

static bool sqlite_save_quickmarks(zathura_database_t* db, const char* file, girara_list_t* quickmarks) {
  g_return_val_if_fail(db != NULL && file != NULL && quickmarks != NULL, false);

  static const char SQL_INSERT_MARK[] =
      "INSERT INTO quickmarks (file, key, x, y, page, zoom) VALUES (?, ?, ?, ?, ?, ?);";
  static const char SQL_REMOVE_QUICKMARKS[] = "DELETE FROM quickmarks WHERE file = ?;";

  ZathuraSQLDatabase* sqldb       = ZATHURA_SQLDATABASE(db);
  ZathuraSQLDatabasePrivate* priv = zathura_sqldatabase_get_instance_private(sqldb);

  if (sqlite3_exec(priv->session, "BEGIN;", NULL, 0, NULL) != SQLITE_OK) {
    return false;
  }

  g_autoptr(sqlite3_stmt) stmt = prepare_statement(priv->session, SQL_REMOVE_QUICKMARKS);
  if (stmt == NULL) {
    sqlite3_exec(priv->session, "ROLLBACK;", NULL, 0, NULL);
    return false;
  }

  if (sqlite3_bind_text(stmt, 1, file, -1, NULL) != SQLITE_OK) {
    sqlite3_exec(priv->session, "ROLLBACK;", NULL, 0, NULL);
    girara_error("Failed to bind arguments.");
    return false;
  }

  if (sqlite3_step(stmt) != SQLITE_DONE) {
    sqlite3_exec(priv->session, "ROLLBACK;", NULL, 0, NULL);
    return false;
  }

  if (girara_list_size(quickmarks) == 0) {
    return sqlite_commit(priv->session);
  }

  bool status = true;
  for (size_t idx = 0; idx != girara_list_size(quickmarks) && status; ++idx) {
    zathura_mark_t* mark               = girara_list_nth(quickmarks, idx);
    g_autoptr(sqlite3_stmt) inner_stmt = prepare_statement(priv->session, SQL_INSERT_MARK);
    if (inner_stmt == NULL) {
      status = false;
      break;
    }

    if (sqlite3_bind_text(inner_stmt, 1, file, -1, NULL) != SQLITE_OK ||
        sqlite3_bind_int(inner_stmt, 2, mark->key) != SQLITE_OK ||
        sqlite3_bind_double(inner_stmt, 3, mark->position_x) != SQLITE_OK ||
        sqlite3_bind_double(inner_stmt, 4, mark->position_y) != SQLITE_OK ||
        sqlite3_bind_int(inner_stmt, 5, mark->page) != SQLITE_OK ||
        sqlite3_bind_double(inner_stmt, 6, mark->zoom) != SQLITE_OK) {
      girara_error("Failed to bind arguments.");
      status = false;
      break;
    }

    if (sqlite3_step(inner_stmt) != SQLITE_DONE) {
      status = false;
    }
  }

  if (status == false) {
    sqlite3_exec(priv->session, "ROLLBACK;", NULL, 0, NULL);
    return false;
  }
  return sqlite_commit(priv->session);
}

static girara_list_t* sqlite_load_quickmarks(zathura_database_t* db, const char* file) {
  g_return_val_if_fail(db != NULL && file != NULL, NULL);

  static const char SQL_GET_QUICKMARKS[] =
      "SELECT key, x, y, page, zoom FROM quickmarks WHERE file = ? ORDER BY key ASC;";

  ZathuraSQLDatabase* sqldb       = ZATHURA_SQLDATABASE(db);
  ZathuraSQLDatabasePrivate* priv = zathura_sqldatabase_get_instance_private(sqldb);

  g_autoptr(sqlite3_stmt) stmt = prepare_statement(priv->session, SQL_GET_QUICKMARKS);
  if (stmt == NULL) {
    return NULL;
  }

  if (sqlite3_bind_text(stmt, 1, file, -1, NULL) != SQLITE_OK) {
    girara_error("Failed to bind arguments.");

    return NULL;
  }

  girara_list_t* quickmarks = girara_list_new_with_free(g_free);
  if (quickmarks == NULL) {
    return NULL;
  }

  int res = 0;
  while ((res = sqlite3_step(stmt)) == SQLITE_ROW) {
    zathura_mark_t* mark = g_try_malloc0(sizeof(zathura_mark_t));
    if (mark == NULL) {
      continue;
    }

    mark->key        = sqlite3_column_int(stmt, 0);
    mark->position_x = sqlite3_column_double(stmt, 1);
    mark->position_y = sqlite3_column_double(stmt, 2);
    mark->page       = sqlite3_column_int(stmt, 3);
    mark->zoom       = sqlite3_column_double(stmt, 4);
    girara_list_append(quickmarks, mark);
  }

  if (res != SQLITE_DONE) {
    girara_list_free(quickmarks);

    return NULL;
  }

  return quickmarks;
}

static bool sqlite_set_fileinfo(zathura_database_t* db, const char* file, const uint8_t* hash,
                                zathura_fileinfo_t* file_info) {
  g_return_val_if_fail(hash != NULL, false);

  ZathuraSQLDatabase* sqldb       = ZATHURA_SQLDATABASE(db);
  ZathuraSQLDatabasePrivate* priv = zathura_sqldatabase_get_instance_private(sqldb);

  static const char SQL_FILEINFO_SET[] =
      "REPLACE INTO fileinfo (file, page, offset, zoom, rotation, pages_per_row, first_page_column, position_x, "
      "position_y, time, page_right_to_left, hash) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, DATETIME('now'), ?, ?);";

  g_autoptr(sqlite3_stmt) stmt = prepare_statement(priv->session, SQL_FILEINFO_SET);
  if (stmt == NULL) {
    return false;
  }

  if (sqlite3_bind_text(stmt, 1, file, -1, SQLITE_STATIC) != SQLITE_OK ||
      sqlite3_bind_int(stmt, 2, file_info->current_page) != SQLITE_OK ||
      sqlite3_bind_int(stmt, 3, file_info->page_offset) != SQLITE_OK ||
      sqlite3_bind_double(stmt, 4, file_info->zoom) != SQLITE_OK ||
      sqlite3_bind_int(stmt, 5, file_info->rotation) != SQLITE_OK ||
      sqlite3_bind_int(stmt, 6, file_info->pages_per_row) != SQLITE_OK ||
      sqlite3_bind_text(stmt, 7, file_info->first_page_column_list, -1, SQLITE_STATIC) != SQLITE_OK ||
      sqlite3_bind_double(stmt, 8, file_info->position_x) != SQLITE_OK ||
      sqlite3_bind_double(stmt, 9, file_info->position_y) != SQLITE_OK ||
      sqlite3_bind_int(stmt, 10, file_info->page_right_to_left) != SQLITE_OK ||
      sqlite3_bind_blob(stmt, 11, hash, DOCUMENT_DIGEST_SIZE, SQLITE_STATIC) != SQLITE_OK) {
    girara_error("Failed to bind arguments.");
    return false;
  }

  return (sqlite3_step(stmt) == SQLITE_DONE) ? true : false;
}

static bool sqlite_get_fileinfo(zathura_database_t* db, const char* file, const uint8_t* hash,
                                zathura_fileinfo_t* file_info) {
  g_return_val_if_fail(hash != NULL, false);

  ZathuraSQLDatabase* sqldb       = ZATHURA_SQLDATABASE(db);
  ZathuraSQLDatabasePrivate* priv = zathura_sqldatabase_get_instance_private(sqldb);

  static const char SQL_FILEINFO_GET[] =
      "SELECT page, offset, zoom, rotation, pages_per_row, first_page_column, position_x, position_y, "
      "page_right_to_left FROM fileinfo WHERE file = ? OR hash = ? ORDER BY time DESC LIMIT 1;";

  g_autoptr(sqlite3_stmt) stmt = prepare_statement(priv->session, SQL_FILEINFO_GET);
  if (stmt == NULL) {
    return false;
  }

  if (sqlite3_bind_text(stmt, 1, file, -1, SQLITE_STATIC) != SQLITE_OK ||
      sqlite3_bind_blob(stmt, 2, hash, DOCUMENT_DIGEST_SIZE, SQLITE_STATIC) != SQLITE_OK) {
    girara_error("Failed to bind arguments.");
    return false;
  }

  if (sqlite3_step(stmt) != SQLITE_ROW) {
    girara_debug("No info for file %s available.", file);
    return false;
  }

  file_info->current_page           = sqlite3_column_int(stmt, 0);
  file_info->page_offset            = sqlite3_column_int(stmt, 1);
  file_info->zoom                   = sqlite3_column_double(stmt, 2);
  file_info->rotation               = sqlite3_column_int(stmt, 3);
  file_info->pages_per_row          = sqlite3_column_int(stmt, 4);
  file_info->first_page_column_list = sqlite3_column_text_dup(stmt, 5);
  file_info->position_x             = sqlite3_column_double(stmt, 6);
  file_info->position_y             = sqlite3_column_double(stmt, 7);
  file_info->page_right_to_left     = sqlite3_column_int(stmt, 8) != 0;

  return true;
}

static void sqlite_io_append(GiraraInputHistoryIO* db, const char* input) {
  static const char SQL_HISTORY_SET[] = "REPLACE INTO history (line, time) VALUES (?, DATETIME('now'));";

  ZathuraSQLDatabase* sqldb       = ZATHURA_SQLDATABASE(db);
  ZathuraSQLDatabasePrivate* priv = zathura_sqldatabase_get_instance_private(sqldb);

  g_autoptr(sqlite3_stmt) stmt = prepare_statement(priv->session, SQL_HISTORY_SET);
  if (stmt == NULL) {
    return;
  }

  if (sqlite3_bind_text(stmt, 1, input, -1, NULL) != SQLITE_OK) {
    girara_error("Failed to bind arguments.");
    return;
  }

  sqlite3_step(stmt);
}

static girara_list_t* sqlite_io_read(GiraraInputHistoryIO* db) {
  static const char SQL_HISTORY_GET[] = "SELECT line FROM history ORDER BY time";

  ZathuraSQLDatabase* sqldb       = ZATHURA_SQLDATABASE(db);
  ZathuraSQLDatabasePrivate* priv = zathura_sqldatabase_get_instance_private(sqldb);

  g_autoptr(sqlite3_stmt) stmt = prepare_statement(priv->session, SQL_HISTORY_GET);
  if (stmt == NULL) {
    return NULL;
  }

  girara_list_t* list = girara_list_new_with_free(g_free);
  if (list == NULL) {
    return NULL;
  }

  while (sqlite3_step(stmt) == SQLITE_ROW) {
    girara_list_append(list, sqlite3_column_text_dup(stmt, 0));
  }

  return list;
}

static girara_list_t* sqlite_get_recent_files(zathura_database_t* db, int max, const char* basepath) {
  static const char SQL_HISTORY_GET[] = "SELECT file FROM fileinfo ORDER BY time DESC LIMIT ?";
  static const char SQL_HISTORY_GET_WITH_BASEPATH[] =
      "SELECT file FROM fileinfo WHERE file LIKE ? || '%' ORDER BY time DESC LIMIT ?";

  ZathuraSQLDatabase* sqldb       = ZATHURA_SQLDATABASE(db);
  ZathuraSQLDatabasePrivate* priv = zathura_sqldatabase_get_instance_private(sqldb);

  g_autoptr(sqlite3_stmt) stmt =
      prepare_statement(priv->session, basepath == NULL ? SQL_HISTORY_GET : SQL_HISTORY_GET_WITH_BASEPATH);
  if (stmt == NULL) {
    return NULL;
  }

  if (max < 0) {
    max = INT_MAX;
  }

  bool failed = false;
  if (basepath != NULL) {
    failed = sqlite3_bind_int(stmt, 2, max) != SQLITE_OK || sqlite3_bind_text(stmt, 1, basepath, -1, NULL) != SQLITE_OK;
  } else {
    failed = sqlite3_bind_int(stmt, 1, max) != SQLITE_OK;
  }

  if (failed == true) {
    girara_error("Failed to bind arguments.");
    return NULL;
  }

  girara_list_t* list = girara_list_new_with_free(g_free);
  if (list == NULL) {
    return NULL;
  }

  while (sqlite3_step(stmt) == SQLITE_ROW) {
    girara_list_append(list, sqlite3_column_text_dup(stmt, 0));
  }

  return list;
}

static bool supports_hash_queries(zathura_database_t* GIRARA_UNUSED(db)) {
  return true;
}

static void zathura_database_interface_init(ZathuraDatabaseInterface* iface) {
  /* initialize interface */
  iface->add_bookmark          = sqlite_add_bookmark;
  iface->remove_bookmark       = sqlite_remove_bookmark;
  iface->load_bookmarks        = sqlite_load_bookmarks;
  iface->add_highlight         = sqlite_add_highlight;
  iface->remove_highlight      = sqlite_remove_highlight;
  iface->load_highlights       = sqlite_load_highlights;
  iface->load_jumplist         = sqlite_load_jumplist;
  iface->save_jumplist         = sqlite_save_jumplist;
  iface->set_fileinfo          = sqlite_set_fileinfo;
  iface->get_fileinfo          = sqlite_get_fileinfo;
  iface->get_recent_files      = sqlite_get_recent_files;
  iface->load_quickmarks       = sqlite_load_quickmarks;
  iface->save_quickmarks       = sqlite_save_quickmarks;
  iface->supports_hash_queries = supports_hash_queries;
}

static void io_interface_init(GiraraInputHistoryIOInterface* iface) {
  /* initialize interface */
  iface->append = sqlite_io_append;
  iface->read   = sqlite_io_read;
}

static void zathura_sqldatabase_class_init(ZathuraSQLDatabaseClass* class) {
  /* override methods */
  GObjectClass* object_class = G_OBJECT_CLASS(class);
  object_class->finalize     = sqlite_finalize;
  object_class->set_property = sqlite_set_property;

  g_object_class_install_property(
      object_class, PROP_PATH,
      g_param_spec_string("path", "path", "path to the database", NULL,
                          G_PARAM_WRITABLE | G_PARAM_CONSTRUCT_ONLY | G_PARAM_STATIC_STRINGS));
}

static void zathura_sqldatabase_init(ZathuraSQLDatabase* db) {
  ZathuraSQLDatabasePrivate* priv = zathura_sqldatabase_get_instance_private(db);
  priv->session                   = NULL;
}
