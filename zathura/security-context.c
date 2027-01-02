/* SPDX-License-Identifier: Zlib */

#include "security-context.h"

#include <errno.h>
#include <fcntl.h>
#include <gdk/wayland/gdkwayland.h>
#include <girara/log.h>
#include <girara/macros.h>
#include <glib-unix.h>
#include <glib/gstdio.h>
#include <gtk/gtk.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include "security-context-v1-client-protocol.h"

static void cb_global(void* data, struct wl_registry* registry, uint32_t name, const char* interface,
                      uint32_t GIRARA_UNUSED(version)) {
  struct wp_security_context_manager_v1** manager = data;
  if (g_strcmp0(interface, wp_security_context_manager_v1_interface.name) == 0) {
    *manager = wl_registry_bind(registry, name, &wp_security_context_manager_v1_interface, 1);
  }
}

static void cb_global_remove(void* GIRARA_UNUSED(data), struct wl_registry* GIRARA_UNUSED(registry),
                             uint32_t GIRARA_UNUSED(name)) {}

static const struct wl_registry_listener registry_listener = {
    .global        = cb_global,
    .global_remove = cb_global_remove,
};

/* the compositor restricts all connections to the socket and accepts them until the returned descriptor is closed */
static int create_socket(struct wl_display* display, struct wp_security_context_manager_v1* manager, const char* path) {
  struct sockaddr_un addr = {.sun_family = AF_UNIX};
  if (g_strlcpy(addr.sun_path, path, sizeof(addr.sun_path)) >= sizeof(addr.sun_path)) {
    errno = ENAMETOOLONG;
    return -1;
  }

  g_unlink(path);
  g_auto(GUnixPipe) close_pipe = G_UNIX_PIPE_INIT;
  g_autofd int listen_fd       = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  if (listen_fd < 0 || bind(listen_fd, (struct sockaddr*)&addr, sizeof(addr)) != 0 || listen(listen_fd, 1) != 0 ||
      !g_unix_pipe_open(&close_pipe, O_CLOEXEC, NULL)) {
    return -1;
  }

  struct wp_security_context_v1* context = wp_security_context_manager_v1_create_listener(
      manager, listen_fd, g_unix_pipe_get(&close_pipe, G_UNIX_PIPE_END_READ));
  wp_security_context_v1_set_sandbox_engine(context, "org.pwmt.zathura");
  wp_security_context_v1_set_app_id(context, "org.pwmt.zathura");
  wp_security_context_v1_commit(context);
  wp_security_context_v1_destroy(context);
  return wl_display_roundtrip(display) < 0 ? -1 : g_unix_pipe_steal(&close_pipe, G_UNIX_PIPE_END_WRITE);
}

/* returns -1 if the connection cannot be restricted */
static int restrict_connection(const char* path) {
  struct wl_display* display = wl_display_connect(NULL);
  if (display == NULL) {
    return -1;
  }

  struct wp_security_context_manager_v1* manager = NULL;
  struct wl_registry* registry                   = wl_display_get_registry(display);
  wl_registry_add_listener(registry, &registry_listener, &manager);
  wl_display_roundtrip(display);
  wl_registry_destroy(registry);

  int close_fd = -1;
  if (manager != NULL) {
    close_fd = create_socket(display, manager, path);
    if (close_fd < 0) {
      girara_error("Failed to restrict the Wayland connection: %s", g_strerror(errno));
      g_unlink(path);
    }
    wp_security_context_manager_v1_destroy(manager);
  }
  wl_display_disconnect(display);
  return close_fd;
}

static bool is_privileged(void) {
  static const char* const interfaces[] = {
      "zwp_virtual_keyboard_manager_v1", "zwlr_virtual_pointer_manager_v1",   "org_kde_kwin_fake_input",
      "zwlr_screencopy_manager_v1",      "ext_image_copy_capture_manager_v1", "zkde_screencast_unstable_v1",
  };

  GdkDisplay* display = gdk_display_get_default();
  for (size_t i = 0; GDK_IS_WAYLAND_DISPLAY(display) && i < G_N_ELEMENTS(interfaces); ++i) {
    if (gdk_wayland_display_query_registry(display, interfaces[i])) {
      return true;
    }
  }
  return false;
}

bool security_context_open_display(void) {
  g_autofree char* path = NULL;
  g_autofd int close_fd = -1;

  /* a connection inherited with WAYLAND_SOCKET can only be used once, leave it to GTK */
  const char* runtime_dir = g_getenv("XDG_RUNTIME_DIR");
  if (runtime_dir != NULL && g_getenv("WAYLAND_SOCKET") == NULL) {
    path     = g_strdup_printf("%s/zathura-sandbox-%d", runtime_dir, (int)getpid());
    close_fd = restrict_connection(path);
  }
  if (close_fd >= 0) {
    g_setenv("WAYLAND_DISPLAY", path, TRUE);
  }

  /* the socket is only needed until GTK is connected */
  const bool opened = gtk_init_check();
  if (close_fd >= 0) {
    g_unlink(path);
  }

  if (is_privileged()) {
    girara_warning("The Wayland compositor does not restrict zathura-sandbox with the security context protocol, "
                   "a sandbox escape is possible.");
  }
  return opened;
}
