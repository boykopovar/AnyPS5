if(BUILD_TESTING AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set_property(TEST agc_driver_bda_shadow_overlay APPEND PROPERTY ENVIRONMENT "APS5_WRITE_WATCH_IMPORTS=watch")
endif()
