if(BUILD_TESTING)
    set_tests_properties(agc_driver_compute_pipeline_ahead_wait PROPERTIES RUN_SERIAL TRUE TIMEOUT 60)
endif()
