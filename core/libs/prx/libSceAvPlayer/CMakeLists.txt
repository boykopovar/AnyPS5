include(${CMAKE_CURRENT_SOURCE_DIR}/AvPlayerLibrary.cmake)
add_sce_avplayer_library(libSceAvPlayer)

if(BUILD_TESTING)
    add_test_executable(avplayer_file_seek_tests ${LIBS_INCLUDE_DIR}/tests/AvPlayerFileSeek.cpp)
    target_include_directories(avplayer_file_seek_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(avplayer_file_seek_tests PRIVATE ffmpeg)
    configure_host_test_executable(avplayer_file_seek_tests)
    add_test(NAME avplayer_file_seek COMMAND avplayer_file_seek_tests)
    foreach(runtimeLinkFlag IN ITEMS -static-libgcc -static-libstdc++ -static)
        string(REPLACE "${runtimeLinkFlag}" "" CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS}")
    endforeach()
    add_test_executable(guest_avplayer_tests ${LIBS_INCLUDE_DIR}/tests/GuestAvPlayer.cpp)
    target_include_directories(guest_avplayer_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_avplayer_tests PRIVATE libSceAvPlayer libc zarchive)
    configure_windows_unwind(guest_avplayer_tests)
    add_test_executable(guest_avplayer_trick_speed_tests ${LIBS_INCLUDE_DIR}/tests/GuestAvPlayerTrickSpeed.cpp)
    target_include_directories(guest_avplayer_trick_speed_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_avplayer_trick_speed_tests PRIVATE libSceAvPlayer libc)
    configure_windows_unwind(guest_avplayer_trick_speed_tests)
    file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/guest_avplayer_trick_speed)
    add_test(NAME guest_avplayer_trick_speed COMMAND guest_avplayer_trick_speed_tests)
    set_tests_properties(guest_avplayer_trick_speed PROPERTIES
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/guest_avplayer_trick_speed TIMEOUT 30)
    file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/guest_avplayer)
    add_test(NAME guest_avplayer COMMAND guest_avplayer_tests)
    file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/guest_avplayer_buffer_wait_accuracy)
    add_test(NAME guest_avplayer_buffer_wait_accuracy COMMAND guest_avplayer_tests --buffer-wait-accuracy)
    set_tests_properties(guest_avplayer_buffer_wait_accuracy PROPERTIES
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/guest_avplayer_buffer_wait_accuracy TIMEOUT 15 RUN_SERIAL TRUE)
    file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/guest_avplayer_archive)
    add_test(NAME guest_avplayer_archive COMMAND guest_avplayer_tests --archive)
    set_tests_properties(guest_avplayer_archive PROPERTIES
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/guest_avplayer_archive TIMEOUT 20)
    file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/guest_avplayer_callback_close)
    add_test(NAME guest_avplayer_callback_close COMMAND guest_avplayer_tests --callback-close)
    file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/guest_avplayer_audio_joins_loop)
    add_test(NAME guest_avplayer_audio_joins_loop COMMAND guest_avplayer_tests --audio-joins-loop)
    set_tests_properties(guest_avplayer_audio_joins_loop PROPERTIES
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/guest_avplayer_audio_joins_loop TIMEOUT 60)
    add_test(NAME guest_avplayer_paused_first_video COMMAND guest_avplayer_tests --paused-first-video)
    file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/guest_avplayer_ps4)
    add_test(NAME guest_avplayer_ps4_process COMMAND guest_avplayer_tests --ps4-process
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/guest_avplayer_ps4)
    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        add_test_executable(avplayer_http_transport_tests ${LIBS_INCLUDE_DIR}/tests/AvPlayerHttpTransport.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/src/HttpStream.cpp)
        target_include_directories(avplayer_http_transport_tests PRIVATE ${LIBS_INCLUDE_DIR})
        target_link_libraries(avplayer_http_transport_tests PRIVATE ffmpeg libSceHttp libkernel libc)
        configure_windows_unwind(avplayer_http_transport_tests)
        file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/guest_avplayer_http)
        add_test(NAME guest_avplayer_http COMMAND ${Python3_EXECUTABLE}
            ${LIBS_INCLUDE_DIR}/tests/AvPlayerHttpServer.py $<TARGET_FILE:guest_avplayer_tests>)
        set_tests_properties(guest_avplayer_http PROPERTIES
            WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/guest_avplayer_http TIMEOUT 40)
        file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/avplayer_http_transport)
        add_test(NAME avplayer_http_transport COMMAND ${Python3_EXECUTABLE}
            ${LIBS_INCLUDE_DIR}/tests/AvPlayerHttpServer.py $<TARGET_FILE:avplayer_http_transport_tests> transport)
        set_tests_properties(avplayer_http_transport PROPERTIES
            WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/avplayer_http_transport TIMEOUT 30)
        file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/avplayer_https_transport)
        add_test(NAME avplayer_https_transport COMMAND ${Python3_EXECUTABLE}
            ${LIBS_INCLUDE_DIR}/tests/AvPlayerHttpServer.py $<TARGET_FILE:avplayer_http_transport_tests> transport-tls)
        set_tests_properties(avplayer_https_transport PROPERTIES
            WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/avplayer_https_transport TIMEOUT 30)
        if(WIN32 OR CMAKE_SYSTEM_NAME STREQUAL "Linux")
            add_test_executable(avplayer_http_patched_modules_tests ${LIBS_INCLUDE_DIR}/tests/AvPlayerHttpModules.cpp)
            target_link_libraries(avplayer_http_patched_modules_tests PRIVATE ${CMAKE_DL_LIBS})
            configure_windows_unwind(avplayer_http_patched_modules_tests)
            if(MINGW)
                target_compile_options(avplayer_http_patched_modules_tests PRIVATE -fasynchronous-unwind-tables)
            endif()
            add_custom_target(avplayer_http_patched_closure)
            add_dependencies(avplayer_http_patched_closure
                libc libkernel libkernel_sys libSceLibcInternal libSceHttp libSceAvPlayer libSceAvPlayer.native nid_patcher)
            set(httpPatchedAllocatorArguments)
            if(WIN32 AND TARGET mimalloc)
                add_dependencies(avplayer_http_patched_closure mimalloc pe_import_first)
                set(httpPatchedAllocatorArguments
                    -DALLOCATOR=$<TARGET_FILE:mimalloc>
                    -DIMPORT_FIRST=$<TARGET_FILE:pe_import_first>)
            endif()
            add_dependencies(avplayer_http_patched_modules_tests avplayer_http_patched_closure
                guest_http_client_tests guest_avplayer_tests nid_patcher)
            add_test(NAME avplayer_http_patched_modules COMMAND ${CMAKE_COMMAND}
                -DPYTHON=${Python3_EXECUTABLE}
                -DSERVER=${LIBS_INCLUDE_DIR}/tests/AvPlayerHttpServer.py
                -DPATCHER=$<TARGET_FILE:nid_patcher>
                -DLIBC=$<TARGET_FILE:libc>
                -DKERNEL=$<TARGET_FILE:libkernel>
                -DKERNEL_SYS=$<TARGET_FILE:libkernel_sys>
                -DINTERNAL=$<TARGET_FILE:libSceLibcInternal>
                -DHTTP=$<TARGET_FILE:libSceHttp>
                -DAVPLAYER=$<TARGET_FILE:libSceAvPlayer>
                -DNATIVE=$<TARGET_FILE:libSceAvPlayer.native>
                -DOBJDUMP=${CMAKE_OBJDUMP}
                ${httpPatchedAllocatorArguments}
                -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/avplayer_http_patched_modules
                -P ${LIBS_INCLUDE_DIR}/tests/AvPlayerHttpModules.cmake
                -- "$<TARGET_FILE:avplayer_http_patched_modules_tests>"
                "$<TARGET_FILE:guest_http_client_tests>" "$<TARGET_FILE:guest_avplayer_tests>")
            set_tests_properties(avplayer_http_patched_modules PROPERTIES TIMEOUT 60)
            if(MINGW)
                get_filename_component(httpPatchedRuntimeDirectory "${CMAKE_CXX_COMPILER}" DIRECTORY)
                set_tests_properties(avplayer_http_patched_modules PROPERTIES
                    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${httpPatchedRuntimeDirectory}")
            endif()
        endif()
    endif()
    set_tests_properties(guest_avplayer_paused_first_video PROPERTIES
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/guest_avplayer_paused_first_video
        TIMEOUT 20)
    file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/guest_avplayer_paused_first_video)
    set_tests_properties(guest_avplayer PROPERTIES
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/guest_avplayer
        TIMEOUT 60)
    set_tests_properties(guest_avplayer_callback_close PROPERTIES
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/guest_avplayer_callback_close
        TIMEOUT 20)
    if(WIN32)
        if(TEST guest_avplayer_http)
            set_tests_properties(guest_avplayer_http avplayer_http_transport avplayer_https_transport PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAvPlayer>")
        endif()
        set_tests_properties(guest_avplayer_buffer_wait_accuracy guest_avplayer guest_avplayer_archive PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAvPlayer>")
        set_tests_properties(guest_avplayer_paused_first_video guest_avplayer_audio_joins_loop PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAvPlayer>")
        set_tests_properties(guest_avplayer_trick_speed PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAvPlayer>")
        set_tests_properties(guest_avplayer_callback_close PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAvPlayer>")
    endif()
endif()
