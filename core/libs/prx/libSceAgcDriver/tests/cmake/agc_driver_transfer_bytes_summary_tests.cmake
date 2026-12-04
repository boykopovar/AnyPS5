if(BUILD_TESTING)
    add_test(NAME agc_driver_transfer_bytes_summary_closing COMMAND agc_driver_transfer_bytes_summary_tests closing)
    set_tests_properties(agc_driver_transfer_bytes_summary_closing PROPERTIES
        ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_TRACE_FRAMES=0:1;APS5_TRACE_SUMMARY_EVERY=3600"
        ENVIRONMENT_MODIFICATION "APS5_TRACE_SECONDS=unset:;APS5_TRACE_TRIGGER_FILE=unset:;APS5_TRACE_BENCH=unset:"
        SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(WIN32)
        set_property(TEST agc_driver_transfer_bytes_summary_closing APPEND PROPERTY ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()
