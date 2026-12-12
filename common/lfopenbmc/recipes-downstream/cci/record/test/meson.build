gtest_dep = dependency('gtest', main: true, disabler: true,
                       required: get_option('tests'), include_type: 'system')

# event_record_test:   typed decoders vs the CXL r3.1 tables (offsets)
# record_handler_test: decode_event_record() and the EventRecordHandlers
# msg_reader_test:     the private MsgReader cursor
foreach t : ['event_record_test', 'record_handler_test', 'msg_reader_test']
  test(t, executable(t, t + '.cpp',
                     dependencies: [gtest_dep, record_dep],
                     implicit_include_directories: false))
endforeach
