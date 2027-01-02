if(WIN32)
    add_test_executable(guest_copy_out_host_stack_windows_tests ${LIBS_INCLUDE_DIR}/tests/GuestCopyOutHostStackWindows.cpp)
    target_include_directories(guest_copy_out_host_stack_windows_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_copy_out_host_stack_windows_tests PRIVATE libc)
    configure_windows_unwind(guest_copy_out_host_stack_windows_tests)
    add_test(NAME guest_copy_out_host_stack_windows COMMAND guest_copy_out_host_stack_windows_tests)
    add_test(NAME guest_copy_out_host_stack_windows_write_log COMMAND guest_copy_out_host_stack_windows_tests --write-log)
    set_tests_properties(guest_copy_out_host_stack_windows PROPERTIES TIMEOUT 25 ENVIRONMENT_MODIFICATION
        "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    set_tests_properties(guest_copy_out_host_stack_windows_write_log PROPERTIES TIMEOUT 10 ENVIRONMENT "APS5_DIGEST_EPOCH_MEMO=1" ENVIRONMENT_MODIFICATION
        "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    set_property(TEST guest_copy_out_host_stack_windows APPEND PROPERTY ENVIRONMENT_MODIFICATION "APS5_DIGEST_EPOCH_MEMO=unset:" "APS5_VERIFY_DIGEST_EPOCH_MEMO=unset:")
endif()
