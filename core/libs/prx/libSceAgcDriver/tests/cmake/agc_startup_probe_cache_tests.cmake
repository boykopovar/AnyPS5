add_test_executable(agc_startup_probe_cache_tests EXCLUDE_FROM_ALL tests/StartupProbeCache.cpp Execution/src/StartupProbeCache.cpp)
target_include_directories(agc_startup_probe_cache_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_link_libraries(agc_startup_probe_cache_tests PRIVATE libc)
set_target_properties(agc_startup_probe_cache_tests PROPERTIES CXX_EXTENSIONS OFF)
configure_windows_unwind(agc_startup_probe_cache_tests)

if(BUILD_TESTING)
    set_target_properties(agc_startup_probe_cache_tests PROPERTIES EXCLUDE_FROM_ALL OFF)
    add_test(NAME agc_startup_probe_cache COMMAND agc_startup_probe_cache_tests)
    if(WIN32)
        set_tests_properties(agc_startup_probe_cache PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()
