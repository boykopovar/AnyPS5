target_include_directories(agc_driver_packed_unorm4444_partial_write_tests PRIVATE $<TARGET_PROPERTY:shader_recompiler_agc_driver,INTERFACE_INCLUDE_DIRECTORIES>)
if(BUILD_TESTING)
    add_test(NAME agc_driver_packed_unorm4444_partial_write_no_gpu_counter COMMAND agc_driver_packed_unorm4444_partial_write_tests no-gpu-counter)
    set_tests_properties(agc_driver_packed_unorm4444_partial_write_no_gpu_counter PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" SKIP_RETURN_CODE 77 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" TIMEOUT 30)
    if(WIN32)
        set_tests_properties(agc_driver_packed_unorm4444_partial_write_no_gpu_counter PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()
