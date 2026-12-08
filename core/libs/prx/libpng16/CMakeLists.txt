include(${CMAKE_SOURCE_DIR}/cmake/LibPng.cmake)

add_bundled_libpng(png_guest_backend)
if(WIN32)
    target_compile_definitions(png_guest_backend PUBLIC "PNGCBAPI=__attribute__((sysv_abi))")
endif()
target_compile_options(png_guest_backend PRIVATE "SHELL:-include \"${CMAKE_CURRENT_SOURCE_DIR}/include/GuestStdio.h\"")

add_library(libpng16 SHARED EXCLUDE_FROM_ALL Errors.cpp Export.cpp Getters.cpp GuestStdio.cpp IntegerReaders.cpp Jumps.cpp Memory.cpp Reading.cpp
    Setters.cpp Simplified.cpp Writing.cpp)
target_include_directories(libpng16 PRIVATE ${LIBS_INCLUDE_DIR})
target_link_libraries(libpng16 PRIVATE png_guest_backend libc)
configure_windows_unwind(libpng16)
target_compile_options(libpng16 PRIVATE -Wno-deprecated-declarations)
if(MINGW OR CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_options(libpng16 PRIVATE "LINKER:--exclude-libs,$<TARGET_FILE_NAME:png_guest_backend>")
endif()

if(BUILD_TESTING)
    add_test_executable(guest_libpng16_integers_tests ${LIBS_INCLUDE_DIR}/tests/GuestLibPng16Integers.cpp)
    target_include_directories(guest_libpng16_integers_tests PRIVATE ${LIBS_INCLUDE_DIR}
        $<TARGET_PROPERTY:png_guest_backend,INTERFACE_INCLUDE_DIRECTORIES>
        $<TARGET_PROPERTY:zlibstatic,INTERFACE_INCLUDE_DIRECTORIES>)
    target_compile_definitions(guest_libpng16_integers_tests PRIVATE $<TARGET_PROPERTY:png_guest_backend,INTERFACE_COMPILE_DEFINITIONS>)
    target_link_libraries(guest_libpng16_integers_tests PRIVATE libpng16 libc)
    configure_windows_unwind(guest_libpng16_integers_tests)
    add_test(NAME guest_libpng16_integers COMMAND guest_libpng16_integers_tests)

    add_test_executable(guest_libpng16_tests ${LIBS_INCLUDE_DIR}/tests/GuestLibPng16.cpp)
    target_include_directories(guest_libpng16_tests PRIVATE ${LIBS_INCLUDE_DIR}
        $<TARGET_PROPERTY:png_guest_backend,INTERFACE_INCLUDE_DIRECTORIES>
        $<TARGET_PROPERTY:zlibstatic,INTERFACE_INCLUDE_DIRECTORIES>)
    target_compile_definitions(guest_libpng16_tests PRIVATE $<TARGET_PROPERTY:png_guest_backend,INTERFACE_COMPILE_DEFINITIONS>)
    target_link_libraries(guest_libpng16_tests PRIVATE libpng16 libc)
    configure_windows_unwind(guest_libpng16_tests)
    add_test(NAME guest_libpng16 COMMAND guest_libpng16_tests)
endif()
