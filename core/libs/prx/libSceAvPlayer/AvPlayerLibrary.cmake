option(ANYPS5_EXPERIMENTAL_AVPLAYER_VULKAN "Build AvPlayer against the local Vulkan FFmpeg package" OFF)

function(add_sce_avplayer_library target)
    set(avPlayerDir ${CMAKE_CURRENT_FUNCTION_LIST_DIR})
    add_library(${target} SHARED EXCLUDE_FROM_ALL
            ${avPlayerDir}/Export.cpp
            ${avPlayerDir}/src/Player.cpp
            ${avPlayerDir}/src/Source.cpp
            ${avPlayerDir}/src/HttpStream.cpp
            ${avPlayerDir}/../libSceVideodec2/AvcMetadata.cpp
            ${avPlayerDir}/../libkernel/Time/TimedWait.cpp
    )
    target_include_directories(${target} PRIVATE ${LIBS_INCLUDE_DIR})
    if(MINGW AND ANYPS5_EXPERIMENTAL_AVPLAYER_VULKAN)
        if(NOT EXISTS "${ANYPS5_TEST_H264_PROBE_PACKAGE}/lib/libavcodec.a")
            message(FATAL_ERROR "ANYPS5_EXPERIMENTAL_AVPLAYER_VULKAN requires ANYPS5_TEST_H264_PROBE_PACKAGE")
        endif()
        target_compile_definitions(${target} PRIVATE NOMINMAX ANYPS5_EXPERIMENTAL_AVPLAYER_VULKAN=1)
        target_include_directories(${target} PRIVATE
            ${ANYPS5_VULKAN_HEADERS_INCLUDE_DIR}
            ${ANYPS5_SPIRV_HEADERS_INCLUDE_DIR}
            $<TARGET_PROPERTY:shader_recompiler_agc_driver,INTERFACE_INCLUDE_DIRECTORIES>
            "${ANYPS5_TEST_H264_PROBE_PACKAGE}/include"
        )
        target_link_libraries(${target} PRIVATE libSceHttp libkernel_sys libc libSceAgcDriver
            "${ANYPS5_TEST_H264_PROBE_PACKAGE}/lib/libavformat.a"
            "${ANYPS5_TEST_H264_PROBE_PACKAGE}/lib/libavcodec.a"
            "${ANYPS5_TEST_H264_PROBE_PACKAGE}/lib/libswscale.a"
            "${ANYPS5_TEST_H264_PROBE_PACKAGE}/lib/libswresample.a"
            "${ANYPS5_TEST_H264_PROBE_PACKAGE}/lib/libavutil.a"
            ws2_32 ole32 user32 bcrypt atomic
        )
    else()
        target_link_libraries(${target} PRIVATE ffmpeg libSceHttp libkernel_sys libc)
    endif()
    set_target_properties(${target} PROPERTIES
            CXX_VISIBILITY_PRESET hidden
            VISIBILITY_INLINES_HIDDEN ON
    )
    configure_windows_unwind(${target})
endfunction()
