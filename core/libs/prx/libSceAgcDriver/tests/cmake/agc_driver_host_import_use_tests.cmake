target_link_libraries(agc_driver_host_import_use_tests PRIVATE libkernel)
if(BUILD_TESTING)
    set_tests_properties(agc_driver_host_import_use PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_TRACE_HOST_MEMORY=1" TIMEOUT 30)
endif()
