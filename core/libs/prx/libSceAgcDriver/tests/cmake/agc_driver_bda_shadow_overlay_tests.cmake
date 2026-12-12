if(BUILD_TESTING)
    set_property(TEST agc_driver_bda_shadow_overlay APPEND PROPERTY ENVIRONMENT "APS5_WRITE_WATCH_IMPORTS=watch")
endif()
