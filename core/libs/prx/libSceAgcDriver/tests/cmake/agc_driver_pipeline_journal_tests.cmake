target_include_directories(agc_driver_pipeline_journal_tests PRIVATE $<TARGET_PROPERTY:shader_recompiler_agc_driver,INTERFACE_INCLUDE_DIRECTORIES>)
target_link_libraries(agc_driver_pipeline_journal_tests PRIVATE ${CMAKE_DL_LIBS})
if(BUILD_TESTING)
    set_tests_properties(agc_driver_pipeline_journal PROPERTIES TIMEOUT 240)
    add_test(NAME agc_driver_pipeline_journal_undecodable_module COMMAND agc_driver_pipeline_journal_tests --undecodable-module)
    set_tests_properties(agc_driver_pipeline_journal_undecodable_module PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(WIN32)
        set_tests_properties(agc_driver_pipeline_journal_undecodable_module PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

if(BUILD_TESTING AND (NOT ANYPS5_AGC_EXECUTION_TESTS OR "PipelineJournal" IN_LIST ANYPS5_AGC_EXECUTION_TESTS))
    target_sources(agc_driver_pipeline_journal_tests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/tools/PipelineInputsCheck.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/Graphics/src/PipelineInputs.cpp")
    target_link_libraries(agc_driver_pipeline_journal_tests PRIVATE libzstd_static)
    add_test(NAME agc_driver_pipeline_journal_compute_inputs COMMAND agc_driver_pipeline_journal_tests --verify-compute-inputs)
    set_tests_properties(agc_driver_pipeline_journal_compute_inputs PROPERTIES
        ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(WIN32)
        set_tests_properties(agc_driver_pipeline_journal_compute_inputs PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()
