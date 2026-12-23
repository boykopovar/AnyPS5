add_test_executable(agc_thread_storage_exit_tests EXCLUDE_FROM_ALL tests/ThreadStorageExit.cpp Execution/src/ThreadStorage.cpp)
set_target_properties(agc_thread_storage_exit_tests PROPERTIES CXX_EXTENSIONS OFF)
configure_windows_unwind(agc_thread_storage_exit_tests)

if(BUILD_TESTING)
    set_target_properties(agc_thread_storage_exit_tests PROPERTIES EXCLUDE_FROM_ALL OFF)
    add_test(NAME agc_thread_storage_exit COMMAND agc_thread_storage_exit_tests)
    set_tests_properties(agc_thread_storage_exit PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 60)
endif()
