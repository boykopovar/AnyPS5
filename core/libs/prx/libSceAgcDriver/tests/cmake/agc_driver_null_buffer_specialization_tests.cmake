if(BUILD_TESTING)
    foreach(agcSwitch IN ITEMS APS5_NO_RUNTIME_BUFFER_WORDS APS5_NO_RUNTIME_BUFFER_STRIDE APS5_NO_RUNTIME_BUFFER_FORMAT APS5_NO_RUNTIME_BUFFER_ALIGNMENT APS5_RUNTIME_TYPED_BUFFER_FORMAT APS5_RUNTIME_FORMATTED_BUFFER_FORMAT)
        string(TOLOWER "${agcSwitch}" agcSwitchTest)
        string(REPLACE "aps5_no_runtime_" "agc_driver_null_buffer_specialization_frozen_" agcSwitchTest "${agcSwitchTest}")
        string(REPLACE "aps5_runtime_" "agc_driver_null_buffer_specialization_runtime_" agcSwitchTest "${agcSwitchTest}")
        add_test(NAME ${agcSwitchTest} COMMAND agc_driver_null_buffer_specialization_tests)
        set_tests_properties(${agcSwitchTest} PROPERTIES
            ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;${agcSwitch}=1" SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
        if(WIN32)
            set_tests_properties(${agcSwitchTest} PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endif()
    endforeach()
    add_test(NAME agc_driver_null_buffer_specialization_written_alignment COMMAND agc_driver_null_buffer_specialization_tests)
    set_tests_properties(agc_driver_null_buffer_specialization_written_alignment PROPERTIES
        ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_RUNTIME_WRITTEN_BUFFER_ALIGNMENT=1" SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(WIN32)
        set_tests_properties(agc_driver_null_buffer_specialization_written_alignment PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    foreach(agcOptIn IN ITEMS APS5_RUNTIME_TYPED_BUFFER_FORMAT APS5_RUNTIME_FORMATTED_BUFFER_FORMAT)
        foreach(agcOverride IN ITEMS APS5_NO_RUNTIME_BUFFER_FORMAT APS5_NO_RUNTIME_BUFFER_WORDS)
            string(TOLOWER "${agcOptIn}_${agcOverride}" agcSwitchTest)
            string(REPLACE "_aps5_no_runtime_" "_frozen_" agcSwitchTest "${agcSwitchTest}")
            string(REPLACE "aps5_runtime_" "agc_driver_null_buffer_specialization_runtime_" agcSwitchTest "${agcSwitchTest}")
            add_test(NAME ${agcSwitchTest} COMMAND agc_driver_null_buffer_specialization_tests)
            set_tests_properties(${agcSwitchTest} PROPERTIES
                ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;${agcOptIn}=1;${agcOverride}=1" SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
            if(WIN32)
                set_tests_properties(${agcSwitchTest} PROPERTIES ENVIRONMENT_MODIFICATION
                    "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
            endif()
        endforeach()
    endforeach()
    add_test(NAME agc_driver_null_buffer_specialization_runtime_written_formatted_buffer_format COMMAND agc_driver_null_buffer_specialization_tests)
    set_tests_properties(agc_driver_null_buffer_specialization_runtime_written_formatted_buffer_format PROPERTIES
        ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_RUNTIME_FORMATTED_BUFFER_FORMAT=1;APS5_RUNTIME_WRITTEN_FORMATTED_BUFFER_FORMAT=1" SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(WIN32)
        set_tests_properties(agc_driver_null_buffer_specialization_runtime_written_formatted_buffer_format PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    add_test(NAME agc_driver_null_buffer_specialization_runtime_typed_and_formatted_buffer_format COMMAND agc_driver_null_buffer_specialization_tests)
    set_tests_properties(agc_driver_null_buffer_specialization_runtime_typed_and_formatted_buffer_format PROPERTIES
        ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_RUNTIME_TYPED_BUFFER_FORMAT=1;APS5_RUNTIME_FORMATTED_BUFFER_FORMAT=1" SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(WIN32)
        set_tests_properties(agc_driver_null_buffer_specialization_runtime_typed_and_formatted_buffer_format PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()
