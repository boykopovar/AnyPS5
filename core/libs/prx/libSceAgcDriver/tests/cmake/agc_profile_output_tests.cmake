if(BUILD_TESTING)
    add_test_executable(agc_profile_output_tests tests/ProfileOutput.cpp Execution/src/ProfileOutput.cpp)
    target_include_directories(agc_profile_output_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(agc_profile_output_tests PRIVATE libc)
    configure_windows_unwind(agc_profile_output_tests)
    add_test(NAME agc_profile_output COMMAND agc_profile_output_tests)
    set_tests_properties(agc_profile_output PROPERTIES TIMEOUT 20)
    add_test(NAME agc_profile_output_merged COMMAND ${CMAKE_COMMAND}
            -DFIXTURE=$<TARGET_FILE:agc_profile_output_tests>
            -DOUTPUT_ROOT=${CMAKE_CURRENT_BINARY_DIR}/profile-output-tests
            -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/ProfileOutputMerged.cmake)
    set_tests_properties(agc_profile_output_merged PROPERTIES TIMEOUT 25)
    if(WIN32)
        set_tests_properties(agc_profile_output agc_profile_output_merged PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()
