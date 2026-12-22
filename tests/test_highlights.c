/* SPDX-License-Identifier: Zlib */

#include <girara/datastructures.h>
#include <glib/gstdio.h>

#include "database-sqlite.h"
#include "highlights.h"

static girara_list_t* make_rectangles(unsigned int count, double offset) {
  girara_list_t* rectangles = girara_list_new_with_free(g_free);
  for (unsigned int idx = 0; idx != count; ++idx) {
    zathura_rectangle_t* rect = g_new0(zathura_rectangle_t, 1);
    rect->x1                  = offset + idx;
    rect->y1                  = offset + 10 * idx;
    rect->x2                  = offset + idx + 100;
    rect->y2                  = offset + 10 * idx + 5;
    girara_list_append(rectangles, rect);
  }
  return rectangles;
}

static void test_database_roundtrip(void) {
  g_autofree char* dir  = g_dir_make_tmp("zathura-test-XXXXXX", NULL);
  g_autofree char* path = g_build_filename(dir, "test.sqlite", NULL);
  g_assert_nonnull(dir);

  zathura_database_t* db = zathura_sqldatabase_new(path);
  g_assert_nonnull(db);

  const GdkRGBA yellow = {.red = 1.0, .green = 1.0, .blue = 0.0, .alpha = 1.0};
  const GdkRGBA red    = {.red = 1.0, .green = 0.0, .blue = 0.0, .alpha = 0.5};

  girara_list_t* highlights = girara_list_new_with_free(zathura_highlight_free);
  /* rectangles are stored in order; more than 10 checks that idx sorts numerically */
  zathura_highlight_t* first  = zathura_highlight_new(NULL, 3, make_rectangles(12, 0.0), yellow, g_strdup("a & b"));
  zathura_highlight_t* second = zathura_highlight_new(NULL, 0, make_rectangles(1, 50.0), red, NULL);
  g_assert_nonnull(first);
  g_assert_nonnull(second);
  second->created = first->created + 1;
  girara_list_append(highlights, first);
  girara_list_append(highlights, second);

  g_assert_true(zathura_db_add_highlight(db, "/file.pdf", first));
  g_assert_true(zathura_db_add_highlight(db, "/file.pdf", second));
  /* adding again replaces the stored highlight instead of duplicating it */
  g_assert_true(zathura_db_add_highlight(db, "/file.pdf", first));

  g_autoptr(girara_list_t) loaded = girara_list_new_with_free(zathura_highlight_free);
  g_assert_true(zathura_db_load_highlights(db, "/file.pdf", loaded));
  g_assert_cmpuint(girara_list_size(loaded), ==, 2);

  for (size_t idx = 0; idx != 2; ++idx) {
    const zathura_highlight_t* expected = girara_list_nth(highlights, idx);
    const zathura_highlight_t* actual   = girara_list_nth(loaded, idx);
    g_assert_cmpstr(actual->id, ==, expected->id);
    g_assert_cmpuint(actual->page, ==, expected->page);
    g_assert_cmpstr(actual->text, ==, expected->text);
    g_assert_cmpint(actual->created, ==, expected->created);
    g_assert_true(gdk_rgba_equal(&actual->color, &expected->color));
    g_assert_cmpuint(girara_list_size(actual->rectangles), ==, girara_list_size(expected->rectangles));
    for (size_t ridx = 0; ridx != girara_list_size(expected->rectangles); ++ridx) {
      const zathura_rectangle_t* e = girara_list_nth(expected->rectangles, ridx);
      const zathura_rectangle_t* a = girara_list_nth(actual->rectangles, ridx);
      g_assert_cmpfloat(a->x1, ==, e->x1);
      g_assert_cmpfloat(a->y1, ==, e->y1);
      g_assert_cmpfloat(a->x2, ==, e->x2);
      g_assert_cmpfloat(a->y2, ==, e->y2);
    }
  }

  /* highlights of other files are not loaded */
  g_autoptr(girara_list_t) other = girara_list_new_with_free(zathura_highlight_free);
  g_assert_true(zathura_db_load_highlights(db, "/other.pdf", other));
  g_assert_cmpuint(girara_list_size(other), ==, 0);

  /* removing deletes the highlight and its rectangles, and leaves the others alone */
  g_assert_true(zathura_db_remove_highlight(db, "/file.pdf", first->id));
  girara_list_clear(loaded);
  g_assert_true(zathura_db_load_highlights(db, "/file.pdf", loaded));
  g_assert_cmpuint(girara_list_size(loaded), ==, 1);
  const zathura_highlight_t* remaining = girara_list_nth(loaded, 0);
  g_assert_cmpstr(remaining->id, ==, second->id);
  g_assert_cmpuint(girara_list_size(remaining->rectangles), ==, 1);

  /* a highlight added from another window (another connection) is kept when
   * this window adds its own */
  zathura_database_t* other_db = zathura_sqldatabase_new(path);
  g_assert_nonnull(other_db);
  zathura_highlight_t* third = zathura_highlight_new(NULL, 1, make_rectangles(2, 7.0), yellow, g_strdup("c"));
  g_assert_nonnull(third);
  third->created = second->created + 1;
  g_assert_true(zathura_db_add_highlight(other_db, "/file.pdf", third));
  g_assert_true(zathura_db_add_highlight(db, "/file.pdf", first));
  girara_list_clear(loaded);
  g_assert_true(zathura_db_load_highlights(db, "/file.pdf", loaded));
  g_assert_cmpuint(girara_list_size(loaded), ==, 3);
  zathura_highlight_free(third);
  g_object_unref(other_db);

  girara_list_free(highlights);
  g_object_unref(db);
  g_remove(path);
  g_rmdir(dir);
}

static void test_palette(void) {
  zathura_t zathura               = {0};
  zathura.highlights.palette      = g_array_new(FALSE, FALSE, sizeof(GdkRGBA));
  zathura.highlights.custom.alpha = -1.0;

  g_assert_true(zathura_highlights_set_palette(&zathura, ZATHURA_HIGHLIGHT_PALETTE_DEFAULT));
  g_assert_cmpuint(zathura.highlights.palette->len, ==, 3);

  /* invalid entries are skipped */
  g_assert_true(zathura_highlights_set_palette(&zathura, "#ff0000: nonsense :rgba(0,0,255,0.5)"));
  g_assert_cmpuint(zathura.highlights.palette->len, ==, 2);

  /* a palette without valid colors is rejected and leaves the palette unchanged */
  g_assert_false(zathura_highlights_set_palette(&zathura, "nonsense"));
  g_assert_false(zathura_highlights_set_palette(&zathura, ""));
  g_assert_cmpuint(zathura.highlights.palette->len, ==, 2);

  /* cycling wraps around and only includes the custom color once it is set */
  const GdkRGBA red = {.red = 1.0, .alpha = 1.0};
  GdkRGBA color     = zathura_highlight_get_active_color(&zathura);
  g_assert_true(gdk_rgba_equal(&color, &red));
  zathura_highlight_cycle_color(&zathura);
  zathura_highlight_cycle_color(&zathura);
  color = zathura_highlight_get_active_color(&zathura);
  g_assert_true(gdk_rgba_equal(&color, &red));

  const GdkRGBA custom = {.green = 1.0, .alpha = 1.0};
  zathura_highlight_set_custom_color(&zathura, custom);
  color = zathura_highlight_get_active_color(&zathura);
  g_assert_true(gdk_rgba_equal(&color, &custom));
  zathura_highlight_cycle_color(&zathura);
  color = zathura_highlight_get_active_color(&zathura);
  g_assert_true(gdk_rgba_equal(&color, &red));

  g_array_unref(zathura.highlights.palette);
}

int main(int argc, char* argv[]) {
  g_test_init(&argc, &argv, NULL);
  g_test_add_func("/highlights/database_roundtrip", test_database_roundtrip);
  g_test_add_func("/highlights/palette", test_palette);
  return g_test_run();
}
