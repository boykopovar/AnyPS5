if(BUILD_TESTING)
    set_property(TEST agc_driver_linear_target_direct_write_completion APPEND PROPERTY ENVIRONMENT "APS5_LABEL_FLUSH_US=100000")
endif()
