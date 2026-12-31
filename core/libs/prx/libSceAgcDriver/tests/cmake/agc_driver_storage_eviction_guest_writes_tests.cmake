if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_libraries(agc_driver_storage_eviction_guest_writes_tests PRIVATE libkernel)
endif()
