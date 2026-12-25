if(BUILD_TESTING)
    add_test_executable(agc_summary_cpu_time_tests tests/SummaryCpuTime.cpp)
    target_include_directories(agc_summary_cpu_time_tests PRIVATE
            ${LIBS_INCLUDE_DIR}
            ${CMAKE_SOURCE_DIR}/core/shader/recompiler
            ${ANYPS5_VULKAN_HEADERS_INCLUDE_DIR}
            ${ANYPS5_SPIRV_HEADERS_INCLUDE_DIR}
    )
    target_link_libraries(agc_summary_cpu_time_tests PRIVATE libSceAgcDriver SDL2-static libc jpeg_turbo)
    set_target_properties(agc_summary_cpu_time_tests PROPERTIES CXX_EXTENSIONS OFF)
    configure_windows_unwind(agc_summary_cpu_time_tests)
    add_test(NAME agc_summary_cpu_time_window COMMAND agc_summary_cpu_time_tests busy-window)
    add_test(NAME agc_summary_cpu_time_interval COMMAND agc_summary_cpu_time_tests busy-interval)
    add_test(NAME agc_summary_cpu_time_idle_worker COMMAND agc_summary_cpu_time_tests idle-worker)
    set(agcSummaryCpuTimeTests agc_summary_cpu_time_window agc_summary_cpu_time_interval agc_summary_cpu_time_idle_worker)
    set_tests_properties(${agcSummaryCpuTimeTests} PROPERTIES TIMEOUT 20)
    set_tests_properties(agc_summary_cpu_time_window agc_summary_cpu_time_idle_worker PROPERTIES ENVIRONMENT "APS5_TRACE_FRAMES=0:2")
    set_tests_properties(agc_summary_cpu_time_interval PROPERTIES ENVIRONMENT "APS5_TRACE_SUMMARY_EVERY=1")
    set(agcSummaryCpuTimeEnvironment "APS5_TRACE_SECONDS=unset:" "APS5_TRACE_TRIGGER_FILE=unset:" "APS5_TRACE_BENCH=unset:" "APS5_TRACE_EVENTS=unset:")
    if(WIN32)
        list(APPEND agcSummaryCpuTimeEnvironment "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAgcDriver>")
    endif()
    set_property(TEST ${agcSummaryCpuTimeTests} APPEND PROPERTY ENVIRONMENT_MODIFICATION ${agcSummaryCpuTimeEnvironment})
endif()
