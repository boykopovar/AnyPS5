target_sources(libSceIcu PRIVATE PathAbsolute.cpp)

if(BUILD_TESTING)
    add_test_executable(guest_icu_path_absolute_tests ${CMAKE_CURRENT_SOURCE_DIR}/tests/PathAbsolute.cpp)
    target_include_directories(guest_icu_path_absolute_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_icu_path_absolute_tests PRIVATE libSceIcu libc)
    configure_windows_unwind(guest_icu_path_absolute_tests)
    add_test(NAME guest_icu_path_absolute COMMAND guest_icu_path_absolute_tests)
    set_tests_properties(guest_icu_path_absolute PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(guest_icu_path_absolute PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceIcu>")
    endif()
endif()
