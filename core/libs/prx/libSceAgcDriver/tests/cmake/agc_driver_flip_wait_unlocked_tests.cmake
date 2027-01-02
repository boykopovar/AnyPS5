if(BUILD_TESTING AND WIN32)
    set_tests_properties(agc_driver_flip_wait_unlocked PROPERTIES TIMEOUT 30)
    set_property(TEST agc_driver_flip_wait_unlocked APPEND PROPERTY ENVIRONMENT "APS5_UNLOCKED_FLIP_SETTLE=1")
    add_test(NAME agc_driver_flip_wait_locked COMMAND agc_driver_flip_wait_unlocked_tests --locked)
    set_tests_properties(agc_driver_flip_wait_locked PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" SKIP_RETURN_CODE 77 TIMEOUT 30
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" ENVIRONMENT_MODIFICATION "APS5_UNLOCKED_FLIP_SETTLE=unset:")
    set_property(TEST agc_driver_flip_wait_locked APPEND PROPERTY ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
endif()
