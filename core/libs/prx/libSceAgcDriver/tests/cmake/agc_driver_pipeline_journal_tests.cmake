target_include_directories(agc_driver_pipeline_journal_tests PRIVATE $<TARGET_PROPERTY:shader_recompiler_agc_driver,INTERFACE_INCLUDE_DIRECTORIES>)
target_link_libraries(agc_driver_pipeline_journal_tests PRIVATE ${CMAKE_DL_LIBS})
if(BUILD_TESTING)
    set_tests_properties(agc_driver_pipeline_journal PROPERTIES TIMEOUT 240)
    add_test(NAME agc_driver_pipeline_journal_undecodable_module COMMAND agc_driver_pipeline_journal_tests --undecodable-module)
    set_tests_properties(agc_driver_pipeline_journal_undecodable_module PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(WIN32)
        set_tests_properties(agc_driver_pipeline_journal_undecodable_module PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    add_test(NAME agc_driver_pipeline_journal_identity_log COMMAND ${CMAKE_COMMAND}
            -DFIXTURE=$<TARGET_FILE:agc_driver_pipeline_journal_tests>
            -DOUTPUT_ROOT=${CMAKE_CURRENT_BINARY_DIR}/pipeline-identity-tests
            -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/PipelineIdentityLog.cmake)
    set_tests_properties(agc_driver_pipeline_journal_identity_log PROPERTIES TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" SKIP_REGULAR_EXPRESSION "pipeline identity log: skipped, no usable Vulkan device")
    if(WIN32)
        set_tests_properties(agc_driver_pipeline_journal_identity_log PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()
