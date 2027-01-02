if(BUILD_TESTING)
    set(tests agc_driver_skipped_dispatch_prebuild_gpu_path)
    foreach(mode IN ITEMS off session_limit priority)
        string(REPLACE "_" "-" option "--${mode}")
        add_test(NAME agc_driver_skipped_dispatch_prebuild_gpu_path_${mode} COMMAND agc_driver_skipped_dispatch_prebuild_gpu_path_tests ${option})
        list(APPEND tests agc_driver_skipped_dispatch_prebuild_gpu_path_${mode})
    endforeach()
    set_tests_properties(${tests} PROPERTIES
        ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_COLD_INDIRECT_CHECK_WORDS=0;APS5_PREBUILD_THREADS=4" SKIP_RETURN_CODE 77 TIMEOUT 60 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    set_property(TEST agc_driver_skipped_dispatch_prebuild_gpu_path_off APPEND PROPERTY ENVIRONMENT "APS5_NO_SKIPPED_DISPATCH_PREBUILD=1")
    if(WIN32)
        set_tests_properties(${tests} PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    add_test(NAME agc_driver_skipped_dispatch_prebuild_gpu_path_first_use COMMAND ${CMAKE_COMMAND}
            -DFIXTURE=$<TARGET_FILE:agc_driver_skipped_dispatch_prebuild_gpu_path_tests>
            -DOUTPUT_ROOT=${CMAKE_CURRENT_BINARY_DIR}/skipped-first-use-tests
            -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/SkippedDispatchFirstUse.cmake)
    set_tests_properties(agc_driver_skipped_dispatch_prebuild_gpu_path_first_use PROPERTIES
        ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_COLD_INDIRECT_CHECK_WORDS=0;APS5_PREBUILD_THREADS=4" TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
        SKIP_REGULAR_EXPRESSION "skipped dispatch first use: skipped, no usable Vulkan device")
    if(WIN32)
        set_tests_properties(agc_driver_skipped_dispatch_prebuild_gpu_path_first_use PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()
