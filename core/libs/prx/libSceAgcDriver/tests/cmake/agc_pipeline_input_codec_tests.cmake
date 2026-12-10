add_test_executable(agc_pipeline_input_codec_tests
    tests/PipelineInputCodec.cpp Graphics/src/PipelineInputs.cpp)
target_include_directories(agc_pipeline_input_codec_tests PRIVATE
    ${LIBS_INCLUDE_DIR}
    $<TARGET_PROPERTY:shader_recompiler_agc_driver,INTERFACE_INCLUDE_DIRECTORIES>
    ${ANYPS5_VULKAN_HEADERS_INCLUDE_DIR})
target_link_libraries(agc_pipeline_input_codec_tests PRIVATE libSceAgcDriver libc libzstd_static)
set_target_properties(agc_pipeline_input_codec_tests PROPERTIES CXX_EXTENSIONS OFF)
configure_windows_unwind(agc_pipeline_input_codec_tests)

if(BUILD_TESTING)
    add_test(NAME agc_pipeline_input_codec COMMAND agc_pipeline_input_codec_tests)
    set_tests_properties(agc_pipeline_input_codec PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(agc_pipeline_input_codec PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()
