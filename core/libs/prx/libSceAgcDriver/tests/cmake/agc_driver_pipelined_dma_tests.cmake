if(BUILD_TESTING)
    agc_add_draw_pipeline_test(agc_driver_pipelined_dma)
    add_test(NAME agc_driver_pipelined_dma_refused_whole_drain COMMAND agc_driver_pipelined_dma_tests --refused-drain)
    set_tests_properties(agc_driver_pipelined_dma_refused_whole_drain PROPERTIES
        ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_DRAW_PIPELINE=1;APS5_PIPELINE_WHOLE_DRAINS=1" SKIP_RETURN_CODE 77 TIMEOUT 30)
    if(WIN32)
        set_tests_properties(agc_driver_pipelined_dma_refused_whole_drain PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()
