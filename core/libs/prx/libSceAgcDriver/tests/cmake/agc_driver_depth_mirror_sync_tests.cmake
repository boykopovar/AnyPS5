if(BUILD_TESTING AND (MINGW OR (CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_SIZEOF_VOID_P EQUAL 8)))
    target_compile_definitions(agc_driver_depth_mirror_sync_tests PRIVATE APS5_AGC_ALLOCATION_COUNT=1)
endif()

if(BUILD_TESTING)
    set_tests_properties(agc_driver_depth_mirror_sync PROPERTIES FAIL_REGULAR_EXPRESSION "VUID-" TIMEOUT 60)
endif()
