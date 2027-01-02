if(BUILD_TESTING AND Python3_Interpreter_FOUND)
    add_test_executable(guest_libc_internal_exit_caller_tests ${LIBS_INCLUDE_DIR}/tests/GuestLibcInternalExitCaller.cpp)
    target_include_directories(guest_libc_internal_exit_caller_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_libc_internal_exit_caller_tests PRIVATE libc libSceLibcInternal)
    configure_windows_unwind(guest_libc_internal_exit_caller_tests)
    add_test(NAME guest_libc_internal_exit_caller COMMAND ${Python3_EXECUTABLE}
        ${LIBS_INCLUDE_DIR}/tests/GuestLibcInternalExitCaller.py $<TARGET_FILE:guest_libc_internal_exit_caller_tests>)
    set_tests_properties(guest_libc_internal_exit_caller PROPERTIES TIMEOUT 30)
    if(WIN32)
        set_tests_properties(guest_libc_internal_exit_caller PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>;PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceLibcInternal>")
    endif()
endif()
