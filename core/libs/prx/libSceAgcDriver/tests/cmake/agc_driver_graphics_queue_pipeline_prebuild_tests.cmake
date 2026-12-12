if(BUILD_TESTING)
    add_test(NAME agc_driver_graphics_queue_pipeline_prebuild_off COMMAND agc_driver_graphics_queue_pipeline_prebuild_tests)
    set_tests_properties(agc_driver_graphics_queue_pipeline_prebuild_off PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_NO_GRAPHICS_QUEUE_PIPELINE_PREBUILD=1" SKIP_RETURN_CODE 77)
    add_test(NAME agc_driver_graphics_queue_pipeline_prebuild_rendering_wait COMMAND agc_driver_graphics_queue_pipeline_prebuild_tests rendering-wait)
    set_tests_properties(agc_driver_graphics_queue_pipeline_prebuild_rendering_wait PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" SKIP_RETURN_CODE 77)
    add_test(NAME agc_driver_graphics_queue_pipeline_prebuild_rendering_wait_off COMMAND agc_driver_graphics_queue_pipeline_prebuild_tests rendering-wait)
    set_tests_properties(agc_driver_graphics_queue_pipeline_prebuild_rendering_wait_off PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_NO_GRAPHICS_QUEUE_PIPELINE_PREBUILD=1" SKIP_RETURN_CODE 77)
    add_test(NAME agc_driver_graphics_queue_pipeline_prebuild_eop_flip COMMAND agc_driver_graphics_queue_pipeline_prebuild_tests eop-flip)
    set_tests_properties(agc_driver_graphics_queue_pipeline_prebuild_eop_flip PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" SKIP_RETURN_CODE 77)
    add_test(NAME agc_driver_graphics_queue_pipeline_prebuild_eop_flip_off COMMAND agc_driver_graphics_queue_pipeline_prebuild_tests eop-flip)
    set_tests_properties(agc_driver_graphics_queue_pipeline_prebuild_eop_flip_off PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_NO_GRAPHICS_QUEUE_PIPELINE_PREBUILD=1" SKIP_RETURN_CODE 77)
    add_test(NAME agc_driver_graphics_queue_pipeline_prebuild_register_list COMMAND agc_driver_graphics_queue_pipeline_prebuild_tests register-list)
    set_tests_properties(agc_driver_graphics_queue_pipeline_prebuild_register_list PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" SKIP_RETURN_CODE 77)
    add_test(NAME agc_driver_graphics_queue_pipeline_prebuild_refused COMMAND agc_driver_graphics_queue_pipeline_prebuild_tests refused)
    set_tests_properties(agc_driver_graphics_queue_pipeline_prebuild_refused PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_SKIP_REFUSED_DISPATCHES=1" SKIP_RETURN_CODE 77)
    add_test(NAME agc_driver_graphics_queue_pipeline_prebuild_reused_address COMMAND agc_driver_graphics_queue_pipeline_prebuild_tests reused-address)
    set_tests_properties(agc_driver_graphics_queue_pipeline_prebuild_reused_address PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" SKIP_RETURN_CODE 77)
    add_test(NAME agc_driver_graphics_queue_pipeline_prebuild_reused_address_off COMMAND agc_driver_graphics_queue_pipeline_prebuild_tests reused-address)
    set_tests_properties(agc_driver_graphics_queue_pipeline_prebuild_reused_address_off PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_NO_GRAPHICS_QUEUE_PIPELINE_PREBUILD=1" SKIP_RETURN_CODE 77)
    add_test(NAME agc_driver_graphics_queue_pipeline_prebuild_registered COMMAND agc_driver_graphics_queue_pipeline_prebuild_tests registered)
    set_tests_properties(agc_driver_graphics_queue_pipeline_prebuild_registered PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" SKIP_RETURN_CODE 77)
    add_test(NAME agc_driver_graphics_queue_pipeline_prebuild_registered_off COMMAND agc_driver_graphics_queue_pipeline_prebuild_tests registered)
    set_tests_properties(agc_driver_graphics_queue_pipeline_prebuild_registered_off PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_NO_GRAPHICS_QUEUE_PIPELINE_PREBUILD=1" SKIP_RETURN_CODE 77)
    add_test(NAME agc_driver_graphics_queue_pipeline_prebuild_warmed_root COMMAND agc_driver_graphics_queue_pipeline_prebuild_tests warmed-root)
    set_tests_properties(agc_driver_graphics_queue_pipeline_prebuild_warmed_root PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 30)
    if(WIN32)
        set_tests_properties(
            agc_driver_graphics_queue_pipeline_prebuild_off
            agc_driver_graphics_queue_pipeline_prebuild_rendering_wait
            agc_driver_graphics_queue_pipeline_prebuild_rendering_wait_off
            agc_driver_graphics_queue_pipeline_prebuild_eop_flip
            agc_driver_graphics_queue_pipeline_prebuild_eop_flip_off
            agc_driver_graphics_queue_pipeline_prebuild_register_list
            agc_driver_graphics_queue_pipeline_prebuild_refused
            agc_driver_graphics_queue_pipeline_prebuild_reused_address
            agc_driver_graphics_queue_pipeline_prebuild_reused_address_off
            agc_driver_graphics_queue_pipeline_prebuild_registered
            agc_driver_graphics_queue_pipeline_prebuild_registered_off
            agc_driver_graphics_queue_pipeline_prebuild_warmed_root
            PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()
