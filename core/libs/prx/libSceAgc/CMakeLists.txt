add_library(libSceAgc SHARED EXCLUDE_FROM_ALL
        ${CMAKE_CURRENT_SOURCE_DIR}/Export.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Unimplemented.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Acb/src/Control.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Acb/src/Dispatch.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Acb/src/Memory.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Acb/src/Sync.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Cb/src/Branch.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Cb/src/Dispatch.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Cb/src/Registers.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Cb/src/Sync.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Command/src/Memory.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Command/src/Memset.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Command/src/Control.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Command/src/Draw.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Command/src/RegisterDefaults.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Command/src/Packet.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/DcbDraw/src/DrawIndexed.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/DcbDraw/src/DrawNonIndexed.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/DcbDraw/src/IndexBuffer.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/DcbDraw/src/Instancing.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/DcbDraw/src/Stats.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/DcbFlow/src/Control.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/DcbFlow/src/Dispatch.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/DcbFlow/src/Memory.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/DcbFlow/src/Sync.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/DcbState/src/ContextState.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/DcbState/src/Display.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/DcbState/src/Init.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/DcbState/src/Marker.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/DcbState/src/Predication.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/DcbState/src/Registers.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/DcbState/src/Workload.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Misc/src/Debug.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Misc/src/PacketInfo.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Misc/src/Platform.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Misc/src/RegisterDefaults.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Misc/src/Semaphore.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Misc/src/ShaderFusion.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Misc/src/StaticBuffer.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Misc/src/Suspend.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Patch/src/CondExec.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Patch/src/Dma.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Patch/src/IndirectRegisters.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Patch/src/Jump.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Patch/src/Nop.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Patch/src/QueueEndOfPipeAction.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Patch/src/Rewind.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Patch/src/WaitRegMem.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Patch/src/Branch.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Predication/src/Predication.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Shader/src/CreateShader.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Shader/src/GsOversubscription.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Shader/src/GsPrimPayload.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Shader/src/InterpolantMapping.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Shader/src/LinkShaders.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Shader/src/PrimState.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Shader/src/ShaderUtils.cpp
)

target_include_directories(libSceAgc PRIVATE ${LIBS_INCLUDE_DIR})
target_link_libraries(libSceAgc PRIVATE libSceAgcDriver libkernel libc)

foreach(runtimeLinkFlag IN ITEMS -static-libgcc -static-libstdc++ -static)
    string(REPLACE "${runtimeLinkFlag}" "" CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS}")
endforeach()

add_test_executable(agc_command_tests EXCLUDE_FROM_ALL tests/Commands.cpp)
target_include_directories(agc_command_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_link_libraries(agc_command_tests PRIVATE libSceAgc libSceAgcDriver libc)
configure_windows_unwind(agc_command_tests)
if(BUILD_TESTING)
    set_target_properties(agc_command_tests PROPERTIES EXCLUDE_FROM_ALL OFF)
    add_test(NAME agc_initialization COMMAND agc_command_tests defaults)
    add_test(NAME agc_initialization_zero COMMAND agc_command_tests defaults-zero)
    add_test(NAME agc_commands COMMAND agc_command_tests)
    if(WIN32)
        set_tests_properties(agc_initialization agc_initialization_zero agc_commands PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

add_test_executable(agc_queue_reset_tests EXCLUDE_FROM_ALL tests/QueueReset.cpp)
target_include_directories(agc_queue_reset_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_link_libraries(agc_queue_reset_tests PRIVATE libSceAgc libc)
configure_windows_unwind(agc_queue_reset_tests)
if(BUILD_TESTING)
    set_target_properties(agc_queue_reset_tests PROPERTIES EXCLUDE_FROM_ALL OFF)
    foreach(mode IN ITEMS uninitialized initialized zero growth cache)
        add_test(NAME agc_queue_reset_${mode} COMMAND agc_queue_reset_tests ${mode})
        if(WIN32)
            set_tests_properties(agc_queue_reset_${mode} PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endif()
    endforeach()
endif()

add_test_executable(agc_atomic_gds_size_tests EXCLUDE_FROM_ALL tests/AtomicGdsSize.cpp)
target_include_directories(agc_atomic_gds_size_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_link_libraries(agc_atomic_gds_size_tests PRIVATE libSceAgc libc)
configure_windows_unwind(agc_atomic_gds_size_tests)
if(BUILD_TESTING)
    set_target_properties(agc_atomic_gds_size_tests PROPERTIES EXCLUDE_FROM_ALL OFF)
    add_test(NAME agc_atomic_gds_size COMMAND agc_atomic_gds_size_tests)
    if(WIN32)
        set_tests_properties(agc_atomic_gds_size PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

add_test_executable(agc_draw_state_tests EXCLUDE_FROM_ALL tests/DrawSetup.cpp)
target_include_directories(agc_draw_state_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_link_libraries(agc_draw_state_tests PRIVATE libSceAgc libc)
configure_windows_unwind(agc_draw_state_tests)
if(BUILD_TESTING)
    set_target_properties(agc_draw_state_tests PROPERTIES EXCLUDE_FROM_ALL OFF)
    add_test(NAME agc_draw_setup COMMAND agc_draw_state_tests)
    if(WIN32)
        set_tests_properties(agc_draw_setup PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

add_test_executable(agc_rewind_patch_tests EXCLUDE_FROM_ALL tests/RewindPatch.cpp)
target_include_directories(agc_rewind_patch_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_link_libraries(agc_rewind_patch_tests PRIVATE libSceAgc libc)
configure_windows_unwind(agc_rewind_patch_tests)
if(BUILD_TESTING)
    set_target_properties(agc_rewind_patch_tests PROPERTIES EXCLUDE_FROM_ALL OFF)
    add_test(NAME agc_rewind_patch COMMAND agc_rewind_patch_tests)
    if(WIN32)
        set_tests_properties(agc_rewind_patch PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

add_test_executable(agc_acb_initialize_hardware_tests EXCLUDE_FROM_ALL tests/AcbInitializeHardware.cpp)
target_include_directories(agc_acb_initialize_hardware_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_link_libraries(agc_acb_initialize_hardware_tests PRIVATE libSceAgc libc)
configure_windows_unwind(agc_acb_initialize_hardware_tests)
if(BUILD_TESTING)
    set_target_properties(agc_acb_initialize_hardware_tests PROPERTIES EXCLUDE_FROM_ALL OFF)
    foreach(mode uninitialized 0 8 10 13)
        add_test(NAME agc_acb_initialize_hardware_${mode} COMMAND agc_acb_initialize_hardware_tests ${mode})
        if(WIN32)
            set_tests_properties(agc_acb_initialize_hardware_${mode} PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endif()
    endforeach()
endif()

add_test_executable(agc_draw_index_multi_instanced_tests EXCLUDE_FROM_ALL tests/DrawIndexMultiInstanced.cpp)
target_include_directories(agc_draw_index_multi_instanced_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_link_libraries(agc_draw_index_multi_instanced_tests PRIVATE libSceAgc libc)
configure_windows_unwind(agc_draw_index_multi_instanced_tests)
if(BUILD_TESTING)
    set_target_properties(agc_draw_index_multi_instanced_tests PROPERTIES EXCLUDE_FROM_ALL OFF)
    add_test(NAME agc_draw_index_multi_instanced COMMAND agc_draw_index_multi_instanced_tests)
    if(WIN32)
        set_tests_properties(agc_draw_index_multi_instanced PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

add_test_executable(agc_atomic_mem_tests EXCLUDE_FROM_ALL tests/AtomicMem.cpp)
target_include_directories(agc_atomic_mem_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_link_libraries(agc_atomic_mem_tests PRIVATE libSceAgc libc)
configure_windows_unwind(agc_atomic_mem_tests)
if(BUILD_TESTING)
    set_target_properties(agc_atomic_mem_tests PROPERTIES EXCLUDE_FROM_ALL OFF)
    add_test(NAME agc_atomic_mem COMMAND agc_atomic_mem_tests)
    if(WIN32)
        set_tests_properties(agc_atomic_mem PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

add_test_executable(agc_copy_data_tests EXCLUDE_FROM_ALL tests/CopyData.cpp)
target_include_directories(agc_copy_data_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_link_libraries(agc_copy_data_tests PRIVATE libSceAgc libc)
configure_windows_unwind(agc_copy_data_tests)
if(BUILD_TESTING)
    set_target_properties(agc_copy_data_tests PROPERTIES EXCLUDE_FROM_ALL OFF)
    add_test(NAME agc_copy_data COMMAND agc_copy_data_tests)
    if(WIN32)
        set_tests_properties(agc_copy_data PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()
configure_windows_unwind(libSceAgc)

add_test_executable(agc_static_buffer_tests EXCLUDE_FROM_ALL tests/StaticBuffer.cpp)
target_include_directories(agc_static_buffer_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_link_libraries(agc_static_buffer_tests PRIVATE libSceAgc libSceAgcDriver libc)
configure_windows_unwind(agc_static_buffer_tests)
if(BUILD_TESTING)
    set_target_properties(agc_static_buffer_tests PROPERTIES EXCLUDE_FROM_ALL OFF)
    add_test(NAME agc_static_buffer COMMAND agc_static_buffer_tests)
    if(WIN32)
        set_tests_properties(agc_static_buffer PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

add_test_executable(agc_platform_tests EXCLUDE_FROM_ALL tests/Platform.cpp)
target_include_directories(agc_platform_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_link_libraries(agc_platform_tests PRIVATE libSceAgc libc)
configure_windows_unwind(agc_platform_tests)
if(BUILD_TESTING)
    set_target_properties(agc_platform_tests PROPERTIES EXCLUDE_FROM_ALL FALSE)
    add_test(NAME agc_platform_tests COMMAND agc_platform_tests)
    if(WIN32)
        set_tests_properties(agc_platform_tests PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

add_test_executable(agc_semaphore_tests EXCLUDE_FROM_ALL tests/Semaphore.cpp)
target_include_directories(agc_semaphore_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_link_libraries(agc_semaphore_tests PRIVATE libSceAgc libSceAgcDriver libc)
configure_windows_unwind(agc_semaphore_tests)
if(BUILD_TESTING)
    set_target_properties(agc_semaphore_tests PROPERTIES EXCLUDE_FROM_ALL FALSE)
    add_test(NAME agc_semaphore_tests COMMAND agc_semaphore_tests)
    if(WIN32)
        set_tests_properties(agc_semaphore_tests PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

add_test_executable(agc_nop_and_compute_event_tests EXCLUDE_FROM_ALL tests/NopAndComputeEvent.cpp)
target_include_directories(agc_nop_and_compute_event_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_link_libraries(agc_nop_and_compute_event_tests PRIVATE libSceAgc libc)
configure_windows_unwind(agc_nop_and_compute_event_tests)
if(BUILD_TESTING)
    set_target_properties(agc_nop_and_compute_event_tests PROPERTIES EXCLUDE_FROM_ALL OFF)
    add_test(NAME agc_nop_and_compute_event COMMAND agc_nop_and_compute_event_tests)
    if(WIN32)
        set_tests_properties(agc_nop_and_compute_event PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

add_test_executable(agc_concurrent_allocation_tests EXCLUDE_FROM_ALL tests/ConcurrentAllocation.cpp)
target_include_directories(agc_concurrent_allocation_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_link_libraries(agc_concurrent_allocation_tests PRIVATE libSceAgc libc)
configure_windows_unwind(agc_concurrent_allocation_tests)
if(BUILD_TESTING)
    set_target_properties(agc_concurrent_allocation_tests PROPERTIES EXCLUDE_FROM_ALL OFF)
    add_test(NAME agc_concurrent_allocation COMMAND agc_concurrent_allocation_tests)
    set_tests_properties(agc_concurrent_allocation PROPERTIES TIMEOUT 60)
    if(WIN32)
        set_tests_properties(agc_concurrent_allocation PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

add_test_executable(agc_packet_info_tests EXCLUDE_FROM_ALL tests/PacketInfo.cpp)
target_include_directories(agc_packet_info_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_link_libraries(agc_packet_info_tests PRIVATE libSceAgc libc)
configure_windows_unwind(agc_packet_info_tests)
if(BUILD_TESTING)
    set_target_properties(agc_packet_info_tests PROPERTIES EXCLUDE_FROM_ALL FALSE)
    add_test(NAME agc_packet_info_tests COMMAND agc_packet_info_tests)
    if(WIN32)
        set_tests_properties(agc_packet_info_tests PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

add_library(agc_test_packet OBJECT EXCLUDE_FROM_ALL
        Command/src/Packet.cpp
)
add_library(agc_test_memory OBJECT EXCLUDE_FROM_ALL
        Command/src/Memory.cpp
)
add_library(agc_test_control OBJECT EXCLUDE_FROM_ALL
        Command/src/Control.cpp
)
add_library(agc_test_branch OBJECT EXCLUDE_FROM_ALL
        Cb/src/Branch.cpp
)
add_library(agc_test_data OBJECT EXCLUDE_FROM_ALL
        Acb/src/Memory.cpp
        DcbFlow/src/Memory.cpp
)
foreach(target IN ITEMS agc_test_packet agc_test_memory agc_test_control agc_test_branch agc_test_data)
    target_include_directories(${target} PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(${target} PRIVATE libSceAgcDriver libc)
endforeach()

add_test_executable(agc_register_command_tests EXCLUDE_FROM_ALL
        tests/RegisterCommands.cpp
        $<TARGET_OBJECTS:agc_test_packet>
        Cb/src/Registers.cpp
        DcbState/src/Registers.cpp
        Patch/src/IndirectRegisters.cpp
)
target_include_directories(agc_register_command_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_link_libraries(agc_register_command_tests PRIVATE libSceAgcDriver libc)
configure_windows_unwind(agc_register_command_tests)
if(BUILD_TESTING)
    set_target_properties(agc_register_command_tests PROPERTIES EXCLUDE_FROM_ALL FALSE)
    add_test(NAME agc_register_command_tests COMMAND agc_register_command_tests)
    if(WIN32)
        set_tests_properties(agc_register_command_tests PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

add_test_executable(agc_cb_cond_write_tests EXCLUDE_FROM_ALL
        tests/CbCondWrite.cpp
        $<TARGET_OBJECTS:agc_test_packet>
        $<TARGET_OBJECTS:agc_test_memory>
        $<TARGET_OBJECTS:agc_test_control>
        $<TARGET_OBJECTS:agc_test_branch>
)
target_include_directories(agc_cb_cond_write_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_link_libraries(agc_cb_cond_write_tests PRIVATE libSceAgcDriver libc)
configure_windows_unwind(agc_cb_cond_write_tests)
if(BUILD_TESTING)
    set_target_properties(agc_cb_cond_write_tests PROPERTIES EXCLUDE_FROM_ALL FALSE)
    add_test(NAME agc_cb_cond_write_tests COMMAND agc_cb_cond_write_tests)
    if(WIN32)
        set_tests_properties(agc_cb_cond_write_tests PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

add_test_executable(agc_payload_range_tests EXCLUDE_FROM_ALL tests/PayloadRange.cpp)
target_include_directories(agc_payload_range_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_link_libraries(agc_payload_range_tests PRIVATE libSceAgc libc)
configure_windows_unwind(agc_payload_range_tests)
if(BUILD_TESTING)
    set_target_properties(agc_payload_range_tests PROPERTIES EXCLUDE_FROM_ALL FALSE)
    add_test(NAME agc_payload_range_tests COMMAND agc_payload_range_tests)
    if(WIN32)
        set_tests_properties(agc_payload_range_tests PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

add_test_executable(agc_end_of_shader_action_size_tests EXCLUDE_FROM_ALL tests/EndOfShaderActionSize.cpp)
target_include_directories(agc_end_of_shader_action_size_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_link_libraries(agc_end_of_shader_action_size_tests PRIVATE libSceAgc libc)
configure_windows_unwind(agc_end_of_shader_action_size_tests)
if(BUILD_TESTING)
    set_target_properties(agc_end_of_shader_action_size_tests PROPERTIES EXCLUDE_FROM_ALL FALSE)
    add_test(NAME agc_end_of_shader_action_size_tests COMMAND agc_end_of_shader_action_size_tests)
    if(WIN32)
        set_tests_properties(agc_end_of_shader_action_size_tests PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

add_test_executable(agc_end_of_pipe_address_header_read_tests EXCLUDE_FROM_ALL
        tests/EndOfPipeAddressHeaderRead.cpp
        $<TARGET_OBJECTS:agc_test_packet>
        Patch/src/QueueEndOfPipeAction.cpp
)
target_include_directories(agc_end_of_pipe_address_header_read_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_link_libraries(agc_end_of_pipe_address_header_read_tests PRIVATE libSceAgcDriver libc)
configure_windows_unwind(agc_end_of_pipe_address_header_read_tests)
if(BUILD_TESTING)
    set_target_properties(agc_end_of_pipe_address_header_read_tests PROPERTIES EXCLUDE_FROM_ALL FALSE)
    add_test(NAME agc_end_of_pipe_address_header_read COMMAND agc_end_of_pipe_address_header_read_tests)
    if(WIN32)
        set_tests_properties(agc_end_of_pipe_address_header_read PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

add_test_executable(agc_end_of_pipe_type_patch_tests EXCLUDE_FROM_ALL tests/EndOfPipeActionType.cpp)
target_include_directories(agc_end_of_pipe_type_patch_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_link_libraries(agc_end_of_pipe_type_patch_tests PRIVATE libSceAgc libc)
configure_windows_unwind(agc_end_of_pipe_type_patch_tests)
if(BUILD_TESTING)
    set_target_properties(agc_end_of_pipe_type_patch_tests PROPERTIES EXCLUDE_FROM_ALL FALSE)
    add_test(NAME agc_end_of_pipe_type_patch COMMAND agc_end_of_pipe_type_patch_tests)
    if(WIN32)
        set_tests_properties(agc_end_of_pipe_type_patch PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

add_test_executable(agc_release_mem_tests EXCLUDE_FROM_ALL tests/ReleaseMem.cpp)
target_include_directories(agc_release_mem_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_link_libraries(agc_release_mem_tests PRIVATE libSceAgc libc)
configure_windows_unwind(agc_release_mem_tests)
if(BUILD_TESTING)
    set_target_properties(agc_release_mem_tests PROPERTIES EXCLUDE_FROM_ALL FALSE)
    add_test(NAME agc_release_mem COMMAND agc_release_mem_tests)
    if(WIN32)
        set_tests_properties(agc_release_mem PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

add_test_executable(agc_branch_patch_tests EXCLUDE_FROM_ALL
        tests/BranchPatch.cpp
        $<TARGET_OBJECTS:agc_test_packet>
        $<TARGET_OBJECTS:agc_test_branch>
        Patch/src/Branch.cpp
)
target_include_directories(agc_branch_patch_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_link_libraries(agc_branch_patch_tests PRIVATE libSceAgcDriver libc)
configure_windows_unwind(agc_branch_patch_tests)
if(BUILD_TESTING)
    set_target_properties(agc_branch_patch_tests PROPERTIES EXCLUDE_FROM_ALL FALSE)
    add_test(NAME agc_branch_patch_tests COMMAND agc_branch_patch_tests)
    if(WIN32)
        set_tests_properties(agc_branch_patch_tests PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

add_test_executable(agc_predication_tests EXCLUDE_FROM_ALL
        tests/Predication.cpp
        $<TARGET_OBJECTS:agc_test_packet>
        $<TARGET_OBJECTS:agc_test_control>
        DcbState/src/Predication.cpp
        DcbDraw/src/IndexBuffer.cpp
        Predication/src/Predication.cpp
)
target_include_directories(agc_predication_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_link_libraries(agc_predication_tests PRIVATE libSceAgcDriver libc)
configure_windows_unwind(agc_predication_tests)
if(BUILD_TESTING)
    set_target_properties(agc_predication_tests PROPERTIES EXCLUDE_FROM_ALL FALSE)
    add_test(NAME agc_predication_tests COMMAND agc_predication_tests)
    if(WIN32)
        set_tests_properties(agc_predication_tests PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

add_test_executable(agc_shader_fusion_tests EXCLUDE_FROM_ALL tests/ShaderFusion.cpp)
target_include_directories(agc_shader_fusion_tests PRIVATE ${LIBS_INCLUDE_DIR} ${CMAKE_SOURCE_DIR}/core/shader/recompiler ${ANYPS5_VULKAN_HEADERS_INCLUDE_DIR} ${ANYPS5_SPIRV_HEADERS_INCLUDE_DIR})
target_link_libraries(agc_shader_fusion_tests PRIVATE libSceAgc libSceAgcDriver libc)
set_target_properties(agc_shader_fusion_tests PROPERTIES CXX_EXTENSIONS OFF)
configure_windows_unwind(agc_shader_fusion_tests)

if(BUILD_TESTING)
    set_target_properties(agc_shader_fusion_tests PROPERTIES EXCLUDE_FROM_ALL OFF)
    add_test(NAME agc_shader_fusion COMMAND agc_shader_fusion_tests)
    set_tests_properties(agc_shader_fusion PROPERTIES SKIP_RETURN_CODE 77)
    if(WIN32)
        set_tests_properties(agc_shader_fusion PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

add_test_executable(agc_instrumentation_query_size_tests EXCLUDE_FROM_ALL tests/InstrumentationQuerySize.cpp)
target_include_directories(agc_instrumentation_query_size_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_link_libraries(agc_instrumentation_query_size_tests PRIVATE libSceAgc libc)
configure_windows_unwind(agc_instrumentation_query_size_tests)
if(BUILD_TESTING)
    set_target_properties(agc_instrumentation_query_size_tests PROPERTIES EXCLUDE_FROM_ALL FALSE)
    add_test(NAME agc_instrumentation_query_size_tests COMMAND agc_instrumentation_query_size_tests)
    if(WIN32)
        set_tests_properties(agc_instrumentation_query_size_tests PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

add_test_executable(agc_default_cx_state_range_tests EXCLUDE_FROM_ALL tests/DefaultCxStateRange.cpp)
target_include_directories(agc_default_cx_state_range_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_link_libraries(agc_default_cx_state_range_tests PRIVATE libSceAgc libc)
configure_windows_unwind(agc_default_cx_state_range_tests)
if(BUILD_TESTING)
    set_target_properties(agc_default_cx_state_range_tests PROPERTIES EXCLUDE_FROM_ALL FALSE)
    add_test(NAME agc_default_cx_state_range COMMAND agc_default_cx_state_range_tests)
    set_tests_properties(agc_default_cx_state_range PROPERTIES TIMEOUT 30)
    if(WIN32)
        set_tests_properties(agc_default_cx_state_range PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

add_test_executable(agc_context_state_size_tests EXCLUDE_FROM_ALL tests/ContextStateSize.cpp)
target_include_directories(agc_context_state_size_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_link_libraries(agc_context_state_size_tests PRIVATE libSceAgc libc)
configure_windows_unwind(agc_context_state_size_tests)
if(BUILD_TESTING)
    set_target_properties(agc_context_state_size_tests PROPERTIES EXCLUDE_FROM_ALL FALSE)
    add_test(NAME agc_context_state_size_tests COMMAND agc_context_state_size_tests)
    if(WIN32)
        set_tests_properties(agc_context_state_size_tests PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

add_test_executable(agc_context_default_push_tests EXCLUDE_FROM_ALL tests/ContextDefaultPush.cpp)
target_include_directories(agc_context_default_push_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_link_libraries(agc_context_default_push_tests PRIVATE libSceAgc libSceAgcDriver libc)
configure_windows_unwind(agc_context_default_push_tests)
if(BUILD_TESTING)
    set_target_properties(agc_context_default_push_tests PROPERTIES EXCLUDE_FROM_ALL FALSE)
    foreach(mode IN ITEMS uninitialized 0 10 13)
        add_test(NAME agc_context_default_push_${mode} COMMAND agc_context_default_push_tests ${mode})
        set_tests_properties(agc_context_default_push_${mode} PROPERTIES TIMEOUT 30)
        if(WIN32)
            set_tests_properties(agc_context_default_push_${mode} PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endif()
    endforeach()
endif()

add_test_executable(agc_context_default_restore_tests EXCLUDE_FROM_ALL tests/ContextDefaultRestore.cpp)
target_include_directories(agc_context_default_restore_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_link_libraries(agc_context_default_restore_tests PRIVATE libSceAgc libSceAgcDriver libc)
configure_windows_unwind(agc_context_default_restore_tests)
if(BUILD_TESTING)
    set_target_properties(agc_context_default_restore_tests PROPERTIES EXCLUDE_FROM_ALL FALSE)
    foreach(mode IN ITEMS uninitialized 0 8 10 13)
        add_test(NAME agc_context_default_restore_${mode} COMMAND agc_context_default_restore_tests ${mode})
        set_tests_properties(agc_context_default_restore_${mode} PROPERTIES TIMEOUT 30)
        if(WIN32)
            set_tests_properties(agc_context_default_restore_${mode} PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endif()
    endforeach()
endif()

add_test_executable(agc_wait_on_address_size_tests EXCLUDE_FROM_ALL tests/WaitOnAddressSize.cpp)
target_include_directories(agc_wait_on_address_size_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_link_libraries(agc_wait_on_address_size_tests PRIVATE libSceAgc libc)
configure_windows_unwind(agc_wait_on_address_size_tests)
if(BUILD_TESTING)
    set_target_properties(agc_wait_on_address_size_tests PROPERTIES EXCLUDE_FROM_ALL FALSE)
    add_test(NAME agc_wait_on_address_size COMMAND agc_wait_on_address_size_tests)
    if(WIN32)
        set_tests_properties(agc_wait_on_address_size PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

add_test_executable(agc_lod_stats_tests EXCLUDE_FROM_ALL tests/LodStats.cpp)
target_include_directories(agc_lod_stats_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_link_libraries(agc_lod_stats_tests PRIVATE libSceAgc libc)
configure_windows_unwind(agc_lod_stats_tests)
if(BUILD_TESTING)
    set_target_properties(agc_lod_stats_tests PROPERTIES EXCLUDE_FROM_ALL FALSE)
    add_test(NAME agc_lod_stats COMMAND agc_lod_stats_tests)
    if(WIN32)
        set_tests_properties(agc_lod_stats PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

add_test_executable(agc_interpolant_mapping_tests EXCLUDE_FROM_ALL
        tests/InterpolantMapping.cpp
        Shader/src/InterpolantMapping.cpp
        Shader/src/ShaderUtils.cpp
)
target_include_directories(agc_interpolant_mapping_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_link_libraries(agc_interpolant_mapping_tests PRIVATE libSceAgcDriver libc)
set_target_properties(agc_interpolant_mapping_tests PROPERTIES CXX_EXTENSIONS OFF)
configure_windows_unwind(agc_interpolant_mapping_tests)

if(BUILD_TESTING)
    set_target_properties(agc_interpolant_mapping_tests PROPERTIES EXCLUDE_FROM_ALL OFF)
    add_test(NAME agc_interpolant_mapping COMMAND agc_interpolant_mapping_tests)
    if(WIN32)
        set_tests_properties(agc_interpolant_mapping PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

if(BUILD_TESTING)
    add_test_executable(guest_shader_link_tests
            ${LIBS_INCLUDE_DIR}/tests/GuestShaderLink.cpp
            Shader/src/LinkShaders.cpp
            Shader/src/PrimState.cpp
            Shader/src/InterpolantMapping.cpp
            Shader/src/ShaderUtils.cpp
    )
    target_include_directories(guest_shader_link_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_shader_link_tests PRIVATE libSceAgc libSceAgcDriver libc)
    configure_windows_unwind(guest_shader_link_tests)
    add_test(NAME guest_shader_link COMMAND guest_shader_link_tests)
    if(WIN32)
        set_tests_properties(guest_shader_link PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

add_test_executable(agc_gs_oversubscription_tests EXCLUDE_FROM_ALL
        tests/GsOversubscription.cpp
        Shader/src/GsOversubscription.cpp
)
target_include_directories(agc_gs_oversubscription_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_link_libraries(agc_gs_oversubscription_tests PRIVATE libc)
configure_windows_unwind(agc_gs_oversubscription_tests)
if(BUILD_TESTING)
    set_target_properties(agc_gs_oversubscription_tests PROPERTIES EXCLUDE_FROM_ALL FALSE)
    add_test(NAME agc_gs_oversubscription_tests COMMAND agc_gs_oversubscription_tests)
    if(WIN32)
        set_tests_properties(agc_gs_oversubscription_tests PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

add_test_executable(agc_gs_prim_payload_tests EXCLUDE_FROM_ALL
        tests/GsPrimPayload.cpp
        Shader/src/GsPrimPayload.cpp
)
target_include_directories(agc_gs_prim_payload_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_link_libraries(agc_gs_prim_payload_tests PRIVATE libc)
configure_windows_unwind(agc_gs_prim_payload_tests)
if(BUILD_TESTING)
    set_target_properties(agc_gs_prim_payload_tests PROPERTIES EXCLUDE_FROM_ALL FALSE)
    add_test(NAME agc_gs_prim_payload_tests COMMAND agc_gs_prim_payload_tests)
    if(WIN32)
        set_tests_properties(agc_gs_prim_payload_tests PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

add_test_executable(agc_dma_data_tests EXCLUDE_FROM_ALL
        tests/DmaData.cpp
        $<TARGET_OBJECTS:agc_test_packet>
        $<TARGET_OBJECTS:agc_test_memory>
        $<TARGET_OBJECTS:agc_test_data>
        Patch/src/Dma.cpp
)
target_include_directories(agc_dma_data_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_link_libraries(agc_dma_data_tests PRIVATE libSceAgcDriver libc)
configure_windows_unwind(agc_dma_data_tests)
if(BUILD_TESTING)
    set_target_properties(agc_dma_data_tests PROPERTIES EXCLUDE_FROM_ALL FALSE)
    add_test(NAME agc_dma_data_tests COMMAND agc_dma_data_tests)
    if(WIN32)
        set_tests_properties(agc_dma_data_tests PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

add_test_executable(agc_write_data_patch_tests EXCLUDE_FROM_ALL
        tests/WriteDataPatch.cpp
        $<TARGET_OBJECTS:agc_test_packet>
        $<TARGET_OBJECTS:agc_test_memory>
        $<TARGET_OBJECTS:agc_test_data>
        Patch/src/WaitRegMem.cpp
)
target_include_directories(agc_write_data_patch_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_link_libraries(agc_write_data_patch_tests PRIVATE libSceAgcDriver libc)
configure_windows_unwind(agc_write_data_patch_tests)
if(BUILD_TESTING)
    set_target_properties(agc_write_data_patch_tests PROPERTIES EXCLUDE_FROM_ALL FALSE)
    add_test(NAME agc_write_data_patch_tests COMMAND agc_write_data_patch_tests)
    if(WIN32)
        set_tests_properties(agc_write_data_patch_tests PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

add_test_executable(agc_prime_utcl2_tests EXCLUDE_FROM_ALL
        tests/PrimeUtcl2.cpp
        $<TARGET_OBJECTS:agc_test_packet>
        $<TARGET_OBJECTS:agc_test_memory>
        $<TARGET_OBJECTS:agc_test_data>
        DcbState/src/Display.cpp
)
target_include_directories(agc_prime_utcl2_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_link_libraries(agc_prime_utcl2_tests PRIVATE libSceAgcDriver libc)
configure_windows_unwind(agc_prime_utcl2_tests)
if(BUILD_TESTING)
    set_target_properties(agc_prime_utcl2_tests PROPERTIES EXCLUDE_FROM_ALL FALSE)
    add_test(NAME agc_prime_utcl2_tests COMMAND agc_prime_utcl2_tests)
    if(WIN32)
        set_tests_properties(agc_prime_utcl2_tests PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

add_test_executable(agc_cond_exec_patch_tests EXCLUDE_FROM_ALL
        tests/CondExecPatch.cpp
        $<TARGET_OBJECTS:agc_test_packet>
        $<TARGET_OBJECTS:agc_test_memory>
        $<TARGET_OBJECTS:agc_test_control>
        DcbFlow/src/Sync.cpp
        Acb/src/Sync.cpp
        Patch/src/CondExec.cpp
)
target_include_directories(agc_cond_exec_patch_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_link_libraries(agc_cond_exec_patch_tests PRIVATE libSceAgcDriver libc)
configure_windows_unwind(agc_cond_exec_patch_tests)
if(BUILD_TESTING)
    set_target_properties(agc_cond_exec_patch_tests PROPERTIES EXCLUDE_FROM_ALL FALSE)
    add_test(NAME agc_cond_exec_patch_tests COMMAND agc_cond_exec_patch_tests)
    if(WIN32)
        set_tests_properties(agc_cond_exec_patch_tests PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

add_test_executable(agc_shader_helpers_tests EXCLUDE_FROM_ALL
        tests/ShaderHelpers.cpp
        Shader/src/LinkShaders.cpp
        Shader/src/PrimState.cpp
        Shader/src/InterpolantMapping.cpp
        Shader/src/ShaderUtils.cpp
)
target_include_directories(agc_shader_helpers_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_link_libraries(agc_shader_helpers_tests PRIVATE libc libSceAgcDriver)
configure_windows_unwind(agc_shader_helpers_tests)
if(BUILD_TESTING)
    set_target_properties(agc_shader_helpers_tests PROPERTIES EXCLUDE_FROM_ALL FALSE)
    add_test(NAME agc_shader_helpers COMMAND agc_shader_helpers_tests)
    set_tests_properties(agc_shader_helpers PROPERTIES TIMEOUT 30)
    if(WIN32)
        set_tests_properties(agc_shader_helpers PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

add_test_executable(agc_create_shader_tests EXCLUDE_FROM_ALL
        tests/CreateShader.cpp
        Shader/src/CreateShader.cpp
        Shader/src/ShaderUtils.cpp
)
target_include_directories(agc_create_shader_tests PRIVATE ${LIBS_INCLUDE_DIR})
target_link_libraries(agc_create_shader_tests PRIVATE libc libSceAgcDriver)
configure_windows_unwind(agc_create_shader_tests)
if(BUILD_TESTING)
    set_target_properties(agc_create_shader_tests PROPERTIES EXCLUDE_FROM_ALL FALSE)
    add_test(NAME agc_create_shader COMMAND agc_create_shader_tests)
    set_tests_properties(agc_create_shader PROPERTIES TIMEOUT 30)
    if(WIN32)
        set_tests_properties(agc_create_shader PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()
