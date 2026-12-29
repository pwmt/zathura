/* SPDX-License-Identifier: Zlib */

#include "file-monitor-glib.h"

#include <girara/log.h>
#include <gio/gio.h>
#include <stdlib.h>

#include "macros.h"

struct zathura_glibfilemonitor_s {
  ZathuraFileMonitor parent;
  GFileMonitor* monitor;        /**< File monitor */
  GFileMonitor* target_monitor; /**< Monitor of the file that a link leads to */
  char* target;                 /**< File that a link leads to */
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

static GFileMonitor* monitor_new(ZathuraFileMonitor* file_monitor, const char* path, GFileMonitorFlags flags) {
  g_autoptr(GFile) file = g_file_new_for_path(path);
  GFileMonitor* monitor = g_file_monitor_file(file, flags, NULL, NULL);
  if (monitor != NULL) {
    g_signal_connect_object(monitor, "changed", G_CALLBACK(file_changed), file_monitor, 0);
  }
  return monitor;
}

static void start(ZathuraFileMonitor* file_monitor) {
  ZathuraGLibFileMonitor* glib_file_monitor = ZATHURA_GLIBFILEMONITOR(file_monitor);

  const char* file_path = zathura_filemonitor_get_filepath(file_monitor);
  const bool is_link    = g_file_test(file_path, G_FILE_TEST_IS_SYMLINK);

  /* install file monitor */
  glib_file_monitor->monitor =
      monitor_new(file_monitor, file_path, is_link ? G_FILE_MONITOR_NONE : G_FILE_MONITOR_WATCH_HARD_LINKS);

#ifdef G_OS_UNIX
  if (is_link) {
    /* keep the last target while it is missing */
    char* target = realpath(file_path, NULL);
    if (target != NULL) {
      free(glib_file_monitor->target);
      glib_file_monitor->target = target;
    }
    if (glib_file_monitor->target != NULL) {
      glib_file_monitor->target_monitor =
          monitor_new(file_monitor, glib_file_monitor->target, G_FILE_MONITOR_WATCH_HARD_LINKS);
    }
  }
#endif
}

static void clear_monitor(GFileMonitor** monitor) {
  if (*monitor != NULL) {
    g_file_monitor_cancel(*monitor);
  }
  g_clear_object(monitor);
}

static void stop(ZathuraFileMonitor* file_monitor) {
  ZathuraGLibFileMonitor* glib_file_monitor = ZATHURA_GLIBFILEMONITOR(file_monitor);

  clear_monitor(&glib_file_monitor->monitor);
  clear_monitor(&glib_file_monitor->target_monitor);
}

static void dispose(GObject* object) {
  stop(ZATHURA_FILEMONITOR(object));

  G_OBJECT_CLASS(zathura_glibfilemonitor_parent_class)->dispose(object);
}

static void finalize(GObject* object) {
  free(ZATHURA_GLIBFILEMONITOR(object)->target);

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
  glibfilemonitor->monitor        = NULL;
  glibfilemonitor->target_monitor = NULL;
  glibfilemonitor->target         = NULL;
}
