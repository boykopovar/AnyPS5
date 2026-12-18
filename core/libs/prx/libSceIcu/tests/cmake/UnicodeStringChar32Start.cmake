target_sources(libSceIcu PRIVATE UnicodeStringChar32Start.cpp)

if(BUILD_TESTING)
    add_test_executable(guest_icu_unicode_string_char32_start_tests ${CMAKE_CURRENT_SOURCE_DIR}/tests/UnicodeStringChar32Start.cpp)
    target_include_directories(guest_icu_unicode_string_char32_start_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_icu_unicode_string_char32_start_tests PRIVATE libSceIcu libc icu_common)
    configure_windows_unwind(guest_icu_unicode_string_char32_start_tests)
    add_test(NAME guest_icu_unicode_string_char32_start COMMAND guest_icu_unicode_string_char32_start_tests)
    set_tests_properties(guest_icu_unicode_string_char32_start PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(guest_icu_unicode_string_char32_start PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceIcu>")
    endif()
endif()
