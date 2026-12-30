enable_language(C)
set(JXR_SOURCE_DIR ${CMAKE_SOURCE_DIR}/3rdparty/jxrlib)
set(JXR_PATCHED_DIR ${CMAKE_CURRENT_BINARY_DIR}/jxrlib)

function(configure_jxr_native target)
    target_include_directories(${target} SYSTEM PRIVATE ${JXR_PATCHED_DIR}
        ${JXR_SOURCE_DIR}/common/include ${JXR_SOURCE_DIR}/image/sys ${JXR_SOURCE_DIR}/jxrgluelib)
    target_compile_definitions(${target} PRIVATE DISABLE_PERF_MEASUREMENT)
    if(WIN32)
        target_compile_definitions(${target} PRIVATE WIN32 __in=)
        target_compile_options(${target} PRIVATE -include ${JXR_SOURCE_DIR}/image/sys/strcodec.h)
    else()
        target_compile_definitions(${target} PRIVATE __ANSI__)
        target_compile_options(${target} PRIVATE -include ${CMAKE_SOURCE_DIR}/cmake/JxrCompat.h)
    endif()
    set_target_properties(${target} PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED ON
        POSITION_INDEPENDENT_CODE ON C_VISIBILITY_PRESET hidden)
endfunction()

function(patch_jxr_signature source old new)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${JXR_SOURCE_DIR}/${source})
    file(READ ${JXR_SOURCE_DIR}/${source} text)
    string(FIND "${text}" "${old}" position)
    if(position EQUAL -1)
        message(FATAL_ERROR "jxrlib ${source} has changed; review the local signature compare")
    endif()
    string(REPLACE "${old}" "${new}" text "${text}")
    get_filename_component(name ${source} NAME)
    file(CONFIGURE OUTPUT ${JXR_PATCHED_DIR}/${name} CONTENT "${text}" @ONLY)
endfunction()
patch_jxr_signature(jxrgluelib/JXRGlueJxr.c "szSig != strstr(szSig, \"II\")" "0 != memcmp(szSig, \"II\", sizeof(szSig))")
patch_jxr_signature(image/decode/strdec.c "szMS != (U8 *) strstr((char *) szMS, \"WMPHOTO\")"
    "0 != memcmp(szMS, \"WMPHOTO\", sizeof(szMS) - 1)")

add_library(jxr STATIC EXCLUDE_FROM_ALL
    ${JXR_SOURCE_DIR}/image/sys/adapthuff.c
    ${JXR_SOURCE_DIR}/image/sys/image.c
    ${JXR_SOURCE_DIR}/image/sys/strcodec.c
    ${JXR_SOURCE_DIR}/image/sys/strPredQuant.c
    ${JXR_SOURCE_DIR}/image/sys/strTransform.c
    ${JXR_SOURCE_DIR}/image/decode/decode.c
    ${JXR_SOURCE_DIR}/image/decode/JXRTranscode.c
    ${JXR_SOURCE_DIR}/image/decode/postprocess.c
    ${JXR_SOURCE_DIR}/image/decode/segdec.c
    ${JXR_PATCHED_DIR}/strdec.c
    ${JXR_SOURCE_DIR}/image/decode/strInvTransform.c
    ${JXR_SOURCE_DIR}/image/decode/strPredQuantDec.c
    ${JXR_SOURCE_DIR}/image/encode/encode.c
    ${JXR_SOURCE_DIR}/image/encode/segenc.c
    ${JXR_SOURCE_DIR}/image/encode/strenc.c
    ${JXR_SOURCE_DIR}/image/encode/strFwdTransform.c
    ${JXR_SOURCE_DIR}/image/encode/strPredQuantEnc.c
    ${JXR_SOURCE_DIR}/jxrgluelib/JXRGlue.c
    ${JXR_PATCHED_DIR}/JXRGlueJxr.c
    ${JXR_SOURCE_DIR}/jxrgluelib/JXRGluePFC.c
    ${JXR_SOURCE_DIR}/jxrgluelib/JXRMeta.c)
configure_jxr_native(jxr)
target_include_directories(jxr PRIVATE ${JXR_SOURCE_DIR}/image/decode)
set_source_files_properties(${JXR_SOURCE_DIR}/image/sys/strcodec.c ${JXR_SOURCE_DIR}/image/decode/segdec.c
    PROPERTIES COMPILE_DEFINITIONS _M_IA64)
if(UNIX)
    target_link_libraries(jxr PRIVATE m)
endif()
set_source_files_properties(${JXR_SOURCE_DIR}/image/decode/postprocess.c PROPERTIES COMPILE_OPTIONS -fwrapv)
target_compile_options(jxr PRIVATE $<$<C_COMPILER_ID:GNU,Clang,AppleClang>:-fno-sanitize=shift>)
