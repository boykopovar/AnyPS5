if(BUILD_TESTING)
    add_test_executable(agc_mapped_copy_tests
            tests/MappedCopy.cpp
            $<TARGET_OBJECTS:agc_guest_memory_test_objects>
    )
    target_include_directories(agc_mapped_copy_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(agc_mapped_copy_tests PRIVATE shader_recompiler_agc_driver libc)
    set_target_properties(agc_mapped_copy_tests PROPERTIES CXX_EXTENSIONS OFF)
    configure_windows_unwind(agc_mapped_copy_tests)

    set(agcMappedCopyModes valid reset partial reuse boundaries hooks committed compare-reset compare-differs compare-prefix)
    if(WIN32)
        list(APPEND agcMappedCopyModes compare-host)
    endif()
    foreach(mode IN LISTS agcMappedCopyModes)
        add_test(NAME agc_mapped_copy_${mode} COMMAND agc_mapped_copy_tests ${mode})
        set_tests_properties(agc_mapped_copy_${mode} PROPERTIES TIMEOUT 20)
        if(WIN32)
            set_tests_properties(agc_mapped_copy_${mode} PROPERTIES ENVIRONMENT_MODIFICATION
                    "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endif()
    endforeach()
    if(WIN32)
        add_test(NAME agc_mapped_copy_compare-host_queried COMMAND agc_mapped_copy_tests compare-host)
        set_tests_properties(agc_mapped_copy_compare-host_queried PROPERTIES TIMEOUT 20 ENVIRONMENT "APS5_NO_HOST_COMPARE_MEMO=1" ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()
