if(NOT WIN32)
    foreach(runtimeLinkFlag IN ITEMS -static-libgcc -static-libstdc++ -static)
        string(REPLACE "${runtimeLinkFlag}" "" CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS}")
    endforeach()
    string(STRIP "${CMAKE_EXE_LINKER_FLAGS}" CMAKE_EXE_LINKER_FLAGS)
endif()

add_executable(library_oracle_replay EXCLUDE_FROM_ALL replay.cpp)
target_include_directories(library_oracle_replay PRIVATE ${CMAKE_SOURCE_DIR}/core/libs)
target_link_libraries(library_oracle_replay PRIVATE ${CMAKE_DL_LIBS})
configure_windows_unwind(library_oracle_replay)

if(BUILD_TESTING AND Python3_Interpreter_FOUND)
    add_test(NAME library_oracle COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test_library_oracle.py)
    set_tests_properties(library_oracle PROPERTIES TIMEOUT 60)

    if(NOT APPLE)
        set(libraryOracleFamilies agc agcargs agcbuild kernel kernelx libc libcmisc libcnum mutexattr nethttp posix rtc userservice)
        set_target_properties(library_oracle_replay PROPERTIES EXCLUDE_FROM_ALL OFF)
        add_dependencies(library_oracle_replay libc libkernel libkernel_sys libSceAgc libSceHttp libSceLibcInternal libSceNet libSceRtc
            libSceSystemService libSceUserService)
        add_test(NAME library_oracle_replay_rows
            COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test_replay.py $<TARGET_FILE:library_oracle_replay> $<TARGET_FILE_DIR:libc>)
        set_tests_properties(library_oracle_replay_rows PROPERTIES TIMEOUT 60)
        foreach(family IN LISTS libraryOracleFamilies)
            add_test(NAME library_oracle_${family}
                COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/library_oracle.py ${family}
                    --replay $<TARGET_FILE:library_oracle_replay> --modules $<TARGET_FILE_DIR:libc> --skip-offline)
            set_tests_properties(library_oracle_${family} PROPERTIES TIMEOUT 60 SKIP_RETURN_CODE 77 ENVIRONMENT TZ=UTC)
        endforeach()
    endif()
endif()
