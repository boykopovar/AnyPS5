if(BUILD_TESTING AND WIN32)
    set_tests_properties(agc_driver_flip_wait_unlocked PROPERTIES TIMEOUT 30)
endif()
