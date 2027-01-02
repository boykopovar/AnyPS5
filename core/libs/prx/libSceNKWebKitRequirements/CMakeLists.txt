include(${CMAKE_SOURCE_DIR}/cmake/Zlib.cmake)

include(${CMAKE_SOURCE_DIR}/cmake/LibXml2.cmake)
include(${CMAKE_SOURCE_DIR}/cmake/LibPsl.cmake)
include(${CMAKE_SOURCE_DIR}/cmake/LibWpe.cmake)

add_library(libSceNKWebKitRequirements SHARED EXCLUDE_FROM_ALL Export.cpp Zlib.cpp src/Sqlite.cpp Jpeg.cpp Xml.cpp Psl.cpp Wpe.cpp)
target_include_directories(libSceNKWebKitRequirements PRIVATE ${LIBS_INCLUDE_DIR}
    ${CMAKE_SOURCE_DIR}/3rdparty/libjpeg-turbo/src
    ${CMAKE_BINARY_DIR}/libjpeg-turbo/include
    ${CMAKE_SOURCE_DIR}/3rdparty/libxml2/include
    ${CMAKE_BINARY_DIR}/3rdparty/libxml2
    ${CMAKE_SOURCE_DIR}/3rdparty/libpsl/include
    ${CMAKE_BINARY_DIR}/3rdparty/libpsl)
set_target_properties(libSceNKWebKitRequirements PROPERTIES CXX_EXTENSIONS OFF)
configure_windows_unwind(libSceNKWebKitRequirements)
target_link_libraries(libSceNKWebKitRequirements PRIVATE sqlite3 zlibstatic jpeg_turbo LibXml2 psl wpe_key_unicode)
if(MINGW OR CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_options(libSceNKWebKitRequirements PRIVATE LINKER:--exclude-libs,ALL)
endif()

if(BUILD_TESTING)
    add_test_executable(guest_nk_req_sqlite_tests ${LIBS_INCLUDE_DIR}/tests/GuestNKWebKitSqlite.cpp)
    target_include_directories(guest_nk_req_sqlite_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_nk_req_sqlite_tests PRIVATE libSceNKWebKitRequirements libc)
    configure_windows_unwind(guest_nk_req_sqlite_tests)
    add_test(NAME guest_nk_req_sqlite COMMAND guest_nk_req_sqlite_tests)
    set_tests_properties(guest_nk_req_sqlite PROPERTIES TIMEOUT 30)
    if(WIN32)
        set_tests_properties(guest_nk_req_sqlite PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceNKWebKitRequirements>")
    endif()

    add_test_executable(guest_nk_req_sqlite_binding_tests tests/SqliteBindingDestructors.cpp src/Sqlite.cpp)
    target_include_directories(guest_nk_req_sqlite_binding_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_nk_req_sqlite_binding_tests PRIVATE sqlite3 libc zarchive)
    configure_windows_unwind(guest_nk_req_sqlite_binding_tests)
    foreach(mode IN ITEMS lifetime errors conversion threads registration archive)
        add_test(NAME guest_nk_req_sqlite_binding_${mode} COMMAND guest_nk_req_sqlite_binding_tests ${mode})
        set_tests_properties(guest_nk_req_sqlite_binding_${mode} PROPERTIES TIMEOUT 30)
        if(WIN32)
            set_tests_properties(guest_nk_req_sqlite_binding_${mode} PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endif()
    endforeach()

    add_test_executable(guest_nk_req_wpe_tests tests/Wpe.cpp)
    target_include_directories(guest_nk_req_wpe_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_nk_req_wpe_tests PRIVATE libSceNKWebKitRequirements libc)
    configure_windows_unwind(guest_nk_req_wpe_tests)
    add_test(NAME guest_nk_req_wpe COMMAND guest_nk_req_wpe_tests)
    set_tests_properties(guest_nk_req_wpe PROPERTIES TIMEOUT 30)
    if(WIN32)
        set_tests_properties(guest_nk_req_wpe PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceNKWebKitRequirements>")
    endif()

    add_test_executable(guest_webkit_zlib_tests ${LIBS_INCLUDE_DIR}/tests/GuestWebKitZlib.cpp)
    target_include_directories(guest_webkit_zlib_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_webkit_zlib_tests PRIVATE libSceNKWebKitRequirements libc)
    configure_windows_unwind(guest_webkit_zlib_tests)
    add_test(NAME guest_webkit_zlib COMMAND guest_webkit_zlib_tests)
    set_tests_properties(guest_webkit_zlib PROPERTIES TIMEOUT 30)
    if(WIN32)
        set_tests_properties(guest_webkit_zlib PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceNKWebKitRequirements>")
    endif()

    add_test_executable(guest_nk_req_xmldiagnostics_tests tests/XmlDiagnostics.cpp)
    target_include_directories(guest_nk_req_xmldiagnostics_tests PRIVATE
        ${LIBS_INCLUDE_DIR} ${CMAKE_SOURCE_DIR}/3rdparty/libxml2/include ${CMAKE_BINARY_DIR}/3rdparty/libxml2)
    target_link_libraries(guest_nk_req_xmldiagnostics_tests PRIVATE libSceNKWebKitRequirements LibXml2 libc)
    configure_windows_unwind(guest_nk_req_xmldiagnostics_tests)
    add_test(NAME guest_nk_req_xmldiagnostics COMMAND guest_nk_req_xmldiagnostics_tests)
    set_tests_properties(guest_nk_req_xmldiagnostics PROPERTIES TIMEOUT 30)
    if(WIN32)
        set_tests_properties(guest_nk_req_xmldiagnostics PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceNKWebKitRequirements>")
    endif()

    add_test_executable(guest_webkit_gzip_tests ${LIBS_INCLUDE_DIR}/tests/GuestWebkitGzip.cpp)
    target_include_directories(guest_webkit_gzip_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_webkit_gzip_tests PRIVATE libSceNKWebKitRequirements zlibstatic)
    configure_windows_unwind(guest_webkit_gzip_tests)
    add_test(NAME guest_webkit_gzip COMMAND guest_webkit_gzip_tests)
    add_test(NAME guest_webkit_gzip_large_totals COMMAND guest_webkit_gzip_tests --large-totals)
    add_test(NAME guest_webkit_gzip_large_trailer COMMAND guest_webkit_gzip_tests --large-gzip)
    set_tests_properties(guest_webkit_gzip guest_webkit_gzip_large_totals guest_webkit_gzip_large_trailer PROPERTIES TIMEOUT 90)
    if(WIN32)
        set_tests_properties(guest_webkit_gzip guest_webkit_gzip_large_totals guest_webkit_gzip_large_trailer PROPERTIES
            ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceNKWebKitRequirements>")
    endif()

    add_test_executable(guest_nk_req_jpeg_error_state_tests tests/JpegErrorState.cpp)
    target_include_directories(guest_nk_req_jpeg_error_state_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_nk_req_jpeg_error_state_tests PRIVATE libSceNKWebKitRequirements jpeg_turbo libc)
    configure_windows_unwind(guest_nk_req_jpeg_error_state_tests)
    add_test(NAME guest_nk_req_jpeg_error_state COMMAND guest_nk_req_jpeg_error_state_tests)
    set_tests_properties(guest_nk_req_jpeg_error_state PROPERTIES TIMEOUT 30)
    if(WIN32)
        set_tests_properties(guest_nk_req_jpeg_error_state PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceNKWebKitRequirements>")
    endif()

    foreach(topic IN ITEMS Jpeg Xml Psl)
        string(TOLOWER ${topic} test_name)
        add_test_executable(guest_nk_req_${test_name}_tests tests/${topic}.cpp)
        target_include_directories(guest_nk_req_${test_name}_tests PRIVATE
            ${LIBS_INCLUDE_DIR}
            ${CMAKE_SOURCE_DIR}/3rdparty/libjpeg-turbo/src
            ${CMAKE_BINARY_DIR}/libjpeg-turbo/include
            ${CMAKE_SOURCE_DIR}/3rdparty/libxml2/include
            ${CMAKE_BINARY_DIR}/3rdparty/libxml2
            ${CMAKE_SOURCE_DIR}/3rdparty/libpsl/include
            ${CMAKE_BINARY_DIR}/3rdparty/libpsl)
        target_link_libraries(guest_nk_req_${test_name}_tests PRIVATE libSceNKWebKitRequirements jpeg_turbo LibXml2 psl libc)
        configure_windows_unwind(guest_nk_req_${test_name}_tests)
        add_test(NAME guest_nk_req_${test_name} COMMAND guest_nk_req_${test_name}_tests)
        set_tests_properties(guest_nk_req_${test_name} PROPERTIES TIMEOUT 30)
        if(topic STREQUAL "Jpeg")
            add_test(NAME guest_nk_req_jpeg_diagnostic_output COMMAND guest_nk_req_jpeg_tests --diagnostic-output)
            set_tests_properties(guest_nk_req_jpeg_diagnostic_output PROPERTIES
                TIMEOUT 30 PASS_REGULAR_EXPRESSION "Corrupt JPEG data: 1 extraneous bytes before marker")
            add_test(NAME guest_nk_req_jpeg_create_object COMMAND guest_nk_req_jpeg_tests --create-object)
            set_tests_properties(guest_nk_req_jpeg_create_object PROPERTIES TIMEOUT 30)
            if(WIN32)
                set_tests_properties(guest_nk_req_jpeg_diagnostic_output guest_nk_req_jpeg_create_object PROPERTIES ENVIRONMENT_MODIFICATION
                    "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceNKWebKitRequirements>")
            endif()
        endif()
        if(WIN32)
            set_tests_properties(guest_nk_req_${test_name} PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceNKWebKitRequirements>")
        endif()
        if(topic STREQUAL "Psl")
            file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/guest_nk_req_psl)
            set_tests_properties(guest_nk_req_psl PROPERTIES WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/guest_nk_req_psl)
        endif()
    endforeach()
    add_test_executable(guest_nk_req_jpeg_messages_tests tests/JpegMessages.cpp)
    target_include_directories(guest_nk_req_jpeg_messages_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_nk_req_jpeg_messages_tests PRIVATE libSceNKWebKitRequirements jpeg_turbo libc)
    configure_windows_unwind(guest_nk_req_jpeg_messages_tests)
    add_test(NAME guest_nk_req_jpeg_messages COMMAND guest_nk_req_jpeg_messages_tests)
    set_tests_properties(guest_nk_req_jpeg_messages PROPERTIES TIMEOUT 30)
    if(WIN32)
        set_tests_properties(guest_nk_req_jpeg_messages PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceNKWebKitRequirements>")
    endif()
endif()

if(BUILD_TESTING)
    add_test_executable(guest_ubsan_cfi_tests ${LIBS_INCLUDE_DIR}/tests/GuestUbsanCfi.cpp)
    target_include_directories(guest_ubsan_cfi_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_ubsan_cfi_tests PRIVATE libSceNKWebKitRequirements libkernel_sys libc)
    configure_windows_unwind(guest_ubsan_cfi_tests)
    add_test(NAME guest_ubsan_cfi COMMAND guest_ubsan_cfi_tests)
    set_tests_properties(guest_ubsan_cfi PROPERTIES TIMEOUT 30)
    if(WIN32)
        set_tests_properties(guest_ubsan_cfi PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceNKWebKitRequirements>\;$<TARGET_FILE_DIR:libkernel_sys>")
    endif()
endif()

if(BUILD_TESTING)
    add_test_executable(guest_nk_req_jpeg_restart_tests tests/JpegRestart.cpp)
    target_include_directories(guest_nk_req_jpeg_restart_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_nk_req_jpeg_restart_tests PRIVATE libSceNKWebKitRequirements jpeg_turbo libc)
    configure_windows_unwind(guest_nk_req_jpeg_restart_tests)
    add_test(NAME guest_nk_req_jpeg_restart COMMAND guest_nk_req_jpeg_restart_tests)
    set_tests_properties(guest_nk_req_jpeg_restart PROPERTIES TIMEOUT 30)
    if(WIN32)
        set_tests_properties(guest_nk_req_jpeg_restart PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceNKWebKitRequirements>")
    endif()

    add_test_executable(guest_nk_req_jpeg_create_guest_access_tests tests/JpegCreateGuestAccess.cpp)
    target_include_directories(guest_nk_req_jpeg_create_guest_access_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_nk_req_jpeg_create_guest_access_tests PRIVATE libSceNKWebKitRequirements libc)
    configure_windows_unwind(guest_nk_req_jpeg_create_guest_access_tests)
    add_test(NAME guest_nk_req_jpeg_create_guest_access COMMAND guest_nk_req_jpeg_create_guest_access_tests)
    set_tests_properties(guest_nk_req_jpeg_create_guest_access PROPERTIES TIMEOUT 30)
    if(WIN32)
        set_tests_properties(guest_nk_req_jpeg_create_guest_access PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceNKWebKitRequirements>")
    endif()
endif()
