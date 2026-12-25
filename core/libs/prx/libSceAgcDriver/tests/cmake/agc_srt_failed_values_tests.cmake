add_test_executable(agc_srt_failed_values_tests EXCLUDE_FROM_ALL tests/SrtFailedValues.cpp)
target_link_libraries(agc_srt_failed_values_tests PRIVATE shader_recompiler_agc_driver libc)
set_target_properties(agc_srt_failed_values_tests PROPERTIES CXX_EXTENSIONS OFF)
configure_windows_unwind(agc_srt_failed_values_tests)

if(BUILD_TESTING)
    set_target_properties(agc_srt_failed_values_tests PROPERTIES EXCLUDE_FROM_ALL OFF)
    add_test(NAME agc_srt_failed_values COMMAND agc_srt_failed_values_tests)
    set_tests_properties(agc_srt_failed_values PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(agc_srt_failed_values PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()
