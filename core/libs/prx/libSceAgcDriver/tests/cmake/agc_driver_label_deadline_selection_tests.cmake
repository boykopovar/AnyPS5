if(BUILD_TESTING AND (NOT ANYPS5_AGC_EXECUTION_TESTS OR "LabelDeadlineSelection" IN_LIST ANYPS5_AGC_EXECUTION_TESTS))
    set_tests_properties(agc_driver_label_deadline_selection PROPERTIES
        ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_LABEL_IDLE_FLUSH_US=100000" TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    set_property(TEST agc_driver_label_deadline_selection APPEND PROPERTY ENVIRONMENT_MODIFICATION
        "APS5_LABEL_FLUSH_US=unset:"
        "APS5_LABEL_FLUSH_BUSY_US=unset:"
        "APS5_NO_LABEL_BATCHING=unset:"
        "APS5_NO_LABEL_BATCH_SUBMIT=unset:"
        "APS5_NO_LABEL_PACKET_FLUSH=unset:")
    if(WIN32)
        set_property(TEST agc_driver_label_deadline_selection APPEND PROPERTY ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()
