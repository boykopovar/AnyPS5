if(BUILD_TESTING AND WIN32)
    add_test_executable(guest_briefly_held_file_tests ${LIBS_INCLUDE_DIR}/tests/GuestBrieflyHeldFile.cpp)
    target_include_directories(guest_briefly_held_file_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_briefly_held_file_tests PRIVATE libkernel libc)
    configure_windows_unwind(guest_briefly_held_file_tests)
    add_test(NAME guest_briefly_held_file COMMAND guest_briefly_held_file_tests)
    set_tests_properties(guest_briefly_held_file PROPERTIES TIMEOUT 20 ENVIRONMENT_MODIFICATION
        "PATH=path_list_prepend:$<TARGET_FILE_DIR:libkernel>")
endif()
