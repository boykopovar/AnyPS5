add_library(libSceMouse SHARED EXCLUDE_FROM_ALL
    ${CMAKE_CURRENT_SOURCE_DIR}/InventoryExports.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Export.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/mouse_impl.cpp
)
target_include_directories(libSceMouse PRIVATE ${LIBS_INCLUDE_DIR})
set_target_properties(libSceMouse PROPERTIES CXX_EXTENSIONS OFF)
configure_windows_unwind(libSceMouse)

if(BUILD_TESTING)
    add_test_executable(mouse_absolute_tests ${CMAKE_CURRENT_SOURCE_DIR}/tests/MouseAbsolute.cpp)
    target_include_directories(mouse_absolute_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(mouse_absolute_tests PRIVATE libSceMouse libkernel libc ${CMAKE_DL_LIBS})
    configure_windows_unwind(mouse_absolute_tests)
    add_test(NAME mouse_absolute_position COMMAND mouse_absolute_tests)
    if(WIN32)
        set_tests_properties(mouse_absolute_position PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceMouse>")
    endif()
    add_test_executable(mouse_query_tests ${CMAKE_CURRENT_SOURCE_DIR}/tests/MouseQueries.cpp)
    target_include_directories(mouse_query_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(mouse_query_tests PRIVATE libSceMouse libkernel libc)
    configure_windows_unwind(mouse_query_tests)
    add_test(NAME mouse_queries COMMAND mouse_query_tests)
    if(WIN32)
        set_tests_properties(mouse_queries PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceMouse>")
    endif()
    add_test_executable(mouse_virtual_device_tests ${CMAKE_CURRENT_SOURCE_DIR}/tests/MouseVirtualDevice.cpp)
    target_include_directories(mouse_virtual_device_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(mouse_virtual_device_tests PRIVATE libSceMouse libkernel libc)
    configure_windows_unwind(mouse_virtual_device_tests)
    add_test(NAME mouse_virtual_device COMMAND mouse_virtual_device_tests)
    if(WIN32)
        set_tests_properties(mouse_virtual_device PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceMouse>")
    endif()
endif()

if(BUILD_TESTING)
    add_test_executable(mouse_tests
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/Mouse.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../libSceVideoOut/src/MouseInput.cpp
    )
    target_include_directories(mouse_tests PRIVATE ${LIBS_INCLUDE_DIR} ${ANYPS5_SDL2_INCLUDE_DIR})
    target_link_libraries(mouse_tests PRIVATE libSceMouse libSceIme libkernel libc SDL2-static)
    configure_windows_unwind(mouse_tests)
    add_test(NAME mouse_input COMMAND mouse_tests)
    if(WIN32)
        set_tests_properties(mouse_input PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceMouse>;PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceIme>")
    endif()
    add_test_executable(guest_mouse_bounds_tests ${CMAKE_CURRENT_SOURCE_DIR}/tests/MouseBounds.cpp)
    target_include_directories(guest_mouse_bounds_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_mouse_bounds_tests PRIVATE libSceMouse libkernel libc)
    configure_windows_unwind(guest_mouse_bounds_tests)
    add_test(NAME guest_mouse_bounds COMMAND guest_mouse_bounds_tests)
    if(WIN32)
        set_tests_properties(guest_mouse_bounds PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceMouse>")
    endif()
endif()
