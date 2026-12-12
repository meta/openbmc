ccid_test_deps = [gtest_dep, record_dep, cxlmi_dep, phosphor_dbus_dep,
                  phosphor_log_dep, sdbusplus_dep]

# The ccid sources under test, built once and linked into every test.
ccid_test_common = static_library(
  'ccid_test_common',
  ['../dbus/EventLogger.cpp'],
  include_directories: include_directories('..', '../..'),
  dependencies: [record_dep, phosphor_dbus_dep, phosphor_log_dep,
                 sdbusplus_dep],
)

ccid_test_common_dep = declare_dependency(
  link_whole: ccid_test_common,
  include_directories: include_directories('..', '../..'),
)

# cxlmi_test:        the libcxlmi helpers (record conversion, return codes)
# event_logger_test: record -> event choice in EventLogger.cpp
tests = ['cxlmi_test', 'event_logger_test']

foreach t : tests
  test(t, executable(t, t + '.cpp',
                     dependencies: [ccid_test_deps, ccid_test_common_dep],
                     implicit_include_directories: false))
endforeach
