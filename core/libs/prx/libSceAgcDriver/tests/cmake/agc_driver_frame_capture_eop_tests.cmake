if(BUILD_TESTING)
    if(WIN32 OR APPLE OR CMAKE_SYSTEM_NAME STREQUAL "Linux")
        add_test_executable(agc_driver_frame_capture_eop_tests tests/FrameCaptureEop.cpp Execution/src/FrameCapture.cpp)
        target_include_directories(agc_driver_frame_capture_eop_tests PRIVATE ${LIBS_INCLUDE_DIR} ${CMAKE_SOURCE_DIR}/core/shader/recompiler ${ANYPS5_VULKAN_HEADERS_INCLUDE_DIR} ${ANYPS5_SPIRV_HEADERS_INCLUDE_DIR})
        target_link_libraries(agc_driver_frame_capture_eop_tests PRIVATE libSceAgcDriver libkernel libc libzstd_static)
        set_target_properties(agc_driver_frame_capture_eop_tests PROPERTIES CXX_EXTENSIONS OFF)
        configure_windows_unwind(agc_driver_frame_capture_eop_tests)
        add_test(NAME agc_driver_frame_capture_eop COMMAND agc_driver_frame_capture_eop_tests)
        set_tests_properties(agc_driver_frame_capture_eop PROPERTIES
                ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_FRAME_CAPTURE=${CMAKE_CURRENT_BINARY_DIR}/frame-capture-eop;APS5_FRAME_CAPTURE_AT_FLIP=1;APS5_FRAME_CAPTURE_FRAMES=3;APS5_FRAME_CAPTURE_MIN_FREE_BYTES=0"
                TIMEOUT 120)
        if(WIN32)
            set_tests_properties(agc_driver_frame_capture_eop PROPERTIES ENVIRONMENT_MODIFICATION
                    "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endif()
        add_test(NAME agc_driver_frame_capture_clock COMMAND agc_driver_frame_capture_eop_tests clock)
        set_tests_properties(agc_driver_frame_capture_clock PROPERTIES
                ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_TIME_SCALE=1;APS5_FRAME_CAPTURE=${CMAKE_CURRENT_BINARY_DIR}/frame-capture-clock;APS5_FRAME_CAPTURE_AT_FLIP=1;APS5_FRAME_CAPTURE_FRAMES=3;APS5_FRAME_CAPTURE_MIN_FREE_BYTES=0"
                TIMEOUT 120)
        if(WIN32)
            set_tests_properties(agc_driver_frame_capture_clock PROPERTIES ENVIRONMENT_MODIFICATION
                    "APS5_PAUSE_CLOCK_FOR_PIPELINES=unset:;PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        else()
            set_tests_properties(agc_driver_frame_capture_clock PROPERTIES ENVIRONMENT_MODIFICATION "APS5_PAUSE_CLOCK_FOR_PIPELINES=unset:")
        endif()
        add_test(NAME agc_driver_frame_capture_clock_waits COMMAND agc_driver_frame_capture_eop_tests clock_waits)
        set_tests_properties(agc_driver_frame_capture_clock_waits PROPERTIES
                ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_TIME_SCALE=1;APS5_FRAME_CAPTURE=${CMAKE_CURRENT_BINARY_DIR}/frame-capture-clock-waits;APS5_FRAME_CAPTURE_AT_FLIP=1;APS5_FRAME_CAPTURE_FRAMES=1;APS5_FRAME_CAPTURE_MIN_FREE_BYTES=0"
                TIMEOUT 120)
        if(WIN32)
            set_tests_properties(agc_driver_frame_capture_clock_waits PROPERTIES ENVIRONMENT_MODIFICATION
                    "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endif()
        add_test(NAME agc_driver_frame_capture_waiting COMMAND agc_driver_frame_capture_eop_tests waiting)
        set_tests_properties(agc_driver_frame_capture_waiting PROPERTIES
                ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_FRAME_CAPTURE=${CMAKE_CURRENT_BINARY_DIR}/frame-capture-waiting;APS5_FRAME_CAPTURE_TRIGGER=${CMAKE_CURRENT_BINARY_DIR}/frame-capture-waiting-trigger-never-written;APS5_FRAME_CAPTURE_MIN_FREE_BYTES=0"
                TIMEOUT 120)
        if(WIN32)
            set_tests_properties(agc_driver_frame_capture_waiting PROPERTIES ENVIRONMENT_MODIFICATION
                    "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endif()
        add_test(NAME agc_driver_frame_capture_startup COMMAND agc_driver_frame_capture_eop_tests startup)
        set_tests_properties(agc_driver_frame_capture_startup PROPERTIES
                ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_FRAME_CAPTURE=${CMAKE_CURRENT_BINARY_DIR}/frame-capture-startup;APS5_FRAME_CAPTURE_TRIGGER=${CMAKE_CURRENT_BINARY_DIR}/frame-capture-startup-trigger;APS5_FRAME_CAPTURE_FRAMES=1;APS5_FRAME_CAPTURE_MIN_FREE_BYTES=0"
                TIMEOUT 120)
        if(WIN32)
            set_tests_properties(agc_driver_frame_capture_startup PROPERTIES ENVIRONMENT_MODIFICATION
                    "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endif()
        add_test(NAME agc_driver_frame_capture_waiting_log COMMAND agc_driver_frame_capture_eop_tests waiting_log)
        set_tests_properties(agc_driver_frame_capture_waiting_log PROPERTIES
                ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_FRAME_CAPTURE=${CMAKE_CURRENT_BINARY_DIR}/frame-capture-waiting-log;APS5_FRAME_CAPTURE_TRIGGER=${CMAKE_CURRENT_BINARY_DIR}/frame-capture-waiting-log-trigger;APS5_FRAME_CAPTURE_FRAMES=1;APS5_FRAME_CAPTURE_MIN_FREE_BYTES=0"
                TIMEOUT 120)
        add_test(NAME agc_driver_frame_capture_waiting_log_scheduled COMMAND agc_driver_frame_capture_eop_tests waiting_log)
        set_tests_properties(agc_driver_frame_capture_waiting_log_scheduled PROPERTIES
                ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_FRAME_CAPTURE=${CMAKE_CURRENT_BINARY_DIR}/frame-capture-waiting-log-scheduled;APS5_FRAME_CAPTURE_AT_FLIP=1;APS5_FRAME_CAPTURE_FRAMES=1;APS5_FRAME_CAPTURE_MIN_FREE_BYTES=0"
                TIMEOUT 120)
        if(WIN32)
            set_tests_properties(agc_driver_frame_capture_waiting_log agc_driver_frame_capture_waiting_log_scheduled PROPERTIES ENVIRONMENT_MODIFICATION
                    "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endif()
        add_test(NAME agc_driver_frame_capture_stall COMMAND agc_driver_frame_capture_eop_tests stall)
        set_tests_properties(agc_driver_frame_capture_stall PROPERTIES
                ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_FRAME_CAPTURE=${CMAKE_CURRENT_BINARY_DIR}/frame-capture-stall;APS5_FRAME_CAPTURE_TRIGGER=${CMAKE_CURRENT_BINARY_DIR}/frame-capture-stall-trigger;APS5_FRAME_CAPTURE_FRAMES=1;APS5_FRAME_CAPTURE_MIN_FREE_BYTES=0;APS5_FRAME_CAPTURE_STALL_MS=250"
                TIMEOUT 120)
        if(WIN32)
            set_tests_properties(agc_driver_frame_capture_stall PROPERTIES ENVIRONMENT_MODIFICATION
                    "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endif()
        foreach(mode IN ITEMS before_first before_trigger before_flip before_prior before_default before_failure before_write_failure)
            set(captureEnv "ANYPS5_NO_SHADER_CACHE=1;APS5_FRAME_CAPTURE=${CMAKE_CURRENT_BINARY_DIR}/frame-capture-${mode};APS5_FRAME_CAPTURE_FRAMES=1;APS5_FRAME_CAPTURE_MIN_FREE_BYTES=0")
            if(NOT mode STREQUAL "before_default")
                list(APPEND captureEnv "APS5_FRAME_CAPTURE_BEFORE_FIRST_SUBMIT=1")
            endif()
            if(mode STREQUAL "before_trigger")
                list(APPEND captureEnv "APS5_FRAME_CAPTURE_TRIGGER=${CMAKE_CURRENT_BINARY_DIR}/frame-capture-${mode}-trigger")
            elseif(mode STREQUAL "before_flip")
                list(APPEND captureEnv "APS5_FRAME_CAPTURE_AT_FLIP=1")
            endif()
            add_test(NAME agc_driver_frame_capture_${mode} COMMAND agc_driver_frame_capture_eop_tests ${mode})
            set_tests_properties(agc_driver_frame_capture_${mode} PROPERTIES ENVIRONMENT "${captureEnv}" TIMEOUT 120)
            if(WIN32)
                set_tests_properties(agc_driver_frame_capture_${mode} PROPERTIES ENVIRONMENT_MODIFICATION
                        "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
            endif()
        endforeach()
        add_test(NAME agc_driver_frame_capture_before_first_busy COMMAND agc_driver_frame_capture_eop_tests before_first)
        set_tests_properties(agc_driver_frame_capture_before_first_busy PROPERTIES
                ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_FRAME_CAPTURE=${CMAKE_CURRENT_BINARY_DIR}/frame-capture-before_first_busy;APS5_FRAME_CAPTURE_FRAMES=1;APS5_FRAME_CAPTURE_BEFORE_FIRST_SUBMIT=1;APS5_FRAME_CAPTURE_BUSY_START_MS=300;APS5_FRAME_CAPTURE_MIN_FREE_BYTES=0"
                TIMEOUT 120)
        add_test(NAME agc_driver_frame_capture_park_refusals COMMAND agc_driver_frame_capture_eop_tests park_refusals)
        set_tests_properties(agc_driver_frame_capture_park_refusals PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" TIMEOUT 120)
        add_test(NAME agc_driver_frame_capture_refusal_reason COMMAND agc_driver_frame_capture_eop_tests refusal_reason)
        set_tests_properties(agc_driver_frame_capture_refusal_reason PROPERTIES
                ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_FRAME_CAPTURE=${CMAKE_CURRENT_BINARY_DIR}/frame-capture-refusal-reason;APS5_FRAME_CAPTURE_TRIGGER=${CMAKE_CURRENT_BINARY_DIR}/frame-capture-refusal-reason-trigger;APS5_FRAME_CAPTURE_FRAMES=1;APS5_FRAME_CAPTURE_MIN_FREE_BYTES=0"
                TIMEOUT 120)
        foreach(mode IN ITEMS busy_held busy_refused busy_reread busy_clock)
            add_test(NAME agc_driver_frame_capture_${mode} COMMAND agc_driver_frame_capture_eop_tests ${mode})
            set_tests_properties(agc_driver_frame_capture_${mode} PROPERTIES
                    ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_FRAME_CAPTURE=${CMAKE_CURRENT_BINARY_DIR}/frame-capture-${mode};APS5_FRAME_CAPTURE_TRIGGER=${CMAKE_CURRENT_BINARY_DIR}/frame-capture-${mode}-trigger;APS5_FRAME_CAPTURE_FRAMES=1;APS5_FRAME_CAPTURE_BUSY_START_MS=300;APS5_FRAME_CAPTURE_MIN_FREE_BYTES=0"
                    TIMEOUT 120)
        endforeach()
        add_test(NAME agc_driver_frame_capture_busy_changed COMMAND agc_driver_frame_capture_eop_tests busy_changed)
        set_tests_properties(agc_driver_frame_capture_busy_changed PROPERTIES
                ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_FRAME_CAPTURE=${CMAKE_CURRENT_BINARY_DIR}/frame-capture-busy_changed;APS5_FRAME_CAPTURE_TRIGGER=${CMAKE_CURRENT_BINARY_DIR}/frame-capture-busy_changed-trigger;APS5_FRAME_CAPTURE_FRAMES=1;APS5_FRAME_CAPTURE_BUSY_START_MS=5000;APS5_FRAME_CAPTURE_MIN_FREE_BYTES=0"
                SKIP_RETURN_CODE 77 TIMEOUT 120)
        if(WIN32)
            set_tests_properties(agc_driver_frame_capture_before_first_busy agc_driver_frame_capture_park_refusals agc_driver_frame_capture_refusal_reason agc_driver_frame_capture_busy_held
                    agc_driver_frame_capture_busy_refused agc_driver_frame_capture_busy_reread agc_driver_frame_capture_busy_clock agc_driver_frame_capture_busy_changed PROPERTIES ENVIRONMENT_MODIFICATION
                    "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endif()
        foreach(mode IN ITEMS rewind rewind_held)
            add_test(NAME agc_driver_frame_capture_${mode} COMMAND agc_driver_frame_capture_eop_tests ${mode})
            set_tests_properties(agc_driver_frame_capture_${mode} PROPERTIES
                    ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_FRAME_CAPTURE=${CMAKE_CURRENT_BINARY_DIR}/frame-capture-${mode};APS5_FRAME_CAPTURE_AT_FLIP=1;APS5_FRAME_CAPTURE_FRAMES=3;APS5_FRAME_CAPTURE_MIN_FREE_BYTES=0"
                    TIMEOUT 120)
            if(WIN32)
                set_tests_properties(agc_driver_frame_capture_${mode} PROPERTIES ENVIRONMENT_MODIFICATION
                        "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
            endif()
        endforeach()
    endif()
endif()
