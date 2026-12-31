add_test_executable(agc_pipeline_variant_trace_tests EXCLUDE_FROM_ALL tests/PipelineVariantTrace.cpp Execution/src/PipelineVariantTraceFile.cpp)
target_include_directories(agc_pipeline_variant_trace_tests PRIVATE ${LIBS_INCLUDE_DIR} ${CMAKE_SOURCE_DIR}/core/shader/recompiler)
target_link_libraries(agc_pipeline_variant_trace_tests PRIVATE shader_recompiler_agc_driver libc)
set_target_properties(agc_pipeline_variant_trace_tests PROPERTIES CXX_EXTENSIONS OFF)
configure_windows_unwind(agc_pipeline_variant_trace_tests)

if(BUILD_TESTING)
    agc_add_default_test(agc_pipeline_variant_trace_tests)
    set_tests_properties(agc_pipeline_variant_trace PROPERTIES TIMEOUT 30)
    add_test(NAME agc_pipeline_variant_trace_constant_names COMMAND ${CMAKE_COMMAND}
            -DRECOMPILER=${CMAKE_SOURCE_DIR}/core/shader/recompiler
            -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/SpecializationConstantNames.cmake)
    set_tests_properties(agc_pipeline_variant_trace_constant_names PROPERTIES TIMEOUT 30)
endif()
