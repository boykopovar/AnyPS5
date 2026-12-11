
if(BUILD_TESTING)
    add_test_executable(agc_driver_offset_lift_tests
            tests/OffsetLift.cpp
            Execution/src/Driver/Shaders/OffsetLift.cpp
            Execution/src/Driver/Shaders/OffsetTwins.cpp
    )
    target_include_directories(agc_driver_offset_lift_tests PRIVATE
            ${LIBS_INCLUDE_DIR}
            ${CMAKE_SOURCE_DIR}/core/shader/recompiler
            ${CMAKE_SOURCE_DIR}/core/shader/recompiler/RdnaDecoder/include
    )
    target_link_libraries(agc_driver_offset_lift_tests PRIVATE shader_recompiler_agc_driver libc)
    set_target_properties(agc_driver_offset_lift_tests PROPERTIES CXX_EXTENSIONS OFF)
    configure_windows_unwind(agc_driver_offset_lift_tests)
    add_test(NAME agc_driver_offset_lift COMMAND agc_driver_offset_lift_tests)
    set_tests_properties(agc_driver_offset_lift PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(agc_driver_offset_lift PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()
