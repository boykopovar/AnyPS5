add_library(libSceVideodec2 SHARED EXCLUDE_FROM_ALL
        ${CMAKE_CURRENT_SOURCE_DIR}/InventoryExports.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Export.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Unimplemented.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/HevcMetadata.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/AvcMetadata.cpp
)

target_include_directories(libSceVideodec2 PRIVATE ${LIBS_INCLUDE_DIR})
configure_windows_unwind(libSceVideodec2)

target_link_libraries(libSceVideodec2 PRIVATE ffmpeg libkernel_sys)

if(BUILD_TESTING)
    add_test_executable(guest_hevc_metadata_tests ${LIBS_INCLUDE_DIR}/tests/GuestHevcMetadata.cpp)
    target_include_directories(guest_hevc_metadata_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_hevc_metadata_tests PRIVATE libSceVideodec2 libc)
    configure_windows_unwind(guest_hevc_metadata_tests)
    add_test(NAME guest_hevc_metadata COMMAND guest_hevc_metadata_tests)
    set_tests_properties(guest_hevc_metadata PROPERTIES TIMEOUT 10)
    if(WIN32)
        set_tests_properties(guest_hevc_metadata PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceVideodec2>")
    endif()

    add_test_executable(guest_videodec2_tests ${LIBS_INCLUDE_DIR}/tests/GuestVideodec2.cpp)
    target_include_directories(guest_videodec2_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_videodec2_tests PRIVATE libSceVideodec2 libc)
    configure_windows_unwind(guest_videodec2_tests)
    add_test(NAME guest_videodec2 COMMAND guest_videodec2_tests)
    file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/guest_videodec2_ps4)
    add_test(NAME guest_videodec2_ps4_process COMMAND guest_videodec2_tests --ps4-process
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/guest_videodec2_ps4)
    if(WIN32)
        set_tests_properties(guest_videodec2 guest_videodec2_ps4_process PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceVideodec2>")
    endif()

    add_test_executable(guest_videodec2_hevc_aliases_tests ${LIBS_INCLUDE_DIR}/tests/GuestVideodec2HevcAliases.cpp)
    target_include_directories(guest_videodec2_hevc_aliases_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_videodec2_hevc_aliases_tests PRIVATE libSceVideodec2 libc)
    configure_windows_unwind(guest_videodec2_hevc_aliases_tests)
    add_test(NAME guest_videodec2_hevc_aliases COMMAND guest_videodec2_hevc_aliases_tests)
    set_tests_properties(guest_videodec2_hevc_aliases PROPERTIES TIMEOUT 10)
    if(WIN32)
        set_tests_properties(guest_videodec2_hevc_aliases PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceVideodec2>")
    endif()

    add_test_executable(guest_videodec2_unimplemented_tests ${LIBS_INCLUDE_DIR}/tests/GuestVideodec2Unimplemented.cpp)
    target_include_directories(guest_videodec2_unimplemented_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_videodec2_unimplemented_tests PRIVATE libSceVideodec2 libc)
    configure_windows_unwind(guest_videodec2_unimplemented_tests)
    add_test(NAME guest_videodec2_unimplemented COMMAND guest_videodec2_unimplemented_tests)
    if(WIN32)
        set_tests_properties(guest_videodec2_unimplemented PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceVideodec2>")
    endif()

    add_test_executable(guest_videodec2_create_decoder_bid_tests ${LIBS_INCLUDE_DIR}/tests/GuestVideodec2CreateDecoderBid.cpp)
    target_include_directories(guest_videodec2_create_decoder_bid_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_videodec2_create_decoder_bid_tests PRIVATE libSceVideodec2 libc)
    configure_windows_unwind(guest_videodec2_create_decoder_bid_tests)
    add_test(NAME guest_videodec2_create_decoder_bid COMMAND guest_videodec2_create_decoder_bid_tests)
    set_tests_properties(guest_videodec2_create_decoder_bid PROPERTIES TIMEOUT 10)
    if(WIN32)
        set_tests_properties(guest_videodec2_create_decoder_bid PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceVideodec2>")
    endif()

    add_test_executable(guest_videodec2_map_memory_tests ${LIBS_INCLUDE_DIR}/tests/GuestVideodec2MapMemory.cpp)
    target_include_directories(guest_videodec2_map_memory_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_videodec2_map_memory_tests PRIVATE libSceVideodec2 libc)
    configure_windows_unwind(guest_videodec2_map_memory_tests)
    add_test(NAME guest_videodec2_map_memory COMMAND guest_videodec2_map_memory_tests)
    set_tests_properties(guest_videodec2_map_memory PROPERTIES TIMEOUT 10)
    if(WIN32)
        set_tests_properties(guest_videodec2_map_memory PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceVideodec2>")
    endif()

    add_test_executable(guest_videodec2_picture_info_pointers_tests ${LIBS_INCLUDE_DIR}/tests/GuestVideodec2PictureInfoPointers.cpp)
    target_include_directories(guest_videodec2_picture_info_pointers_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_videodec2_picture_info_pointers_tests PRIVATE libSceVideodec2 libc)
    configure_windows_unwind(guest_videodec2_picture_info_pointers_tests)
    add_test(NAME guest_videodec2_picture_info_pointers COMMAND guest_videodec2_picture_info_pointers_tests)
    set_tests_properties(guest_videodec2_picture_info_pointers PROPERTIES TIMEOUT 10)
    if(WIN32)
        set_tests_properties(guest_videodec2_picture_info_pointers PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceVideodec2>")
    endif()
endif()
