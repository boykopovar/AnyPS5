if(BUILD_TESTING)
    set_property(TEST agc_driver_libraries_ahead APPEND PROPERTY ENVIRONMENT "APS5_PREBUILD_THREADS=2")
endif()
