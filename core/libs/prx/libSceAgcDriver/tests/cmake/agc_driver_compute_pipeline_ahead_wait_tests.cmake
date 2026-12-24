if(BUILD_TESTING)
    set_tests_properties(agc_driver_compute_pipeline_ahead_wait PROPERTIES RUN_SERIAL TRUE TIMEOUT 60)
    set_property(TEST agc_driver_compute_pipeline_ahead_wait APPEND PROPERTY ENVIRONMENT_MODIFICATION "APS5_COMPILE_RESERVE_MB=set:0")
endif()
