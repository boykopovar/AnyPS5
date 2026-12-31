add_test_executable(agc_first_pipeline_tests EXCLUDE_FROM_ALL tests/FirstPipeline.cpp Execution/src/FirstPipeline.cpp ${agcFirstPipelineShaderHeader})
target_include_directories(agc_first_pipeline_tests PRIVATE ${LIBS_INCLUDE_DIR} ${agcTextureDetileGeneratedRoot} ${ANYPS5_VULKAN_HEADERS_INCLUDE_DIR})
target_link_libraries(agc_first_pipeline_tests PRIVATE libc)
set_target_properties(agc_first_pipeline_tests PROPERTIES CXX_EXTENSIONS OFF)
configure_windows_unwind(agc_first_pipeline_tests)

if(BUILD_TESTING)
    set_target_properties(agc_first_pipeline_tests PROPERTIES EXCLUDE_FROM_ALL OFF)
    add_test(NAME agc_first_pipeline COMMAND agc_first_pipeline_tests)
    if(WIN32)
        set_tests_properties(agc_first_pipeline PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()
