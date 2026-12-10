gtest_dep = dependency('gtest', main: true, disabler: true, required: false)
gmock_dep = dependency('gmock', disabler: true, required: false)
if not gtest_dep.found() or not gmock_dep.found()
    gtest_proj = import('cmake').subproject('googletest', required: false)
    if gtest_proj.found()
        gtest_dep = declare_dependency(
            dependencies: [
                dependency('threads'),
                gtest_proj.dependency('gtest'),
                gtest_proj.dependency('gtest_main'),
            ],
        )
        gmock_dep = gtest_proj.dependency('gmock')
    else
        assert(
            not get_option('tests').enabled(),
            'Googletest is required if tests are enabled',
        )
    endif
endif

tests = {
    'async_http_client_tests': ['helper.cpp', 'async_http_client_tests.cpp'],
    'redfish_client_tests': ['redfish_client_tests.cpp', 'helper.cpp'],
    'log_service_handler_tests': ['log_service_handler_tests.cpp', 'helper.cpp'],
    'persist_map_tests': ['persist_map_tests.cpp'],
    'redfish_binding_tests': ['redfish_binding_tests.cpp'],
    'sensor_tests': ['sensor_tests.cpp'],
    'sensor_handler_tests': ['sensor_handler_tests.cpp', 'helper.cpp'],
    'update_service_handler_tests': [
        'update_service_handler_tests.cpp',
        'helper.cpp',
    ],
    'config_tests': ['config_tests.cpp'],
    'amc_events_tests': ['amc_events_tests.cpp'],
}

# Tests that start a fake xyz.openbmc_project.Logging service claim that
# well-known bus name, so they must not run alongside one another (or alongside
# anything else that does): committed entries would land in the wrong process.
serial_tests = ['amc_events_tests', 'log_service_handler_tests']

foreach name, sources : tests
    test(
        name,
        executable(
            'test-' + name,
            sources,
            dependencies: [gtest_dep, gmock_dep, base_deps],
            cpp_args: cpp_args,
            link_args: link_args,
            link_with: redfish_client_library,
            include_directories: ['../', '../include/'],
        ),
        is_parallel: name not in serial_tests,
    )
endforeach
