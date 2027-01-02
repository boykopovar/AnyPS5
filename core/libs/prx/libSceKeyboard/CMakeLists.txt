add_library(libSceKeyboard SHARED EXCLUDE_FROM_ALL
    ${CMAKE_CURRENT_SOURCE_DIR}/Export.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/PadEmulate.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/keyboard_impl.cpp
)
target_include_directories(libSceKeyboard PRIVATE ${LIBS_INCLUDE_DIR})
target_link_libraries(libSceKeyboard PRIVATE libSceUserService)
set_target_properties(libSceKeyboard PROPERTIES CXX_EXTENSIONS OFF)
configure_windows_unwind(libSceKeyboard)

if(BUILD_TESTING)
    add_test_executable(keyboard_tests
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/Keyboard.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../libSceVideoOut/src/KeyboardInput.cpp
    )
    target_include_directories(keyboard_tests PRIVATE ${LIBS_INCLUDE_DIR} ${ANYPS5_SDL2_INCLUDE_DIR})
    target_link_libraries(keyboard_tests PRIVATE libSceKeyboard libSceIme libSceUserService libkernel libc SDL2-static)
    configure_windows_unwind(keyboard_tests)
    add_test(NAME keyboard_input COMMAND keyboard_tests)
    if(WIN32)
        set_tests_properties(keyboard_input PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceKeyboard>;PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceIme>")
    endif()
    add_test_executable(keyboard_dbg_alias_tests ${CMAKE_CURRENT_SOURCE_DIR}/tests/KeyboardDbgAliases.cpp)
    target_include_directories(keyboard_dbg_alias_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(keyboard_dbg_alias_tests PRIVATE libSceKeyboard libkernel libc)
    configure_windows_unwind(keyboard_dbg_alias_tests)
    add_test(NAME keyboard_dbg_alias COMMAND keyboard_dbg_alias_tests)
    if(WIN32)
        set_tests_properties(keyboard_dbg_alias PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceKeyboard>")
    endif()
    add_test_executable(keyboard_dialog_tests
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/KeyboardDialog.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../libSceVideoOut/src/KeyboardInput.cpp
    )
    target_include_directories(keyboard_dialog_tests PRIVATE ${LIBS_INCLUDE_DIR} ${ANYPS5_SDL2_INCLUDE_DIR})
    target_link_libraries(keyboard_dialog_tests PRIVATE libSceKeyboard libSceIme libSceUserService libkernel libc SDL2-static)
    configure_windows_unwind(keyboard_dialog_tests)
    add_test(NAME keyboard_dialog COMMAND keyboard_dialog_tests)
    add_test(NAME keyboard_ignored COMMAND keyboard_dialog_tests ignored)
    set_tests_properties(keyboard_ignored PROPERTIES ENVIRONMENT "APS5_NO_PAD_INPUT=1")
    if(WIN32)
        set_tests_properties(keyboard_dialog keyboard_ignored PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceKeyboard>;PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceIme>")
    endif()
    add_test_executable(guest_keyboard_bounds_tests ${CMAKE_CURRENT_SOURCE_DIR}/tests/KeyboardBounds.cpp)
    target_include_directories(guest_keyboard_bounds_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_keyboard_bounds_tests PRIVATE libSceKeyboard libSceUserService libkernel libc)
    configure_windows_unwind(guest_keyboard_bounds_tests)
    add_test(NAME guest_keyboard_bounds COMMAND guest_keyboard_bounds_tests)
    set_tests_properties(guest_keyboard_bounds PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(guest_keyboard_bounds PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceKeyboard>")
    endif()
endif()
