add_library(libSceAudioOut SHARED EXCLUDE_FROM_ALL
        ${CMAKE_CURRENT_SOURCE_DIR}/src/AudioOut.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/AudioOutSdl.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/AudioOutShutdown.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/AudioOut2Context.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/AudioOut2Low.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/AudioOut2PadMix.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/AudioOut2Port.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/AudioOut2SpeakerArray.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/AudioOut2User.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/AudioOut2Mastering.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/AudioOut2System.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/InventoryExports.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/Unimplemented.cpp
)

target_include_directories(libSceAudioOut PRIVATE
        ${LIBS_INCLUDE_DIR}
        ${ANYPS5_SDL2_INCLUDE_DIR}
)
target_link_libraries(libSceAudioOut PRIVATE libc libkernel libScePad SDL2-static)
configure_windows_unwind(libSceAudioOut)

if(BUILD_TESTING)
    add_test_executable(audio_out_vibration_timeline_tests tests/AudioOutVibrationTimeline.cpp)
    target_include_directories(audio_out_vibration_timeline_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(audio_out_vibration_timeline_tests PRIVATE libc)
    configure_windows_unwind(audio_out_vibration_timeline_tests)
    add_test(NAME audio_out_vibration_timeline COMMAND audio_out_vibration_timeline_tests)
    set_tests_properties(audio_out_vibration_timeline PROPERTIES TIMEOUT 5)
    if(WIN32)
        set_tests_properties(audio_out_vibration_timeline PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()

    add_test_executable(audio_out_host_volume_tests tests/HostVolume.cpp)
    target_include_directories(audio_out_host_volume_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(audio_out_host_volume_tests PRIVATE libc)
    configure_windows_unwind(audio_out_host_volume_tests)
    add_test(NAME audio_out_host_volume COMMAND audio_out_host_volume_tests)
    set_tests_properties(audio_out_host_volume PROPERTIES TIMEOUT 5)
    if(WIN32)
        set_tests_properties(audio_out_host_volume PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()

    add_test_executable(audio_out_output_device_tests tests/OutputDevice.cpp)
    target_include_directories(audio_out_output_device_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(audio_out_output_device_tests PRIVATE libc)
    configure_windows_unwind(audio_out_output_device_tests)
    add_test(NAME audio_out_output_device COMMAND audio_out_output_device_tests)
    set_tests_properties(audio_out_output_device PROPERTIES TIMEOUT 5)

    add_test_executable(audio_out_host_gain_tests tests/HostGain.cpp)
    target_include_directories(audio_out_host_gain_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(audio_out_host_gain_tests PRIVATE libc)
    configure_windows_unwind(audio_out_host_gain_tests)
    add_test(NAME audio_out_host_gain COMMAND audio_out_host_gain_tests)
    set_tests_properties(audio_out_host_gain PROPERTIES TIMEOUT 5)
    if(WIN32)
        set_tests_properties(audio_out_host_gain PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()

    add_test_executable(audio_out_host_volume_state_tests tests/HostVolumeState.cpp ../libScePad/src/HostVolumeState.cpp)
    target_include_directories(audio_out_host_volume_state_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(audio_out_host_volume_state_tests PRIVATE libc)
    configure_windows_unwind(audio_out_host_volume_state_tests)
    add_test(NAME audio_out_host_volume_state COMMAND audio_out_host_volume_state_tests)
    set_tests_properties(audio_out_host_volume_state PROPERTIES TIMEOUT 10)
    if(WIN32)
        set_tests_properties(audio_out_host_volume_state PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()

    add_test_executable(audio_out_vibration_device_tests tests/AudioOutVibrationDevice.cpp src/AudioOut.cpp src/AudioOut2PadMix.cpp src/AudioOutShutdown.cpp ../libScePad/src/HostVolumeState.cpp)
    target_compile_definitions(audio_out_vibration_device_tests PRIVATE SDL_MAIN_HANDLED)
    target_include_directories(audio_out_vibration_device_tests PRIVATE ${LIBS_INCLUDE_DIR} ${ANYPS5_SDL2_INCLUDE_DIR})
    target_link_libraries(audio_out_vibration_device_tests PRIVATE libc libkernel libScePad)
    configure_windows_unwind(audio_out_vibration_device_tests)
    foreach(vibrationDeviceMode IN ITEMS quad pulse open_failure timing cadence discovery_failure disconnect)
        set(vibrationDeviceTest "audio_out_vibration_device_${vibrationDeviceMode}")
        add_test(NAME ${vibrationDeviceTest} COMMAND audio_out_vibration_device_tests ${vibrationDeviceMode})
        set_tests_properties(${vibrationDeviceTest} PROPERTIES TIMEOUT 5)
        if(WIN32)
            set_tests_properties(${vibrationDeviceTest} PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endif()
    endforeach()

    add_test_executable(audio_out_default_open_tests tests/AudioOutDefaultOpen.cpp src/AudioOut.cpp src/AudioOut2PadMix.cpp src/AudioOutShutdown.cpp ../libScePad/src/HostVolumeState.cpp)
    target_compile_definitions(audio_out_default_open_tests PRIVATE SDL_MAIN_HANDLED)
    target_include_directories(audio_out_default_open_tests PRIVATE ${LIBS_INCLUDE_DIR} ${ANYPS5_SDL2_INCLUDE_DIR})
    add_test(NAME audio_out_default_open_startup_retry COMMAND audio_out_default_open_tests startup_retry)
    set_tests_properties(audio_out_default_open_startup_retry PROPERTIES TIMEOUT 5)
    if(WIN32)
        set_tests_properties(audio_out_default_open_startup_retry PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    target_link_libraries(audio_out_default_open_tests PRIVATE libc libkernel libScePad)
    configure_windows_unwind(audio_out_default_open_tests)
    foreach(defaultOpenMode IN ITEMS zero_default wasapi_zero_default no_endpoint positive unknown disconnect retry_absent retry_open retry_absent_multiple retry_open_multiple slow_reopen slow_reopen_multiple named_default default_switch)
        set(defaultOpenTest "audio_out_default_open_${defaultOpenMode}")
        add_test(NAME ${defaultOpenTest} COMMAND audio_out_default_open_tests ${defaultOpenMode})
        set_tests_properties(${defaultOpenTest} PROPERTIES TIMEOUT 5)
        if(WIN32)
            set_tests_properties(${defaultOpenTest} PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endif()
    endforeach()

    add_test_executable(audio_out_buffer_size_tests tests/AudioOutBufferSize.cpp src/AudioOut.cpp src/AudioOut2PadMix.cpp src/AudioOutShutdown.cpp ../libScePad/src/HostVolumeState.cpp)
    target_compile_definitions(audio_out_buffer_size_tests PRIVATE SDL_MAIN_HANDLED)
    target_include_directories(audio_out_buffer_size_tests PRIVATE ${LIBS_INCLUDE_DIR} ${ANYPS5_SDL2_INCLUDE_DIR})
    target_link_libraries(audio_out_buffer_size_tests PRIVATE libc libkernel libScePad)
    configure_windows_unwind(audio_out_buffer_size_tests)
    foreach(bufferSizeMode IN ITEMS pass_through wrap mix threshold virtual_overflow invalid_format invalid_sample_rate)
        set(bufferSizeTest "audio_out_buffer_size_${bufferSizeMode}")
        add_test(NAME ${bufferSizeTest} COMMAND audio_out_buffer_size_tests ${bufferSizeMode})
        set_tests_properties(${bufferSizeTest} PROPERTIES TIMEOUT 5)
        if(WIN32)
            set_tests_properties(${bufferSizeTest} PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endif()
    endforeach()
    add_test(NAME audio_out_buffer_size_any_index COMMAND audio_out_buffer_size_tests any_index)
    set_tests_properties(audio_out_buffer_size_any_index PROPERTIES TIMEOUT 5)
    if(WIN32)
        set_tests_properties(audio_out_buffer_size_any_index PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    add_test(NAME audio_out_buffer_size_invalid_length COMMAND audio_out_buffer_size_tests invalid_length)
    set_tests_properties(audio_out_buffer_size_invalid_length PROPERTIES TIMEOUT 5)
    if(WIN32)
        set_tests_properties(audio_out_buffer_size_invalid_length PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()

    add_test_executable(audio_out_vibration_tests tests/AudioOutVibration.cpp)
    target_include_directories(audio_out_vibration_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(audio_out_vibration_tests PRIVATE libSceAudioOut libScePad libc)
    configure_windows_unwind(audio_out_vibration_tests)
    foreach(vibrationMode IN ITEMS s16 f32 batch_s16 batch_f32 mono_s16 mono_f32 gain_s16 gain_f32 muted silence drain ex pad_control)
        set(vibrationTest "audio_out_vibration_${vibrationMode}")
        add_test(NAME ${vibrationTest} COMMAND audio_out_vibration_tests --${vibrationMode})
        set_tests_properties(${vibrationTest} PROPERTIES TIMEOUT 5 ENVIRONMENT "SDL_AUDIODRIVER=dummy")
        if(WIN32)
            set_tests_properties(${vibrationTest} PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAudioOut>")
        endif()
    endforeach()

    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        add_test_executable(audio_out_port_locks_tests tests/AudioOutPortLocks.cpp)
        target_include_directories(audio_out_port_locks_tests PRIVATE ${LIBS_INCLUDE_DIR} ${ANYPS5_SDL2_INCLUDE_DIR})
        target_link_libraries(audio_out_port_locks_tests PRIVATE libSceAudioOut libc)
        set_target_properties(audio_out_port_locks_tests PROPERTIES ENABLE_EXPORTS ON)
        add_test(NAME audio_out_independent_output COMMAND audio_out_port_locks_tests output)
        add_test(NAME audio_out_independent_close COMMAND audio_out_port_locks_tests close)
        add_test(NAME audio_out_same_port_close COMMAND audio_out_port_locks_tests same-close)
        set_tests_properties(audio_out_independent_output audio_out_independent_close audio_out_same_port_close PROPERTIES TIMEOUT 10)

        add_test_executable(audio_out_resampling_tests tests/AudioOutResampling.cpp)
        target_include_directories(audio_out_resampling_tests PRIVATE ${LIBS_INCLUDE_DIR} ${ANYPS5_SDL2_INCLUDE_DIR})
        target_link_libraries(audio_out_resampling_tests PRIVATE libSceAudioOut libc SDL2-static)
        set_target_properties(audio_out_resampling_tests PROPERTIES ENABLE_EXPORTS ON)
        add_test(NAME audio_out_resampling COMMAND audio_out_resampling_tests)
        set_tests_properties(audio_out_resampling PROPERTIES TIMEOUT 10)

    endif()

    add_test_executable(audio_out_initialization_tests tests/AudioOutInitialization.cpp src/AudioOutSdl.cpp)
    target_include_directories(audio_out_initialization_tests PRIVATE ${LIBS_INCLUDE_DIR} ${ANYPS5_SDL2_INCLUDE_DIR})
    target_link_libraries(audio_out_initialization_tests PRIVATE libc)
    configure_windows_unwind(audio_out_initialization_tests)
    add_test(NAME audio_out_initialization COMMAND audio_out_initialization_tests)
    set_tests_properties(audio_out_initialization PROPERTIES TIMEOUT 10)
    if(WIN32)
        set_tests_properties(audio_out_initialization PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()

    add_test_executable(audio_out2_pad_mix_tests tests/AudioOut2PadMix.cpp src/AudioOut2PadMix.cpp)
    target_include_directories(audio_out2_pad_mix_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(audio_out2_pad_mix_tests PRIVATE libc)
    configure_windows_unwind(audio_out2_pad_mix_tests)
    add_test(NAME audio_out2_pad_mix COMMAND audio_out2_pad_mix_tests)
    if(WIN32)
        set_tests_properties(audio_out2_pad_mix PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()

    add_test_executable(audio_out2_pad_haptic_intensity_tests tests/AudioOut2PadHapticIntensity.cpp src/AudioOut2PadMix.cpp)
    target_include_directories(audio_out2_pad_haptic_intensity_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(audio_out2_pad_haptic_intensity_tests PRIVATE libc)
    configure_windows_unwind(audio_out2_pad_haptic_intensity_tests)
    add_test(NAME audio_out2_pad_haptic_intensity COMMAND audio_out2_pad_haptic_intensity_tests)
    set_tests_properties(audio_out2_pad_haptic_intensity PROPERTIES TIMEOUT 30)
    if(WIN32)
        set_tests_properties(audio_out2_pad_haptic_intensity PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()

    add_test_executable(audio_out_mix_level_pad_spk_tests tests/AudioOutMixLevelPadSpk.cpp)
    target_include_directories(audio_out_mix_level_pad_spk_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(audio_out_mix_level_pad_spk_tests PRIVATE libSceAudioOut libc)
    configure_windows_unwind(audio_out_mix_level_pad_spk_tests)
    add_test(NAME audio_out_mix_level_pad_spk COMMAND audio_out_mix_level_pad_spk_tests)
    if(WIN32)
        set_tests_properties(audio_out_mix_level_pad_spk PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAudioOut>")
    endif()

    add_test_executable(audio_out_set_volume_channel_mask_tests tests/AudioOutSetVolumeChannelMask.cpp)
    target_include_directories(audio_out_set_volume_channel_mask_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(audio_out_set_volume_channel_mask_tests PRIVATE libSceAudioOut libc)
    configure_windows_unwind(audio_out_set_volume_channel_mask_tests)
    add_test(NAME audio_out_set_volume_channel_mask COMMAND audio_out_set_volume_channel_mask_tests)
    if(WIN32)
        set_tests_properties(audio_out_set_volume_channel_mask PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAudioOut>")
    endif()

    add_test_executable(audio_out_last_output_time_tests tests/AudioOutLastOutputTime.cpp)
    target_include_directories(audio_out_last_output_time_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(audio_out_last_output_time_tests PRIVATE libSceAudioOut libkernel libc)
    configure_windows_unwind(audio_out_last_output_time_tests)
    add_test(NAME audio_out_last_output_time COMMAND audio_out_last_output_time_tests)
    if(WIN32)
        set_tests_properties(audio_out_last_output_time PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAudioOut>")
    endif()

    add_test_executable(audio_out_ex_tests tests/AudioOutEx.cpp)
    target_include_directories(audio_out_ex_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(audio_out_ex_tests PRIVATE libSceAudioOut libc)
    configure_windows_unwind(audio_out_ex_tests)
    add_test(NAME audio_out_ex COMMAND audio_out_ex_tests)
    add_test(NAME audio_out_ex_foreign_shutdown COMMAND audio_out_ex_tests --foreign-shutdown)
    set_tests_properties(audio_out_ex_foreign_shutdown PROPERTIES TIMEOUT 10)
    if(WIN32)
        set_tests_properties(audio_out_ex PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAudioOut>")
        set_tests_properties(audio_out_ex_foreign_shutdown PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAudioOut>")
    endif()

    add_test_executable(audio_out_sys_tests tests/AudioOutSys.cpp)
    target_include_directories(audio_out_sys_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(audio_out_sys_tests PRIVATE libSceAudioOut libc)
    configure_windows_unwind(audio_out_sys_tests)
    add_test(NAME audio_out_sys COMMAND audio_out_sys_tests)
    if(WIN32)
        set_tests_properties(audio_out_sys PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAudioOut>")
    endif()

    add_test_executable(audio_out_sys_hdmi_monitor_info_tests tests/AudioOutSysHdmiMonitorInfo.cpp)
    target_include_directories(audio_out_sys_hdmi_monitor_info_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(audio_out_sys_hdmi_monitor_info_tests PRIVATE libSceAudioOut libc)
    configure_windows_unwind(audio_out_sys_hdmi_monitor_info_tests)
    add_test(NAME audio_out_sys_hdmi_monitor_info COMMAND audio_out_sys_hdmi_monitor_info_tests)
    if(WIN32)
        set_tests_properties(audio_out_sys_hdmi_monitor_info PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAudioOut>")
    endif()

    add_test_executable(audio_out_ex_monitor_info_tests tests/AudioOutExMonitorInfo.cpp)
    target_include_directories(audio_out_ex_monitor_info_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(audio_out_ex_monitor_info_tests PRIVATE libSceAudioOut libc)
    configure_windows_unwind(audio_out_ex_monitor_info_tests)
    add_test(NAME audio_out_ex_monitor_info COMMAND audio_out_ex_monitor_info_tests)
    if(WIN32)
        set_tests_properties(audio_out_ex_monitor_info PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAudioOut>")
    endif()

    add_test_executable(audio_out2_latency_tests tests/AudioOut2Latency.cpp)
    target_include_directories(audio_out2_latency_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(audio_out2_latency_tests PRIVATE libSceAudioOut libc)
    configure_windows_unwind(audio_out2_latency_tests)
    add_test(NAME audio_out2_latency COMMAND audio_out2_latency_tests)
    if(WIN32)
        set_tests_properties(audio_out2_latency PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAudioOut>")
    endif()

    add_test_executable(audio_out2_speaker_array_tests tests/AudioOut2SpeakerArray.cpp)
    target_include_directories(audio_out2_speaker_array_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(audio_out2_speaker_array_tests PRIVATE libSceAudioOut libc)
    configure_windows_unwind(audio_out2_speaker_array_tests)
    add_test(NAME audio_out2_speaker_array COMMAND audio_out2_speaker_array_tests)
    if(WIN32)
        set_tests_properties(audio_out2_speaker_array PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAudioOut>")
    endif()

    add_test_executable(audio_out2_ambisonics_encode_tests tests/AudioOut2AmbisonicsEncode.cpp)
    target_include_directories(audio_out2_ambisonics_encode_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(audio_out2_ambisonics_encode_tests PRIVATE libSceAudioOut libc)
    configure_windows_unwind(audio_out2_ambisonics_encode_tests)
    add_test(NAME audio_out2_ambisonics_encode COMMAND audio_out2_ambisonics_encode_tests)
    if(WIN32)
        set_tests_properties(audio_out2_ambisonics_encode PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAudioOut>")
    endif()

    add_test_executable(audio_out_info_tests tests/AudioOutInfo.cpp)
    target_include_directories(audio_out_info_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(audio_out_info_tests PRIVATE libSceAudioOut libc)
    configure_windows_unwind(audio_out_info_tests)
    add_test(NAME audio_out_info COMMAND audio_out_info_tests)
    if(WIN32)
        set_tests_properties(audio_out_info PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAudioOut>")
    endif()

    add_test_executable(audio_out2_port_layouts_tests tests/AudioOut2PortLayouts.cpp)
    target_include_directories(audio_out2_port_layouts_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(audio_out2_port_layouts_tests PRIVATE libSceAudioOut libc)
    configure_windows_unwind(audio_out2_port_layouts_tests)
    add_test(NAME audio_out2_port_layouts COMMAND audio_out2_port_layouts_tests)
    if(WIN32)
        set_tests_properties(audio_out2_port_layouts PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAudioOut>")
    endif()
    add_test_executable(audio_out2_port_buffers_tests tests/AudioOut2PortBuffers.cpp)
    target_include_directories(audio_out2_port_buffers_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(audio_out2_port_buffers_tests PRIVATE libSceAudioOut libc)
    configure_windows_unwind(audio_out2_port_buffers_tests)
    add_test(NAME audio_out2_port_buffers COMMAND audio_out2_port_buffers_tests)
    if(WIN32)
        set_tests_properties(audio_out2_port_buffers PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAudioOut>")
    endif()
    add_test_executable(audio_out2_mastering_state_tests tests/GuestAudioOut2MasteringState.cpp)
    target_include_directories(audio_out2_mastering_state_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(audio_out2_mastering_state_tests PRIVATE libSceAudioOut libc)
    configure_windows_unwind(audio_out2_mastering_state_tests)
    add_test(NAME audio_out2_mastering_state COMMAND audio_out2_mastering_state_tests)
    set_tests_properties(audio_out2_mastering_state PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(audio_out2_mastering_state PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAudioOut>")
    endif()

    add_test_executable(audio_out2_default_output_tests tests/AudioOut2DefaultOutput.cpp src/AudioOut.cpp src/AudioOut2Context.cpp src/AudioOut2Low.cpp src/AudioOut2PadMix.cpp src/AudioOut2Port.cpp src/AudioOut2SpeakerArray.cpp src/AudioOut2User.cpp src/AudioOut2Mastering.cpp src/AudioOut2System.cpp src/AudioOutShutdown.cpp ../libScePad/src/HostVolumeState.cpp)
    target_compile_definitions(audio_out2_default_output_tests PRIVATE SDL_MAIN_HANDLED)
    target_include_directories(audio_out2_default_output_tests PRIVATE ${LIBS_INCLUDE_DIR} ${ANYPS5_SDL2_INCLUDE_DIR})
    target_link_libraries(audio_out2_default_output_tests PRIVATE libc libkernel libScePad)
    configure_windows_unwind(audio_out2_default_output_tests)
    add_test(NAME audio_out2_default_output COMMAND audio_out2_default_output_tests)
    set_tests_properties(audio_out2_default_output PROPERTIES TIMEOUT 10)
    if(WIN32)
        set_tests_properties(audio_out2_default_output PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    add_test_executable(audio_out2_device_state_tests tests/AudioOut2DeviceState.cpp)
    target_include_directories(audio_out2_device_state_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(audio_out2_device_state_tests PRIVATE libSceAudioOut libc)
    configure_windows_unwind(audio_out2_device_state_tests)
    add_test(NAME audio_out2_device_state COMMAND audio_out2_device_state_tests)
    if(WIN32)
        set_tests_properties(audio_out2_device_state PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAudioOut>")
    endif()
    add_test_executable(audio_out2_timing_tests tests/AudioOut2Timing.cpp)
    target_include_directories(audio_out2_timing_tests PRIVATE ${LIBS_INCLUDE_DIR} ${ANYPS5_SDL2_INCLUDE_DIR})
    target_compile_definitions(audio_out2_timing_tests PRIVATE SDL_MAIN_HANDLED)
    target_link_libraries(audio_out2_timing_tests PRIVATE libSceAudioOut libc)
    configure_windows_unwind(audio_out2_timing_tests)
    add_test(NAME audio_out2_timing COMMAND audio_out2_timing_tests)
    if(WIN32)
        set_tests_properties(audio_out2_timing PROPERTIES RUN_SERIAL TRUE ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAudioOut>")
    endif()
    add_test_executable(audio_out_shutdown_tests tests/AudioOutShutdown.cpp)
    target_include_directories(audio_out_shutdown_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(audio_out_shutdown_tests PRIVATE libSceAudioOut libkernel libc)
    configure_windows_unwind(audio_out_shutdown_tests)
    add_test(NAME audio_out2_shutdown COMMAND audio_out_shutdown_tests --audio-out2)
    add_test(NAME audio_out2_waiting_push_shutdown COMMAND audio_out_shutdown_tests --audio-out2-waiting-push)
    add_test(NAME audio_out2_advance_shutdown COMMAND audio_out_shutdown_tests --audio-out2-advance)
    add_test(NAME audio_out_shutdown COMMAND audio_out_shutdown_tests --audio-out)
    set_tests_properties(audio_out2_shutdown audio_out2_waiting_push_shutdown audio_out2_advance_shutdown audio_out_shutdown PROPERTIES TIMEOUT 10)
    if(WIN32)
        set_tests_properties(audio_out2_shutdown audio_out2_waiting_push_shutdown audio_out2_advance_shutdown audio_out_shutdown PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAudioOut>")
    endif()

    add_test_executable(audio_out_system_state_tests tests/AudioOutSystemState.cpp)
    target_include_directories(audio_out_system_state_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(audio_out_system_state_tests PRIVATE libSceAudioOut libc)
    configure_windows_unwind(audio_out_system_state_tests)
    add_test(NAME audio_out_system_state COMMAND audio_out_system_state_tests)
    if(WIN32)
        set_tests_properties(audio_out_system_state PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAudioOut>")
    endif()

    add_test_executable(audio_out_port_state_tests tests/AudioOutPortState.cpp)
    target_include_directories(audio_out_port_state_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(audio_out_port_state_tests PRIVATE libSceAudioOut libc)
    configure_windows_unwind(audio_out_port_state_tests)
    add_test(NAME audio_out_port_state COMMAND audio_out_port_state_tests)
    if(WIN32)
        set_tests_properties(audio_out_port_state PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAudioOut>")
    endif()

    add_test_executable(guest_audio_out_tests ${LIBS_INCLUDE_DIR}/tests/GuestAudioOut.cpp)
    target_include_directories(guest_audio_out_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_audio_out_tests PRIVATE libSceAudioOut libc)
    configure_windows_unwind(guest_audio_out_tests)
    add_test(NAME guest_audio_out COMMAND guest_audio_out_tests)
    if(WIN32)
        set_tests_properties(guest_audio_out PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAudioOut>")
    endif()

    add_test_executable(guest_audio_out_mastering_tests ${LIBS_INCLUDE_DIR}/tests/GuestAudioOutMastering.cpp)
    target_include_directories(guest_audio_out_mastering_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_audio_out_mastering_tests PRIVATE libSceAudioOut libc)
    configure_windows_unwind(guest_audio_out_mastering_tests)
    add_test(NAME guest_audio_out_mastering COMMAND guest_audio_out_mastering_tests)
    if(WIN32)
        set_tests_properties(guest_audio_out_mastering PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAudioOut>")
    endif()

    add_test_executable(guest_audio_out_ports_tests ${LIBS_INCLUDE_DIR}/tests/GuestAudioOutPorts.cpp)
    target_include_directories(guest_audio_out_ports_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_audio_out_ports_tests PRIVATE libSceAudioOut libc)
    configure_windows_unwind(guest_audio_out_ports_tests)
    add_test(NAME guest_audio_out_ports COMMAND guest_audio_out_ports_tests)
    if(WIN32)
        set_tests_properties(guest_audio_out_ports PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAudioOut>")
    endif()
    add_test_executable(guest_audio_out_ex_monitor_bounds_tests ${LIBS_INCLUDE_DIR}/tests/GuestAudioOutExMonitorBounds.cpp)
    target_include_directories(guest_audio_out_ex_monitor_bounds_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_audio_out_ex_monitor_bounds_tests PRIVATE libSceAudioOut libc)
    configure_windows_unwind(guest_audio_out_ex_monitor_bounds_tests)
    add_test(NAME guest_audio_out_ex_monitor_bounds COMMAND guest_audio_out_ex_monitor_bounds_tests)
    if(WIN32)
        set_tests_properties(guest_audio_out_ex_monitor_bounds PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAudioOut>")
    endif()
    add_test_executable(guest_audio_out_speaker_array_info_bounds_tests ${LIBS_INCLUDE_DIR}/tests/GuestAudioOutSpeakerArrayInfoBounds.cpp)
    target_include_directories(guest_audio_out_speaker_array_info_bounds_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_audio_out_speaker_array_info_bounds_tests PRIVATE libSceAudioOut libc)
    configure_windows_unwind(guest_audio_out_speaker_array_info_bounds_tests)
    add_test(NAME guest_audio_out_speaker_array_info_bounds COMMAND guest_audio_out_speaker_array_info_bounds_tests)
    set_tests_properties(guest_audio_out_speaker_array_info_bounds PROPERTIES TIMEOUT 10)
    if(WIN32)
        set_tests_properties(guest_audio_out_speaker_array_info_bounds PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAudioOut>")
    endif()

    add_test_executable(guest_audio_out2_latency_attributes_bounds_tests ${LIBS_INCLUDE_DIR}/tests/GuestAudioOut2LatencyAttributesBounds.cpp)
    target_include_directories(guest_audio_out2_latency_attributes_bounds_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_audio_out2_latency_attributes_bounds_tests PRIVATE libSceAudioOut libc)
    configure_windows_unwind(guest_audio_out2_latency_attributes_bounds_tests)
    add_test(NAME guest_audio_out2_latency_attributes_bounds COMMAND guest_audio_out2_latency_attributes_bounds_tests)
    if(WIN32)
        set_tests_properties(guest_audio_out2_latency_attributes_bounds PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAudioOut>")
    endif()

    add_test_executable(guest_audio_out2_volume_format_bounds_tests ${LIBS_INCLUDE_DIR}/tests/GuestAudioOut2VolumeFormatBounds.cpp)
    target_include_directories(guest_audio_out2_volume_format_bounds_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_audio_out2_volume_format_bounds_tests PRIVATE libSceAudioOut libc)
    configure_windows_unwind(guest_audio_out2_volume_format_bounds_tests)
    add_test(NAME guest_audio_out2_volume_format_bounds COMMAND guest_audio_out2_volume_format_bounds_tests)
    if(WIN32)
        set_tests_properties(guest_audio_out2_volume_format_bounds PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAudioOut>")
    endif()

    add_test_executable(audio_out2_context_handles_tests tests/AudioOut2ContextHandles.cpp)
    target_include_directories(audio_out2_context_handles_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(audio_out2_context_handles_tests PRIVATE libSceAudioOut libc)
    configure_windows_unwind(audio_out2_context_handles_tests)
    add_test(NAME audio_out2_context_handles COMMAND audio_out2_context_handles_tests)
    if(WIN32)
        set_tests_properties(audio_out2_context_handles PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAudioOut>")
    endif()

    add_test_executable(audio_out_set_volume_tests tests/AudioOutSetVolume.cpp src/AudioOut.cpp src/AudioOut2PadMix.cpp src/AudioOutShutdown.cpp ../libScePad/src/HostVolumeState.cpp)
    target_compile_definitions(audio_out_set_volume_tests PRIVATE SDL_MAIN_HANDLED)
    target_include_directories(audio_out_set_volume_tests PRIVATE ${LIBS_INCLUDE_DIR} ${ANYPS5_SDL2_INCLUDE_DIR})
    target_link_libraries(audio_out_set_volume_tests PRIVATE libc libkernel libScePad)
    configure_windows_unwind(audio_out_set_volume_tests)
    add_test(NAME audio_out_set_volume COMMAND audio_out_set_volume_tests)
    set_tests_properties(audio_out_set_volume PROPERTIES TIMEOUT 10)
    if(WIN32)
        set_tests_properties(audio_out_set_volume PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()

    add_test_executable(guest_audio_out_outputs_bounds_tests ${LIBS_INCLUDE_DIR}/tests/GuestAudioOutOutputsBounds.cpp)
    target_include_directories(guest_audio_out_outputs_bounds_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_audio_out_outputs_bounds_tests PRIVATE libSceAudioOut libc)
    configure_windows_unwind(guest_audio_out_outputs_bounds_tests)
    add_test(NAME guest_audio_out_outputs_bounds COMMAND guest_audio_out_outputs_bounds_tests)
    set_tests_properties(guest_audio_out_outputs_bounds PROPERTIES ENVIRONMENT "SDL_AUDIODRIVER=dummy")
    if(WIN32)
        set_tests_properties(guest_audio_out_outputs_bounds PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAudioOut>")
    endif()

    add_test_executable(guest_audio_out_volume_bounds_tests ${LIBS_INCLUDE_DIR}/tests/GuestAudioOutVolumeBounds.cpp)
    target_include_directories(guest_audio_out_volume_bounds_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_audio_out_volume_bounds_tests PRIVATE libSceAudioOut libc)
    configure_windows_unwind(guest_audio_out_volume_bounds_tests)
    add_test(NAME guest_audio_out_volume_bounds COMMAND guest_audio_out_volume_bounds_tests)
    if(WIN32)
        set_tests_properties(guest_audio_out_volume_bounds PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAudioOut>")
    endif()

    add_test_executable(guest_audio_out_port_bounds_tests ${LIBS_INCLUDE_DIR}/tests/GuestAudioOutPortBounds.cpp)
    target_include_directories(guest_audio_out_port_bounds_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_audio_out_port_bounds_tests PRIVATE libSceAudioOut libc)
    configure_windows_unwind(guest_audio_out_port_bounds_tests)
    add_test(NAME guest_audio_out_port_bounds COMMAND guest_audio_out_port_bounds_tests)
    set_tests_properties(guest_audio_out_port_bounds PROPERTIES ENVIRONMENT "SDL_AUDIODRIVER=dummy")
    if(WIN32)
        set_tests_properties(guest_audio_out_port_bounds PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAudioOut>")
    endif()

    add_test_executable(guest_audio_out_system_state_output_time_bounds_tests ${LIBS_INCLUDE_DIR}/tests/GuestAudioOutSystemStateOutputTimeBounds.cpp)
    target_include_directories(guest_audio_out_system_state_output_time_bounds_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_audio_out_system_state_output_time_bounds_tests PRIVATE libSceAudioOut libkernel libc)
    configure_windows_unwind(guest_audio_out_system_state_output_time_bounds_tests)
    add_test(NAME guest_audio_out_system_state_output_time_bounds COMMAND guest_audio_out_system_state_output_time_bounds_tests)
    set_tests_properties(guest_audio_out_system_state_output_time_bounds PROPERTIES TIMEOUT 10 ENVIRONMENT "SDL_AUDIODRIVER=dummy")
    if(WIN32)
        set_tests_properties(guest_audio_out_system_state_output_time_bounds PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAudioOut>;PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

# SPDX-License-Identifier: GPL-2.0-only
