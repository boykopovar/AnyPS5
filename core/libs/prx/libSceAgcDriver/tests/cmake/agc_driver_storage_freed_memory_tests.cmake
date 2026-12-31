target_link_libraries(agc_driver_storage_freed_memory_tests PRIVATE libkernel)
if(BUILD_TESTING)
    set_tests_properties(agc_driver_storage_freed_memory PROPERTIES TIMEOUT 120)
endif()
