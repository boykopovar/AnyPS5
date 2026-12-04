add_test_executable(agc_label_writers_tests
        tests/LabelWriters.cpp
        Execution/src/Driver/Synchronization/LabelWriters.cpp)
target_include_directories(agc_label_writers_tests PRIVATE ${LIBS_INCLUDE_DIR})
set_target_properties(agc_label_writers_tests PROPERTIES CXX_EXTENSIONS OFF)
configure_host_test_executable(agc_label_writers_tests)
add_test(NAME agc_label_writers COMMAND agc_label_writers_tests)
