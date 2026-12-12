if(BUILD_TESTING AND TEST agc_driver_direct_census)
    set_property(TEST agc_driver_direct_census APPEND PROPERTY ENVIRONMENT_MODIFICATION
        "APS5_TRACE_FRAMES=unset:" "APS5_TRACE_SECONDS=unset:" "APS5_TRACE_TRIGGER_FILE=unset:" "APS5_TRACE_SUMMARY_EVERY=unset:" "APS5_TRACE_BENCH=unset:")
endif()
