if(BUILD_TESTING AND WIN32)
    add_test(NAME agc_driver_transfer_queue_uploads_fallback COMMAND agc_driver_transfer_queue_uploads_tests --fallback)
    set_tests_properties(agc_driver_transfer_queue_uploads_fallback PROPERTIES
            ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" TIMEOUT 30 SKIP_RETURN_CODE 77 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
            ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
endif()
if(BUILD_TESTING)
    set_tests_properties(agc_driver_transfer_queue_uploads PROPERTIES TIMEOUT 30)
endif()
