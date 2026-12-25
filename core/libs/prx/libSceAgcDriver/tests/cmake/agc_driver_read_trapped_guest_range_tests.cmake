if(BUILD_TESTING AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_test(NAME agc_driver_read_trapped_guest_range_maps_fallback COMMAND agc_driver_read_trapped_guest_range_tests)
    set_tests_properties(agc_driver_read_trapped_guest_range_maps_fallback PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_NO_PROCMAP_QUERY=1" SKIP_RETURN_CODE 77 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
endif()
