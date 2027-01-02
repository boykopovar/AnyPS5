if(BUILD_TESTING)
    set_tests_properties(agc_driver_buffer_unaligned_base PROPERTIES TIMEOUT 30)
    foreach(agcSwitch IN ITEMS APS5_NO_RUNTIME_BUFFER_WORDS APS5_NO_RUNTIME_BUFFER_STRIDE APS5_NO_RUNTIME_BUFFER_FORMAT APS5_NO_RUNTIME_BUFFER_ALIGNMENT APS5_RUNTIME_WRITTEN_BUFFER_ALIGNMENT APS5_RUNTIME_TYPED_BUFFER_FORMAT APS5_NO_RUNTIME_FORMATTED_BUFFER_FORMAT)
        string(TOLOWER "${agcSwitch}" agcSwitchTest)
        string(REPLACE "aps5_no_runtime_" "agc_driver_buffer_unaligned_base_frozen_" agcSwitchTest "${agcSwitchTest}")
        string(REPLACE "aps5_runtime_" "agc_driver_buffer_unaligned_base_runtime_" agcSwitchTest "${agcSwitchTest}")
        add_test(NAME ${agcSwitchTest} COMMAND agc_driver_buffer_unaligned_base_tests)
        set_tests_properties(${agcSwitchTest} PROPERTIES
            ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;${agcSwitch}=1" SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
        if(WIN32)
            set_tests_properties(${agcSwitchTest} PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endif()
    endforeach()
    add_test(NAME agc_driver_buffer_unaligned_base_runtime_typed_buffer_format_frozen_buffer_format COMMAND agc_driver_buffer_unaligned_base_tests)
    set_tests_properties(agc_driver_buffer_unaligned_base_runtime_typed_buffer_format_frozen_buffer_format PROPERTIES
        ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_RUNTIME_TYPED_BUFFER_FORMAT=1;APS5_NO_RUNTIME_BUFFER_FORMAT=1" SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(WIN32)
        set_tests_properties(agc_driver_buffer_unaligned_base_runtime_typed_buffer_format_frozen_buffer_format PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    add_test(NAME agc_driver_buffer_unaligned_base_frozen_buffer_words_no_exact COMMAND agc_driver_buffer_unaligned_base_tests)
    set_tests_properties(agc_driver_buffer_unaligned_base_frozen_buffer_words_no_exact PROPERTIES
        ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_NO_RUNTIME_BUFFER_WORDS=1;APS5_NO_EXACT_ROBUST_LOADS=1" SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(WIN32)
        set_tests_properties(agc_driver_buffer_unaligned_base_frozen_buffer_words_no_exact PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()
