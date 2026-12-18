add_library(libSceJsc SHARED EXCLUDE_FROM_ALL Export.cpp)
target_sources(libSceJsc PRIVATE LegacyExports.cpp src/PlacementNew.cpp src/WtfRandom.cpp src/WtfStringSearch.cpp src/WtfUrl.cpp)
target_include_directories(libSceJsc PRIVATE ${LIBS_INCLUDE_DIR})
target_link_libraries(libSceJsc PRIVATE libSceIcu)
target_sources(libSceJsc PRIVATE src/WtfHexNumber.cpp src/WtfMediaTime.cpp src/WtfSixCharacterHash.cpp src/WtfGraphemeClusters.cpp)
configure_windows_unwind(libSceJsc)
target_sources(libSceJsc PRIVATE src/WtfSha1.cpp)
target_sources(libSceJsc PRIVATE src/WtfUnicodeConversion.cpp)
target_link_libraries(libSceJsc PRIVATE icu_common)

target_sources(libSceJsc PRIVATE src/ApiBridge.cpp)
target_sources(libSceJsc PRIVATE src/WtfBase64.cpp)
target_sources(libSceJsc PRIVATE src/WtfPageBlock.cpp)
target_sources(libSceJsc PRIVATE src/WtfCpuTime.cpp)
target_sources(libSceJsc PRIVATE src/WtfDataLog.cpp)
target_sources(libSceJsc PRIVATE src/InspectorAccessors.cpp)
target_sources(libSceJsc PRIVATE src/HandleSet.cpp)
target_sources(libSceJsc PRIVATE src/JsCellCallData.cpp)
target_sources(libSceJsc PRIVATE src/InspectorEnumParsing.cpp)
target_sources(libSceJsc PRIVATE src/WtfFileSystem.cpp)
target_sources(libSceJsc PRIVATE src/DeprecatedScriptValue.cpp)
target_sources(libSceJsc PRIVATE src/ScriptCallArgumentHandler.cpp)
target_sources(libSceJsc PRIVATE src/ProtoCallFrame.cpp)
target_link_libraries(libSceJsc PRIVATE libkernel libc)
if(BUILD_TESTING)
    add_test_executable(guest_jsc_string_tests ${LIBS_INCLUDE_DIR}/tests/GuestJscString.cpp)
    target_include_directories(guest_jsc_string_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_jsc_string_tests PRIVATE libSceJsc libc)
    configure_windows_unwind(guest_jsc_string_tests)
    add_test(NAME guest_jsc_string COMMAND guest_jsc_string_tests)
    add_test_executable(jsc_placement_new_tests ${CMAKE_CURRENT_SOURCE_DIR}/tests/PlacementNew.cpp)
    target_include_directories(jsc_placement_new_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(jsc_placement_new_tests PRIVATE libSceJsc libc)
    configure_windows_unwind(jsc_placement_new_tests)
    add_test(NAME jsc_placement_new COMMAND jsc_placement_new_tests)
    if(WIN32)
        set_tests_properties(jsc_placement_new PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceJsc>")
    endif()
    add_test_executable(jsc_wtf_string_search_tests ${CMAKE_CURRENT_SOURCE_DIR}/tests/WtfStringSearch.cpp)
    target_include_directories(jsc_wtf_string_search_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(jsc_wtf_string_search_tests PRIVATE libSceJsc libc)
    configure_windows_unwind(jsc_wtf_string_search_tests)
    add_test(NAME jsc_wtf_string_search COMMAND jsc_wtf_string_search_tests)
    if(WIN32)
        set_tests_properties(jsc_wtf_string_search PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceJsc>;PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceIcu>")
    endif()
    add_test_executable(jsc_wtf_random_tests ${CMAKE_CURRENT_SOURCE_DIR}/tests/WtfRandom.cpp)
    target_include_directories(jsc_wtf_random_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(jsc_wtf_random_tests PRIVATE libSceJsc libc)
    configure_windows_unwind(jsc_wtf_random_tests)
    add_test(NAME jsc_wtf_random COMMAND jsc_wtf_random_tests)
    if(WIN32)
        set_tests_properties(jsc_wtf_random PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceJsc>")
    endif()
    add_test_executable(jsc_wtf_base64_tests ${CMAKE_CURRENT_SOURCE_DIR}/tests/WtfBase64.cpp)
    target_include_directories(jsc_wtf_base64_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(jsc_wtf_base64_tests PRIVATE libSceJsc libc)
    configure_windows_unwind(jsc_wtf_base64_tests)
    add_test(NAME jsc_wtf_base64 COMMAND jsc_wtf_base64_tests)
    if(WIN32)
        set_tests_properties(jsc_wtf_base64 PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceJsc>")
    endif()
    add_test_executable(jsc_wtf_url_tests ${CMAKE_CURRENT_SOURCE_DIR}/tests/WtfUrl.cpp)
    target_include_directories(jsc_wtf_url_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(jsc_wtf_url_tests PRIVATE libSceJsc libc)
    configure_windows_unwind(jsc_wtf_url_tests)
    add_test(NAME jsc_wtf_url COMMAND jsc_wtf_url_tests)
    if(WIN32)
        set_tests_properties(jsc_wtf_url PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceJsc>")
    endif()
    add_test_executable(jsc_wtf_file_system_tests ${CMAKE_CURRENT_SOURCE_DIR}/tests/WtfFileSystem.cpp)
    target_include_directories(jsc_wtf_file_system_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(jsc_wtf_file_system_tests PRIVATE libSceJsc libkernel libc)
    configure_windows_unwind(jsc_wtf_file_system_tests)
    add_test(NAME jsc_wtf_file_system COMMAND jsc_wtf_file_system_tests)
    if(WIN32)
        set_tests_properties(jsc_wtf_file_system PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceJsc>;PATH=path_list_prepend:$<TARGET_FILE_DIR:libkernel>")
    endif()
    if(WIN32)
        set_tests_properties(guest_jsc_string PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceJsc>")
    endif()
    add_test_executable(guest_jsc_trivial_returns_tests ${LIBS_INCLUDE_DIR}/tests/GuestJscTrivialReturns.cpp)
    target_include_directories(guest_jsc_trivial_returns_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_jsc_trivial_returns_tests PRIVATE libSceJsc libc)
    configure_windows_unwind(guest_jsc_trivial_returns_tests)
    add_test(NAME guest_jsc_trivial_returns COMMAND guest_jsc_trivial_returns_tests)
    if(WIN32)
        set_tests_properties(guest_jsc_trivial_returns PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceJsc>")
    endif()
    add_test_executable(jsc_wtf_helpers_tests ${CMAKE_CURRENT_SOURCE_DIR}/tests/WtfHelpers.cpp)
    target_include_directories(jsc_wtf_helpers_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(jsc_wtf_helpers_tests PRIVATE libSceJsc libc)
    configure_windows_unwind(jsc_wtf_helpers_tests)
    add_test(NAME jsc_wtf_helpers COMMAND jsc_wtf_helpers_tests)
    if(WIN32)
        set_tests_properties(jsc_wtf_helpers PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceJsc>")
    endif()
    add_test_executable(jsc_wtf_page_block_tests ${CMAKE_CURRENT_SOURCE_DIR}/tests/WtfPageBlock.cpp)
    target_include_directories(jsc_wtf_page_block_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(jsc_wtf_page_block_tests PRIVATE libSceJsc libc)
    configure_windows_unwind(jsc_wtf_page_block_tests)
    add_test(NAME jsc_wtf_page_block COMMAND jsc_wtf_page_block_tests)
    if(WIN32)
        set_tests_properties(jsc_wtf_page_block PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceJsc>;PATH=path_list_prepend:$<TARGET_FILE_DIR:libkernel>")
    endif()
    add_test_executable(jsc_script_call_argument_handler_tests ${CMAKE_CURRENT_SOURCE_DIR}/tests/ScriptCallArgumentHandler.cpp)
    target_include_directories(jsc_script_call_argument_handler_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(jsc_script_call_argument_handler_tests PRIVATE libSceJsc libc)
    configure_windows_unwind(jsc_script_call_argument_handler_tests)
    add_test(NAME jsc_script_call_argument_handler COMMAND jsc_script_call_argument_handler_tests)
    if(WIN32)
        set_tests_properties(jsc_script_call_argument_handler PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceJsc>;PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    add_test_executable(jsc_inspector_accessors_tests ${CMAKE_CURRENT_SOURCE_DIR}/tests/InspectorAccessors.cpp)
    target_include_directories(jsc_inspector_accessors_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(jsc_inspector_accessors_tests PRIVATE libSceJsc libc)
    configure_windows_unwind(jsc_inspector_accessors_tests)
    add_test(NAME jsc_inspector_accessors COMMAND jsc_inspector_accessors_tests)
    if(WIN32)
        set_tests_properties(jsc_inspector_accessors PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceJsc>")
    endif()
    add_test_executable(jsc_handle_set_tests ${CMAKE_CURRENT_SOURCE_DIR}/tests/HandleSet.cpp)
    target_include_directories(jsc_handle_set_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(jsc_handle_set_tests PRIVATE libSceJsc libc)
    configure_windows_unwind(jsc_handle_set_tests)
    add_test(NAME jsc_handle_set COMMAND jsc_handle_set_tests)
    if(WIN32)
        set_tests_properties(jsc_handle_set PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceJsc>")
    endif()
    add_test_executable(jsc_cell_call_data_tests ${CMAKE_CURRENT_SOURCE_DIR}/tests/JsCellCallData.cpp)
    target_include_directories(jsc_cell_call_data_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(jsc_cell_call_data_tests PRIVATE libSceJsc libc)
    configure_windows_unwind(jsc_cell_call_data_tests)
    add_test(NAME jsc_cell_call_data COMMAND jsc_cell_call_data_tests)
    if(WIN32)
        set_tests_properties(jsc_cell_call_data PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceJsc>")
    endif()
    add_test_executable(jsc_inspector_enum_parsing_tests ${CMAKE_CURRENT_SOURCE_DIR}/tests/InspectorEnumParsing.cpp)
    target_include_directories(jsc_inspector_enum_parsing_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(jsc_inspector_enum_parsing_tests PRIVATE libSceJsc libc)
    configure_windows_unwind(jsc_inspector_enum_parsing_tests)
    add_test(NAME jsc_inspector_enum_parsing COMMAND jsc_inspector_enum_parsing_tests)
    if(WIN32)
        set_tests_properties(jsc_inspector_enum_parsing PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceJsc>")
    endif()
    add_test_executable(jsc_wtf_cpu_time_tests ${CMAKE_CURRENT_SOURCE_DIR}/tests/WtfCpuTime.cpp)
    target_include_directories(jsc_wtf_cpu_time_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(jsc_wtf_cpu_time_tests PRIVATE libSceJsc libkernel libc)
    configure_windows_unwind(jsc_wtf_cpu_time_tests)
    add_test(NAME jsc_wtf_cpu_time COMMAND jsc_wtf_cpu_time_tests)
    if(WIN32)
        set_tests_properties(jsc_wtf_cpu_time PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceJsc>;PATH=path_list_prepend:$<TARGET_FILE_DIR:libkernel>")
    endif()
    add_test_executable(guest_jsc_register_sets_and_constructors_tests ${LIBS_INCLUDE_DIR}/tests/GuestJscRegisterSetsAndConstructors.cpp)
    target_include_directories(guest_jsc_register_sets_and_constructors_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_jsc_register_sets_and_constructors_tests PRIVATE libSceJsc libc)
    configure_windows_unwind(guest_jsc_register_sets_and_constructors_tests)
    add_test(NAME guest_jsc_register_sets_and_constructors COMMAND guest_jsc_register_sets_and_constructors_tests)
    if(WIN32)
        set_tests_properties(guest_jsc_register_sets_and_constructors PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceJsc>")
    endif()
    add_test_executable(jsc_wtf_sha1_tests ${CMAKE_CURRENT_SOURCE_DIR}/tests/WtfSha1.cpp)
    target_include_directories(jsc_wtf_sha1_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(jsc_wtf_sha1_tests PRIVATE libSceJsc libc)
    configure_windows_unwind(jsc_wtf_sha1_tests)
    add_test(NAME jsc_wtf_sha1 COMMAND jsc_wtf_sha1_tests)
    if(WIN32)
        set_tests_properties(jsc_wtf_sha1 PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceJsc>")
    endif()
    add_test_executable(jsc_wtf_unicode_conversion_tests ${CMAKE_CURRENT_SOURCE_DIR}/tests/WtfUnicodeConversion.cpp)
    target_include_directories(jsc_wtf_unicode_conversion_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(jsc_wtf_unicode_conversion_tests PRIVATE libSceJsc libc)
    configure_windows_unwind(jsc_wtf_unicode_conversion_tests)
    add_test(NAME jsc_wtf_unicode_conversion COMMAND jsc_wtf_unicode_conversion_tests)
    if(WIN32)
        set_tests_properties(jsc_wtf_unicode_conversion PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceJsc>")
    endif()
    add_test_executable(guest_jsc_script_value_tests ${LIBS_INCLUDE_DIR}/tests/GuestJscScriptValue.cpp)
    target_include_directories(guest_jsc_script_value_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_jsc_script_value_tests PRIVATE libSceJsc libc)
    configure_windows_unwind(guest_jsc_script_value_tests)
    add_test(NAME guest_jsc_script_value COMMAND guest_jsc_script_value_tests)
    if(WIN32)
        set_tests_properties(guest_jsc_script_value PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceJsc>")
    endif()
    add_test_executable(jsc_proto_call_frame_tests ${CMAKE_CURRENT_SOURCE_DIR}/tests/ProtoCallFrame.cpp)
    target_include_directories(jsc_proto_call_frame_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(jsc_proto_call_frame_tests PRIVATE libSceJsc libc)
    configure_windows_unwind(jsc_proto_call_frame_tests)
    add_test(NAME jsc_proto_call_frame COMMAND jsc_proto_call_frame_tests)
    if(WIN32)
        set_tests_properties(jsc_proto_call_frame PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceJsc>")
    endif()
    add_test_executable(jsc_weak_object_map_tests ${CMAKE_CURRENT_SOURCE_DIR}/tests/WeakObjectMap.cpp)
    target_include_directories(jsc_weak_object_map_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(jsc_weak_object_map_tests PRIVATE libSceJsc libc)
    configure_windows_unwind(jsc_weak_object_map_tests)
    add_test(NAME jsc_weak_object_map COMMAND jsc_weak_object_map_tests)
    if(WIN32)
        set_tests_properties(jsc_weak_object_map PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceJsc>")
    endif()
endif()

target_sources(libSceJsc PRIVATE src/CallFrame.cpp)
if(BUILD_TESTING)
    add_test_executable(jsc_call_frame_tests ${CMAKE_CURRENT_SOURCE_DIR}/tests/CallFrame.cpp)
    target_include_directories(jsc_call_frame_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(jsc_call_frame_tests PRIVATE libSceJsc libc)
    configure_windows_unwind(jsc_call_frame_tests)
    add_test(NAME jsc_call_frame COMMAND jsc_call_frame_tests)
    if(WIN32)
        set_tests_properties(jsc_call_frame PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceJsc>")
    endif()
endif()

target_sources(libSceJsc PRIVATE src/WtfBitVector.cpp)
target_sources(libSceJsc PRIVATE src/YarrFlags.cpp)
add_library(jsc_libregexp STATIC EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/3rdparty/quickjs/libregexp.c ${CMAKE_SOURCE_DIR}/3rdparty/quickjs/libunicode.c src/YarrRegExpEngineHooks.cpp)
foreach(property LINK_LIBRARIES INTERFACE_LINK_LIBRARIES)
    get_target_property(libraries jsc_libregexp ${property})
    if(libraries)
        list(REMOVE_ITEM libraries windows_seh_personalities)
        set_property(TARGET jsc_libregexp PROPERTY ${property} "${libraries}")
    endif()
endforeach()
target_include_directories(jsc_libregexp PUBLIC ${CMAKE_SOURCE_DIR}/3rdparty/quickjs)
target_include_directories(jsc_libregexp PRIVATE ${LIBS_INCLUDE_DIR})
target_compile_definitions(jsc_libregexp PRIVATE _GNU_SOURCE)
if(WIN32)
    target_compile_definitions(jsc_libregexp PRIVATE WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0601)
endif()
target_compile_options(jsc_libregexp PRIVATE -w)
set_target_properties(jsc_libregexp PROPERTIES POSITION_INDEPENDENT_CODE ON C_VISIBILITY_PRESET hidden CXX_VISIBILITY_PRESET hidden)
if(MINGW OR CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_options(jsc_libregexp INTERFACE LINKER:--exclude-libs,libjsc_libregexp.a)
endif()
target_sources(libSceJsc PRIVATE src/YarrRegularExpression.cpp)
target_link_libraries(libSceJsc PRIVATE jsc_libregexp)
if(BUILD_TESTING)
    add_test_executable(jsc_yarr_regular_expression_tests ${CMAKE_CURRENT_SOURCE_DIR}/tests/YarrRegularExpression.cpp)
    target_include_directories(jsc_yarr_regular_expression_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(jsc_yarr_regular_expression_tests PRIVATE libSceJsc libc)
    configure_windows_unwind(jsc_yarr_regular_expression_tests)
    add_test(NAME jsc_yarr_regular_expression COMMAND jsc_yarr_regular_expression_tests)
    if(WIN32)
        set_tests_properties(jsc_yarr_regular_expression PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceJsc>")
    endif()
endif()
if(BUILD_TESTING)
    add_test_executable(jsc_wtf_bit_vector_tests ${CMAKE_CURRENT_SOURCE_DIR}/tests/WtfBitVector.cpp)
    target_include_directories(jsc_wtf_bit_vector_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(jsc_wtf_bit_vector_tests PRIVATE libSceJsc libc)
    configure_windows_unwind(jsc_wtf_bit_vector_tests)
    add_test(NAME jsc_wtf_bit_vector COMMAND jsc_wtf_bit_vector_tests)
    if(WIN32)
        set_tests_properties(jsc_wtf_bit_vector PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceJsc>")
    endif()
    add_test_executable(jsc_wtf_guest_pointers_tests ${CMAKE_CURRENT_SOURCE_DIR}/tests/WtfGuestPointers.cpp)
    target_include_directories(jsc_wtf_guest_pointers_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(jsc_wtf_guest_pointers_tests PRIVATE libSceJsc libc)
    configure_windows_unwind(jsc_wtf_guest_pointers_tests)
    add_test(NAME jsc_wtf_guest_pointers COMMAND jsc_wtf_guest_pointers_tests)
    if(WIN32)
        set_tests_properties(jsc_wtf_guest_pointers PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceJsc>")
    endif()
    add_test_executable(jsc_yarr_flags_tests ${CMAKE_CURRENT_SOURCE_DIR}/tests/YarrFlags.cpp)
    target_include_directories(jsc_yarr_flags_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(jsc_yarr_flags_tests PRIVATE libSceJsc libc)
    configure_windows_unwind(jsc_yarr_flags_tests)
    add_test(NAME jsc_yarr_flags COMMAND jsc_yarr_flags_tests)
    if(WIN32)
        set_tests_properties(jsc_yarr_flags PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceJsc>")
    endif()
endif()

target_sources(libSceJsc PRIVATE src/FreeList.cpp)
if(BUILD_TESTING)
    add_test_executable(jsc_free_list_tests ${CMAKE_CURRENT_SOURCE_DIR}/tests/FreeList.cpp)
    target_include_directories(jsc_free_list_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(jsc_free_list_tests PRIVATE libSceJsc libc)
    configure_windows_unwind(jsc_free_list_tests)
    add_test(NAME jsc_free_list COMMAND jsc_free_list_tests)
    if(WIN32)
        set_tests_properties(jsc_free_list PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceJsc>")
    endif()
endif()

target_sources(libSceJsc PRIVATE src/SpeculatedType.cpp)
if(BUILD_TESTING)
    add_test_executable(jsc_speculated_type_tests ${CMAKE_CURRENT_SOURCE_DIR}/tests/SpeculatedType.cpp)
    target_include_directories(jsc_speculated_type_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(jsc_speculated_type_tests PRIVATE libSceJsc libc)
    configure_windows_unwind(jsc_speculated_type_tests)
    add_test(NAME jsc_speculated_type COMMAND jsc_speculated_type_tests)
    if(WIN32)
        set_tests_properties(jsc_speculated_type PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceJsc>")
    endif()
endif()

target_sources(libSceJsc PRIVATE src/JsCellDestroy.cpp)
if(BUILD_TESTING)
    add_test_executable(jsc_cell_destroy_tests ${CMAKE_CURRENT_SOURCE_DIR}/tests/JsCellDestroy.cpp)
    target_include_directories(jsc_cell_destroy_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(jsc_cell_destroy_tests PRIVATE libSceJsc libc)
    configure_windows_unwind(jsc_cell_destroy_tests)
    add_test(NAME jsc_cell_destroy COMMAND jsc_cell_destroy_tests)
    if(WIN32)
        set_tests_properties(jsc_cell_destroy PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceJsc>")
    endif()
endif()

target_sources(libSceJsc PRIVATE src/ContentSearchUtilities.cpp)
if(BUILD_TESTING)
    add_test_executable(jsc_content_search_utilities_tests ${CMAKE_CURRENT_SOURCE_DIR}/tests/ContentSearchUtilities.cpp)
    target_include_directories(jsc_content_search_utilities_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(jsc_content_search_utilities_tests PRIVATE libSceJsc libc)
    configure_windows_unwind(jsc_content_search_utilities_tests)
    add_test(NAME jsc_content_search_utilities COMMAND jsc_content_search_utilities_tests)
    if(WIN32)
        set_tests_properties(jsc_content_search_utilities PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceJsc>")
    endif()
    add_test_executable(jsc_api_bridge_text_tests ${CMAKE_CURRENT_SOURCE_DIR}/tests/ApiBridgeText.cpp)
    target_include_directories(jsc_api_bridge_text_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(jsc_api_bridge_text_tests PRIVATE libSceJsc libc)
    configure_windows_unwind(jsc_api_bridge_text_tests)
    add_test(NAME jsc_api_bridge_text COMMAND jsc_api_bridge_text_tests)
    if(WIN32)
        set_tests_properties(jsc_api_bridge_text PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceJsc>;PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

target_sources(libSceJsc PRIVATE src/WtfThreading.cpp)
if(BUILD_TESTING)
    add_test_executable(jsc_wtf_threading_tests ${CMAKE_CURRENT_SOURCE_DIR}/tests/WtfThreading.cpp)
    target_include_directories(jsc_wtf_threading_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(jsc_wtf_threading_tests PRIVATE libSceJsc libc)
    configure_windows_unwind(jsc_wtf_threading_tests)
    add_test(NAME jsc_wtf_threading COMMAND jsc_wtf_threading_tests)
    if(WIN32)
        set_tests_properties(jsc_wtf_threading PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceJsc>")
    endif()
endif()

target_sources(libSceJsc PRIVATE src/WtfAssertions.cpp)
if(BUILD_TESTING)
    add_test_executable(jsc_wtf_log_always_tests ${CMAKE_CURRENT_SOURCE_DIR}/tests/WtfLogAlways.cpp)
    target_include_directories(jsc_wtf_log_always_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(jsc_wtf_log_always_tests PRIVATE libSceJsc libc)
    configure_windows_unwind(jsc_wtf_log_always_tests)
    add_test(NAME jsc_wtf_log_always COMMAND jsc_wtf_log_always_tests)
    add_test(NAME jsc_wtf_log_always_stderr COMMAND jsc_wtf_log_always_tests stderr)
    set_tests_properties(jsc_wtf_log_always_stderr PROPERTIES PASS_REGULAR_EXPRESSION
        "first 41 text\r?\nsecond\r?\n\r?\nthird -7\r?\nx+!\r?\n100% done\r?\nend\r?\n")
    if(WIN32)
        set_tests_properties(jsc_wtf_log_always jsc_wtf_log_always_stderr PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceJsc>;PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

target_sources(libSceJsc PRIVATE src/WtfLogger.cpp)
if(BUILD_TESTING)
    add_test_executable(jsc_wtf_logger_tests ${CMAKE_CURRENT_SOURCE_DIR}/tests/WtfLogger.cpp)
    target_include_directories(jsc_wtf_logger_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(jsc_wtf_logger_tests PRIVATE libSceJsc libc)
    configure_windows_unwind(jsc_wtf_logger_tests)
    add_test(NAME jsc_wtf_logger COMMAND jsc_wtf_logger_tests)
    if(WIN32)
        set_tests_properties(jsc_wtf_logger PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceJsc>")
    endif()
endif()

target_sources(libSceJsc PRIVATE src/SanitizeStack.cpp)
if(BUILD_TESTING)
    add_test_executable(jsc_sanitize_stack_tests ${CMAKE_CURRENT_SOURCE_DIR}/tests/SanitizeStack.cpp)
    target_include_directories(jsc_sanitize_stack_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(jsc_sanitize_stack_tests PRIVATE libSceJsc libc)
    configure_windows_unwind(jsc_sanitize_stack_tests)
    add_test(NAME jsc_sanitize_stack COMMAND jsc_sanitize_stack_tests)
    if(WIN32)
        set_tests_properties(jsc_sanitize_stack PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceJsc>")
    endif()
endif()

target_sources(libSceJsc PRIVATE src/ArrayBufferContents.cpp)
if(BUILD_TESTING)
    add_test_executable(jsc_array_buffer_contents_tests ${CMAKE_CURRENT_SOURCE_DIR}/tests/ArrayBufferContents.cpp)
    target_include_directories(jsc_array_buffer_contents_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(jsc_array_buffer_contents_tests PRIVATE libSceJsc libc)
    configure_windows_unwind(jsc_array_buffer_contents_tests)
    add_test(NAME jsc_array_buffer_contents COMMAND jsc_array_buffer_contents_tests)
    if(WIN32)
        set_tests_properties(jsc_array_buffer_contents PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceJsc>")
    endif()
endif()

set(JSC_BRKITR_DATA_DIR ${CMAKE_SOURCE_DIR}/3rdparty/icu/icu4j/main/core/src/main/resources/com/ibm/icu/impl/data/icudata/brkitr)
set(JSC_BRKITR_DATA_FILES
    burmesedict.dict
    char.brk
    cjdict.dict
    de.res
    el.res
    en.res
    en_US.res
    en_US_POSIX.res
    es.res
    fr.res
    it.res
    ja.res
    khmerdict.dict
    ko.res
    laodict.dict
    line.brk
    line_cj.brk
    line_loose.brk
    line_loose_cj.brk
    line_loose_phrase_cj.brk
    line_normal.brk
    line_normal_cj.brk
    line_normal_phrase_cj.brk
    line_phrase_cj.brk
    pt.res
    res_index.res
    root.res
    ru.res
    thaidict.dict
    zh.res
    zh_Hant.res)
list(SORT JSC_BRKITR_DATA_FILES COMPARE STRING ORDER ASCENDING)
list(LENGTH JSC_BRKITR_DATA_FILES JSC_BRKITR_DATA_COUNT)
set(JSC_BRKITR_DATA_DECLARATIONS "")
set(JSC_BRKITR_DATA_ENTRIES "")
foreach(JSC_BRKITR_DATA_FILE IN LISTS JSC_BRKITR_DATA_FILES)
    string(MAKE_C_IDENTIFIER ${JSC_BRKITR_DATA_FILE} JSC_BRKITR_DATA_NAME)
    set(JSC_BRKITR_DATA_INPUT ${JSC_BRKITR_DATA_DIR}/${JSC_BRKITR_DATA_FILE})
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${JSC_BRKITR_DATA_INPUT})
    file(READ ${JSC_BRKITR_DATA_INPUT} JSC_BRKITR_DATA_HEX HEX)
    string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," JSC_BRKITR_DATA_BYTES "${JSC_BRKITR_DATA_HEX}")
    string(APPEND JSC_BRKITR_DATA_DECLARATIONS
        "alignas(16) constexpr unsigned char ${JSC_BRKITR_DATA_NAME}[]{${JSC_BRKITR_DATA_BYTES}};\n")
    string(APPEND JSC_BRKITR_DATA_ENTRIES
        "    {\"brkitr/${JSC_BRKITR_DATA_FILE}\", ${JSC_BRKITR_DATA_NAME}, sizeof(${JSC_BRKITR_DATA_NAME})},\n")
endforeach()
set(JSC_BRKITR_DATA_SOURCE ${CMAKE_CURRENT_BINARY_DIR}/JscBreakIteratorData.cpp)
file(CONFIGURE OUTPUT "${JSC_BRKITR_DATA_SOURCE}" CONTENT
"#include <dictionarydata.h>
#include <rbbidata.h>
#include <udataswp.h>
#include <unicode/udata.h>
#include <unicode/utypes.h>
#include <uresdata.h>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

@JSC_BRKITR_DATA_DECLARATIONS@
struct RawEntry {
    const char* suffix;
    const std::uint8_t* data;
    std::size_t size;
};

constexpr RawEntry RawEntries[@JSC_BRKITR_DATA_COUNT@]{
@JSC_BRKITR_DATA_ENTRIES@};

struct Entry {
    const char* name;
    const void* data;
};

struct CommonData {
    std::uint16_t headerSize;
    std::uint8_t magic1;
    std::uint8_t magic2;
    UDataInfo info;
    char padding[8];
    std::uint32_t count;
    std::uint32_t reserved;
    Entry entries[@JSC_BRKITR_DATA_COUNT@];
};

static_assert(offsetof(CommonData, count) == 32);
static_assert(offsetof(CommonData, entries) == 40);

struct SwappedStorage {
    std::vector<std::unique_ptr<std::uint64_t[]>> buffers;
    std::vector<std::string> names;
    alignas(16) CommonData package{};
};

const CommonData* InitBreakIteratorData() {
    static std::once_flag once;
    static SwappedStorage storage;
    static bool ok = false;
    std::call_once(once, [] {
        storage.package.headerSize = 32;
        storage.package.magic1 = 0xda;
        storage.package.magic2 = 0x27;
        storage.package.info = {
            sizeof(UDataInfo), 0, U_IS_BIG_ENDIAN, U_CHARSET_FAMILY, sizeof(char16_t), 0,
            {0x54, 0x6f, 0x43, 0x50}, {1, 0, 0, 0}, {}};
        storage.package.count = @JSC_BRKITR_DATA_COUNT@;
        storage.package.reserved = 0;
        storage.buffers.reserve(@JSC_BRKITR_DATA_COUNT@);
        storage.names.reserve(@JSC_BRKITR_DATA_COUNT@);

        UErrorCode swapperStatus = U_ZERO_ERROR;
        std::unique_ptr<UDataSwapper, decltype(&udata_closeSwapper)> swapper(
            U_IS_BIG_ENDIAN
                ? nullptr
                : udata_openSwapper(true, U_ASCII_FAMILY, U_IS_BIG_ENDIAN, U_CHARSET_FAMILY, &swapperStatus),
            udata_closeSwapper);
        if (!U_IS_BIG_ENDIAN && (!swapper || U_FAILURE(swapperStatus))) return;

        for (std::size_t i = 0; i < @JSC_BRKITR_DATA_COUNT@; ++i) {
            const RawEntry& raw = RawEntries[i];
            storage.names.emplace_back(std::string(U_ICUDATA_NAME) + \"/\" + raw.suffix);
            storage.package.entries[i].name = storage.names.back().c_str();
            if (U_IS_BIG_ENDIAN) {
                storage.package.entries[i].data = raw.data;
                continue;
            }
            const std::size_t words = (raw.size + sizeof(std::uint64_t) - 1) / sizeof(std::uint64_t);
            auto buf = std::make_unique<std::uint64_t[]>(words ? words : 1);
            UErrorCode itemStatus = U_ZERO_ERROR;
            const auto length = static_cast<std::int32_t>(raw.size);
            const std::string_view suffix(raw.suffix);
            if (suffix.ends_with(\".res\")) {
                ures_swap(swapper.get(), raw.data, length, buf.get(), &itemStatus);
            } else if (suffix.ends_with(\".dict\")) {
                udict_swap(swapper.get(), raw.data, length, buf.get(), &itemStatus);
            } else {
                ubrk_swap(swapper.get(), raw.data, length, buf.get(), &itemStatus);
            }
            if (U_FAILURE(itemStatus)) return;
            storage.package.entries[i].data = buf.get();
            storage.buffers.push_back(std::move(buf));
        }
        ok = true;
    });
    return ok ? &storage.package : nullptr;
}

}

namespace Jsc {

const void* BreakIteratorCommonData() {
    return InitBreakIteratorData();
}

}
" @ONLY)

target_sources(libSceJsc PRIVATE src/TextBreakIterator.cpp ${JSC_BRKITR_DATA_SOURCE})
if(BUILD_TESTING)
    add_test_executable(jsc_text_break_iterator_tests ${CMAKE_CURRENT_SOURCE_DIR}/tests/TextBreakIterator.cpp)
    target_include_directories(jsc_text_break_iterator_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(jsc_text_break_iterator_tests PRIVATE libSceJsc icu_common libc)
    configure_windows_unwind(jsc_text_break_iterator_tests)
    add_test(NAME jsc_text_break_iterator COMMAND jsc_text_break_iterator_tests)
    if(WIN32)
        set_tests_properties(jsc_text_break_iterator PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceJsc>")
    endif()
endif()
