if(BUILD_TESTING)
    add_test(NAME agc_driver_skipped_dispatch_prebuild_off COMMAND agc_driver_skipped_dispatch_prebuild_tests --off)
    add_test(NAME agc_driver_skipped_dispatch_prebuild_before_device COMMAND agc_driver_skipped_dispatch_prebuild_tests --before-device)
    set(tests agc_driver_skipped_dispatch_prebuild agc_driver_skipped_dispatch_prebuild_off agc_driver_skipped_dispatch_prebuild_before_device)
    set_tests_properties(${tests} PROPERTIES
        ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_NO_GPU_INDIRECT=1;APS5_PREBUILD_THREADS=4" SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    set_property(TEST agc_driver_skipped_dispatch_prebuild_off APPEND PROPERTY ENVIRONMENT "APS5_NO_SKIPPED_DISPATCH_PREBUILD=1")
    add_test(NAME agc_driver_skipped_dispatch_prebuild_registered COMMAND agc_driver_skipped_dispatch_prebuild_tests --registered)
    set_tests_properties(agc_driver_skipped_dispatch_prebuild_registered PROPERTIES
        ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=0;ANYPS5_SHADER_CACHE_DIR=${CMAKE_CURRENT_BINARY_DIR}/skipped dispatch prebuild cache;APS5_SYNC_SHADER_PREPARE=1;APS5_NO_GPU_INDIRECT=1;APS5_PREBUILD_THREADS=4" SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    list(APPEND tests agc_driver_skipped_dispatch_prebuild_registered)
    add_test(NAME agc_driver_skipped_dispatch_prebuild_lifted_offsets COMMAND agc_driver_skipped_dispatch_prebuild_tests --lifted-offsets)
    set_tests_properties(agc_driver_skipped_dispatch_prebuild_lifted_offsets PROPERTIES
        ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_LIFT_OFFSET_TWINS=1;APS5_NO_GPU_INDIRECT=1;APS5_PREBUILD_THREADS=4" SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    list(APPEND tests agc_driver_skipped_dispatch_prebuild_lifted_offsets)
    add_test(NAME agc_driver_skipped_dispatch_prebuild_queued_label COMMAND agc_driver_skipped_dispatch_prebuild_tests --queued-label-refusal)
    set_tests_properties(agc_driver_skipped_dispatch_prebuild_queued_label PROPERTIES
        ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    list(APPEND tests agc_driver_skipped_dispatch_prebuild_queued_label)
    if(WIN32)
        set_tests_properties(${tests} PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    add_test(NAME agc_driver_skipped_dispatch_prebuild_first_use COMMAND ${CMAKE_COMMAND}
            -DFIXTURE=$<TARGET_FILE:agc_driver_skipped_dispatch_prebuild_tests>
            -DOUTPUT_ROOT=${CMAKE_CURRENT_BINARY_DIR}/skipped-first-use-tests
            -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/SkippedDispatchFirstUse.cmake)
    set_tests_properties(agc_driver_skipped_dispatch_prebuild_first_use PROPERTIES
        ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_NO_GPU_INDIRECT=1;APS5_PREBUILD_THREADS=4" TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
        SKIP_REGULAR_EXPRESSION "skipped dispatch first use: skipped, no usable Vulkan device")
    if(WIN32)
        set_tests_properties(agc_driver_skipped_dispatch_prebuild_first_use PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()
