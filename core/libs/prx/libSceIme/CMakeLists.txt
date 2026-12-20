add_library(libSceIme SHARED EXCLUDE_FROM_ALL ${CMAKE_CURRENT_SOURCE_DIR}/Export.cpp ${CMAKE_CURRENT_SOURCE_DIR}/src/ModalDialog.cpp ${CMAKE_CURRENT_SOURCE_DIR}/src/PsnDialogNotice.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../libSceImeDialog/src/PadKeyboard.cpp)
target_include_directories(libSceIme PRIVATE ${LIBS_INCLUDE_DIR})
configure_windows_unwind(libSceIme)

if(BUILD_TESTING)
    add_test_executable(ime_clipboard_tests tests/ImeClipboard.cpp)
    target_include_directories(ime_clipboard_tests PRIVATE ${LIBS_INCLUDE_DIR})
    configure_host_test_executable(ime_clipboard_tests)
    add_test(NAME ime_clipboard COMMAND ime_clipboard_tests)

    add_test_executable(guest_ime_parameters_tests ${LIBS_INCLUDE_DIR}/tests/GuestImeParameters.cpp)
    target_include_directories(guest_ime_parameters_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_ime_parameters_tests PRIVATE libSceIme libc)
    configure_windows_unwind(guest_ime_parameters_tests)
    add_test(NAME guest_ime_parameters COMMAND guest_ime_parameters_tests)
    if(WIN32)
        set_tests_properties(guest_ime_parameters PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceIme>")
    endif()

    add_test_executable(ime_host_text_tests tests/HostText.cpp)
    target_include_directories(ime_host_text_tests PRIVATE ${LIBS_INCLUDE_DIR})
    configure_host_test_executable(ime_host_text_tests)
    add_test(NAME ime_host_text COMMAND ime_host_text_tests)

    add_test_executable(ime_composition_tests tests/Composition.cpp)
    target_include_directories(ime_composition_tests PRIVATE ${LIBS_INCLUDE_DIR})
    configure_host_test_executable(ime_composition_tests)
    add_test(NAME ime_composition COMMAND ime_composition_tests)

    add_test_executable(guest_ime_pad_route_tests ${LIBS_INCLUDE_DIR}/tests/GuestImePadRoute.cpp)
    target_include_directories(guest_ime_pad_route_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_ime_pad_route_tests PRIVATE libSceIme libc)
    configure_windows_unwind(guest_ime_pad_route_tests)
    add_test(NAME guest_ime_pad_route COMMAND guest_ime_pad_route_tests)
    if(WIN32)
        set_tests_properties(guest_ime_pad_route PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceIme>")
    endif()

    add_test_executable(guest_ime_keyboard_tests ${LIBS_INCLUDE_DIR}/tests/GuestImeKeyboard.cpp)
    target_include_directories(guest_ime_keyboard_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_ime_keyboard_tests PRIVATE libSceIme libc)
    configure_windows_unwind(guest_ime_keyboard_tests)
    add_test(NAME guest_ime_keyboard COMMAND guest_ime_keyboard_tests)
    if(WIN32)
        set_tests_properties(guest_ime_keyboard PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceIme>")
    endif()

    add_test_executable(guest_ime_keyboard_open_pointers_tests ${LIBS_INCLUDE_DIR}/tests/GuestImeKeyboardOpenPointers.cpp)
    target_include_directories(guest_ime_keyboard_open_pointers_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_ime_keyboard_open_pointers_tests PRIVATE libSceIme libc)
    configure_windows_unwind(guest_ime_keyboard_open_pointers_tests)
    add_test(NAME guest_ime_keyboard_open_pointers COMMAND guest_ime_keyboard_open_pointers_tests)
    if(WIN32)
        set_tests_properties(guest_ime_keyboard_open_pointers PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceIme>")
    endif()

    add_test_executable(guest_ime_filter_text_tests ${LIBS_INCLUDE_DIR}/tests/GuestImeFilterText.cpp)
    target_include_directories(guest_ime_filter_text_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_ime_filter_text_tests PRIVATE libSceIme libc)
    configure_windows_unwind(guest_ime_filter_text_tests)
    add_test(NAME guest_ime_filter_text COMMAND guest_ime_filter_text_tests)
    if(WIN32)
        set_tests_properties(guest_ime_filter_text PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceIme>")
    endif()

    add_test_executable(guest_ime_modal_dialog_tests ${LIBS_INCLUDE_DIR}/tests/GuestImeModalDialog.cpp)
    target_include_directories(guest_ime_modal_dialog_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_ime_modal_dialog_tests PRIVATE libSceIme libc)
    configure_windows_unwind(guest_ime_modal_dialog_tests)
    add_test(NAME guest_ime_modal_dialog COMMAND guest_ime_modal_dialog_tests)
    if(WIN32)
        set_tests_properties(guest_ime_modal_dialog PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceIme>")
    endif()

    add_test_executable(psn_dialog_notice_mode_tests ${LIBS_INCLUDE_DIR}/tests/PsnDialogNoticeMode.cpp)
    target_include_directories(psn_dialog_notice_mode_tests PRIVATE ${LIBS_INCLUDE_DIR})
    configure_host_test_executable(psn_dialog_notice_mode_tests)
    add_test(NAME psn_dialog_notice_mode COMMAND psn_dialog_notice_mode_tests)

    add_test_executable(psn_dialog_notice_tests ${LIBS_INCLUDE_DIR}/tests/PsnDialogNotice.cpp)
    target_include_directories(psn_dialog_notice_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(psn_dialog_notice_tests PRIVATE libSceIme libc)
    configure_windows_unwind(psn_dialog_notice_tests)
    add_test(NAME psn_dialog_notice COMMAND psn_dialog_notice_tests)
    if(WIN32)
        set_tests_properties(psn_dialog_notice PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceIme>")
    endif()

    add_test_executable(guest_ime_composition_tests ${LIBS_INCLUDE_DIR}/tests/GuestImeComposition.cpp)
    target_include_directories(guest_ime_composition_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_ime_composition_tests PRIVATE libSceIme libc)
    configure_windows_unwind(guest_ime_composition_tests)
    add_test(NAME guest_ime_composition COMMAND guest_ime_composition_tests)
    if(WIN32)
        set_tests_properties(guest_ime_composition PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceIme>")
    endif()

    add_test_executable(guest_ime_paste_tests ${LIBS_INCLUDE_DIR}/tests/GuestImePaste.cpp)
    target_include_directories(guest_ime_paste_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_ime_paste_tests PRIVATE libSceIme libc)
    configure_windows_unwind(guest_ime_paste_tests)
    add_test(NAME guest_ime_paste COMMAND guest_ime_paste_tests)
    if(WIN32)
        set_tests_properties(guest_ime_paste PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceIme>")
    endif()

    add_test_executable(guest_ime_open_tests ${LIBS_INCLUDE_DIR}/tests/GuestImeOpen.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../libSceVideoOut/src/ImeTextInput.cpp)
    target_include_directories(guest_ime_open_tests PRIVATE ${LIBS_INCLUDE_DIR} ${ANYPS5_SDL2_INCLUDE_DIR})
    target_link_libraries(guest_ime_open_tests PRIVATE libSceIme libc SDL2-static)
    configure_windows_unwind(guest_ime_open_tests)
    add_test(NAME guest_ime_open COMMAND guest_ime_open_tests)
    if(WIN32)
        set_tests_properties(guest_ime_open PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceIme>")
    endif()

    add_test_executable(guest_ime_for_test_function_tests ${LIBS_INCLUDE_DIR}/tests/GuestImeForTestFunction.cpp)
    target_include_directories(guest_ime_for_test_function_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_ime_for_test_function_tests PRIVATE libSceIme libc)
    configure_windows_unwind(guest_ime_for_test_function_tests)
    add_test(NAME guest_ime_for_test_function COMMAND guest_ime_for_test_function_tests)
    if(WIN32)
        set_tests_properties(guest_ime_for_test_function PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceIme>")
    endif()
endif()
