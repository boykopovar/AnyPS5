include(${CMAKE_SOURCE_DIR}/cmake/LibXml2.cmake)

add_library(libScePlayGo SHARED EXCLUDE_FROM_ALL Export.cpp)
target_include_directories(libScePlayGo PRIVATE ${LIBS_INCLUDE_DIR})
target_link_libraries(libScePlayGo PRIVATE LibXml2)
configure_windows_unwind(libScePlayGo)

if(BUILD_TESTING)
    add_test_executable(guest_playgo_tests ${LIBS_INCLUDE_DIR}/tests/GuestPlayGo.cpp)
    target_include_directories(guest_playgo_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_playgo_tests PRIVATE libScePlayGo libc zarchive)
    configure_windows_unwind(guest_playgo_tests)
    add_test(NAME guest_playgo COMMAND guest_playgo_tests)
    if(WIN32)
        set_tests_properties(guest_playgo PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libScePlayGo>")
    endif()

    add_test_executable(guest_playgo_bounds_tests ${LIBS_INCLUDE_DIR}/tests/GuestPlayGoBounds.cpp)
    target_include_directories(guest_playgo_bounds_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_playgo_bounds_tests PRIVATE libScePlayGo libc)
    configure_windows_unwind(guest_playgo_bounds_tests)
    add_test(NAME guest_playgo_bounds COMMAND guest_playgo_bounds_tests)
    set_tests_properties(guest_playgo_bounds PROPERTIES TIMEOUT 30)
    if(WIN32)
        set_tests_properties(guest_playgo_bounds PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libScePlayGo>")
    endif()
endif()
