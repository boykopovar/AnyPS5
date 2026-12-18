target_sources(libSceIcu PRIVATE Itou.cpp)

if(BUILD_TESTING)
    add_test_executable(guest_icu_itou_tests ${CMAKE_CURRENT_SOURCE_DIR}/tests/Itou.cpp)
    target_include_directories(guest_icu_itou_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_icu_itou_tests PRIVATE libSceIcu libc icu_common)
    configure_windows_unwind(guest_icu_itou_tests)
    add_test(NAME guest_icu_itou COMMAND guest_icu_itou_tests)
    set_tests_properties(guest_icu_itou PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(guest_icu_itou PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceIcu>")
    endif()
endif()
