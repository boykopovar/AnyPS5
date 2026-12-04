add_test_executable(agc_pipeline_input_codec_tests EXCLUDE_FROM_ALL
    tests/PipelineInputCodec.cpp Graphics/src/PipelineInputs.cpp)
target_include_directories(agc_pipeline_input_codec_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_link_libraries(agc_pipeline_input_codec_tests PRIVATE shader_recompiler_agc_driver libc libzstd_static)
set_target_properties(agc_pipeline_input_codec_tests PROPERTIES CXX_EXTENSIONS OFF)
configure_windows_unwind(agc_pipeline_input_codec_tests)

if(BUILD_TESTING)
    add_test(NAME agc_pipeline_input_codec COMMAND agc_pipeline_input_codec_tests)
    set_tests_properties(agc_pipeline_input_codec PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(agc_pipeline_input_codec PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()
