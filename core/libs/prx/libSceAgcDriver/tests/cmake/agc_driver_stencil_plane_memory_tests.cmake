if(BUILD_TESTING)
    add_test(NAME agc_driver_stencil_plane_memory_rewatch_unimported COMMAND agc_driver_stencil_plane_memory_tests --rewatch-only)
    set_tests_properties(agc_driver_stencil_plane_memory_rewatch_unimported PROPERTIES
            ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_NO_HOST_IMPORT=1"
            SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(WIN32)
        set_tests_properties(agc_driver_stencil_plane_memory_rewatch_unimported PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    add_test(NAME agc_driver_stencil_plane_memory_no_write_watch COMMAND agc_driver_stencil_plane_memory_tests --rewatch-only)
    set_tests_properties(agc_driver_stencil_plane_memory_no_write_watch PROPERTIES
            ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_NO_PIPELINE_JOURNAL=1;APS5_NO_WRITE_WATCH=1"
            SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(WIN32)
        set_tests_properties(agc_driver_stencil_plane_memory_no_write_watch PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    add_test(NAME agc_driver_stencil_plane_guest_write_during_store COMMAND agc_driver_stencil_plane_memory_tests --guest-write-during-store)
    set_tests_properties(agc_driver_stencil_plane_guest_write_during_store PROPERTIES
            ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_NO_HOST_IMPORT=1" TIMEOUT 30 SKIP_RETURN_CODE 77 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(WIN32)
        set_tests_properties(agc_driver_stencil_plane_guest_write_during_store PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    foreach(watched partly wholly)
        add_test(NAME agc_driver_stencil_plane_guest_write_left_${watched}_watched COMMAND agc_driver_stencil_plane_memory_tests --guest-write-left-${watched}-watched)
        set_tests_properties(agc_driver_stencil_plane_guest_write_left_${watched}_watched PROPERTIES
                ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_NO_HOST_IMPORT=1" TIMEOUT 60 SKIP_RETURN_CODE 77 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
        if(WIN32)
            set_tests_properties(agc_driver_stencil_plane_guest_write_left_${watched}_watched PROPERTIES ENVIRONMENT_MODIFICATION
                    "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endif()
    endforeach()
    add_test(NAME agc_driver_stencil_plane_memory_unimported COMMAND agc_driver_stencil_plane_memory_tests)
    set_tests_properties(agc_driver_stencil_plane_memory_unimported PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_NO_HOST_IMPORT=1" SKIP_RETURN_CODE 77 TIMEOUT 120)
    if(WIN32)
        set_tests_properties(agc_driver_stencil_plane_memory_unimported PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()
