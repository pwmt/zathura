/* SPDX-License-Identifier: Zlib */

#include "file-monitor-glib.h"

#include <girara/log.h>
#include <gio/gio.h>
#include <string.h>

#include "macros.h"

/* links can lead in a circle */
#define MAX_LINKS 40

struct zathura_glibfilemonitor_s {
  ZathuraFileMonitor parent;
  GPtrArray* monitors; /**< Monitors of the file and of all links that lead to it */
};

G_DEFINE_TYPE(ZathuraGLibFileMonitor, zathura_glibfilemonitor, ZATHURA_TYPE_FILEMONITOR)

static void start(ZathuraFileMonitor* file_monitor);
static void stop(ZathuraFileMonitor* file_monitor);

static void file_changed(GFileMonitor* UNUSED(monitor), GFile* file, GFile* UNUSED(other_file), GFileMonitorEvent event,
                         gpointer user_data) {
  ZathuraFileMonitor* file_monitor = user_data;
  const bool replaced              = event == G_FILE_MONITOR_EVENT_CREATED || event == G_FILE_MONITOR_EVENT_DELETED;

  /* the old monitor stays on the replaced file */
  if (replaced) {
    stop(file_monitor);
    start(file_monitor);
  }

  if (event == G_FILE_MONITOR_EVENT_CHANGES_DONE_HINT ||
      (replaced && g_file_test(zathura_filemonitor_get_filepath(file_monitor), G_FILE_TEST_EXISTS))) {
    g_autofree char* uri = g_file_get_uri(file);
    girara_debug("received file-monitor event for %s", uri);

    g_signal_emit_by_name(file_monitor, "reload-file");
  }
}

static void remove_monitor(void* monitor) {
  /* cancel directly because the current event can still hold a reference */
  g_file_monitor_cancel(monitor);
  g_object_unref(monitor);
}

static void add_monitor(ZathuraFileMonitor* file_monitor, const char* path, GFileMonitorFlags flags) {
  g_autoptr(GFile) file = g_file_new_for_path(path);
  GFileMonitor* monitor = g_file_monitor_file(file, flags, NULL, NULL);
  if (monitor != NULL) {
    g_signal_connect_object(monitor, "changed", G_CALLBACK(file_changed), file_monitor, 0);
    g_ptr_array_add(ZATHURA_GLIBFILEMONITOR(file_monitor)->monitors, monitor);
  }
}

static void start(ZathuraFileMonitor* file_monitor) {
  g_autofree char* path = g_strdup(zathura_filemonitor_get_filepath(file_monitor));

  /* every directory in the path can be a link and a link can lead to other links */
  unsigned int links = 0;
  for (const char* end = path; end != NULL && links < MAX_LINKS;) {
    end = strchr(end + 1, G_DIR_SEPARATOR);

    g_autofree char* link   = end != NULL ? g_strndup(path, end - path) : g_strdup(path);
    g_autofree char* target = g_file_read_link(link, NULL);
    if (target != NULL) {
      add_monitor(file_monitor, link, G_FILE_MONITOR_NONE);

      /* continue with the path that the link leads to */
      g_autofree char* directory = g_path_is_absolute(target) ? g_strdup("") : g_path_get_dirname(link);
      char* target_path          = g_build_filename(directory, target, end, NULL);
      g_free(path);
      end = path = target_path;
      ++links;
    }
  }

  add_monitor(file_monitor, path, G_FILE_MONITOR_WATCH_HARD_LINKS);
}

static void stop(ZathuraFileMonitor* file_monitor) {
  g_ptr_array_set_size(ZATHURA_GLIBFILEMONITOR(file_monitor)->monitors, 0);
}

static void dispose(GObject* object) {
  stop(ZATHURA_FILEMONITOR(object));

  G_OBJECT_CLASS(zathura_glibfilemonitor_parent_class)->dispose(object);
}

static void finalize(GObject* object) {
  g_ptr_array_unref(ZATHURA_GLIBFILEMONITOR(object)->monitors);

  G_OBJECT_CLASS(zathura_glibfilemonitor_parent_class)->finalize(object);
}

static void zathura_glibfilemonitor_class_init(ZathuraGLibFileMonitorClass* class) {
  ZathuraFileMonitorClass* filemonitor_class = ZATHURA_FILEMONITOR_CLASS(class);
  filemonitor_class->start                   = start;
  filemonitor_class->stop                    = stop;

  GObjectClass* object_class = G_OBJECT_CLASS(class);
  object_class->dispose      = dispose;
  object_class->finalize     = finalize;
}

static void zathura_glibfilemonitor_init(ZathuraGLibFileMonitor* glibfilemonitor) {
  glibfilemonitor->monitors = g_ptr_array_new_with_free_func(remove_monitor);
}
