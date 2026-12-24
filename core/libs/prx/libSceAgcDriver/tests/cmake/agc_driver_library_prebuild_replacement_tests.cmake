if(BUILD_TESTING)
    set_property(TEST agc_driver_library_prebuild_replacement APPEND PROPERTY ENVIRONMENT_MODIFICATION "APS5_COMPILE_RESERVE_MB=set:4294967295")
endif()
