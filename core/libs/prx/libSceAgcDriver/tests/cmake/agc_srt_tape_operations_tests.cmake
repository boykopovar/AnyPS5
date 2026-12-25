add_test_executable(agc_srt_tape_operations_tests EXCLUDE_FROM_ALL tests/SrtTapeOperations.cpp)
target_link_libraries(agc_srt_tape_operations_tests PRIVATE shader_recompiler_agc_driver libc)
set_target_properties(agc_srt_tape_operations_tests PROPERTIES CXX_EXTENSIONS OFF)
configure_windows_unwind(agc_srt_tape_operations_tests)

if(BUILD_TESTING)
    set_target_properties(agc_srt_tape_operations_tests PROPERTIES EXCLUDE_FROM_ALL OFF)
    add_test(NAME agc_srt_tape_operations COMMAND agc_srt_tape_operations_tests)
    set_tests_properties(agc_srt_tape_operations PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" TIMEOUT 20)
    if(WIN32)
        set_tests_properties(agc_srt_tape_operations PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()
