target_sources(agc_driver_dynamic_draw_set_offsets_tests PRIVATE ${agcCoverShaderHeaders} ${agcDrawRecipeHeaders})
target_include_directories(agc_driver_dynamic_draw_set_offsets_tests PRIVATE ${agcTestShaderGeneratedRoot})

if(BUILD_TESTING)
    set_tests_properties(agc_driver_dynamic_draw_set_offsets PROPERTIES
        ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
        FAIL_REGULAR_EXPRESSION "SYNC-HAZARD-|VUID-")
    foreach(agcVariant IN ITEMS dynamic_draw_sets no_cached_draw_sets)
        set(agcSwitches "APS5_DYNAMIC_DRAW_SETS=1")
        if(agcVariant STREQUAL "no_cached_draw_sets")
            list(APPEND agcSwitches "APS5_NO_CACHED_DRAW_SETS=1")
        endif()
        set(agcSwitchTest "agc_driver_dynamic_draw_set_offsets_${agcVariant}")
        add_test(NAME ${agcSwitchTest} COMMAND agc_driver_dynamic_draw_set_offsets_tests)
        set_tests_properties(${agcSwitchTest} PROPERTIES
            ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;${agcSwitches}" SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
            FAIL_REGULAR_EXPRESSION "SYNC-HAZARD-|VUID-")
        if(WIN32)
            set_tests_properties(${agcSwitchTest} PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endif()
    endforeach()
endif()
