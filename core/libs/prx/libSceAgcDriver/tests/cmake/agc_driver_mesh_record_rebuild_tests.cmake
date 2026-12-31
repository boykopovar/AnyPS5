if(BUILD_TESTING)
    set_property(TEST agc_driver_mesh_record_rebuild APPEND PROPERTY ENVIRONMENT "APS5_RUNTIME_GRAPHICS_FIELDS=1;APS5_NO_GPL=1")
endif()
