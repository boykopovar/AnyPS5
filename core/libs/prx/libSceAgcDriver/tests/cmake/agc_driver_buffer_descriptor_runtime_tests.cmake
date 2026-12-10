target_include_directories(agc_driver_buffer_descriptor_runtime_tests PRIVATE $<TARGET_PROPERTY:shader_recompiler_agc_driver,INTERFACE_INCLUDE_DIRECTORIES>)

add_test(NAME agc_driver_equivalent_specialization_pipeline COMMAND agc_driver_buffer_descriptor_runtime_tests --equivalent-specializations)
set_tests_properties(agc_driver_equivalent_specialization_pipeline PROPERTIES
    ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1"
    SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
add_test(NAME agc_driver_equivalent_specialization_pipeline_frozen_buffer_format COMMAND agc_driver_buffer_descriptor_runtime_tests --equivalent-specializations)
set_tests_properties(agc_driver_equivalent_specialization_pipeline_frozen_buffer_format PROPERTIES
    ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_NO_RUNTIME_BUFFER_FORMAT=1"
    SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
if(WIN32)
    set_tests_properties(agc_driver_equivalent_specialization_pipeline PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    set_tests_properties(agc_driver_equivalent_specialization_pipeline_frozen_buffer_format PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
endif()
