if(BUILD_TESTING AND WIN32)
    add_test(NAME agc_driver_depth_compared_shared_completion_unmap COMMAND agc_driver_depth_compared_shared_tests --completion-unmap)
    set_tests_properties(agc_driver_depth_compared_shared agc_driver_depth_compared_shared_completion_unmap PROPERTIES TIMEOUT 30)
    set_tests_properties(agc_driver_depth_compared_shared_completion_unmap PROPERTIES
            ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" SKIP_RETURN_CODE 77 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    set_tests_properties(agc_driver_depth_compared_shared_completion_unmap PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    foreach(mode IN ITEMS late-cpu-write large-unit writeback-device writeback-discard writeback-order baseline-retry write-during-store)
        string(REPLACE "-" "_" name "${mode}")
        add_test(NAME agc_driver_depth_compared_shared_${name} COMMAND agc_driver_depth_compared_shared_tests --${mode})
        set_tests_properties(agc_driver_depth_compared_shared_${name} PROPERTIES TIMEOUT 30
                ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" SKIP_RETURN_CODE 77 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
        set_tests_properties(agc_driver_depth_compared_shared_${name} PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endforeach()
    set_tests_properties(agc_driver_depth_compared_shared_write_during_store PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_NO_HOST_IMPORT=1")
endif()
