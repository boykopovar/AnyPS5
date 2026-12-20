if(ANYPS5_ENABLE_SPIRV_TOOLS)
    add_test_executable(agc_spirv_optimizer_tests EXCLUDE_FROM_ALL tests/SpirvOptimizer.cpp)
    target_link_libraries(agc_spirv_optimizer_tests PRIVATE shader_recompiler_agc_driver libc SPIRV-Tools-static)
    set_target_properties(agc_spirv_optimizer_tests PROPERTIES CXX_EXTENSIONS OFF)
    configure_windows_unwind(agc_spirv_optimizer_tests)
endif()

if(BUILD_TESTING)
    agc_add_spirv_mode_tests(agc_spirv_optimizer_tests)
    if(TARGET agc_spirv_optimizer_tests)
        add_test(NAME agc_spirv_optimizer_duplicate_ballots_none COMMAND ${CMAKE_COMMAND} -E env
                ANYPS5_NO_SHADER_CACHE=1 APS5_SPIRV_OPT=none "$<TARGET_FILE:agc_spirv_optimizer_tests>" --none-duplicate-ballots)
        set_tests_properties(agc_spirv_optimizer_duplicate_ballots_none PROPERTIES
                TIMEOUT 30 SKIP_RETURN_CODE 77 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    endif()
endif()
