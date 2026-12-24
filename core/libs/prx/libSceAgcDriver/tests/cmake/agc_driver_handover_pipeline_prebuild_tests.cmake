if(BUILD_TESTING)
    set_tests_properties(agc_driver_handover_pipeline_prebuild PROPERTIES
            ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_PREBUILD_THREADS=2;APS5_HANDOVER_PIPELINES=1;APS5_COMPILE_RESERVE_MB=0" TIMEOUT 30)
    add_test(NAME agc_driver_handover_pipeline_prebuild_off COMMAND agc_driver_handover_pipeline_prebuild_tests --off)
    set_tests_properties(agc_driver_handover_pipeline_prebuild_off PROPERTIES
            ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_PREBUILD_THREADS=2" TIMEOUT 30 SKIP_RETURN_CODE 77 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    add_test(NAME agc_driver_handover_pipeline_prebuild_stalled COMMAND agc_driver_handover_pipeline_prebuild_tests --stalled)
    add_test(NAME agc_driver_handover_pipeline_prebuild_race COMMAND agc_driver_handover_pipeline_prebuild_tests --race)
    add_test(NAME agc_driver_handover_pipeline_prebuild_linear_targets COMMAND agc_driver_handover_pipeline_prebuild_tests --linear-targets)
    set_tests_properties(agc_driver_handover_pipeline_prebuild_stalled agc_driver_handover_pipeline_prebuild_race agc_driver_handover_pipeline_prebuild_linear_targets PROPERTIES
            ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_PREBUILD_THREADS=2;APS5_HANDOVER_PIPELINES=1;APS5_COMPILE_RESERVE_MB=0" TIMEOUT 30 SKIP_RETURN_CODE 77 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    set_property(TEST agc_driver_pipelined_indirect_draw APPEND PROPERTY ENVIRONMENT "APS5_HANDOVER_PIPELINES=1")
    if(WIN32)
        set_tests_properties(agc_driver_handover_pipeline_prebuild_off agc_driver_handover_pipeline_prebuild_stalled agc_driver_handover_pipeline_prebuild_race agc_driver_handover_pipeline_prebuild_linear_targets PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()
