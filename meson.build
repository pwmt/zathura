# SPDX-License-Identifier: Zlib

project('zathura', 'c',
  version: '2026.12.22',
  meson_version: '>=1.5',
  default_options: ['c_std=c23', 'warning_level=3'],
)

version = meson.project_version()
version_array = version.split('.')

# Rules for plugin API and ABI (non-exhaustive):
# * zathura_plugin_function_t: If functions are added or removed or their
#   signature changes, bump both ABI and API.
# * zathura_plugin_definition_t: If the struct changes in an ABI-incompatible
#   way, bump the ABI.
plugin_api_version = '9'
plugin_abi_version = '10'

conf_data = configuration_data()
conf_data.set('ZVMAJOR', version_array[0])
conf_data.set('ZVMINOR', version_array[1])
conf_data.set('ZVREV', version_array[2])
conf_data.set('ZVFULL', version)
conf_data.set('ZVAPI', plugin_api_version)
conf_data.set('ZVABI', plugin_abi_version)

cc = meson.get_compiler('c')

prefix = get_option('prefix')
localedir = get_option('localedir')
datadir = get_option('datadir')
metainfodir = join_paths(datadir, 'metainfo')
desktopdir = join_paths(datadir, 'applications')
dbusinterfacesdir = join_paths(datadir, 'dbus-1', 'interfaces')
plugindir = join_paths(get_option('libdir'), 'zathura')
sysconfdir = get_option('sysconfdir')
if not sysconfdir.startswith('/')
  sysconfdir = join_paths(prefix, sysconfdir)
endif

# required attributes
cc.compiles('''#if !__has_attribute(cleanup)
#error attribute cleanup not supported
#endif''', name: '__attribute__(cleanup)', required: true)

# required dependencies
libm = cc.find_library('m', required: false)
girara = dependency('girara', version: '>=2026.07.07')
glib = dependency('glib-2.0', version: '>=2.84')
gio = dependency('gio-unix-2.0', version: '>=2.84', required: host_machine.system() != 'windows')
gthread = dependency('gthread-2.0', version: '>=2.84')
gmodule = dependency('gmodule-no-export-2.0', version: '>=2.84')
gtk4 = dependency('gtk4', version: '>=4.18', include_type: 'system')
gtk4_wayland = dependency('gtk4-wayland', include_type: 'system', required: false)
json_glib = dependency('json-glib-1.0')
cairo = dependency('cairo')
magic = dependency('libmagic')
sqlite = dependency('sqlite3', version: '>=3.35.0')
xxhash = dependency('libxxhash')

build_dependencies = [libm, girara, glib, gio, gthread, gmodule, gtk4, gtk4_wayland, cairo, magic, json_glib, xxhash]

# defines
defines = [
  '-DGETTEXT_PACKAGE="org.pwmt.zathura"',
  '-DLOCALEDIR="@0@"'.format(join_paths(prefix, localedir)),
  '-DZATHURA_PLUGINDIR="@0@"'.format(join_paths(prefix, plugindir)),
  '-DSYSCONFDIR="@0@"'.format(sysconfdir),
  '-D_DEFAULT_SOURCE',
]
if get_option('manpages').allowed()
  defines += '-DWITH_MANPAGES'
endif

# compile flags
flags = [
  '-Werror=implicit-function-declaration',
  '-Werror=vla',
  '-Werror=int-conversion',
  '-Werror=maybe-uninitialized'
]
flags = cc.get_supported_arguments(flags)

# optional dependencies
synctex = dependency('synctex', version: '>=2', required: get_option('synctex'))
seccomp = dependency('libseccomp', required: get_option('seccomp'))
landlock = cc.check_header('linux/landlock.h', required: get_option('landlock'))
if landlock
  landlock = cc.has_member('struct landlock_ruleset_attr', 'scoped', args: ['-D_GNU_SOURCE'], prefix: ['#include <linux/landlock.h>'])
endif

if synctex.found()
  build_dependencies += synctex
  defines += '-DWITH_SYNCTEX'
endif

# generate version header file
version_header = configure_file(
  input: 'zathura/version.h.in',
  output: 'zathura-version.h',
  configuration: conf_data
)

include_directories = [
  include_directories('.')
]

subdir('data')
subdir('po')

# source files
sources = files(
  'girara-gtk/callbacks.c',
  'girara-gtk/commands.c',
  'girara-gtk/completion.c',
  'girara-gtk/config.c',
  'girara-gtk/dialog.c',
  'girara-gtk/inputbar.c',
  'girara-gtk/notification-area.c',
  'girara-gtk/session.c',
  'girara-gtk/settings.c',
  'girara-gtk/shortcuts.c',
  'girara-gtk/statusbar.c',
  'girara-gtk/utils.c',
  'zathura/adjustment.c',
  'zathura/bookmarks.c',
  'zathura/callbacks.c',
  'zathura/commands.c',
  'zathura/completion.c',
  'zathura/config.c',
  'zathura/content-type.c',
  'zathura/database.c',
  'zathura/database-null.c',
  'zathura/dbus-interface.c',
  'zathura/document.c',
  'zathura/document-widget.c',
  'zathura/file-monitor.c',
  'zathura/file-monitor-glib.c',
  'zathura/file-monitor-noop.c',
  'zathura/file-monitor-signal.c',
  'zathura/index-element-object.c',
  'zathura/jumplist.c',
  'zathura/links.c',
  'zathura/marks.c',
  'zathura/page.c',
  'zathura/page-widget.c',
  'zathura/plugin.c',
  'zathura/print.c',
  'zathura/render.c',
  'zathura/shortcuts.c',
  'zathura/synctex.c',
  'zathura/types.c',
  'zathura/utils.c',
  'zathura/visual.c',
  'zathura/zathura.c',
)
sources += zathura_resources

# header files to install
headers = files(
  'zathura/document.h',
  'zathura/links.h',
  'zathura/macros.h',
  'zathura/page.h',
  'zathura/plugin-api.h',
  'zathura/types.h',
)
headers += version_header

# zathura helper library
libzathura = static_library('zathura',
  sources + ['zathura/database-sqlite.c'],
  dependencies: build_dependencies + [sqlite],
  include_directories: include_directories,
  c_args: defines + flags,
  gnu_symbol_visibility: 'hidden',
)
libzathura_dep = declare_dependency(link_with: libzathura)

# zathura-sandbox executable
if seccomp.found() or landlock or target_machine.system() == 'openbsd'
  sandbox_sources = files()
  sandbox_defines = ['-DWITH_SANDBOX']
  sandbox_dependencies = []
  if seccomp.found()
    sandbox_defines += '-DWITH_SECCOMP'
    sandbox_dependencies += seccomp
    sandbox_sources += files('zathura/seccomp-filters.c')
  endif
  if landlock
    sandbox_defines += '-DWITH_LANDLOCK'
    sandbox_sources += files('zathura/landlock.c')
  endif
  if gtk4_wayland.found()
    wayland_protocols = dependency('wayland-protocols', version: '>=1.32', required: false)
    wayland_scanner = find_program('wayland-scanner', native: true, required: false)
    if not wayland_protocols.found() or not wayland_scanner.found()
      error('zathura-sandbox needs wayland-protocols (>= 1.32) and wayland-scanner')
    endif
    protocol = wayland_protocols.get_variable('pkgdatadir') / 'staging/security-context/security-context-v1.xml'
    sandbox_defines += '-DWITH_SECURITY_CONTEXT'
    sandbox_sources += files('zathura/security-context.c')
    foreach mode, output : {'client-header': 'client-protocol.h', 'private-code': 'protocol.c'}
      sandbox_sources += custom_target(
        input: protocol,
        output: 'security-context-v1-' + output,
        command: [wayland_scanner, mode, '@INPUT@', '@OUTPUT@'],
      )
    endforeach
  endif

  # zathura helper library
  libzathura_sandbox = static_library('zathura-sandbox',
    sources + sandbox_sources,
    dependencies: build_dependencies + sandbox_dependencies,
    include_directories: include_directories,
    c_args: defines + flags + sandbox_defines,
    gnu_symbol_visibility: 'hidden',
  )
  libzathura_sandbox_dep = declare_dependency(link_with: libzathura_sandbox)

  zathura_sandbox = executable(
    'zathura-sandbox',
    files('zathura/main.c'),
    dependencies: build_dependencies + [libzathura_sandbox_dep] + sandbox_dependencies,
    install: true,
    include_directories: include_directories,
    c_args: defines + sandbox_defines + flags,
    gnu_symbol_visibility: 'hidden',
    export_dynamic: true,
    win_subsystem: 'windows'
  )
endif

# zathura executable
zathura = executable(
  'zathura',
  files('zathura/main.c'),
  dependencies: build_dependencies + [libzathura_dep],
  install: true,
  include_directories: include_directories,
  c_args: defines + flags,
  gnu_symbol_visibility: 'hidden',
  export_dynamic: true,
  win_subsystem: 'windows'
)
install_headers(headers, subdir: 'zathura')

# pkg-config file
pkg = import('pkgconfig')
pkg.generate(
  name: 'zathura',
  description: 'document viewer - plugin API',
  url: 'https://pwmt.org/projects/zathura',
  version: version,
  requires: ['girara', 'cairo'],
  variables: [
    'apiversion=@0@'.format(plugin_api_version),
    'abiversion=@0@'.format(plugin_abi_version),
    'plugindir=${libdir}/zathura'
  ]
)

zathura_dependency = declare_dependency(link_with: zathura, include_directories: include_directories)

if get_option('manpages').allowed()
  subdir('doc')
endif
subdir('tests')
