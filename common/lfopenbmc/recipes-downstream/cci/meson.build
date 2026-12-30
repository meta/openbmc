project('ccid', 'cpp',
  default_options: ['warning_level=3', 'werror=true', 'cpp_std=c++23'],
  license: 'Apache-2.0',
  version: '0.1.0',
  meson_version: '>=1.1.1',
)

# libcxlmi is C: its headers use flexible array members, which -Wpedantic
# rejects in C++ unless they are system headers.
libcxlmi_dep      = dependency('libcxlmi', include_type: 'system')
nlohmann_json_dep = dependency('nlohmann_json', include_type: 'system')
phosphor_dbus_dep = dependency('phosphor-dbus-interfaces')
sdbusplus_dep    = dependency('sdbusplus')
phosphor_log_dep = dependency('phosphor-logging')
sdeventplus_dep  = dependency('sdeventplus')
stdplus_dep      = dependency('stdplus')
threads_dep      = dependency('threads')

# Event record decode (CXL r3.1 section 8.2.9.2.1), shared by ccid and
# ccitool. libcxlmi returns the records; it does not decode them.
record_lib = static_library(
  'cxl_record',
  files('record/types.cpp', 'record/event.cpp', 'record/record_handler.cpp'),
  include_directories: include_directories('.'),
)

record_dep = declare_dependency(
  include_directories: include_directories('.'),
  link_with: record_lib,
)

# libcxlmi helpers, shared by ccid and ccitool.
cxlmi_lib = static_library(
  'ccid_cxlmi',
  files('ccid/common/cxlmi.cpp'),
  include_directories: include_directories('.'),
  dependencies: [record_dep, libcxlmi_dep],
)

cxlmi_dep = declare_dependency(
  include_directories: include_directories('.'),
  link_with: cxlmi_lib,
  dependencies: [record_dep, libcxlmi_dep],
)

common_lib = static_library(
  'ccid_common',
  files('ccid/common/transport.cpp', 'ccid/common/utils.cpp'),
  include_directories: include_directories('.'),
  dependencies: [cxlmi_dep, sdeventplus_dep, phosphor_log_dep],
)

common_dep = declare_dependency(
  include_directories: include_directories('.'),
  link_with: common_lib,
  dependencies: [cxlmi_dep, sdeventplus_dep, phosphor_log_dep],
)

# CLI tool, sends commands with libcxlmi directly, without the daemon.
executable(
  'ccitool',
  files('ccitool/ccitool.cpp'),
  dependencies: [cxlmi_dep],
  install: true,
  install_dir: get_option('prefix') / get_option('bindir'),
)

# Unit tests (googletest), run on the build host with `meson test`.
# record/test also defines gtest_dep for ccid/test.
if not get_option('tests').disabled()
  subdir('record/test')
endif

# Event daemon
subdir('ccid')
