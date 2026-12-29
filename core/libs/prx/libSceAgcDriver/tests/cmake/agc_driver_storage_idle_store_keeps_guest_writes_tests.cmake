if(BUILD_TESTING)
    add_test(NAME agc_driver_storage_idle_store_keeps_guest_writes_unimported COMMAND agc_driver_storage_idle_store_keeps_guest_writes_tests)
    set_tests_properties(agc_driver_storage_idle_store_keeps_guest_writes_unimported PROPERTIES
            ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_NO_HOST_IMPORT=1" TIMEOUT 60 SKIP_RETURN_CODE 77 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(WIN32)
        set_tests_properties(agc_driver_storage_idle_store_keeps_guest_writes_unimported PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    add_test(NAME agc_driver_storage_direct_write_back_once COMMAND agc_driver_storage_idle_store_keeps_guest_writes_tests --direct-write-back)
    set_tests_properties(agc_driver_storage_direct_write_back_once PROPERTIES
            ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_NO_HOST_IMPORT=1" TIMEOUT 60 SKIP_RETURN_CODE 77 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(WIN32)
        set_tests_properties(agc_driver_storage_direct_write_back_once PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    add_test(NAME agc_driver_storage_late_guest_write_warned COMMAND agc_driver_storage_idle_store_keeps_guest_writes_tests --dropped-results)
    set_tests_properties(agc_driver_storage_late_guest_write_warned PROPERTIES
            ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_NO_HOST_IMPORT=1" TIMEOUT 60 SKIP_RETURN_CODE 77 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(WIN32)
        set_tests_properties(agc_driver_storage_late_guest_write_warned PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    add_test(NAME agc_driver_storage_two_pending_write_back_once COMMAND agc_driver_storage_idle_store_keeps_guest_writes_tests --two-pending-write-back)
    set_tests_properties(agc_driver_storage_two_pending_write_back_once PROPERTIES
            ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_NO_HOST_IMPORT=1" TIMEOUT 60 SKIP_RETURN_CODE 77 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(WIN32)
        set_tests_properties(agc_driver_storage_two_pending_write_back_once PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    add_test(NAME agc_driver_storage_overlapping_pending_order COMMAND agc_driver_storage_idle_store_keeps_guest_writes_tests --overlapping-pending-order)
    set_tests_properties(agc_driver_storage_overlapping_pending_order PROPERTIES
            ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_NO_HOST_IMPORT=1" TIMEOUT 60 SKIP_RETURN_CODE 77 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(WIN32)
        set_tests_properties(agc_driver_storage_overlapping_pending_order PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    add_test(NAME agc_driver_storage_overlapping_pending_order_imported COMMAND agc_driver_storage_idle_store_keeps_guest_writes_tests --overlapping-pending-order-imported)
    set_tests_properties(agc_driver_storage_overlapping_pending_order_imported PROPERTIES
            ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" TIMEOUT 60 SKIP_RETURN_CODE 77 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(WIN32)
        set_tests_properties(agc_driver_storage_overlapping_pending_order_imported PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    add_test(NAME agc_driver_storage_evict_behind_recorded_write COMMAND agc_driver_storage_idle_store_keeps_guest_writes_tests --evict-behind-recorded-write)
    set_tests_properties(agc_driver_storage_evict_behind_recorded_write PROPERTIES
            ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" TIMEOUT 60 SKIP_RETURN_CODE 77 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(WIN32)
        set_tests_properties(agc_driver_storage_evict_behind_recorded_write PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()
