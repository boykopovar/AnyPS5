if(BUILD_TESTING)
    set_tests_properties(agc_driver_pipeline_variant_trace_line PROPERTIES TIMEOUT 30)
    foreach(agcTraceMode IN ITEMS untraced default-size)
        string(REPLACE "-" "_" agcTraceTest "agc_driver_pipeline_variant_trace_line_${agcTraceMode}")
        add_test(NAME ${agcTraceTest} COMMAND agc_driver_pipeline_variant_trace_line_tests ${agcTraceMode})
        set_tests_properties(${agcTraceTest} PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
        if(WIN32)
            set_tests_properties(${agcTraceTest} PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endif()
    endforeach()
    add_test(NAME agc_driver_pipeline_variant_trace_line_modules COMMAND ${CMAKE_COMMAND}
            -DTEST=$<TARGET_FILE:agc_driver_pipeline_variant_trace_line_tests>
            -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/PipelineVariantTraceModules.cmake)
    set_tests_properties(agc_driver_pipeline_variant_trace_line_modules PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" TIMEOUT 30
            SKIP_REGULAR_EXPRESSION "pipeline variant trace modules: skipped" WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(WIN32)
        set_tests_properties(agc_driver_pipeline_variant_trace_line_modules PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    add_test(NAME agc_driver_pipeline_variant_trace_line_boots COMMAND ${CMAKE_COMMAND}
            -DTEST=$<TARGET_FILE:agc_driver_pipeline_variant_trace_line_tests>
            -DFILE=${CMAKE_CURRENT_BINARY_DIR}/pipeline-variant-trace-boots.txt
            -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/PipelineVariantTraceBoots.cmake)
    set_tests_properties(agc_driver_pipeline_variant_trace_line_boots PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" TIMEOUT 30
            SKIP_REGULAR_EXPRESSION "pipeline variant trace boots: skipped" WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(WIN32)
        set_tests_properties(agc_driver_pipeline_variant_trace_line_boots PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()
