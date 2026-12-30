# Event daemon
executable(
  'ccid',
  files(
    'ccid.cpp',
    'dbus/DimmMap.hpp',
    'dbus/DimmMap.cpp',
    'dbus/EventLogger.hpp',
    'dbus/EventLogger.cpp',
    'requester/Handler.hpp',
    'requester/Handler.cpp',
    'requester/DeviceManager.cpp',
    'requester/EventHandler.cpp',
  ),
  include_directories: include_directories('..', '.'),
  dependencies: [common_dep, nlohmann_json_dep, phosphor_dbus_dep,
                 sdbusplus_dep, stdplus_dep, threads_dep],
  install: true,
  install_dir: get_option('prefix') / get_option('sbindir'),
)

if get_option('tests').allowed()
  subdir('test')
endif
