add_test_executable(agc_profiles_tests EXCLUDE_FROM_ALL
        tests/Profiles.cpp
        Execution/src/Profiles.cpp
)
target_include_directories(agc_profiles_tests PRIVATE ${LIBS_INCLUDE_DIR})
set_target_properties(agc_profiles_tests PROPERTIES CXX_EXTENSIONS OFF)
configure_windows_unwind(agc_profiles_tests)

if(BUILD_TESTING)
    set_target_properties(agc_profiles_tests PROPERTIES EXCLUDE_FROM_ALL OFF)
    add_test(NAME agc_profiles COMMAND agc_profiles_tests)
    set_tests_properties(agc_profiles PROPERTIES TIMEOUT 20)
    if(MINGW)
        target_link_libraries(agc_profiles_tests PRIVATE libc)
        set_tests_properties(agc_profiles PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()
