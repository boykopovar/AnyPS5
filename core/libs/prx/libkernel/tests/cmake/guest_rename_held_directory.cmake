if(BUILD_TESTING AND WIN32)
    add_test_executable(guest_rename_held_directory_tests ${LIBS_INCLUDE_DIR}/tests/GuestRenameHeldDirectory.cpp)
    target_include_directories(guest_rename_held_directory_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_rename_held_directory_tests PRIVATE libkernel_sys libkernel libc)
    configure_windows_unwind(guest_rename_held_directory_tests)
    add_test(NAME guest_rename_held_directory COMMAND guest_rename_held_directory_tests)
    set_tests_properties(guest_rename_held_directory PROPERTIES TIMEOUT 20 ENVIRONMENT_MODIFICATION
        "PATH=path_list_prepend:$<TARGET_FILE_DIR:libkernel_sys>")
endif()
