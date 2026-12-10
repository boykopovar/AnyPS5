add_test_executable(agc_formatted_buffer_once_tests EXCLUDE_FROM_ALL tests/FormattedBufferOnce.cpp)
target_link_libraries(agc_formatted_buffer_once_tests PRIVATE shader_recompiler_agc_driver libc)
set_target_properties(agc_formatted_buffer_once_tests PROPERTIES CXX_EXTENSIONS OFF)
configure_windows_unwind(agc_formatted_buffer_once_tests)

if(BUILD_TESTING)
    agc_add_default_test(agc_formatted_buffer_once_tests)
    add_test(NAME agc_formatted_buffer_once_runtime_formatted_buffer_format COMMAND agc_formatted_buffer_once_tests)
    set_tests_properties(agc_formatted_buffer_once_runtime_formatted_buffer_format PROPERTIES
        ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_RUNTIME_FORMATTED_BUFFER_FORMAT=1" SKIP_RETURN_CODE 77 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(WIN32)
        set_tests_properties(agc_formatted_buffer_once_runtime_formatted_buffer_format PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()
