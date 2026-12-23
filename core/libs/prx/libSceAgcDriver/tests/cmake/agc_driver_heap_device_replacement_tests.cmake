if(BUILD_TESTING)
    set_property(TEST agc_driver_heap_device_replacement APPEND PROPERTY ENVIRONMENT_MODIFICATION "APS5_BINDLESS_IMAGES=set:1")
endif()
