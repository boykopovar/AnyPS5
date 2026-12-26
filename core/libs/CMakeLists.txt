if(NOT WIN32)
    foreach(runtimeLinkFlag IN ITEMS -static-libgcc -static-libstdc++ -static)
        string(REPLACE "${runtimeLinkFlag}" "" CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS}")
    endforeach()
    string(STRIP "${CMAKE_EXE_LINKER_FLAGS}" CMAKE_EXE_LINKER_FLAGS)
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    include(CheckPIESupported)
    check_pie_supported(LANGUAGES C CXX)
    set(CMAKE_POSITION_INDEPENDENT_CODE ON)
endif()

if(APPLE)
    set(ANYPS5_PRX_RPATH "@loader_path")
else()
    set(ANYPS5_PRX_RPATH "$ORIGIN")
endif()

add_executable(nid_patcher
        ${CMAKE_CURRENT_SOURCE_DIR}/nid/src/Sha1.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/nid/src/NidCompute.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/nid/src/NidResolver.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/nid/src/ExportExclusions.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/nid/src/ElfNidPatcher.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/nid/src/PeNidPatcher.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/nid/src/MachONidPatcher.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/nid/src/BinaryPatcherFactory.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/nid/src/main.cpp
)

target_include_directories(nid_patcher PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/nid/include)
target_compile_features(nid_patcher PRIVATE cxx_std_20)

if(MINGW)
    target_link_options(nid_patcher PRIVATE -municode -static -static-libgcc -static-libstdc++)
    include(CheckCXXSourceCompiles)
    set(CMAKE_REQUIRED_FLAGS -fno-asynchronous-unwind-tables)
    check_cxx_source_compiles("#ifdef __USING_SJLJ_EXCEPTIONS__\n#error\n#endif\nint main() { return 0; }" ANYPS5_MINGW_DWARF_EXCEPTIONS)
    unset(CMAKE_REQUIRED_FLAGS)
    if(NOT ANYPS5_MINGW_DWARF_EXCEPTIONS)
        check_cxx_source_compiles("#if !defined(__SEH__) || defined(__USING_SJLJ_EXCEPTIONS__)\n#error\n#endif\n[[gnu::sysv_abi, gnu::noinline]] void Throw() { throw 1; }\n[[gnu::sysv_abi, gnu::noinline]] int Catch() { try { Throw(); } catch (int value) { return value; } return 0; }\nint main() { return Catch() != 1; }" ANYPS5_MINGW_SYSV_SEH_EXCEPTIONS)
        if(NOT ANYPS5_MINGW_SYSV_SEH_EXCEPTIONS)
            message(FATAL_ERROR "The Windows libraries require DWARF exceptions or GCC with System V ABI SEH support. Use the toolchains listed in docs/dev/BUILD.md.")
        endif()
        add_library(windows_seh_personalities OBJECT ${CMAKE_CURRENT_SOURCE_DIR}/prx/libc/src/specifics/windows/SehPersonalities.cpp)
        target_link_options(windows_seh_personalities INTERFACE LINKER:--undefined=LibcSehPersonalities_nid_no_patch)
        link_libraries(windows_seh_personalities)
    else()
        add_compile_options(-fno-asynchronous-unwind-tables)
    endif()
endif()

if(MINGW)
    add_library(windows_single_write_stdio OBJECT ${CMAKE_CURRENT_SOURCE_DIR}/prx/libc/src/specifics/windows/SingleWriteStdio.cpp)
endif()

function(configure_single_write_stdio target)
    if(MINGW)
        get_target_property(targetType ${target} TYPE)
        if(targetType STREQUAL "SHARED_LIBRARY" OR targetType STREQUAL "MODULE_LIBRARY" OR targetType STREQUAL "EXECUTABLE")
            target_sources(${target} PRIVATE $<TARGET_OBJECTS:windows_single_write_stdio>)
            target_link_options(${target} PRIVATE LINKER:--wrap=__mingw_fprintf LINKER:--wrap=__mingw_vfprintf LINKER:--wrap=__mingw_printf LINKER:--wrap=__mingw_vprintf)
            if(NOT targetType STREQUAL "EXECUTABLE")
                target_link_options(${target} PRIVATE LINKER:--exclude-symbols,__wrap___mingw_fprintf:__wrap___mingw_vfprintf:__wrap___mingw_printf:__wrap___mingw_vprintf)
            endif()
        endif()
    endif()
endfunction()

function(configure_windows_unwind target)
    if(MINGW)
        if(NOT EXISTS "${CMAKE_OBJCOPY}")
            message(FATAL_ERROR "Windows DWARF unwinding requires objcopy")
        endif()
        set(refreshStagedRuntime "")
        get_target_property(targetType ${target} TYPE)
        if(BUILD_TESTING AND NOT CMAKE_VERSION VERSION_LESS 3.21 AND targetType STREQUAL "SHARED_LIBRARY")
            set(refreshStagedRuntime COMMAND "${CMAKE_COMMAND}" "-DSOURCE=$<TARGET_FILE:${target}>" "-DSTAGED_DIR=${ANYPS5_TEST_OUTPUT_DIRECTORY}" -P "${CMAKE_SOURCE_DIR}/cmake/RefreshStagedRuntime.cmake")
        endif()
        add_custom_command(TARGET ${target} POST_BUILD
                COMMAND "${CMAKE_OBJCOPY}" --rename-section .eh_frame=.ehfram --rename-section .eh_fram=.ehfram "$<TARGET_FILE:${target}>"
                ${refreshStagedRuntime}
                VERBATIM
        )
    endif()
endfunction()

function(configure_macos_unwind target)
    if(APPLE)
        target_compile_options(${target} PRIVATE -femit-dwarf-unwind=always)
        target_link_options(${target} PRIVATE LINKER:-no_compact_unwind)
    endif()
endfunction()

if(MINGW)
    foreach(runtimeLinkFlag IN ITEMS -static-libgcc -static-libstdc++ -static)
        string(REPLACE "${runtimeLinkFlag}" "" CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS}")
    endforeach()

    if(NOT EXISTS "${CMAKE_RANLIB}")
        if(EXISTS "${CMAKE_CXX_COMPILER_RANLIB}")
            set(CMAKE_RANLIB "${CMAKE_CXX_COMPILER_RANLIB}")
        else()
            get_filename_component(_compiler_dir "${CMAKE_CXX_COMPILER}" DIRECTORY)
            if(EXISTS "${_compiler_dir}/gcc-ranlib${CMAKE_EXECUTABLE_SUFFIX}")
                set(CMAKE_RANLIB "${_compiler_dir}/gcc-ranlib${CMAKE_EXECUTABLE_SUFFIX}")
            elseif(EXISTS "${_compiler_dir}/ranlib${CMAKE_EXECUTABLE_SUFFIX}")
                set(CMAKE_RANLIB "${_compiler_dir}/ranlib${CMAKE_EXECUTABLE_SUFFIX}")
            endif()
        endif()
    endif()
    if(NOT EXISTS "${CMAKE_RANLIB}")
        message(FATAL_ERROR "Stable import libraries require ranlib")
    endif()
    list(LENGTH CMAKE_CXX_CREATE_SHARED_LIBRARY linkCommandCount)
    string(FIND "${CMAKE_CXX_CREATE_SHARED_LIBRARY}" "-Wl,--out-implib,<TARGET_IMPLIB> " implibOption)
    if(NOT linkCommandCount EQUAL 1 OR implibOption EQUAL -1)
        message(FATAL_ERROR "Expected one shared library link command that writes -Wl,--out-implib,<TARGET_IMPLIB>: ${CMAKE_CXX_CREATE_SHARED_LIBRARY}")
    endif()
    string(REPLACE "-Wl,--out-implib,<TARGET_IMPLIB> " "-Wl,--out-implib,<TARGET_IMPLIB>.new " linkCommand "${CMAKE_CXX_CREATE_SHARED_LIBRARY}")
    set(CMAKE_CXX_CREATE_SHARED_LIBRARY
            "\"${CMAKE_COMMAND}\" -E env SOURCE_DATE_EPOCH=0 ${linkCommand}"
            "\"${CMAKE_RANLIB}\" -D <TARGET_IMPLIB>.new"
            "\"${CMAKE_COMMAND}\" -E copy_if_different <TARGET_IMPLIB>.new <TARGET_IMPLIB>"
    )
endif()

set(LIBC_DIR ${CMAKE_CURRENT_SOURCE_DIR}/prx/libc)
add_library(libc SHARED EXCLUDE_FROM_ALL)
set(LIBS_INCLUDE_DIR ${CMAKE_CURRENT_SOURCE_DIR})
add_subdirectory(${LIBC_DIR} ${CMAKE_CURRENT_BINARY_DIR}/prx/libc)
target_include_directories(libc PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
if(WIN32)
    target_compile_options(libc PRIVATE "SHELL:-include \"${CMAKE_CURRENT_SOURCE_DIR}/prx/libc/include/HostStandardStreams.hpp\"")
endif()
configure_single_write_stdio(libc)
configure_windows_unwind(libc)
configure_macos_unwind(libc)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_options(libc PRIVATE LINKER:-z,now)
    target_link_options(libc INTERFACE LINKER:--no-as-needed)
endif()

set(UNPATCHED_DIR ${CMAKE_CURRENT_BINARY_DIR}/libs/unpatched)
set(PATCHED_DIR ${CMAKE_CURRENT_BINARY_DIR}/libs)
set(IMPLIB_DIR ${PATCHED_DIR}/implib)
set(RELEASE_IMPLIBS "libc=$<TARGET_LINKER_FILE:libc>\n")

set_target_properties(libc PROPERTIES
        PREFIX ""
        SUFFIX .prx
        RUNTIME_OUTPUT_DIRECTORY ${UNPATCHED_DIR}
        LIBRARY_OUTPUT_DIRECTORY ${UNPATCHED_DIR}
        ARCHIVE_OUTPUT_DIRECTORY ${IMPLIB_DIR}
        BUILD_WITH_INSTALL_RPATH ON
        INSTALL_RPATH "${ANYPS5_PRX_RPATH}"
)

set(LIBC_UNPATCHED ${UNPATCHED_DIR}/libc.prx)
set(LIBC_PATCHED ${PATCHED_DIR}/libc.prx)
set(LIBC_EXPORT_LIST ${CMAKE_CURRENT_BINARY_DIR}/libc.exports)

add_custom_command(
        OUTPUT ${LIBC_EXPORT_LIST}
        COMMAND $<TARGET_FILE:nid_patcher> --write-export-list ${LIBC_UNPATCHED} ${LIBC_EXPORT_LIST}
        DEPENDS nid_patcher libc ${LIBC_UNPATCHED}
        COMMENT "Listing libc exports"
)

add_custom_command(
        OUTPUT ${LIBC_PATCHED}
        COMMAND ${CMAKE_COMMAND} -E copy ${LIBC_UNPATCHED} ${LIBC_PATCHED}
        COMMAND $<TARGET_FILE:nid_patcher> libc ${LIBC_PATCHED}
        DEPENDS nid_patcher libc ${LIBC_UNPATCHED}
        COMMENT "Patching NIDs for libc"
)

file(GLOB LIBS_DIRS LIST_DIRECTORIES true CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/prx/*)
file(GLOB LIBS_CMAKE_LISTS CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/prx/*/CMakeLists.txt)
list(REMOVE_ITEM LIBS_DIRS ${LIBC_DIR})

set(PATCHED_OUTPUTS ${LIBC_PATCHED})

foreach(LIB_DIR ${LIBS_DIRS})
    if(IS_DIRECTORY ${LIB_DIR})
        get_filename_component(LIB_NAME ${LIB_DIR} NAME)
        if((ANYPS5_ENABLE_ASAN OR ANYPS5_ENABLE_TSAN) AND LIB_NAME STREQUAL "libSceAddressSanitizer")
            continue()
        endif()

        if(EXISTS ${LIB_DIR}/CMakeLists.txt)
            set(LIBS_INCLUDE_DIR ${CMAKE_CURRENT_SOURCE_DIR})
            add_subdirectory(${LIB_DIR} ${CMAKE_CURRENT_BINARY_DIR}/prx/${LIB_NAME})
        else()
            add_library(${LIB_NAME} SHARED EXCLUDE_FROM_ALL ${LIB_DIR}/Export.cpp)
            target_include_directories(${LIB_NAME} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
            configure_windows_unwind(${LIB_NAME})
        endif()

        if(WIN32)
            target_compile_options(${LIB_NAME} PRIVATE "SHELL:-include \"${CMAKE_CURRENT_SOURCE_DIR}/prx/libc/include/HostStandardStreams.hpp\"")
        endif()
        configure_single_write_stdio(${LIB_NAME})
        if(LIB_NAME STREQUAL "libkernel")
            target_link_libraries(${LIB_NAME} PUBLIC libc)
        else()
            target_link_libraries(${LIB_NAME} PRIVATE libkernel PUBLIC libc)
        endif()
        if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
            target_link_options(${LIB_NAME} PRIVATE LINKER:-z,now)
        endif()
        if(WIN32 AND LIB_NAME STREQUAL "libSceNet")
            target_link_libraries(${LIB_NAME} PRIVATE ws2_32 iphlpapi)
            target_compile_definitions(${LIB_NAME} PRIVATE _WIN32_WINNT=0x0602)
        elseif(WIN32 AND LIB_NAME STREQUAL "libSceNetCtl")
            target_link_libraries(${LIB_NAME} PRIVATE ws2_32 iphlpapi)
            target_compile_definitions(${LIB_NAME} PRIVATE _WIN32_WINNT=0x0602)
        endif()

        set_target_properties(${LIB_NAME} PROPERTIES
                PREFIX ""
                SUFFIX .prx
                RUNTIME_OUTPUT_DIRECTORY ${UNPATCHED_DIR}
                LIBRARY_OUTPUT_DIRECTORY ${UNPATCHED_DIR}
                ARCHIVE_OUTPUT_DIRECTORY ${IMPLIB_DIR}
                BUILD_WITH_INSTALL_RPATH ON
                INSTALL_RPATH "${ANYPS5_PRX_RPATH}"
        )

        set(UNPATCHED_FILE ${UNPATCHED_DIR}/${LIB_NAME}.prx)
        set(PATCHED_FILE ${PATCHED_DIR}/${LIB_NAME}.prx)

        add_custom_command(
                OUTPUT ${PATCHED_FILE}
                COMMAND ${CMAKE_COMMAND} -E copy ${UNPATCHED_FILE} ${PATCHED_FILE}
                COMMAND $<TARGET_FILE:nid_patcher> ${LIB_NAME} --preserve-export-list "${LIBC_EXPORT_LIST}" "${PATCHED_FILE}"
                DEPENDS nid_patcher ${LIB_NAME} ${UNPATCHED_FILE} ${LIBC_EXPORT_LIST}
                COMMENT "Patching NIDs for ${LIB_NAME}"
        )

        list(APPEND PATCHED_OUTPUTS ${PATCHED_FILE})
        string(APPEND RELEASE_IMPLIBS "${LIB_NAME}=$<TARGET_LINKER_FILE:${LIB_NAME}>\n")
    endif()
endforeach()

if(WIN32)
    file(GENERATE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/release-implibs.txt CONTENT "${RELEASE_IMPLIBS}")
endif()

include(prx/libSceFreeType/PostScriptPrivate.cmake)

target_link_libraries(libSceUsbStorageDialog PRIVATE libSceUserService)

add_subdirectory(${CMAKE_SOURCE_DIR}/3rdparty/libfvad ${CMAKE_CURRENT_BINARY_DIR}/webrtc-fvad EXCLUDE_FROM_ALL)
set_target_properties(fvad PROPERTIES C_VISIBILITY_PRESET hidden)
target_compile_options(fvad PRIVATE $<$<C_COMPILER_ID:GNU,Clang,AppleClang>:-fno-sanitize=shift>)

target_sources(libwebrtc PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/prx/libwebrtc/Vad.cpp)
target_include_directories(libwebrtc PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/3rdparty/libfvad/src)
target_link_libraries(libwebrtc PRIVATE fvad)

if(NOT EXISTS ${CMAKE_SOURCE_DIR}/3rdparty/libyuv/source/scale.cc)
    message(FATAL_ERROR "libyuv: ${CMAKE_SOURCE_DIR}/3rdparty/libyuv/source/scale.cc is missing; initialize the submodule with git submodule update --init 3rdparty/libyuv")
endif()
add_library(webrtc_yuv STATIC EXCLUDE_FROM_ALL
    ${CMAKE_SOURCE_DIR}/3rdparty/libyuv/source/cpu_id.cc
    ${CMAKE_SOURCE_DIR}/3rdparty/libyuv/source/planar_functions.cc
    ${CMAKE_SOURCE_DIR}/3rdparty/libyuv/source/row_any.cc
    ${CMAKE_SOURCE_DIR}/3rdparty/libyuv/source/row_common.cc
    ${CMAKE_SOURCE_DIR}/3rdparty/libyuv/source/row_gcc.cc
    ${CMAKE_SOURCE_DIR}/3rdparty/libyuv/source/scale.cc
    ${CMAKE_SOURCE_DIR}/3rdparty/libyuv/source/scale_any.cc
    ${CMAKE_SOURCE_DIR}/3rdparty/libyuv/source/scale_common.cc
    ${CMAKE_SOURCE_DIR}/3rdparty/libyuv/source/scale_gcc.cc
    ${CMAKE_SOURCE_DIR}/3rdparty/libyuv/source/scale_uv.cc)
target_include_directories(webrtc_yuv PUBLIC ${CMAKE_SOURCE_DIR}/3rdparty/libyuv/include)
set_target_properties(webrtc_yuv PROPERTIES POSITION_INDEPENDENT_CODE ON CXX_VISIBILITY_PRESET hidden)
target_compile_options(webrtc_yuv PRIVATE -w)
set_source_files_properties(${CMAKE_SOURCE_DIR}/3rdparty/libyuv/source/scale_common.cc PROPERTIES COMPILE_OPTIONS -fwrapv)
target_link_libraries(libwebrtc PRIVATE webrtc_yuv)
if(MINGW OR CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_options(libwebrtc PRIVATE LINKER:--exclude-libs,ALL)
endif()

if(BUILD_TESTING)
    add_test_executable(guest_system_logger_tests ${CMAKE_CURRENT_SOURCE_DIR}/tests/GuestSystemLogger.cpp)
    target_include_directories(guest_system_logger_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_system_logger_tests PRIVATE libSceSystemLogger libc libkernel)
    configure_windows_unwind(guest_system_logger_tests)
    add_test(NAME guest_system_logger COMMAND guest_system_logger_tests)
    if(WIN32)
        set_tests_properties(guest_system_logger PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceSystemLogger>")
    endif()

    add_test_executable(guest_webrtc_vad_tests ${CMAKE_CURRENT_SOURCE_DIR}/tests/GuestWebrtcVad.cpp)
    target_include_directories(guest_webrtc_vad_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_webrtc_vad_tests PRIVATE libwebrtc fvad)
    configure_windows_unwind(guest_webrtc_vad_tests)
    add_test(NAME guest_webrtc_vad COMMAND guest_webrtc_vad_tests)
    set_tests_properties(guest_webrtc_vad PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(guest_webrtc_vad PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libwebrtc>")
    endif()

    add_test_executable(guest_wtf_data_log_tests ${CMAKE_CURRENT_SOURCE_DIR}/tests/GuestWtfDataLog.cpp)
    target_include_directories(guest_wtf_data_log_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_wtf_data_log_tests PRIVATE libSceNKWebKit libSceJsc libc)
    configure_windows_unwind(guest_wtf_data_log_tests)
    add_test(NAME guest_wtf_data_log COMMAND guest_wtf_data_log_tests)
    add_test(NAME guest_wtf_data_log_install_first COMMAND guest_wtf_data_log_tests install-first)
    add_test(NAME guest_wtf_data_log_install_null COMMAND guest_wtf_data_log_tests install-null)
    set_tests_properties(guest_wtf_data_log guest_wtf_data_log_install_first guest_wtf_data_log_install_null PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(guest_wtf_data_log guest_wtf_data_log_install_first guest_wtf_data_log_install_null PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceNKWebKit>;PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceJsc>")
    endif()
endif()

if(BUILD_TESTING)
    add_test_executable(guest_abstract_youtube_immediate_returns_tests tests/GuestAbstractYoutubeImmediateReturns.cpp)
    target_include_directories(guest_abstract_youtube_immediate_returns_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_abstract_youtube_immediate_returns_tests PRIVATE libSceAbstractYoutube libc)
    configure_windows_unwind(guest_abstract_youtube_immediate_returns_tests)
    add_test(NAME guest_abstract_youtube_immediate_returns COMMAND guest_abstract_youtube_immediate_returns_tests)
    if(WIN32)
        set_tests_properties(guest_abstract_youtube_immediate_returns PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAbstractYoutube>")
    endif()

    add_test_executable(guest_playready_profile_tests tests/GuestPlayReadyProfile.cpp)
    target_include_directories(guest_playready_profile_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_playready_profile_tests PRIVATE libScePlayReady4 libc)
    configure_windows_unwind(guest_playready_profile_tests)
    add_test(NAME guest_playready_profile COMMAND guest_playready_profile_tests)
    if(WIN32)
        set_tests_properties(guest_playready_profile PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libScePlayReady4>")
    endif()

    add_test_executable(guest_metadata_reader_writer_tests tests/GuestMetadataReaderWriter.cpp)
    target_include_directories(guest_metadata_reader_writer_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_metadata_reader_writer_tests PRIVATE libSceMetadataReaderWriter libc)
    configure_windows_unwind(guest_metadata_reader_writer_tests)
    add_test(NAME guest_metadata_reader_writer COMMAND guest_metadata_reader_writer_tests)
    if(WIN32)
        set_tests_properties(guest_metadata_reader_writer PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceMetadataReaderWriter>")
    endif()
endif()

include(prx/libSceFreeType/PostScriptInfo.cmake)

if(TARGET mimalloc AND WIN32)
    add_executable(pe_import_first ${CMAKE_CURRENT_SOURCE_DIR}/allocator/PeImportFirstMain.cpp ${CMAKE_CURRENT_SOURCE_DIR}/allocator/PeImportFirst.cpp)
    target_compile_features(pe_import_first PRIVATE cxx_std_20)
    if(MINGW)
        target_compile_options(pe_import_first PRIVATE -fasynchronous-unwind-tables)
        target_link_options(pe_import_first PRIVATE -municode -static -static-libgcc -static-libstdc++)
    endif()
    add_custom_command(
            OUTPUT ${PATCHED_DIR}/mimalloc.dll
            COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_FILE:mimalloc> ${PATCHED_DIR}/mimalloc.dll
            COMMAND $<TARGET_FILE:pe_import_first> ${PATCHED_DIR}/mimalloc.dll mimalloc-redirect.dll
            DEPENDS mimalloc pe_import_first
            COMMENT "Copying mimalloc.dll beside the libraries, its redirection module imported first"
    )
    add_custom_command(
            OUTPUT ${PATCHED_DIR}/mimalloc-redirect.dll
            COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_FILE_DIR:mimalloc>/mimalloc-redirect.dll ${PATCHED_DIR}/mimalloc-redirect.dll
            DEPENDS mimalloc
            COMMENT "Copying mimalloc-redirect.dll beside the libraries"
    )
    list(APPEND PATCHED_OUTPUTS ${PATCHED_DIR}/mimalloc.dll ${PATCHED_DIR}/mimalloc-redirect.dll)
elseif(TARGET mimalloc)
    set(MIMALLOC_NAME ${CMAKE_SHARED_LIBRARY_PREFIX}mimalloc${CMAKE_SHARED_LIBRARY_SUFFIX})
    add_custom_command(
            OUTPUT ${PATCHED_DIR}/${MIMALLOC_NAME}
            COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_FILE:mimalloc> ${PATCHED_DIR}/${MIMALLOC_NAME}
            DEPENDS mimalloc
            COMMENT "Copying ${MIMALLOC_NAME} beside the libraries"
    )
    list(APPEND PATCHED_OUTPUTS ${PATCHED_DIR}/${MIMALLOC_NAME})
endif()

set(COMPUTE_COMPILE_HELPER ${UNPATCHED_DIR}/agc_compute_pipeline_replay${CMAKE_EXECUTABLE_SUFFIX})
add_custom_command(
        OUTPUT ${COMPUTE_COMPILE_HELPER}
        COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_FILE:agc_compute_pipeline_replay> ${COMPUTE_COMPILE_HELPER}
        DEPENDS agc_compute_pipeline_replay
        COMMENT "Copying agc_compute_pipeline_replay beside the unpatched libraries"
)
list(APPEND PATCHED_OUTPUTS ${COMPUTE_COMPILE_HELPER})

include(prx/libSceFreeType/BuildInfo.cmake)

include(${CMAKE_SOURCE_DIR}/cmake/PatchedRuntimeTargets.cmake)
add_patched_runtime_targets(libs ${PATCHED_OUTPUTS})

if(APS5_ENABLE_TRACY)
    set_target_properties(TracyClient PROPERTIES
            RUNTIME_OUTPUT_DIRECTORY ${UNPATCHED_DIR}
            LIBRARY_OUTPUT_DIRECTORY ${UNPATCHED_DIR}
            ARCHIVE_OUTPUT_DIRECTORY ${IMPLIB_DIR}
    )
    add_custom_target(libs_TracyClient
            COMMAND "${CMAKE_COMMAND}" -E make_directory "${PATCHED_DIR}"
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_FILE:TracyClient>" "${PATCHED_DIR}"
            DEPENDS TracyClient
            COMMENT "Checking the Tracy client next to the patched libraries"
            VERBATIM
    )
    add_dependencies(libs libs_TracyClient)
endif()

include(prx/libSceLibreSsl/ErrorQueue.cmake)
include(prx/libSceLibreSsl/MemoryBio.cmake)
include(prx/libSceLibreSsl/Cmac.cmake)

include(prx/libSceLibreSsl/ProtocolSelection.cmake)

if(BUILD_TESTING)
    add_library(guest_kernel_nid_objects OBJECT nid/src/NidCompute.cpp nid/src/Sha1.cpp)
    target_include_directories(guest_kernel_nid_objects PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/nid/include)
    if(MINGW)
        target_compile_options(guest_kernel_nid_objects PRIVATE -fasynchronous-unwind-tables)
    endif()

    add_test_executable(guest_kernel_sys_paths_tests tests/GuestKernelSysPaths.cpp)
    target_link_libraries(guest_kernel_sys_paths_tests PRIVATE guest_kernel_nid_objects ${CMAKE_DL_LIBS})
    add_custom_target(guest_kernel_sys_paths_libraries DEPENDS
        ${PATCHED_DIR}/libkernel_sys.prx ${PATCHED_DIR}/libkernel.prx ${LIBC_PATCHED})
    add_dependencies(guest_kernel_sys_paths_tests guest_kernel_sys_paths_libraries)
    configure_windows_unwind(guest_kernel_sys_paths_tests)
    if(MINGW)
        target_compile_options(guest_kernel_sys_paths_tests PRIVATE -fasynchronous-unwind-tables)
        target_link_options(guest_kernel_sys_paths_tests PRIVATE -static -static-libgcc -static-libstdc++)
    endif()
    set(kernelSysPathsCases statfs symlinkat symlinkat_errors futimesat readlink_limits readlinkat_limits dirfd_clamps dirfd_symlink_clamps)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        # Mount namespaces exist only on Linux; elsewhere this case can only skip.
        list(APPEND kernelSysPathsCases readlink_remounts)
    endif()
    foreach(case IN LISTS kernelSysPathsCases)
        add_test(NAME guest_kernel_sys_paths_${case} COMMAND guest_kernel_sys_paths_tests ${UNPATCHED_DIR} unpatched ${case})
        add_test(NAME guest_kernel_sys_paths_${case}_patched COMMAND guest_kernel_sys_paths_tests ${PATCHED_DIR} patched ${case})
        set_tests_properties(guest_kernel_sys_paths_${case} guest_kernel_sys_paths_${case}_patched PROPERTIES TIMEOUT 20)
        if(MINGW)
            get_filename_component(kernelSysPathsRuntimeDirectory "${CMAKE_CXX_COMPILER}" DIRECTORY)
            set_tests_properties(guest_kernel_sys_paths_${case} guest_kernel_sys_paths_${case}_patched PROPERTIES
                ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${kernelSysPathsRuntimeDirectory}")
        endif()
    endforeach()
    set_tests_properties(guest_kernel_sys_paths_symlinkat guest_kernel_sys_paths_symlinkat_patched
        guest_kernel_sys_paths_readlink_limits guest_kernel_sys_paths_readlink_limits_patched
        guest_kernel_sys_paths_readlinkat_limits guest_kernel_sys_paths_readlinkat_limits_patched
        guest_kernel_sys_paths_dirfd_symlink_clamps guest_kernel_sys_paths_dirfd_symlink_clamps_patched PROPERTIES SKIP_RETURN_CODE 77)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        set_tests_properties(guest_kernel_sys_paths_readlink_remounts guest_kernel_sys_paths_readlink_remounts_patched
            PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 60)
    endif()

    add_test_executable(guest_kernel_mapper_export_parity_tests tests/GuestKernelMapperExportParity.cpp)
    target_link_libraries(guest_kernel_mapper_export_parity_tests PRIVATE guest_kernel_nid_objects ${CMAKE_DL_LIBS})
    add_custom_target(guest_kernel_mapper_export_parity_libraries DEPENDS
        ${PATCHED_DIR}/libkernel_sys.prx ${PATCHED_DIR}/libkernel.prx ${LIBC_PATCHED})
    add_dependencies(guest_kernel_mapper_export_parity_tests guest_kernel_mapper_export_parity_libraries)
    configure_windows_unwind(guest_kernel_mapper_export_parity_tests)
    if(MINGW)
        target_compile_options(guest_kernel_mapper_export_parity_tests PRIVATE -fasynchronous-unwind-tables)
        target_link_options(guest_kernel_mapper_export_parity_tests PRIVATE -static -static-libgcc -static-libstdc++)
    endif()
    add_test(NAME guest_kernel_mapper_export_parity COMMAND guest_kernel_mapper_export_parity_tests ${UNPATCHED_DIR} unpatched)
    add_test(NAME guest_kernel_mapper_export_parity_patched COMMAND guest_kernel_mapper_export_parity_tests ${PATCHED_DIR} patched)
    set_tests_properties(guest_kernel_mapper_export_parity guest_kernel_mapper_export_parity_patched PROPERTIES TIMEOUT 20)
    if(MINGW)
        get_filename_component(kernelMapperExportParityRuntimeDirectory "${CMAKE_CXX_COMPILER}" DIRECTORY)
        set_tests_properties(guest_kernel_mapper_export_parity guest_kernel_mapper_export_parity_patched PROPERTIES
            ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${kernelMapperExportParityRuntimeDirectory}")
    endif()

    add_test_executable(guest_posix_scalar_io_tests tests/GuestPosixScalarIo.cpp)
    target_include_directories(guest_posix_scalar_io_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_posix_scalar_io_tests PRIVATE libkernel libc)
    configure_windows_unwind(guest_posix_scalar_io_tests)
    add_test(NAME guest_posix_scalar_io COMMAND guest_posix_scalar_io_tests)
    if(WIN32)
        set_tests_properties(guest_posix_scalar_io PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libkernel>")
    endif()
    add_test_executable(guest_kernel_sys_upd_version_tests tests/GuestKernelSysUpdVersion.cpp)
    target_include_directories(guest_kernel_sys_upd_version_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_kernel_sys_upd_version_tests PRIVATE libkernel_sys libkernel libc ${CMAKE_DL_LIBS})
    configure_windows_unwind(guest_kernel_sys_upd_version_tests)
    add_test(NAME guest_kernel_sys_upd_version COMMAND guest_kernel_sys_upd_version_tests)
    if(WIN32)
        set_tests_properties(guest_kernel_sys_upd_version PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libkernel_sys>")
    endif()
    add_test_executable(guest_kernel_sys_sdk_version_tests tests/GuestKernelSysSdkVersion.cpp)
    target_include_directories(guest_kernel_sys_sdk_version_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_kernel_sys_sdk_version_tests PRIVATE libkernel_sys libkernel libc)
    configure_windows_unwind(guest_kernel_sys_sdk_version_tests)
    add_test(NAME guest_kernel_sys_sdk_version COMMAND guest_kernel_sys_sdk_version_tests)
    add_test(NAME guest_kernel_sys_sdk_version_configured COMMAND guest_kernel_sys_sdk_version_tests configured)
    set_tests_properties(guest_kernel_sys_sdk_version PROPERTIES ENVIRONMENT "ANYPS5_FIRMWARE_VERSION=")
    set_tests_properties(guest_kernel_sys_sdk_version_configured PROPERTIES ENVIRONMENT "ANYPS5_FIRMWARE_VERSION=13.600.007")
    if(WIN32)
        set_tests_properties(guest_kernel_sys_sdk_version guest_kernel_sys_sdk_version_configured PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libkernel_sys>")
    endif()
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux" OR APPLE)
        foreach(fixture IN ITEMS name nid)
            add_library(guest_kernel_sys_cfi_check_${fixture}_fixture SHARED tests/GuestKernelSysCfiCheckFixture.cpp)
            target_include_directories(guest_kernel_sys_cfi_check_${fixture}_fixture PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
        endforeach()
        target_compile_definitions(guest_kernel_sys_cfi_check_nid_fixture PRIVATE CFI_FIXTURE_NID)
        add_custom_command(TARGET guest_kernel_sys_cfi_check_nid_fixture POST_BUILD
            COMMAND $<TARGET_FILE:nid_patcher> guest_kernel_sys_cfi_check_nid_fixture $<TARGET_FILE:guest_kernel_sys_cfi_check_nid_fixture>
            VERBATIM)
        add_dependencies(guest_kernel_sys_cfi_check_nid_fixture nid_patcher)
        add_library(guest_kernel_sys_cfi_check_dependent_fixture SHARED tests/GuestKernelSysCfiDependentFixture.cpp)
        target_link_libraries(guest_kernel_sys_cfi_check_dependent_fixture PRIVATE guest_kernel_sys_cfi_check_name_fixture)
        set_target_properties(guest_kernel_sys_cfi_check_dependent_fixture PROPERTIES BUILD_WITH_INSTALL_RPATH ON INSTALL_RPATH "${ANYPS5_PRX_RPATH}")
        add_test_executable(guest_kernel_sys_cfi_slowpath_tests tests/GuestKernelSysCfiSlowPath.cpp)
        target_include_directories(guest_kernel_sys_cfi_slowpath_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
        target_link_libraries(guest_kernel_sys_cfi_slowpath_tests PRIVATE libkernel_sys libkernel libc ${CMAKE_DL_LIBS})
        add_dependencies(guest_kernel_sys_cfi_slowpath_tests guest_kernel_sys_cfi_check_name_fixture guest_kernel_sys_cfi_check_nid_fixture
            guest_kernel_sys_cfi_check_dependent_fixture)
        add_test(NAME guest_kernel_sys_cfi_slowpath COMMAND guest_kernel_sys_cfi_slowpath_tests $<TARGET_FILE:guest_kernel_sys_cfi_check_name_fixture>
            $<TARGET_FILE:guest_kernel_sys_cfi_check_nid_fixture> $<TARGET_FILE:guest_kernel_sys_cfi_check_dependent_fixture>)
        set_tests_properties(guest_kernel_sys_cfi_slowpath PROPERTIES TIMEOUT 30)
    endif()

    add_test_executable(guest_kernel_sys_app_category_tests tests/GuestKernelSysAppCategory.cpp)
    target_include_directories(guest_kernel_sys_app_category_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_kernel_sys_app_category_tests PRIVATE libkernel_sys libkernel libc)
    configure_windows_unwind(guest_kernel_sys_app_category_tests)
    file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/guest_kernel_sys_app_category")
    add_test(NAME guest_kernel_sys_app_category COMMAND guest_kernel_sys_app_category_tests WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/guest_kernel_sys_app_category")
    if(WIN32)
        set_tests_properties(guest_kernel_sys_app_category PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libkernel_sys>")
    endif()
    add_test_executable(guest_kernel_sys_console_identity_tests tests/GuestKernelSysConsoleIdentity.cpp)
    target_include_directories(guest_kernel_sys_console_identity_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_kernel_sys_console_identity_tests PRIVATE libkernel_sys libkernel libc)
    configure_windows_unwind(guest_kernel_sys_console_identity_tests)
    add_test(NAME guest_kernel_sys_console_identity COMMAND guest_kernel_sys_console_identity_tests)
    if(WIN32)
        set_tests_properties(guest_kernel_sys_console_identity PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libkernel_sys>")
    endif()
    add_test_executable(guest_kernel_sys_cpumode_tests tests/GuestKernelSysCpumode.cpp)
    target_include_directories(guest_kernel_sys_cpumode_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_kernel_sys_cpumode_tests PRIVATE libkernel_sys libkernel libc)
    configure_windows_unwind(guest_kernel_sys_cpumode_tests)
    add_test(NAME guest_kernel_sys_cpumode COMMAND guest_kernel_sys_cpumode_tests)
    if(WIN32)
        set_tests_properties(guest_kernel_sys_cpumode PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libkernel_sys>")
    endif()
    add_test_executable(guest_kernel_sys_neo_mode_tests tests/GuestKernelSysNeoMode.cpp)
    target_include_directories(guest_kernel_sys_neo_mode_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_kernel_sys_neo_mode_tests PRIVATE libkernel_sys libkernel libc)
    configure_windows_unwind(guest_kernel_sys_neo_mode_tests)
    add_test(NAME guest_kernel_sys_neo_mode COMMAND guest_kernel_sys_neo_mode_tests)
    file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/guest_kernel_sys_neo_mode")
    set_tests_properties(guest_kernel_sys_neo_mode PROPERTIES TIMEOUT 20 WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/guest_kernel_sys_neo_mode")
    if(WIN32)
        set_tests_properties(guest_kernel_sys_neo_mode PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libkernel_sys>")
    endif()

    add_test_executable(guest_kernel_neo_mode_tests tests/GuestKernelSysNeoMode.cpp)
    target_include_directories(guest_kernel_neo_mode_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_kernel_neo_mode_tests PRIVATE libkernel libc)
    configure_windows_unwind(guest_kernel_neo_mode_tests)
    add_test(NAME guest_kernel_neo_mode COMMAND guest_kernel_neo_mode_tests)
    file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/guest_kernel_neo_mode")
    set_tests_properties(guest_kernel_neo_mode PROPERTIES TIMEOUT 20 WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/guest_kernel_neo_mode")
    if(WIN32)
        set_tests_properties(guest_kernel_neo_mode PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libkernel>")
    endif()

    add_test_executable(guest_kernel_app_category_tests tests/GuestKernelSysAppCategory.cpp)
    target_include_directories(guest_kernel_app_category_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_kernel_app_category_tests PRIVATE libkernel libc)
    configure_windows_unwind(guest_kernel_app_category_tests)
    add_test(NAME guest_kernel_app_category COMMAND guest_kernel_app_category_tests)
    if(WIN32)
        set_tests_properties(guest_kernel_app_category PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libkernel>")
    endif()


    add_test_executable(guest_kernel_sys_constant_unknowns_tests tests/GuestKernelSysConstantUnknowns.cpp)
    target_include_directories(guest_kernel_sys_constant_unknowns_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_kernel_sys_constant_unknowns_tests PRIVATE libkernel_sys libkernel libc)
    configure_windows_unwind(guest_kernel_sys_constant_unknowns_tests)
    add_test(NAME guest_kernel_sys_constant_unknowns COMMAND guest_kernel_sys_constant_unknowns_tests)
    set_tests_properties(guest_kernel_sys_constant_unknowns PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(guest_kernel_sys_constant_unknowns PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libkernel_sys>")
    endif()
    add_test_executable(guest_kernel_sys_process_property_tests tests/GuestKernelProcessProperty.cpp)
    target_include_directories(guest_kernel_sys_process_property_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_kernel_sys_process_property_tests PRIVATE libkernel_sys libkernel libc)
    configure_windows_unwind(guest_kernel_sys_process_property_tests)
    add_test(NAME guest_kernel_sys_process_property COMMAND guest_kernel_sys_process_property_tests)
    set_tests_properties(guest_kernel_sys_process_property PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(guest_kernel_sys_process_property PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libkernel_sys>")
    endif()

    add_test_executable(guest_kernel_sys_named_object_tests tests/GuestKernelSysNamedObject.cpp)
    target_include_directories(guest_kernel_sys_named_object_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_kernel_sys_named_object_tests PRIVATE libkernel_sys libkernel libc)
    configure_windows_unwind(guest_kernel_sys_named_object_tests)
    add_test(NAME guest_kernel_sys_named_object COMMAND guest_kernel_sys_named_object_tests)
    set_tests_properties(guest_kernel_sys_named_object PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(guest_kernel_sys_named_object PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libkernel_sys>")
    endif()
    add_test_executable(nid_buffer_validation_tests nid/tests/BufferValidation.cpp)
    target_include_directories(nid_buffer_validation_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/nid/include)
    target_compile_features(nid_buffer_validation_tests PRIVATE cxx_std_20)
    if(MINGW)
        target_compile_options(nid_buffer_validation_tests PRIVATE -fasynchronous-unwind-tables)
    endif()
    add_test(NAME nid_buffer_validation COMMAND nid_buffer_validation_tests)
    set_tests_properties(nid_buffer_validation PROPERTIES TIMEOUT 10)
    add_test_executable(nid_compute_tests nid/tests/NidComputeTests.cpp
        nid/src/NidCompute.cpp nid/src/Sha1.cpp)
    target_include_directories(nid_compute_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/nid/include)
    target_compile_features(nid_compute_tests PRIVATE cxx_std_20)
    configure_host_test_executable(nid_compute_tests)
    add_test(NAME nid_compute COMMAND nid_compute_tests)
    set_tests_properties(nid_compute PROPERTIES TIMEOUT 10)

    add_test_executable(guest_dinkumware_fetch_tests NO_RUNTIME_DLL_STAGING
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/GuestDinkumwareFetch.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/nid/src/NidCompute.cpp ${CMAKE_CURRENT_SOURCE_DIR}/nid/src/Sha1.cpp)
    target_include_directories(guest_dinkumware_fetch_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/nid/include)
    target_link_libraries(guest_dinkumware_fetch_tests PRIVATE ${CMAKE_DL_LIBS})
    configure_windows_unwind(guest_dinkumware_fetch_tests)
    if(MINGW)
        target_link_libraries(guest_dinkumware_fetch_tests PRIVATE libc)
    endif()
    add_custom_target(guest_dinkumware_fetch_libraries DEPENDS ${LIBC_PATCHED})
    add_dependencies(guest_dinkumware_fetch_tests guest_dinkumware_fetch_libraries)
    foreach(operation IN ITEMS and or xor)
        foreach(width IN ITEMS 1 2 4 8)
            add_test(NAME guest_dinkumware_fetch_${operation}_${width} COMMAND guest_dinkumware_fetch_tests
                $<TARGET_FILE_DIR:libc> unpatched ${operation} ${width})
            add_test(NAME guest_dinkumware_fetch_${operation}_${width}_patched COMMAND guest_dinkumware_fetch_tests
                ${PATCHED_DIR} patched ${operation} ${width})
            set_tests_properties(guest_dinkumware_fetch_${operation}_${width}
                guest_dinkumware_fetch_${operation}_${width}_patched PROPERTIES TIMEOUT 20)
            if(WIN32)
                set_tests_properties(guest_dinkumware_fetch_${operation}_${width} PROPERTIES ENVIRONMENT_MODIFICATION
                    "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
                set_tests_properties(guest_dinkumware_fetch_${operation}_${width}_patched PROPERTIES ENVIRONMENT_MODIFICATION
                    "PATH=path_list_prepend:${PATCHED_DIR}")
            endif()
        endforeach()
    endforeach()
    add_test(NAME guest_dinkumware_fetch_add_8 COMMAND guest_dinkumware_fetch_tests
        $<TARGET_FILE_DIR:libc> unpatched add 8)
    add_test(NAME guest_dinkumware_fetch_add_8_patched COMMAND guest_dinkumware_fetch_tests
        ${PATCHED_DIR} patched add 8)
    set_tests_properties(guest_dinkumware_fetch_add_8
        guest_dinkumware_fetch_add_8_patched PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(guest_dinkumware_fetch_add_8 PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        set_tests_properties(guest_dinkumware_fetch_add_8_patched PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:${PATCHED_DIR}")
    endif()
    add_test_executable(pe_import_first_tests allocator/tests/PeImportFirstTests.cpp allocator/PeImportFirst.cpp)
    target_include_directories(pe_import_first_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(pe_import_first_tests PRIVATE cxx_std_20)
    if(MINGW)
        target_compile_options(pe_import_first_tests PRIVATE -fasynchronous-unwind-tables)
    endif()
    add_test(NAME pe_import_first COMMAND pe_import_first_tests)
    set_tests_properties(pe_import_first PROPERTIES TIMEOUT 10)

    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        add_test_executable(patched_self_imports_tests ${CMAKE_CURRENT_SOURCE_DIR}/tests/PatchedSelfImports.cpp)
        target_compile_features(patched_self_imports_tests PRIVATE cxx_std_20)
        add_dependencies(patched_self_imports_tests libs)
        add_test(NAME patched_self_imports COMMAND patched_self_imports_tests ${PATCHED_DIR})
        set_tests_properties(patched_self_imports PROPERTIES TIMEOUT 30)
    endif()

    find_package(Python3 QUIET COMPONENTS Interpreter)
    if(Python3_Interpreter_FOUND)
        set(public_header_compiler_args)
        if(APPLE)
            foreach(architecture IN LISTS CMAKE_OSX_ARCHITECTURES)
                list(APPEND public_header_compiler_args --compiler-arg=-arch "--compiler-arg=${architecture}")
            endforeach()
            if(CMAKE_OSX_SYSROOT)
                list(APPEND public_header_compiler_args --compiler-arg=-isysroot "--compiler-arg=${CMAKE_OSX_SYSROOT}")
            endif()
        endif()
        set(public_header_manifest "${CMAKE_CURRENT_BINARY_DIR}/public_headers.json")
        add_test(NAME public_headers COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_public_headers.py --audit-only --manifest "${public_header_manifest}")
        set_tests_properties(public_headers PROPERTIES TIMEOUT 300 RUN_SERIAL TRUE FIXTURES_SETUP public_headers_manifest)
        foreach(batch RANGE 0 255)
            add_test(NAME public_headers_compile_${batch} COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_public_headers.py --compiler ${CMAKE_CXX_COMPILER} ${public_header_compiler_args}
                --manifest "${public_header_manifest}" --batch-index ${batch} --batch-count 256)
            set_tests_properties(public_headers_compile_${batch} PROPERTIES TIMEOUT 30 FIXTURES_REQUIRED public_headers_manifest)
        endforeach()
        add_test(NAME nid_gnu_hash COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/nid/tests/test_gnu_hash.py $<TARGET_FILE:nid_patcher>)
        add_test(NAME nid_elf_duplicates COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/nid/tests/test_elf_duplicates.py $<TARGET_FILE:nid_patcher>)
        add_test(NAME nid_mangled_imports COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/nid/tests/test_mangled_imports.py $<TARGET_FILE:nid_patcher>)
        add_test(NAME nid_patcher_macho COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/nid/tests/test_macho_nids.py $<TARGET_FILE:nid_patcher>)
        add_test(NAME nid_patcher_native_paths COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/nid/tests/test_native_paths.py $<TARGET_FILE:nid_patcher>)
        set_tests_properties(nid_patcher_native_paths PROPERTIES TIMEOUT 30)
        if(CMAKE_GENERATOR MATCHES "^Ninja")
            add_test(NAME nid_patch_dependencies COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/nid/tests/test_patch_dependencies.py --mode graph
                --build "${CMAKE_BINARY_DIR}" --ninja "${CMAKE_MAKE_PROGRAM}" --config "$<CONFIG>")
            add_test(NAME nid_patch_dependencies_helper COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/nid/tests/test_patch_dependencies.py --mode helper
                --cmake "${CMAKE_COMMAND}" --ninja "${CMAKE_MAKE_PROGRAM}"
                --generator "${CMAKE_GENERATOR}" --config "$<CONFIG>")
            add_test(NAME nid_patch_module_targets COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/nid/tests/test_patch_dependencies.py --mode aliases
                --cmake "${CMAKE_COMMAND}" --ninja "${CMAKE_MAKE_PROGRAM}" --config "$<CONFIG>")
            set_tests_properties(nid_patch_dependencies nid_patch_dependencies_helper PROPERTIES TIMEOUT 20)
            set_tests_properties(nid_patch_module_targets PROPERTIES TIMEOUT 30)
        endif()
    endif()
    add_test_executable(patched_libraries_tests tests/PatchedLibraries.cpp)
    add_dependencies(patched_libraries_tests libs)
    if(Python3_Interpreter_FOUND)
        add_test(NAME nid_pe_references COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/nid/tests/test_pe_references.py $<TARGET_FILE:nid_patcher>)
    endif()
    configure_host_test_executable(patched_libraries_tests)
    add_test(NAME patched_libraries COMMAND patched_libraries_tests ${PATCHED_DIR})
    if(MINGW)
        get_filename_component(patchedLibrariesRuntimeDirectory "${CMAKE_CXX_COMPILER}" DIRECTORY)
        set_tests_properties(patched_libraries PROPERTIES
            ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${patchedLibrariesRuntimeDirectory}")
    endif()
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        add_library(host_libstdcxx_exception_module SHARED tests/HostLibstdcxxExceptionModule.cpp)
        target_link_libraries(host_libstdcxx_exception_module PRIVATE ${PATCHED_DIR}/libc.prx)
        add_dependencies(host_libstdcxx_exception_module libs)
        add_test_executable(host_libstdcxx_exception_tests tests/HostLibstdcxxException.cpp)
        target_link_libraries(host_libstdcxx_exception_tests PRIVATE host_libstdcxx_exception_module ${PATCHED_DIR}/libc.prx)
        add_dependencies(host_libstdcxx_exception_tests libs)
        set_target_properties(host_libstdcxx_exception_module host_libstdcxx_exception_tests PROPERTIES BUILD_RPATH ${PATCHED_DIR})
        add_test(NAME host_libstdcxx_exception COMMAND host_libstdcxx_exception_tests)
        set_tests_properties(host_libstdcxx_exception PROPERTIES TIMEOUT 20)
        if(NOT ANYPS5_ENABLE_ASAN)
            add_library(host_private_runtime_exception_module MODULE tests/HostPrivateRuntimeExceptionModule.cpp)
            target_link_options(host_private_runtime_exception_module PRIVATE -static-libstdc++ LINKER:--exclude-libs,ALL)
            add_test_executable(host_private_runtime_exception_tests tests/HostPrivateRuntimeException.cpp)
            target_link_libraries(host_private_runtime_exception_tests PRIVATE -Wl,--no-as-needed ${PATCHED_DIR}/libc.prx -Wl,--as-needed ${CMAKE_DL_LIBS})
            add_dependencies(host_private_runtime_exception_tests libs host_private_runtime_exception_module)
            set_target_properties(host_private_runtime_exception_tests PROPERTIES BUILD_RPATH ${PATCHED_DIR})
            add_test(NAME host_private_runtime_exception COMMAND host_private_runtime_exception_tests $<TARGET_FILE:host_private_runtime_exception_module>)
            set_tests_properties(host_private_runtime_exception PROPERTIES TIMEOUT 20)
        endif()
    endif()
    if(Python3_Interpreter_FOUND)
        add_test(NAME nid_elf_layout COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/nid/tests/test_elf_layout.py $<TARGET_FILE:nid_patcher>)
        add_test(NAME nid_exec_dynstr COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/nid/tests/test_exec_dynstr.py $<TARGET_FILE:nid_patcher>)
    endif()
    add_test_executable(guest_appinstutil_declarations_tests tests/GuestAppInstUtilDeclarations.cpp)
    target_include_directories(guest_appinstutil_declarations_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_appinstutil_declarations_tests PRIVATE libSceAppInstUtil libkernel libc)
    configure_windows_unwind(guest_appinstutil_declarations_tests)
    add_test(NAME guest_appinstutil_declarations COMMAND guest_appinstutil_declarations_tests)
    set_tests_properties(guest_appinstutil_declarations PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(guest_appinstutil_declarations PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAppInstUtil>")
    endif()
    add_test_executable(guest_kernel_sys_pwrite_tests tests/GuestKernelSysPwrite.cpp)
    target_link_libraries(guest_kernel_sys_pwrite_tests PRIVATE guest_kernel_nid_objects ${CMAKE_DL_LIBS})
    add_custom_target(guest_kernel_sys_pwrite_libraries DEPENDS
        ${PATCHED_DIR}/libkernel_sys.prx ${PATCHED_DIR}/libkernel.prx ${LIBC_PATCHED})
    add_dependencies(guest_kernel_sys_pwrite_tests guest_kernel_sys_pwrite_libraries)
    configure_windows_unwind(guest_kernel_sys_pwrite_tests)
    if(MINGW)
        target_compile_options(guest_kernel_sys_pwrite_tests PRIVATE -fasynchronous-unwind-tables)
        target_link_options(guest_kernel_sys_pwrite_tests PRIVATE -static -static-libgcc -static-libstdc++)
    endif()
    add_test(NAME guest_kernel_sys_pwrite COMMAND guest_kernel_sys_pwrite_tests ${UNPATCHED_DIR} unpatched)
    add_test(NAME guest_kernel_sys_pwrite_patched COMMAND guest_kernel_sys_pwrite_tests ${PATCHED_DIR} patched)
    set_tests_properties(guest_kernel_sys_pwrite guest_kernel_sys_pwrite_patched PROPERTIES TIMEOUT 20)
    add_test_executable(guest_media_framework_interface_catalog_exports_tests tests/GuestMediaFrameworkInterfaceCatalogExports.cpp)
    target_include_directories(guest_media_framework_interface_catalog_exports_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_media_framework_interface_catalog_exports_tests PRIVATE libSceMediaFrameworkInterface libkernel libc)
    configure_windows_unwind(guest_media_framework_interface_catalog_exports_tests)
    add_test(NAME guest_media_framework_interface_catalog_exports COMMAND guest_media_framework_interface_catalog_exports_tests)
    set_tests_properties(guest_media_framework_interface_catalog_exports PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(guest_media_framework_interface_catalog_exports PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceMediaFrameworkInterface>")
    endif()
    if(MINGW)
        get_filename_component(kernelSysPwriteRuntimeDirectory "${CMAKE_CXX_COMPILER}" DIRECTORY)
        set_tests_properties(guest_kernel_sys_pwrite guest_kernel_sys_pwrite_patched PROPERTIES
            ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${kernelSysPwriteRuntimeDirectory}")
    endif()
    add_test_executable(guest_kernel_sys_tests tests/GuestKernelSys.cpp)
    target_include_directories(guest_kernel_sys_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_kernel_sys_tests PRIVATE libkernel_sys libSceNet libSceAmpr libkernel libc)
    configure_windows_unwind(guest_kernel_sys_tests)
    add_test(NAME guest_kernel_sys COMMAND guest_kernel_sys_tests)
    set_tests_properties(guest_kernel_sys PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(guest_kernel_sys PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAmpr>")
        add_test_executable(guest_kernel_sys_substituted_drive_tests tests/GuestKernelSysSubstitutedDrive.cpp)
        target_include_directories(guest_kernel_sys_substituted_drive_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
        target_link_libraries(guest_kernel_sys_substituted_drive_tests PRIVATE libkernel_sys libkernel libc)
        configure_windows_unwind(guest_kernel_sys_substituted_drive_tests)
        file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/guest_kernel_sys_substituted_drive")
        add_test(NAME guest_kernel_sys_substituted_drive COMMAND guest_kernel_sys_substituted_drive_tests WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/guest_kernel_sys_substituted_drive")
        set_tests_properties(guest_kernel_sys_substituted_drive PROPERTIES TIMEOUT 20 SKIP_RETURN_CODE 77 ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAmpr>")
    endif()
    add_test_executable(guest_kernel_sys_vm_map_timestamp_tests tests/GuestKernelSysVmMapTimestamp.cpp)
    target_include_directories(guest_kernel_sys_vm_map_timestamp_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_kernel_sys_vm_map_timestamp_tests PRIVATE libkernel_sys libkernel libc)
    configure_windows_unwind(guest_kernel_sys_vm_map_timestamp_tests)
    add_test(NAME guest_kernel_sys_vm_map_timestamp COMMAND guest_kernel_sys_vm_map_timestamp_tests)
    set_tests_properties(guest_kernel_sys_vm_map_timestamp PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(guest_kernel_sys_vm_map_timestamp PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libkernel_sys>")
    endif()
    add_test_executable(guest_kernel_sys_thread_defaults_tests tests/GuestKernelSysThreadDefaults.cpp)
    target_include_directories(guest_kernel_sys_thread_defaults_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_kernel_sys_thread_defaults_tests PRIVATE libkernel_sys libkernel libc)
    configure_windows_unwind(guest_kernel_sys_thread_defaults_tests)
    add_test(NAME guest_kernel_sys_thread_defaults COMMAND guest_kernel_sys_thread_defaults_tests)
    set_tests_properties(guest_kernel_sys_thread_defaults PROPERTIES TIMEOUT 20)
    add_test_executable(guest_kernel_sys_kld_tests tests/GuestKernelSysKld.cpp)
    target_include_directories(guest_kernel_sys_kld_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_kernel_sys_kld_tests PRIVATE libkernel_sys libkernel libc)
    configure_windows_unwind(guest_kernel_sys_kld_tests)
    add_test(NAME guest_kernel_sys_kld COMMAND guest_kernel_sys_kld_tests)
    set_tests_properties(guest_kernel_sys_kld PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(guest_kernel_sys_kld PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libkernel_sys>")
    endif()
    add_test_executable(guest_kernel_sys_barrier_tests tests/GuestKernelSysBarrier.cpp)
    target_include_directories(guest_kernel_sys_barrier_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_kernel_sys_barrier_tests PRIVATE libkernel_sys libkernel libc)
    configure_windows_unwind(guest_kernel_sys_barrier_tests)
    add_test(NAME guest_kernel_sys_barrier COMMAND guest_kernel_sys_barrier_tests)
    set_tests_properties(guest_kernel_sys_barrier PROPERTIES TIMEOUT 20)
    add_test_executable(guest_kernel_sys_execve_tests tests/GuestKernelSysExecve.cpp)
    target_include_directories(guest_kernel_sys_execve_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_kernel_sys_execve_tests PRIVATE libkernel_sys libkernel libc)
    configure_windows_unwind(guest_kernel_sys_execve_tests)
    add_test(NAME guest_kernel_sys_execve COMMAND guest_kernel_sys_execve_tests)
    set_tests_properties(guest_kernel_sys_execve PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(guest_kernel_sys_execve PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libkernel_sys>")
    endif()
    add_test_executable(guest_kernel_sys_execvpe_tests tests/GuestKernelSysExecvpe.cpp)
    target_include_directories(guest_kernel_sys_execvpe_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_kernel_sys_execvpe_tests PRIVATE libkernel_sys libkernel libc)
    configure_windows_unwind(guest_kernel_sys_execvpe_tests)
    file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/guest_kernel_sys_execvpe")
    add_test(NAME guest_kernel_sys_execvpe COMMAND guest_kernel_sys_execvpe_tests WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/guest_kernel_sys_execvpe")
    set_tests_properties(guest_kernel_sys_execvpe PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(guest_kernel_sys_execvpe PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libkernel_sys>")
    endif()
    add_test_executable(guest_kernel_sys_nanosleep_tests tests/GuestKernelSysNanosleep.cpp)
    target_include_directories(guest_kernel_sys_nanosleep_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_kernel_sys_nanosleep_tests PRIVATE libkernel_sys libkernel libc)
    configure_windows_unwind(guest_kernel_sys_nanosleep_tests)
    add_test(NAME guest_kernel_sys_nanosleep COMMAND guest_kernel_sys_nanosleep_tests)
    set_tests_properties(guest_kernel_sys_nanosleep PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(guest_kernel_sys_nanosleep PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libkernel_sys>")
    endif()
    add_test_executable(guest_kernel_sys_adjtime_tests tests/GuestKernelSysAdjtime.cpp)
    target_include_directories(guest_kernel_sys_adjtime_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_kernel_sys_adjtime_tests PRIVATE libkernel_sys libkernel libc)
    configure_windows_unwind(guest_kernel_sys_adjtime_tests)
    add_test(NAME guest_kernel_sys_adjtime COMMAND guest_kernel_sys_adjtime_tests)
    set_tests_properties(guest_kernel_sys_adjtime PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(guest_kernel_sys_adjtime PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libkernel_sys>")
    endif()
    add_test_executable(guest_kernel_sys_pthread_tests tests/GuestKernelSysPthread.cpp)
    target_include_directories(guest_kernel_sys_pthread_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_kernel_sys_pthread_tests PRIVATE libkernel_sys libkernel libc)
    configure_windows_unwind(guest_kernel_sys_pthread_tests)
    add_test(NAME guest_kernel_sys_pthread COMMAND guest_kernel_sys_pthread_tests)
    add_test_executable(guest_kernel_sys_constants_tests tests/GuestKernelSysConstants.cpp)
    target_include_directories(guest_kernel_sys_constants_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_kernel_sys_constants_tests PRIVATE libkernel_sys libkernel libc)
    configure_windows_unwind(guest_kernel_sys_constants_tests)
    add_test(NAME guest_kernel_sys_constants COMMAND guest_kernel_sys_constants_tests)
    set_tests_properties(guest_kernel_sys_constants PROPERTIES TIMEOUT 20)
    add_test_executable(guest_kernel_sys_dup_tests tests/GuestKernelSysDup.cpp)
    target_include_directories(guest_kernel_sys_dup_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_kernel_sys_dup_tests PRIVATE libkernel_sys libkernel libc)
    configure_windows_unwind(guest_kernel_sys_dup_tests)
    add_test(NAME guest_kernel_sys_dup COMMAND guest_kernel_sys_dup_tests)
    set_tests_properties(guest_kernel_sys_dup PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(guest_kernel_sys_dup PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libkernel_sys>")
    endif()
    add_test_executable(guest_kernel_sys_normalize_path_tests tests/GuestKernelSysNormalizePath.cpp)
    target_include_directories(guest_kernel_sys_normalize_path_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_kernel_sys_normalize_path_tests PRIVATE libkernel_sys libkernel libc)
    configure_windows_unwind(guest_kernel_sys_normalize_path_tests)
    add_test(NAME guest_kernel_sys_normalize_path COMMAND guest_kernel_sys_normalize_path_tests)
    set_tests_properties(guest_kernel_sys_normalize_path PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(guest_kernel_sys_normalize_path PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libkernel_sys>")
    endif()
    add_test_executable(guest_firmware_constant_returns_tests tests/GuestFirmwareConstantReturns.cpp)
    target_include_directories(guest_firmware_constant_returns_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_firmware_constant_returns_tests PRIVATE libSceAvSetting libSceComposite libSceFsInternalForVsh libSceHttpCache libScePlayReady libScePSNowGkp libSceSdma libSceSsl libSceSystemLogger2 libSceVisionManager libmdbg_syscore libkernel libc)
    configure_windows_unwind(guest_firmware_constant_returns_tests)
    add_test(NAME guest_firmware_constant_returns COMMAND guest_firmware_constant_returns_tests)
    set_tests_properties(guest_firmware_constant_returns PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(guest_firmware_constant_returns PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAvSetting>;PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceComposite>;PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceFsInternalForVsh>;PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceHttpCache>;PATH=path_list_prepend:$<TARGET_FILE_DIR:libScePlayReady>;PATH=path_list_prepend:$<TARGET_FILE_DIR:libScePSNowGkp>;PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceSdma>;PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceSsl>;PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceSystemLogger2>;PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceVisionManager>;PATH=path_list_prepend:$<TARGET_FILE_DIR:libmdbg_syscore>")
    endif()
    add_test_executable(guest_compositor_index_tests tests/GuestCompositorIndex.cpp)
    target_include_directories(guest_compositor_index_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_compositor_index_tests PRIVATE libSceComposite libkernel libc)
    configure_windows_unwind(guest_compositor_index_tests)
    add_test(NAME guest_compositor_index COMMAND guest_compositor_index_tests)
    set_tests_properties(guest_compositor_index PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(guest_compositor_index PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceComposite>")
    endif()
    add_test_executable(guest_bemp2sys_tests tests/GuestBemp2sys.cpp)
    target_include_directories(guest_bemp2sys_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_bemp2sys_tests PRIVATE libSceBemp2sys libkernel libc)
    configure_windows_unwind(guest_bemp2sys_tests)
    add_test(NAME guest_bemp2sys COMMAND guest_bemp2sys_tests)
    set_tests_properties(guest_bemp2sys PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(guest_bemp2sys PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceBemp2sys>")
    endif()
    add_test_executable(guest_playready_tests tests/GuestPlayReady.cpp)
    target_include_directories(guest_playready_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_playready_tests PRIVATE libScePlayReady libkernel libc)
    configure_windows_unwind(guest_playready_tests)
    add_test(NAME guest_playready COMMAND guest_playready_tests)
    set_tests_properties(guest_playready PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(guest_playready PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libScePlayReady>")
    endif()
    add_test_executable(guest_sdec_version_tests tests/GuestSdecVersion.cpp)
    target_include_directories(guest_sdec_version_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_sdec_version_tests PRIVATE libSceVdecSavc libSceVdecSavc2 libSceVdecShevc libkernel libc)
    configure_windows_unwind(guest_sdec_version_tests)
    add_test(NAME guest_sdec_version COMMAND guest_sdec_version_tests)
    set_tests_properties(guest_sdec_version PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(guest_sdec_version PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceVdecSavc>;PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceVdecSavc2>;PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceVdecShevc>")
    endif()
    add_test_executable(render_override_tests prx/libSceAgcDriver/tests/RenderOverride.cpp prx/libSceAgcDriver/Graphics/src/RenderOverride.cpp)
    target_include_directories(render_override_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    configure_host_test_executable(render_override_tests)
    add_test(NAME render_override COMMAND render_override_tests)
    set_tests_properties(render_override PROPERTIES TIMEOUT 10)
    if(Python3_Interpreter_FOUND)
        add_test(NAME nid_verneed COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/nid/tests/test_verneed.py $<TARGET_FILE:nid_patcher>)
    endif()
    if(WIN32)
        set_tests_properties(guest_kernel_sys guest_kernel_sys_thread_defaults guest_kernel_sys_barrier guest_kernel_sys_pthread guest_kernel_sys_constants PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libkernel_sys>")
    endif()
    add_test_executable(guest_kernel_sys_threads_tests tests/GuestKernelSysThreads.cpp)
    target_link_libraries(guest_kernel_sys_threads_tests PRIVATE guest_kernel_nid_objects ${CMAKE_DL_LIBS})
    add_custom_target(guest_kernel_sys_threads_libraries DEPENDS
        ${PATCHED_DIR}/libkernel_sys.prx ${PATCHED_DIR}/libkernel.prx ${LIBC_PATCHED})
    add_dependencies(guest_kernel_sys_threads_tests guest_kernel_sys_threads_libraries)
    configure_windows_unwind(guest_kernel_sys_threads_tests)
    configure_host_test_executable(guest_kernel_sys_threads_tests)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        add_test(NAME guest_kernel_sys_threads_main_late_load COMMAND guest_kernel_sys_threads_tests ${UNPATCHED_DIR} unpatched main_late_load)
        add_test(NAME guest_kernel_sys_threads_main_late_load_patched COMMAND guest_kernel_sys_threads_tests ${PATCHED_DIR} patched main_late_load)
        set_tests_properties(guest_kernel_sys_threads_main_late_load guest_kernel_sys_threads_main_late_load_patched PROPERTIES TIMEOUT 20)
    endif()
    foreach(case IN ITEMS main)
        add_test(NAME guest_kernel_sys_threads_${case} COMMAND guest_kernel_sys_threads_tests ${UNPATCHED_DIR} unpatched ${case})
        add_test(NAME guest_kernel_sys_threads_${case}_patched COMMAND guest_kernel_sys_threads_tests ${PATCHED_DIR} patched ${case})
        set_tests_properties(guest_kernel_sys_threads_${case} guest_kernel_sys_threads_${case}_patched PROPERTIES TIMEOUT 20)
        if(MINGW)
            get_filename_component(kernelSysThreadsRuntimeDirectory "${CMAKE_CXX_COMPILER}" DIRECTORY)
            set_tests_properties(guest_kernel_sys_threads_${case} guest_kernel_sys_threads_${case}_patched PROPERTIES
                ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${kernelSysThreadsRuntimeDirectory}")
        endif()
    endforeach()

    add_test_executable(guest_gnm_neo_packets_tests tests/GuestGnmNeoPackets.cpp)
    target_include_directories(guest_gnm_neo_packets_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_gnm_neo_packets_tests PRIVATE libSceGnmDriverForNeoMode libc)
    configure_windows_unwind(guest_gnm_neo_packets_tests)
    add_test(NAME guest_gnm_neo_packets COMMAND guest_gnm_neo_packets_tests)
    if(WIN32)
        set_tests_properties(guest_gnm_neo_packets PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceGnmDriverForNeoMode>")
    endif()
    if(APPLE)
        add_subdirectory(tests/write_watch)
        add_subdirectory(tests/guest_arena)
    endif()
    add_test_executable(guest_kernel_sys_pthread_np_tests tests/GuestKernelSysPthreadNp.cpp)
    target_include_directories(guest_kernel_sys_pthread_np_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_kernel_sys_pthread_np_tests PRIVATE libkernel_sys libkernel libc)
    configure_windows_unwind(guest_kernel_sys_pthread_np_tests)
    foreach(pthreadNpMode IN ITEMS rwlockattr kind stack attr)
        add_test(NAME guest_kernel_sys_pthread_np_${pthreadNpMode} COMMAND guest_kernel_sys_pthread_np_tests ${pthreadNpMode})
        set_tests_properties(guest_kernel_sys_pthread_np_${pthreadNpMode} PROPERTIES TIMEOUT 20)
        if(WIN32)
            set_tests_properties(guest_kernel_sys_pthread_np_${pthreadNpMode} PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libkernel_sys>")
        endif()
    endforeach()
    add_test_executable(guest_kernel_sys_module_internal_tests tests/GuestKernelSysModuleInternal.cpp)
    target_include_directories(guest_kernel_sys_module_internal_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_kernel_sys_module_internal_tests PRIVATE libkernel_sys libkernel libc)
    configure_windows_unwind(guest_kernel_sys_module_internal_tests)
    add_test(NAME guest_kernel_sys_module_internal COMMAND guest_kernel_sys_module_internal_tests)
    set_tests_properties(guest_kernel_sys_module_internal PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(guest_kernel_sys_module_internal PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libkernel_sys>")
    endif()
    if(WIN32)
        add_test_executable(windows_write_watch_tests tests/WindowsWriteWatch.cpp)
        target_include_directories(windows_write_watch_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
        target_compile_definitions(windows_write_watch_tests PRIVATE _WIN32_WINNT=0x0A00 APS5_COUNT_MAPPING_QUERIES=1)
        if(MINGW)
            target_compile_options(windows_write_watch_tests PRIVATE -fasynchronous-unwind-tables)
        endif()
        add_test(NAME windows_write_watch COMMAND windows_write_watch_tests)
        set_tests_properties(windows_write_watch PROPERTIES TIMEOUT 20)
        add_test(NAME windows_write_watch_verify_direct COMMAND windows_write_watch_tests --verify-direct)
        set_tests_properties(windows_write_watch_verify_direct PROPERTIES TIMEOUT 20 ENVIRONMENT "APS5_VERIFY_DIRECT_COLLECT=1")
        add_test_executable(windows_shared_map_cost_tests tests/WindowsSharedMapCost.cpp)
        target_include_directories(windows_shared_map_cost_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
        target_compile_definitions(windows_shared_map_cost_tests PRIVATE _WIN32_WINNT=0x0A00)
        if(MINGW)
            target_compile_options(windows_shared_map_cost_tests PRIVATE -fasynchronous-unwind-tables)
        endif()
        add_test(NAME windows_shared_map_cost COMMAND windows_shared_map_cost_tests)
        set_tests_properties(windows_shared_map_cost PROPERTIES TIMEOUT 120)
    endif()
    add_test_executable(guest_kernel_sys_login_tests tests/GuestKernelSysLogin.cpp)
    target_include_directories(guest_kernel_sys_login_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_kernel_sys_login_tests PRIVATE libkernel_sys libkernel libc)
    configure_windows_unwind(guest_kernel_sys_login_tests)
    add_test(NAME guest_kernel_sys_login COMMAND guest_kernel_sys_login_tests)
    if(WIN32)
        set_tests_properties(guest_kernel_sys_login PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libkernel_sys>")
    endif()

    if(WIN32)
        add_test_executable(undeliverable_host_exception_tests tests/UndeliverableHostException.cpp)
        if(MINGW)
            target_compile_options(undeliverable_host_exception_tests PRIVATE -fno-asynchronous-unwind-tables -fno-exceptions)
        endif()
        add_dependencies(undeliverable_host_exception_tests libc)
        add_test(NAME undeliverable_host_exception COMMAND undeliverable_host_exception_tests $<TARGET_FILE:libc>)
        set_tests_properties(undeliverable_host_exception PROPERTIES
            PASS_REGULAR_EXPRESSION "C\\+\\+ exception St9bad_alloc raised on thread [0-9]+ cannot be delivered: 0x[0-9a-f]+ undeliverable_host_exception_tests\\.exe\\+0x[0-9a-f]+ has no unwind data")
    endif()

    if(MINGW AND Python3_Interpreter_FOUND AND ANYPS5_MINGW_DWARF_EXCEPTIONS)
        add_test(NAME mingw_unwind_probe COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tools/check_mingw_unwind.py --compiler ${CMAKE_CXX_COMPILER} --dwarf 1)
        set_tests_properties(mingw_unwind_probe PROPERTIES TIMEOUT 30)
    endif()

    add_test_executable(guest_kernel_sys_uuid_tests tests/GuestKernelSysUuid.cpp)
    target_include_directories(guest_kernel_sys_uuid_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_kernel_sys_uuid_tests PRIVATE libkernel_sys libkernel libc)
    configure_windows_unwind(guest_kernel_sys_uuid_tests)
    add_test(NAME guest_kernel_sys_uuid COMMAND guest_kernel_sys_uuid_tests)
    set_tests_properties(guest_kernel_sys_uuid PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(guest_kernel_sys_uuid PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libkernel_sys>")
    endif()

    add_test_executable(guest_kernel_sys_lwfs_tests tests/GuestKernelSysLwfs.cpp)
    target_include_directories(guest_kernel_sys_lwfs_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_kernel_sys_lwfs_tests PRIVATE libkernel_sys libkernel libc)
    configure_windows_unwind(guest_kernel_sys_lwfs_tests)
    add_test(NAME guest_kernel_sys_lwfs COMMAND guest_kernel_sys_lwfs_tests)
    set_tests_properties(guest_kernel_sys_lwfs PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(guest_kernel_sys_lwfs PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libkernel_sys>")
    endif()

    add_test_executable(guest_kernel_sys_thread_name_tests tests/GuestKernelSysThreadName.cpp)
    target_include_directories(guest_kernel_sys_thread_name_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_kernel_sys_thread_name_tests PRIVATE libkernel_sys libkernel libc)
    configure_windows_unwind(guest_kernel_sys_thread_name_tests)
    add_test(NAME guest_kernel_sys_thread_name COMMAND guest_kernel_sys_thread_name_tests)
    set_tests_properties(guest_kernel_sys_thread_name PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(guest_kernel_sys_thread_name PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libkernel_sys>")
    endif()

    add_test_executable(crash_text_tests tests/CrashText.cpp)
    target_include_directories(crash_text_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    if(MINGW)
        target_compile_options(crash_text_tests PRIVATE -fasynchronous-unwind-tables)
    endif()
    add_test(NAME crash_text COMMAND crash_text_tests)
    add_test_executable(guest_kernel_sys_pselect_tests tests/GuestKernelSysPselect.cpp)
    target_include_directories(guest_kernel_sys_pselect_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_kernel_sys_pselect_tests PRIVATE libkernel_sys libkernel libc)
    configure_windows_unwind(guest_kernel_sys_pselect_tests)
    add_test(NAME guest_kernel_sys_pselect COMMAND guest_kernel_sys_pselect_tests)
    set_tests_properties(guest_kernel_sys_pselect PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(guest_kernel_sys_pselect PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libkernel_sys>")
    endif()

    if(WIN32)
        add_test_executable(windows_crash_thread_name_tests tests/WindowsCrashThreadName.cpp)
        add_dependencies(windows_crash_thread_name_tests libc)
        configure_host_test_executable(windows_crash_thread_name_tests)
        add_test(NAME windows_crash_thread_name COMMAND windows_crash_thread_name_tests $<TARGET_FILE:libc>)
        set_tests_properties(windows_crash_thread_name PROPERTIES TIMEOUT 20
            PASS_REGULAR_EXPRESSION "on thread [0-9]+ 'a+Z'[^~]*thread [0-9]+ 'c+Y':"
            FAIL_REGULAR_EXPRESSION "thread [0-9]+ 'a+Z[^']|thread [0-9]+ 'c+Y[^']|did not fault")
        add_test_executable(windows_timed_dump_tests tests/WindowsTimedDump.cpp)
        add_dependencies(windows_timed_dump_tests libc)
        configure_host_test_executable(windows_timed_dump_tests)
        add_test(NAME windows_timed_dump COMMAND windows_timed_dump_tests $<TARGET_FILE:libc>)
        set_tests_properties(windows_timed_dump PROPERTIES TIMEOUT 20
            ENVIRONMENT "APS5_HANG_DUMP_SECS=1"
            PASS_REGULAR_EXPRESSION "timed dump after 1 s[^~]*all threads:[^~]*thread [0-9]+ 'idleworker':"
            FAIL_REGULAR_EXPRESSION "did not end the process")
        add_test_executable(windows_crash_text_tests tests/WindowsCrashText.cpp)
        add_dependencies(windows_crash_text_tests libc)
        if(MINGW)
            target_compile_options(windows_crash_text_tests PRIVATE -fasynchronous-unwind-tables)
        endif()
        add_test(NAME windows_crash_text COMMAND windows_crash_text_tests $<TARGET_FILE:libc>)
        set_tests_properties(windows_crash_text PROPERTIES TIMEOUT 20
            PASS_REGULAR_EXPRESSION "faulting[^~]*FATAL: unhandled exception 0xc0000005[^~]*  \\[r12\\] \"allocation failed in the heap\"[\r\n]+  \\[r13\\] u\"LowLevelFatalError \\[File:Unknown\\] \\[Line: 42\\] Out of memory\"[\r\n]+  \\[r14\\] \"PAGE END\"[.][.][.]"
            FAIL_REGULAR_EXPRESSION "\\[rbx\\] u?\"|did not fault")
        add_test(NAME windows_crash_in_page COMMAND windows_crash_text_tests $<TARGET_FILE:libc> in-page)
        set_tests_properties(windows_crash_in_page PROPERTIES TIMEOUT 20
            PASS_REGULAR_EXPRESSION "FATAL: unhandled exception 0xc0000006[^~]*read of 0x0000000000010000[^~]*in-page status 0xc000007f"
            FAIL_REGULAR_EXPRESSION "in-page exception returned")
        add_test_executable(windows_integer_overflow_report_tests tests/WindowsIntegerOverflowReport.cpp)
        add_dependencies(windows_integer_overflow_report_tests libc)
        configure_host_test_executable(windows_integer_overflow_report_tests)
        add_test(NAME windows_integer_overflow_report COMMAND windows_integer_overflow_report_tests $<TARGET_FILE:libc>)
        set_tests_properties(windows_integer_overflow_report PROPERTIES TIMEOUT 20
            PASS_REGULAR_EXPRESSION "dividing[^~]*FATAL: unhandled exception 0xc0000095"
            FAIL_REGULAR_EXPRESSION "did not fault")
    endif()

    add_test_executable(guest_kernel_sys_wait_tests tests/GuestKernelSysWait.cpp)
    target_link_libraries(guest_kernel_sys_wait_tests PRIVATE guest_kernel_nid_objects ${CMAKE_DL_LIBS})
    add_custom_target(guest_kernel_sys_wait_libraries DEPENDS
        ${PATCHED_DIR}/libkernel_sys.prx ${PATCHED_DIR}/libkernel.prx ${LIBC_PATCHED})
    add_dependencies(guest_kernel_sys_wait_tests guest_kernel_sys_wait_libraries)
    configure_windows_unwind(guest_kernel_sys_wait_tests)
    if(MINGW)
        target_compile_options(guest_kernel_sys_wait_tests PRIVATE -fasynchronous-unwind-tables)
        target_link_options(guest_kernel_sys_wait_tests PRIVATE -static -static-libgcc -static-libstdc++)
    endif()
    foreach(case IN ITEMS wait3 wait4 _wait4)
        add_test(NAME guest_kernel_sys_wait_${case} COMMAND guest_kernel_sys_wait_tests ${UNPATCHED_DIR} unpatched ${case})
        add_test(NAME guest_kernel_sys_wait_${case}_patched COMMAND guest_kernel_sys_wait_tests ${PATCHED_DIR} patched ${case})
        set_tests_properties(guest_kernel_sys_wait_${case} guest_kernel_sys_wait_${case}_patched PROPERTIES TIMEOUT 20)
        if(MINGW)
            get_filename_component(kernelSysWaitRuntimeDirectory "${CMAKE_CXX_COMPILER}" DIRECTORY)
            set_tests_properties(guest_kernel_sys_wait_${case} guest_kernel_sys_wait_${case}_patched PROPERTIES
                ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${kernelSysWaitRuntimeDirectory}")
        endif()
    endforeach()
    add_test_executable(guest_voice_port_attr_tests tests/GuestVoicePortAttr.cpp)
    target_include_directories(guest_voice_port_attr_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_voice_port_attr_tests PRIVATE libSceVoice libc)
    configure_windows_unwind(guest_voice_port_attr_tests)
    add_test(NAME guest_voice_port_attr COMMAND guest_voice_port_attr_tests)
    if(WIN32)
        set_tests_properties(guest_voice_port_attr PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceVoice>")
    endif()

    add_test_executable(guest_remoteplay_tests tests/GuestRemoteplay.cpp)
    target_include_directories(guest_remoteplay_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_remoteplay_tests PRIVATE libSceRemoteplay libc)
    configure_windows_unwind(guest_remoteplay_tests)
    add_test(NAME guest_remoteplay COMMAND guest_remoteplay_tests)
    if(WIN32)
        set_tests_properties(guest_remoteplay PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceRemoteplay>")
    endif()

    add_test_executable(guest_gnm_neo_retail_tests tests/GuestGnmNeoRetail.cpp)
    target_include_directories(guest_gnm_neo_retail_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_gnm_neo_retail_tests PRIVATE libSceGnmDriverForNeoMode libc)
    configure_windows_unwind(guest_gnm_neo_retail_tests)
    add_test(NAME guest_gnm_neo_retail COMMAND guest_gnm_neo_retail_tests)
    if(WIN32)
        set_tests_properties(guest_gnm_neo_retail PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceGnmDriverForNeoMode>")
    endif()

    add_test_executable(guest_abstract_storage_trivial_returns_tests tests/GuestAbstractStorageTrivialReturns.cpp)
    target_include_directories(guest_abstract_storage_trivial_returns_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_abstract_storage_trivial_returns_tests PRIVATE libSceAbstractStorage libc)
    configure_windows_unwind(guest_abstract_storage_trivial_returns_tests)
    add_test(NAME guest_abstract_storage_trivial_returns COMMAND guest_abstract_storage_trivial_returns_tests)
    if(WIN32)
        set_tests_properties(guest_abstract_storage_trivial_returns PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAbstractStorage>")
    endif()
    add_test_executable(guest_abstract_youtube_trivial_returns_tests tests/GuestAbstractYoutubeTrivialReturns.cpp)
    target_include_directories(guest_abstract_youtube_trivial_returns_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_abstract_youtube_trivial_returns_tests PRIVATE libSceAbstractYoutube libc)
    configure_windows_unwind(guest_abstract_youtube_trivial_returns_tests)
    add_test(NAME guest_abstract_youtube_trivial_returns COMMAND guest_abstract_youtube_trivial_returns_tests)
    if(WIN32)
        set_tests_properties(guest_abstract_youtube_trivial_returns PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAbstractYoutube>")
    endif()
    add_test_executable(guest_gnm_neo_context_state_internal_tests tests/GuestGnmNeoContextStateInternal.cpp)
    target_include_directories(guest_gnm_neo_context_state_internal_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_gnm_neo_context_state_internal_tests PRIVATE libSceGnmDriverForNeoMode libc)
    configure_windows_unwind(guest_gnm_neo_context_state_internal_tests)
    add_test(NAME guest_gnm_neo_context_state_internal COMMAND guest_gnm_neo_context_state_internal_tests)
    if(WIN32)
        set_tests_properties(guest_gnm_neo_context_state_internal PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceGnmDriverForNeoMode>")
    endif()

    add_test_executable(guest_vr_tracker_devices_tests tests/GuestVrTrackerDevices.cpp)
    target_include_directories(guest_vr_tracker_devices_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_vr_tracker_devices_tests PRIVATE libSceVrTracker libc)
    configure_windows_unwind(guest_vr_tracker_devices_tests)
    add_test(NAME guest_vr_tracker_devices COMMAND guest_vr_tracker_devices_tests)
    if(WIN32)
        set_tests_properties(guest_vr_tracker_devices PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceVrTracker>")
    endif()

    add_test_executable(guest_vr_tracker_tests tests/GuestVrTracker.cpp)
    target_include_directories(guest_vr_tracker_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_vr_tracker_tests PRIVATE libSceVrTracker libkernel libc)
    configure_windows_unwind(guest_vr_tracker_tests)
    add_test(NAME guest_vr_tracker COMMAND guest_vr_tracker_tests)
    if(WIN32)
        set_tests_properties(guest_vr_tracker PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceVrTracker>")
    endif()

    add_test_executable(guest_tts_core_g3_bc_unknown_returns_tests tests/GuestTtsCoreG3BcUnknownReturns.cpp)
    target_include_directories(guest_tts_core_g3_bc_unknown_returns_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_tts_core_g3_bc_unknown_returns_tests PRIVATE libSceTtsCoreG3Bc libc)
    configure_windows_unwind(guest_tts_core_g3_bc_unknown_returns_tests)
    add_test(NAME guest_tts_core_g3_bc_unknown_returns COMMAND guest_tts_core_g3_bc_unknown_returns_tests)
    if(WIN32)
        set_tests_properties(guest_tts_core_g3_bc_unknown_returns PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceTtsCoreG3Bc>")
    endif()
    add_test_executable(guest_move_tests tests/GuestMove.cpp)
    target_include_directories(guest_move_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_move_tests PRIVATE libSceMove libc)
    configure_windows_unwind(guest_move_tests)
    add_test(NAME guest_move COMMAND guest_move_tests)
    if(WIN32)
        set_tests_properties(guest_move PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceMove>")
    endif()

    add_test_executable(guest_pthread_create_suspended_tests tests/GuestPthreadCreateSuspended.cpp)
    target_include_directories(guest_pthread_create_suspended_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_pthread_create_suspended_tests PRIVATE libkernel_sys libkernel libc)
    configure_windows_unwind(guest_pthread_create_suspended_tests)
    add_test(NAME guest_pthread_create_suspended COMMAND guest_pthread_create_suspended_tests)
    set_tests_properties(guest_pthread_create_suspended PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(guest_pthread_create_suspended PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libkernel_sys>")
    endif()

    if(NOT APPLE)
        add_test_executable(guest_pthread_suspend_tests tests/GuestPthreadSuspend.cpp)
        target_include_directories(guest_pthread_suspend_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
        target_link_libraries(guest_pthread_suspend_tests PRIVATE libkernel_sys libkernel libc)
        configure_windows_unwind(guest_pthread_suspend_tests)
        add_test(NAME guest_pthread_suspend COMMAND guest_pthread_suspend_tests)
        set_tests_properties(guest_pthread_suspend PROPERTIES TIMEOUT 30)
        if(WIN32)
            set_tests_properties(guest_pthread_suspend PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libkernel_sys>")
        endif()

        add_test_executable(guest_pthread_suspend_all_tests tests/GuestPthreadSuspendAll.cpp)
        target_include_directories(guest_pthread_suspend_all_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
        target_link_libraries(guest_pthread_suspend_all_tests PRIVATE libkernel_sys libkernel libc)
        configure_windows_unwind(guest_pthread_suspend_all_tests)
        add_test(NAME guest_pthread_suspend_all COMMAND guest_pthread_suspend_all_tests)
        set_tests_properties(guest_pthread_suspend_all PROPERTIES TIMEOUT 30)
        if(WIN32)
            set_tests_properties(guest_pthread_suspend_all PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libkernel_sys>")
        endif()

        add_test_executable(guest_sce_pthread_suspend_tests tests/GuestScePthreadSuspend.cpp)
        target_include_directories(guest_sce_pthread_suspend_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
        target_link_libraries(guest_sce_pthread_suspend_tests PRIVATE libkernel_sys libkernel libc)
        configure_windows_unwind(guest_sce_pthread_suspend_tests)
        add_test(NAME guest_sce_pthread_suspend COMMAND guest_sce_pthread_suspend_tests)
        set_tests_properties(guest_sce_pthread_suspend PROPERTIES TIMEOUT 30)
        if(WIN32)
            set_tests_properties(guest_sce_pthread_suspend PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libkernel_sys>")
        endif()
        if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
            add_library(guest_pthread_suspend_late_module MODULE tests/GuestPthreadSuspendLateModule.cpp)
            set_target_properties(guest_pthread_suspend_late_module PROPERTIES
                PREFIX ""
                OUTPUT_NAME "suspend_late"
                SUFFIX ".guest.prx")
            add_dependencies(guest_sce_pthread_suspend_tests guest_pthread_suspend_late_module)
            add_library(guest_pthread_suspend_late_host SHARED tests/GuestPthreadSuspendLateHost.cpp)
            target_link_libraries(guest_sce_pthread_suspend_tests PRIVATE guest_pthread_suspend_late_host)
            target_compile_definitions(guest_sce_pthread_suspend_tests PRIVATE
                "LATE_GUEST_MODULE=\"$<TARGET_FILE:guest_pthread_suspend_late_module>\"")
            target_link_libraries(guest_sce_pthread_suspend_tests PRIVATE ${CMAKE_DL_LIBS})
        endif()
    endif()

    add_test_executable(guest_np_party_tests tests/GuestNpParty.cpp)
    target_include_directories(guest_np_party_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_np_party_tests PRIVATE libSceNpParty libc)
    configure_windows_unwind(guest_np_party_tests)
    add_test(NAME guest_np_party COMMAND guest_np_party_tests)
    if(WIN32)
        set_tests_properties(guest_np_party PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceNpParty>")
    endif()

    add_test_executable(guest_np_ps4_imports_tests tests/GuestNpPs4Imports.cpp)
    target_include_directories(guest_np_ps4_imports_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_np_ps4_imports_tests PRIVATE libSceNpMatching2 libSceNpSignaling libSceNpTrophy libc)
    configure_windows_unwind(guest_np_ps4_imports_tests)
    add_test(NAME guest_np_ps4_imports COMMAND guest_np_ps4_imports_tests)
    if(WIN32)
        set_tests_properties(guest_np_ps4_imports PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceNpMatching2>")
    endif()

    add_test_executable(guest_np_common_tests tests/GuestNpCommon.cpp)
    target_include_directories(guest_np_common_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_np_common_tests PRIVATE libSceNpCommon libkernel libc)
    configure_windows_unwind(guest_np_common_tests)
    foreach(testCase IN ITEMS ids sync clock wake utf8 alloc jws xml)
        add_test(NAME guest_np_common_${testCase} COMMAND guest_np_common_tests ${testCase})
        set_tests_properties(guest_np_common_${testCase} PROPERTIES TIMEOUT 20)
        if(WIN32)
            set_tests_properties(guest_np_common_${testCase} PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceNpCommon>")
        endif()
    endforeach()

    add_test_executable(guest_np_common_runtime_tests tests/GuestNpCommonRuntime.cpp)
    target_include_directories(guest_np_common_runtime_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_np_common_runtime_tests PRIVATE libSceNpCommon libSceUserService libkernel libc)
    configure_windows_unwind(guest_np_common_runtime_tests)
    add_test(NAME guest_np_common_runtime COMMAND guest_np_common_runtime_tests)
    set_tests_properties(guest_np_common_runtime PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(guest_np_common_runtime PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceNpCommon>")
    endif()

    add_test_executable(guest_xml_value_types_tests tests/GuestXmlValueTypes.cpp)
    target_include_directories(guest_xml_value_types_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_xml_value_types_tests PRIVATE libSceXml libkernel libc)
    configure_windows_unwind(guest_xml_value_types_tests)
    add_test(NAME guest_xml_value_types COMMAND guest_xml_value_types_tests)
    set_tests_properties(guest_xml_value_types PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(guest_xml_value_types PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceXml>")
    endif()

    add_test_executable(guest_fontconfig_current_tests tests/GuestFontconfigCurrent.cpp)
    target_include_directories(guest_fontconfig_current_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_fontconfig_current_tests PRIVATE libfontconfig libkernel libc)
    configure_windows_unwind(guest_fontconfig_current_tests)
    add_test(NAME guest_fontconfig_current COMMAND guest_fontconfig_current_tests)
    set_tests_properties(guest_fontconfig_current PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(guest_fontconfig_current PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libfontconfig>")
    endif()

    add_test_executable(guest_xml_initializer_tests tests/GuestXmlInitializer.cpp)
    target_include_directories(guest_xml_initializer_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_xml_initializer_tests PRIVATE libSceXml libkernel libc)
    configure_windows_unwind(guest_xml_initializer_tests)
    add_test(NAME guest_xml_initializer COMMAND guest_xml_initializer_tests)
    add_test(NAME guest_xml_wrapper COMMAND guest_xml_initializer_tests wrapper)
    add_test(NAME guest_xml_preserved COMMAND guest_xml_initializer_tests preserved)
    set_tests_properties(guest_xml_initializer guest_xml_wrapper guest_xml_preserved PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(guest_xml_initializer guest_xml_wrapper guest_xml_preserved PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceXml>")
    endif()

    add_test_executable(guest_offline_imports_tests tests/GuestOfflineImports.cpp)
    target_include_directories(guest_offline_imports_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_offline_imports_tests PRIVATE libSceHttp libSceNpEntitlementAccess libSceRudp libSceVideoRecordingP libc)
    configure_windows_unwind(guest_offline_imports_tests)
    add_test(NAME guest_offline_imports COMMAND guest_offline_imports_tests)
    if(Python3_Interpreter_FOUND)
        add_test(NAME nid_shared_strings COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/nid/tests/test_shared_strings.py $<TARGET_FILE:nid_patcher>)
    endif()
    if(WIN32)
        set_tests_properties(guest_offline_imports PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceHttp>")
    endif()

    add_test_executable(guest_share_utility_advance_tests tests/GuestShareUtilityAdvance.cpp)
    target_include_directories(guest_share_utility_advance_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_share_utility_advance_tests PRIVATE libSceShareUtility libc)
    configure_windows_unwind(guest_share_utility_advance_tests)
    add_test(NAME guest_share_utility_advance COMMAND guest_share_utility_advance_tests)
    if(WIN32)
        set_tests_properties(guest_share_utility_advance PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceShareUtility>")
    endif()
    add_test_executable(guest_entitlements_tests tests/GuestEntitlements.cpp)
    target_include_directories(guest_entitlements_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_entitlements_tests PRIVATE libSceNpEntitlementAccess libc)
    configure_windows_unwind(guest_entitlements_tests)
    add_test(NAME guest_entitlements COMMAND guest_entitlements_tests)
    add_test(NAME guest_entitlements_missing COMMAND guest_entitlements_tests missing)
    if(WIN32)
        set_tests_properties(guest_entitlements guest_entitlements_missing PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceNpEntitlementAccess>")
    endif()

    add_test_executable(guest_signin_dialog_tests tests/GuestSigninDialog.cpp)
    target_include_directories(guest_signin_dialog_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_signin_dialog_tests PRIVATE libSceSigninDialog libc)
    configure_windows_unwind(guest_signin_dialog_tests)
    add_test(NAME guest_signin_dialog COMMAND guest_signin_dialog_tests)
    if(WIN32)
        set_tests_properties(guest_signin_dialog PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceSigninDialog>")
    endif()

    add_test_executable(guest_audiodec_cpu_tests tests/GuestAudiodecCpu.cpp)
    target_include_directories(guest_audiodec_cpu_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_audiodec_cpu_tests PRIVATE libSceAudiodecCpu libc)
    configure_windows_unwind(guest_audiodec_cpu_tests)
    add_test(NAME guest_audiodec_cpu COMMAND guest_audiodec_cpu_tests)
    if(WIN32)
        set_tests_properties(guest_audiodec_cpu PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAudiodecCpu>")
    endif()

    add_test_executable(guest_usb_storage_dialog_tests tests/GuestUsbStorageDialog.cpp)
    target_include_directories(guest_usb_storage_dialog_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_usb_storage_dialog_tests PRIVATE libSceUsbStorageDialog libSceUserService libc)
    configure_windows_unwind(guest_usb_storage_dialog_tests)
    add_test(NAME guest_usb_storage_dialog COMMAND guest_usb_storage_dialog_tests)
    if(WIN32)
        set_tests_properties(guest_usb_storage_dialog PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceUsbStorageDialog>")
    endif()

    add_test_executable(guest_game_live_streaming_tests tests/GuestGameLiveStreaming.cpp)
    target_include_directories(guest_game_live_streaming_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_game_live_streaming_tests PRIVATE libSceGameLiveStreaming libc)
    configure_windows_unwind(guest_game_live_streaming_tests)
    add_test(NAME guest_game_live_streaming COMMAND guest_game_live_streaming_tests)
    if(WIN32)
        set_tests_properties(guest_game_live_streaming PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceGameLiveStreaming>")
    endif()

    add_test_executable(guest_kernel_sys_revoke_tests tests/GuestKernelSysRevoke.cpp)
    target_include_directories(guest_kernel_sys_revoke_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_kernel_sys_revoke_tests PRIVATE libkernel_sys libkernel libc)
    configure_windows_unwind(guest_kernel_sys_revoke_tests)
    add_test(NAME guest_kernel_sys_revoke COMMAND guest_kernel_sys_revoke_tests)
    set_tests_properties(guest_kernel_sys_revoke PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(guest_kernel_sys_revoke PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libkernel_sys>")
    endif()

    add_test_executable(guest_netctl_ap_tests tests/GuestNetCtlAp.cpp)
    target_include_directories(guest_netctl_ap_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_netctl_ap_tests PRIVATE libSceNetCtlAp libc)
    configure_windows_unwind(guest_netctl_ap_tests)
    add_test(NAME guest_netctl_ap COMMAND guest_netctl_ap_tests)
    if(WIN32)
        set_tests_properties(guest_netctl_ap PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceNetCtlAp>")
    endif()

    add_test_executable(guest_netctl_ap_dialog_tests tests/GuestNetCtlApDialog.cpp)
    target_include_directories(guest_netctl_ap_dialog_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_netctl_ap_dialog_tests PRIVATE libSceNetCtlApDialog libc)
    configure_windows_unwind(guest_netctl_ap_dialog_tests)
    add_test(NAME guest_netctl_ap_dialog COMMAND guest_netctl_ap_dialog_tests)
    if(WIN32)
        set_tests_properties(guest_netctl_ap_dialog PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceNetCtlApDialog>")
    endif()

    add_test_executable(guest_np_auth_tests tests/GuestNpAuth.cpp)
    target_include_directories(guest_np_auth_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_np_auth_tests PRIVATE libSceNpAuth libc)
    configure_windows_unwind(guest_np_auth_tests)
    add_test(NAME guest_np_auth COMMAND guest_np_auth_tests)
    if(WIN32)
        set_tests_properties(guest_np_auth PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceNpAuth>")
    endif()

    add_test_executable(guest_rudp_status_tests tests/GuestRudpStatus.cpp)
    target_include_directories(guest_rudp_status_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_rudp_status_tests PRIVATE libSceRudp libc)
    configure_windows_unwind(guest_rudp_status_tests)
    add_test(NAME guest_rudp_status COMMAND guest_rudp_status_tests)
    if(WIN32)
        set_tests_properties(guest_rudp_status PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceRudp>")
    endif()

    add_test_executable(guest_rudp_context_queries_tests tests/GuestRudpContextQueries.cpp)
    target_include_directories(guest_rudp_context_queries_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_rudp_context_queries_tests PRIVATE libSceRudp libc)
    configure_windows_unwind(guest_rudp_context_queries_tests)
    add_test(NAME guest_rudp_context_queries COMMAND guest_rudp_context_queries_tests)
    if(WIN32)
        set_tests_properties(guest_rudp_context_queries PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceRudp>")
    endif()

    add_test_executable(guest_rudp_pump_tests tests/GuestRudpPump.cpp)
    target_include_directories(guest_rudp_pump_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_rudp_pump_tests PRIVATE libSceRudp libc)
    configure_windows_unwind(guest_rudp_pump_tests)
    add_test(NAME guest_rudp_pump COMMAND guest_rudp_pump_tests)
    if(WIN32)
        set_tests_properties(guest_rudp_pump PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceRudp>")
    endif()

    add_test_executable(guest_rudp_context_lifecycle_tests tests/GuestRudpContextLifecycle.cpp)
    target_include_directories(guest_rudp_context_lifecycle_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_rudp_context_lifecycle_tests PRIVATE libSceRudp libc)
    configure_windows_unwind(guest_rudp_context_lifecycle_tests)
    add_test(NAME guest_rudp_context_lifecycle COMMAND guest_rudp_context_lifecycle_tests)
    if(WIN32)
        set_tests_properties(guest_rudp_context_lifecycle PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceRudp>")
    endif()

    add_test_executable(guest_rudp_poll_tests tests/GuestRudpPoll.cpp)
    target_include_directories(guest_rudp_poll_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_rudp_poll_tests PRIVATE libSceRudp libc)
    configure_windows_unwind(guest_rudp_poll_tests)
    add_test(NAME guest_rudp_poll COMMAND guest_rudp_poll_tests)
    if(WIN32)
        set_tests_properties(guest_rudp_poll PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceRudp>")
    endif()
    add_test_executable(guest_rudp_poll_drain_tests tests/GuestRudpPollDrain.cpp prx/libkernel/Time/TimedWait.cpp)
    target_include_directories(guest_rudp_poll_drain_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_rudp_poll_drain_tests PRIVATE libSceNet libc)
    configure_windows_unwind(guest_rudp_poll_drain_tests)
    add_test(NAME guest_rudp_poll_drain COMMAND guest_rudp_poll_drain_tests)
    set_tests_properties(guest_rudp_poll_drain PROPERTIES TIMEOUT 60)
    if(WIN32)
        set_tests_properties(guest_rudp_poll_drain PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceNet>")
    endif()
    if(WIN32)
        add_test_executable(rudp_poll_wait_exception_tests tests/RudpPollWaitException.cpp
            prx/libSceRudp/Export.cpp prx/libkernel/Time/TimedWait.cpp)
        target_include_directories(rudp_poll_wait_exception_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
        target_link_libraries(rudp_poll_wait_exception_tests PRIVATE libSceNet libc)
        configure_windows_unwind(rudp_poll_wait_exception_tests)
        add_test(NAME rudp_poll_wait_exception COMMAND rudp_poll_wait_exception_tests)
        set_tests_properties(rudp_poll_wait_exception PROPERTIES TIMEOUT 30 SKIP_RETURN_CODE 77 ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()

    add_test_executable(guest_memory_pool_stats_tests tests/GuestMemoryPoolStats.cpp)
    target_include_directories(guest_memory_pool_stats_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_memory_pool_stats_tests PRIVATE libSceSsl libSceHttp2 libSceNet libkernel libc)
    configure_windows_unwind(guest_memory_pool_stats_tests)
    add_test(NAME guest_memory_pool_stats COMMAND guest_memory_pool_stats_tests)
    if(WIN32)
        set_tests_properties(guest_memory_pool_stats PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceSsl>")
    endif()

    add_test_executable(guest_kernel_sys_ksem_tests tests/GuestKernelSysKsem.cpp)
    target_compile_definitions(guest_kernel_sys_ksem_tests PRIVATE ANYPS5_KSEM_TESTING)
    target_include_directories(guest_kernel_sys_ksem_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_kernel_sys_ksem_tests PRIVATE libkernel_sys libkernel libc)
    configure_windows_unwind(guest_kernel_sys_ksem_tests)
    add_test(NAME guest_kernel_sys_ksem COMMAND guest_kernel_sys_ksem_tests)
    set_tests_properties(guest_kernel_sys_ksem PROPERTIES TIMEOUT 30)
    if(WIN32)
        set_tests_properties(guest_kernel_sys_ksem PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libkernel_sys>")
    endif()

    add_test_executable(guest_system_service_unknown_returns_tests tests/GuestSystemServiceUnknownReturns.cpp)
    target_include_directories(guest_system_service_unknown_returns_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_system_service_unknown_returns_tests PRIVATE libSceSystemService libc)
    configure_windows_unwind(guest_system_service_unknown_returns_tests)
    add_test(NAME guest_system_service_unknown_returns COMMAND guest_system_service_unknown_returns_tests)
    if(WIN32)
        set_tests_properties(guest_system_service_unknown_returns PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceSystemService>")
    endif()
    add_test_executable(guest_system_gesture_tests tests/GuestSystemGesture.cpp)
    target_include_directories(guest_system_gesture_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_system_gesture_tests PRIVATE libSceSystemGesture libc)
    configure_windows_unwind(guest_system_gesture_tests)
    add_test(NAME guest_system_gesture COMMAND guest_system_gesture_tests)
    if(WIN32)
        set_tests_properties(guest_system_gesture PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceSystemGesture>")
    endif()

    if(UNIX AND (CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64)$" OR CMAKE_OSX_ARCHITECTURES STREQUAL "x86_64"))
        add_subdirectory(tests/register_context)
    endif()

    add_test_executable(guest_savedata_progress_tests tests/GuestSaveDataProgress.cpp)
    target_include_directories(guest_savedata_progress_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_savedata_progress_tests PRIVATE libSceSaveData.native)
    configure_windows_unwind(guest_savedata_progress_tests)
    add_test(NAME guest_savedata_progress COMMAND guest_savedata_progress_tests)
    if(MINGW)
        target_compile_options(guest_savedata_progress_tests PRIVATE -fasynchronous-unwind-tables)
    endif()
    if(WIN32)
        set_tests_properties(guest_savedata_progress PROPERTIES
            ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceSaveData.native>")
    endif()

    add_test_executable(guest_savedata_required_blocks_tests tests/GuestSaveDataRequiredBlocks.cpp)
    target_include_directories(guest_savedata_required_blocks_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_savedata_required_blocks_tests PRIVATE libSceSaveData libc)
    configure_windows_unwind(guest_savedata_required_blocks_tests)
    add_test(NAME guest_savedata_required_blocks COMMAND guest_savedata_required_blocks_tests)
    if(WIN32)
        set_tests_properties(guest_savedata_required_blocks PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>;PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceSaveData>")
    endif()

    add_test_executable(guest_kernel_sys_mqueue_tests tests/GuestKernelSysMqueue.cpp)
    target_include_directories(guest_kernel_sys_mqueue_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_definitions(guest_kernel_sys_mqueue_tests PRIVATE APS5_MQUEUE_TESTING)
    target_link_libraries(guest_kernel_sys_mqueue_tests PRIVATE libkernel_sys libkernel libc)
    configure_windows_unwind(guest_kernel_sys_mqueue_tests)
    add_test(NAME guest_kernel_sys_mqueue COMMAND guest_kernel_sys_mqueue_tests)
    set_tests_properties(guest_kernel_sys_mqueue PROPERTIES TIMEOUT 30)
    if(WIN32)
        set_tests_properties(guest_kernel_sys_mqueue PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libkernel_sys>")
    endif()

    add_test_executable(savedata_memory_metadata_tests tests/SaveDataMemoryMetadata.cpp)
    target_include_directories(savedata_memory_metadata_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(savedata_memory_metadata_tests PRIVATE libSceSaveData.native)
    configure_windows_unwind(savedata_memory_metadata_tests)
    add_test(NAME savedata_memory_metadata COMMAND savedata_memory_metadata_tests)
    if(MINGW)
        target_compile_options(savedata_memory_metadata_tests PRIVATE -fasynchronous-unwind-tables)
    endif()
    if(WIN32)
        set_tests_properties(savedata_memory_metadata PROPERTIES
            ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceSaveData.native>")
    endif()
    add_test_executable(savedata_memory_growth_tests tests/SaveDataMemoryGrowth.cpp)
    target_include_directories(savedata_memory_growth_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(savedata_memory_growth_tests PRIVATE libSceSaveData.native)
    configure_windows_unwind(savedata_memory_growth_tests)
    if(MINGW)
        target_compile_options(savedata_memory_growth_tests PRIVATE -fasynchronous-unwind-tables)
    endif()
    add_test(NAME savedata_memory_growth COMMAND savedata_memory_growth_tests)
    add_test(NAME savedata_memory_growth_read_failure COMMAND savedata_memory_growth_tests read-failure)
    set_tests_properties(savedata_memory_growth_read_failure PROPERTIES SKIP_RETURN_CODE 77)
    if(WIN32)
        set_tests_properties(savedata_memory_growth savedata_memory_growth_read_failure PROPERTIES
            ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceSaveData.native>")
        add_test_executable(savedata_memory_host_write_tests tests/SaveDataMemoryHostWrite.cpp)
        target_include_directories(savedata_memory_host_write_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
        target_link_libraries(savedata_memory_host_write_tests PRIVATE libSceSaveData.native libkernel libc)
        configure_windows_unwind(savedata_memory_host_write_tests)
        add_test(NAME savedata_memory_host_write COMMAND savedata_memory_host_write_tests)
        set_tests_properties(savedata_memory_host_write PROPERTIES TIMEOUT 20
            ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceSaveData.native>")
    endif()
    add_test_executable(savedata_memory_journal_tests tests/SaveDataMemoryJournal.cpp)
    target_include_directories(savedata_memory_journal_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(savedata_memory_journal_tests PRIVATE libSceSaveData.native)
    configure_windows_unwind(savedata_memory_journal_tests)
    if(MINGW)
        target_compile_options(savedata_memory_journal_tests PRIVATE -fasynchronous-unwind-tables)
    endif()
    add_test(NAME savedata_memory_journal COMMAND savedata_memory_journal_tests)
    if(WIN32)
        set_tests_properties(savedata_memory_journal PROPERTIES
            ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceSaveData.native>")
    endif()
    add_test_executable(guest_json_reader_equivalence_tests tests/GuestJsonReaderEquivalence.cpp)
    target_include_directories(guest_json_reader_equivalence_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_json_reader_equivalence_tests PRIVATE libSceJson2 libc)
    configure_windows_unwind(guest_json_reader_equivalence_tests)
    add_test(NAME guest_json_reader_equivalence COMMAND guest_json_reader_equivalence_tests)
    set_tests_properties(guest_json_reader_equivalence PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(guest_json_reader_equivalence PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceJson2>")
    endif()

    add_library(host_thread_local_test_library SHARED tests/HostThreadLocalLibrary.cpp)
    set_target_properties(host_thread_local_test_library PROPERTIES RUNTIME_OUTPUT_DIRECTORY "$<1:${ANYPS5_TEST_OUTPUT_DIRECTORY}>")
    target_include_directories(host_thread_local_test_library PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test_executable(host_thread_local_tests tests/HostThreadLocal.cpp)
    target_link_libraries(host_thread_local_tests PRIVATE host_thread_local_test_library)
    if(MINGW)
        target_compile_options(host_thread_local_test_library PRIVATE -fasynchronous-unwind-tables)
        target_compile_options(host_thread_local_tests PRIVATE -fasynchronous-unwind-tables)
    endif()
    add_test(NAME host_thread_local COMMAND host_thread_local_tests)
    set_tests_properties(host_thread_local PROPERTIES TIMEOUT 15)
    add_test_executable(host_thread_mxcsr_tests tests/HostThreadMxcsr.cpp)
    target_include_directories(host_thread_mxcsr_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(host_thread_mxcsr_tests PRIVATE libc)
    add_test(NAME host_thread_mxcsr COMMAND host_thread_mxcsr_tests)
    if(WIN32)
        set_tests_properties(host_thread_mxcsr PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    if(MINGW)
        add_test(NAME prx_thread_local_destructors COMMAND ${CMAKE_COMMAND} -DNM=${CMAKE_NM} -DOBJDUMP=${CMAKE_OBJDUMP}
            -DMODULES=$<TARGET_FILE_DIR:libc> -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/ThreadLocalDestructors.cmake)
        set_tests_properties(prx_thread_local_destructors PROPERTIES TIMEOUT 300)
        foreach(shard RANGE 0 3)
            if(shard EQUAL 0)
                set(thread_local_destructors_test_name test_thread_local_destructors)
            else()
                set(thread_local_destructors_test_name test_thread_local_destructors_shard_${shard})
            endif()
            add_test(NAME ${thread_local_destructors_test_name} COMMAND ${CMAKE_COMMAND} -DNM=${CMAKE_NM} -DOBJDUMP=${CMAKE_OBJDUMP}
                -DPATTERN=*.exe -DSHARD=${shard} -DSHARDS=4 -DMODULES=$<1:${ANYPS5_TEST_OUTPUT_DIRECTORY}>
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/ThreadLocalDestructors.cmake)
            set_tests_properties(${thread_local_destructors_test_name} PROPERTIES TIMEOUT 300)
        endforeach()
        add_test(NAME thread_local_destructors_unusable_nm COMMAND ${CMAKE_COMMAND} -DNM=${CMAKE_CURRENT_BINARY_DIR}/missing/nm
            -DOBJDUMP=${CMAKE_OBJDUMP} -DPATTERN=ThreadLocalDestructors.cmake -DMODULES=${CMAKE_CURRENT_SOURCE_DIR}/tests
            -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/ThreadLocalDestructors.cmake)
        set_tests_properties(thread_local_destructors_unusable_nm PROPERTIES WILL_FAIL TRUE TIMEOUT 30)
    endif()

    add_test_executable(guest_np_cpp_web_api_catalog_leaderboards_tests tests/GuestNpCppWebApiCatalogLeaderboards.cpp)
    target_include_directories(guest_np_cpp_web_api_catalog_leaderboards_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_np_cpp_web_api_catalog_leaderboards_tests PRIVATE libSceNpCppWebApi libc)
    configure_windows_unwind(guest_np_cpp_web_api_catalog_leaderboards_tests)
    add_test(NAME guest_np_cpp_web_api_catalog_leaderboards COMMAND guest_np_cpp_web_api_catalog_leaderboards_tests)
    if(WIN32)
        set_tests_properties(guest_np_cpp_web_api_catalog_leaderboards PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceNpCppWebApi>")
    endif()

    add_test_executable(guest_np_cpp_web_api_intrusive_ptr_tests tests/GuestNpCppWebApiIntrusivePtr.cpp)
    target_include_directories(guest_np_cpp_web_api_intrusive_ptr_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_np_cpp_web_api_intrusive_ptr_tests PRIVATE libSceNpCppWebApi libc libkernel)
    configure_windows_unwind(guest_np_cpp_web_api_intrusive_ptr_tests)
    add_test(NAME guest_np_cpp_web_api_intrusive_ptr COMMAND guest_np_cpp_web_api_intrusive_ptr_tests)
    if(WIN32)
        set_tests_properties(guest_np_cpp_web_api_intrusive_ptr PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceNpCppWebApi>;PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>;PATH=path_list_prepend:$<TARGET_FILE_DIR:libkernel>")
    endif()

    add_test_executable(guest_np_cpp_web_api_friends_tests tests/GuestNpCppWebApiFriends.cpp)
    target_include_directories(guest_np_cpp_web_api_friends_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_np_cpp_web_api_friends_tests PRIVATE libSceNpCppWebApi libc)
    configure_windows_unwind(guest_np_cpp_web_api_friends_tests)
    add_test(NAME guest_np_cpp_web_api_friends COMMAND guest_np_cpp_web_api_friends_tests)
    if(WIN32)
        set_tests_properties(guest_np_cpp_web_api_friends PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceNpCppWebApi>")
    endif()

    add_test_executable(guest_np_cpp_web_api_transaction_base_tests tests/GuestNpCppWebApiTransactionBase.cpp)
    target_include_directories(guest_np_cpp_web_api_transaction_base_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_np_cpp_web_api_transaction_base_tests PRIVATE libSceNpCppWebApi libc)
    configure_windows_unwind(guest_np_cpp_web_api_transaction_base_tests)
    add_test(NAME guest_np_cpp_web_api_transaction_base COMMAND guest_np_cpp_web_api_transaction_base_tests)
    if(WIN32)
        set_tests_properties(guest_np_cpp_web_api_transaction_base PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceNpCppWebApi>;PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()

    add_test_executable(guest_np_cpp_web_api_signed_out_tests tests/GuestNpCppWebApiSignedOut.cpp)
    target_include_directories(guest_np_cpp_web_api_signed_out_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_np_cpp_web_api_signed_out_tests PRIVATE libSceNpCppWebApi libc libkernel)
    configure_windows_unwind(guest_np_cpp_web_api_signed_out_tests)
    add_test(NAME guest_np_cpp_web_api_signed_out COMMAND guest_np_cpp_web_api_signed_out_tests)
    if(WIN32)
        set_tests_properties(guest_np_cpp_web_api_signed_out PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceNpCppWebApi>;PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>;PATH=path_list_prepend:$<TARGET_FILE_DIR:libkernel>")
    endif()

    add_test_executable(guest_np_cpp_web_api_offline_tests tests/GuestNpCppWebApiOffline.cpp)
    target_include_directories(guest_np_cpp_web_api_offline_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_np_cpp_web_api_offline_tests PRIVATE libSceNpCppWebApi libc libkernel)
    configure_windows_unwind(guest_np_cpp_web_api_offline_tests)
    add_test(NAME guest_np_cpp_web_api_offline COMMAND guest_np_cpp_web_api_offline_tests)
    if(WIN32)
        set_tests_properties(guest_np_cpp_web_api_offline PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceNpCppWebApi>;PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>;PATH=path_list_prepend:$<TARGET_FILE_DIR:libkernel>")
    endif()

    add_test_executable(guest_np_cpp_web_api_matches_tests tests/GuestNpCppWebApiMatches.cpp)
    target_include_directories(guest_np_cpp_web_api_matches_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_np_cpp_web_api_matches_tests PRIVATE libSceNpCppWebApi libc)
    configure_windows_unwind(guest_np_cpp_web_api_matches_tests)
    add_test(NAME guest_np_cpp_web_api_matches COMMAND guest_np_cpp_web_api_matches_tests)
    if(WIN32)
        set_tests_properties(guest_np_cpp_web_api_matches PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceNpCppWebApi>")
    endif()

    add_test_executable(savedata_native_write_replacement_tests tests/SaveDataWriteReplacement.cpp)
    target_include_directories(savedata_native_write_replacement_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(savedata_native_write_replacement_tests PRIVATE libSceSaveData.native)
    configure_windows_unwind(savedata_native_write_replacement_tests)
    add_test(NAME savedata_native_write_replacement COMMAND savedata_native_write_replacement_tests)

    add_test_executable(savedata_replace_file_failure_tests tests/SaveDataFileWriteFailure.cpp)
    target_include_directories(savedata_replace_file_failure_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    configure_windows_unwind(savedata_replace_file_failure_tests)
    add_test(NAME savedata_replace_file_failure COMMAND savedata_replace_file_failure_tests)

    add_test_executable(guest_kernel_sys_ktimer_tests tests/GuestKernelSysKtimer.cpp)
    target_include_directories(guest_kernel_sys_ktimer_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_kernel_sys_ktimer_tests PRIVATE libkernel_sys libkernel libc)
    configure_windows_unwind(guest_kernel_sys_ktimer_tests)
    add_test(NAME guest_kernel_sys_ktimer COMMAND guest_kernel_sys_ktimer_tests)
    set_tests_properties(guest_kernel_sys_ktimer PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(guest_kernel_sys_ktimer PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libkernel_sys>")
    endif()

    add_test_executable(guest_kernel_sys_ktimer_exit_tests tests/GuestKernelSysKtimerExit.cpp)
    target_include_directories(guest_kernel_sys_ktimer_exit_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_kernel_sys_ktimer_exit_tests PRIVATE libkernel_sys libkernel libc)
    configure_windows_unwind(guest_kernel_sys_ktimer_exit_tests)
    foreach(mode armed deleted)
        add_test(NAME guest_kernel_sys_ktimer_exit_${mode} COMMAND guest_kernel_sys_ktimer_exit_tests ${mode})
        set_tests_properties(guest_kernel_sys_ktimer_exit_${mode} PROPERTIES TIMEOUT 10)
        if(WIN32)
            set_tests_properties(guest_kernel_sys_ktimer_exit_${mode} PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libkernel_sys>")
        endif()
    endforeach()

    add_test_executable(guest_kernel_timer_gettime_bounds_tests tests/GuestKernelTimerGettimeBounds.cpp)
    target_include_directories(guest_kernel_timer_gettime_bounds_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_kernel_timer_gettime_bounds_tests PRIVATE libkernel_sys libkernel libc)
    configure_windows_unwind(guest_kernel_timer_gettime_bounds_tests)
    add_test(NAME guest_kernel_timer_gettime_bounds COMMAND guest_kernel_timer_gettime_bounds_tests)
    set_tests_properties(guest_kernel_timer_gettime_bounds PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(guest_kernel_timer_gettime_bounds PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libkernel_sys>")
    endif()

    add_test_executable(guest_crt_tests tests/GuestCrt.cpp)
    target_include_directories(guest_crt_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_crt_tests PRIVATE libSceAmpr libc)
    configure_windows_unwind(guest_crt_tests)
    add_test(NAME guest_crt COMMAND guest_crt_tests)
    if(WIN32)
        set_tests_properties(guest_crt PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAmpr>")
    endif()

    if(MINGW)
        target_compile_options(savedata_native_write_replacement_tests PRIVATE -fasynchronous-unwind-tables)
        target_compile_options(savedata_replace_file_failure_tests PRIVATE -fasynchronous-unwind-tables)
    endif()
    if(WIN32)
        set_tests_properties(savedata_native_write_replacement PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceSaveData.native>")
    endif()

    add_test_executable(guest_kernel_sys_aio_tests tests/GuestKernelSysAio.cpp)
    target_include_directories(guest_kernel_sys_aio_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_kernel_sys_aio_tests PRIVATE libkernel_sys libkernel libc)
    configure_windows_unwind(guest_kernel_sys_aio_tests)
    add_test(NAME guest_kernel_sys_aio COMMAND guest_kernel_sys_aio_tests)
    set_tests_properties(guest_kernel_sys_aio PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(guest_kernel_sys_aio PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libkernel_sys>")
    endif()

    add_test_executable(guest_kernel_sys_cpuset_tests tests/GuestKernelSysCpuset.cpp)
    target_include_directories(guest_kernel_sys_cpuset_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_kernel_sys_cpuset_tests PRIVATE libkernel libc)
    configure_windows_unwind(guest_kernel_sys_cpuset_tests)
    add_test(NAME guest_kernel_sys_cpuset COMMAND guest_kernel_sys_cpuset_tests)
    set_tests_properties(guest_kernel_sys_cpuset PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(guest_kernel_sys_cpuset PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libkernel>")
    endif()

    add_test_executable(guest_kernel_process_exports_tests NO_RUNTIME_DLL_STAGING tests/GuestKernelProcessExports.cpp)
    target_include_directories(guest_kernel_process_exports_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_kernel_process_exports_tests PRIVATE ${CMAKE_DL_LIBS})
    configure_host_test_executable(guest_kernel_process_exports_tests)
    add_custom_target(guest_kernel_process_exports_libraries DEPENDS libkernel ${PATCHED_DIR}/libkernel.prx ${LIBC_PATCHED})
    add_dependencies(guest_kernel_process_exports_tests guest_kernel_process_exports_libraries)
    add_test(NAME guest_kernel_process_exports COMMAND guest_kernel_process_exports_tests ${UNPATCHED_DIR} unpatched)
    add_test(NAME guest_kernel_process_exports_patched COMMAND guest_kernel_process_exports_tests ${PATCHED_DIR} patched)
    set_tests_properties(guest_kernel_process_exports guest_kernel_process_exports_patched PROPERTIES TIMEOUT 20)
    if(WIN32)
        set(processExportsUnpatchedPath "PATH=path_list_prepend:${UNPATCHED_DIR}")
        set(processExportsPatchedPath "PATH=path_list_prepend:${PATCHED_DIR}")
        if(MINGW)
            get_filename_component(processExportsRuntimeDirectory "${CMAKE_CXX_COMPILER}" DIRECTORY)
            list(APPEND processExportsUnpatchedPath "PATH=path_list_prepend:${processExportsRuntimeDirectory}")
            list(APPEND processExportsPatchedPath "PATH=path_list_prepend:${processExportsRuntimeDirectory}")
        endif()
        set_tests_properties(guest_kernel_process_exports PROPERTIES ENVIRONMENT_MODIFICATION "${processExportsUnpatchedPath}")
        set_tests_properties(guest_kernel_process_exports_patched PROPERTIES ENVIRONMENT_MODIFICATION "${processExportsPatchedPath}")
    endif()

    add_test_executable(guest_posix_random_tests tests/GuestPosixRandom.cpp)
    target_include_directories(guest_posix_random_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_posix_random_tests PRIVATE libScePosixForWebKit)
    configure_windows_unwind(guest_posix_random_tests)
    add_test(NAME guest_posix_random COMMAND guest_posix_random_tests)
    if(WIN32)
        set_tests_properties(guest_posix_random PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libScePosixForWebKit>")
    endif()

    add_subdirectory(tests/floating_prefix)

    add_test_executable(MemoryPoolTest
        tests/MemoryPoolTest.cpp
        prx/libkernel/DirectMemory/MemoryPool.cpp
    )
    target_include_directories(MemoryPoolTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    if(MINGW)
        target_compile_options(MemoryPoolTest PRIVATE -fasynchronous-unwind-tables)
    endif()
    add_test(NAME MemoryPoolTest COMMAND MemoryPoolTest)

    add_test_executable(guest_kernel_sys_swapcontext_tests tests/GuestKernelSysSwapcontext.cpp)
    target_include_directories(guest_kernel_sys_swapcontext_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_options(guest_kernel_sys_swapcontext_tests PRIVATE -fno-omit-frame-pointer)
    target_link_libraries(guest_kernel_sys_swapcontext_tests PRIVATE libkernel_sys libSceLibcInternal libkernel libc)
    configure_windows_unwind(guest_kernel_sys_swapcontext_tests)
    add_test(NAME guest_kernel_sys_swapcontext COMMAND guest_kernel_sys_swapcontext_tests)
    set_tests_properties(guest_kernel_sys_swapcontext PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(guest_kernel_sys_swapcontext PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libkernel_sys>")
    endif()

    add_test_executable(guest_kernel_sys_development_mode_tests tests/GuestKernelSysDevelopmentMode.cpp)
    target_include_directories(guest_kernel_sys_development_mode_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_kernel_sys_development_mode_tests PRIVATE libkernel_sys libkernel libc)
    configure_windows_unwind(guest_kernel_sys_development_mode_tests)
    add_test(NAME guest_kernel_sys_development_mode COMMAND guest_kernel_sys_development_mode_tests)
    set_tests_properties(guest_kernel_sys_development_mode PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(guest_kernel_sys_development_mode PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libkernel_sys>")
    endif()

    add_test_executable(guest_acm_tests tests/GuestAcm.cpp)
    target_include_directories(guest_acm_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_acm_tests PRIVATE libSceAcm libc)
    configure_windows_unwind(guest_acm_tests)
    add_test(NAME guest_acm COMMAND guest_acm_tests)
    if(WIN32)
        set_tests_properties(guest_acm PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAcm>")
    endif()

    add_test_executable(guest_bemp2sys_decoder_release_tests tests/GuestBemp2sysDecoderRelease.cpp)
    target_include_directories(guest_bemp2sys_decoder_release_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_bemp2sys_decoder_release_tests PRIVATE libSceBemp2sys libc)
    configure_windows_unwind(guest_bemp2sys_decoder_release_tests)
    add_test(NAME guest_bemp2sys_decoder_release COMMAND guest_bemp2sys_decoder_release_tests)
    if(WIN32)
        set_tests_properties(guest_bemp2sys_decoder_release PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceBemp2sys>")
    endif()
    add_test_executable(guest_gnm_neo_embedded_tests tests/GuestGnmNeoEmbedded.cpp)
    target_include_directories(guest_gnm_neo_embedded_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_gnm_neo_embedded_tests PRIVATE libSceGnmDriverForNeoMode libc)
    configure_windows_unwind(guest_gnm_neo_embedded_tests)
    add_test(NAME guest_gnm_neo_embedded COMMAND guest_gnm_neo_embedded_tests)
    if(WIN32)
        set_tests_properties(guest_gnm_neo_embedded PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceGnmDriverForNeoMode>")
    endif()

    add_test_executable(guest_np_game_intent_tests tests/GuestNpGameIntent.cpp)
    target_include_directories(guest_np_game_intent_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_np_game_intent_tests PRIVATE libSceNpGameIntent libc)
    configure_windows_unwind(guest_np_game_intent_tests)
    add_test(NAME guest_np_game_intent COMMAND guest_np_game_intent_tests)
    if(WIN32)
        set_tests_properties(guest_np_game_intent PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceNpGameIntent>")
    endif()

    add_test_executable(guest_sdma_tests tests/GuestSdma.cpp)
    target_include_directories(guest_sdma_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_sdma_tests PRIVATE libSceSdma libc)
    configure_windows_unwind(guest_sdma_tests)
    add_test(NAME guest_sdma COMMAND guest_sdma_tests)
    if(WIN32)
        set_tests_properties(guest_sdma PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceSdma>")
    endif()

    add_test_executable(guest_gnm_neo_shaders_tests tests/GuestGnmNeoShaders.cpp)
    target_include_directories(guest_gnm_neo_shaders_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_gnm_neo_shaders_tests PRIVATE libSceGnmDriverForNeoMode libc)
    configure_windows_unwind(guest_gnm_neo_shaders_tests)
    add_test(NAME guest_gnm_neo_shaders COMMAND guest_gnm_neo_shaders_tests)
    if(WIN32)
        set_tests_properties(guest_gnm_neo_shaders PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceGnmDriverForNeoMode>")
    endif()

    add_test_executable(guest_agc_driver_unknown_tests tests/GuestAgcDriverUnknown.cpp)
    target_include_directories(guest_agc_driver_unknown_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_agc_driver_unknown_tests PRIVATE libSceAgcDriver libc)
    configure_windows_unwind(guest_agc_driver_unknown_tests)
    add_test(NAME guest_agc_driver_unknown COMMAND guest_agc_driver_unknown_tests)
    if(WIN32)
        set_tests_properties(guest_agc_driver_unknown PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAgcDriver>")
    endif()

    add_test_executable(guest_gnm_neo_default_state_tests tests/GuestGnmNeoDefaultState.cpp)
    target_include_directories(guest_gnm_neo_default_state_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_gnm_neo_default_state_tests PRIVATE libSceGnmDriverForNeoMode libc)
    configure_windows_unwind(guest_gnm_neo_default_state_tests)
    add_test(NAME guest_gnm_neo_default_state COMMAND guest_gnm_neo_default_state_tests)
    if(WIN32)
        set_tests_properties(guest_gnm_neo_default_state PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceGnmDriverForNeoMode>")
    endif()
    add_test_executable(guest_division_prx_abi_tests tests/GuestDivisionPrxAbi.cpp nid/src/NidCompute.cpp nid/src/Sha1.cpp)
    target_include_directories(guest_division_prx_abi_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/nid/include)
    configure_host_test_executable(guest_division_prx_abi_tests)
    target_link_libraries(guest_division_prx_abi_tests PRIVATE ${CMAKE_DL_LIBS})
    add_custom_target(guest_division_prx_library DEPENDS ${LIBC_PATCHED})
    add_dependencies(guest_division_prx_abi_tests guest_division_prx_library)
    file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/guest_division_prx_abi")
    add_test(NAME guest_division_prx_abi COMMAND guest_division_prx_abi_tests $<TARGET_FILE:libc> ${PATCHED_DIR}/libc.prx
        WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/guest_division_prx_abi")
    set_tests_properties(guest_division_prx_abi PROPERTIES TIMEOUT 20)

endif()

include(prx/libfreetype/NewGlyph.cmake)
include(prx/libSceFreeType/CurveBounds.cmake)
include(prx/libSceFreeType/LibraryObject.cmake)
target_sources(libwebrtc PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/prx/libwebrtc/src/FileWrapper.cpp)

if(BUILD_TESTING)
    add_test_executable(guest_webrtc_file_wrapper_tests ${CMAKE_CURRENT_SOURCE_DIR}/tests/GuestWebrtcFileWrapper.cpp)
    target_include_directories(guest_webrtc_file_wrapper_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_webrtc_file_wrapper_tests PRIVATE libwebrtc libc)
    configure_windows_unwind(guest_webrtc_file_wrapper_tests)
    add_test(NAME guest_webrtc_file_wrapper COMMAND guest_webrtc_file_wrapper_tests)
    set_tests_properties(guest_webrtc_file_wrapper PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(guest_webrtc_file_wrapper PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libwebrtc>")
    endif()
    add_test_executable(guest_np_partner_subscription_tests ${CMAKE_CURRENT_SOURCE_DIR}/tests/GuestNpPartnerSubscription.cpp)
    target_include_directories(guest_np_partner_subscription_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_np_partner_subscription_tests PRIVATE libSceNpPartnerSubscription libc)
    configure_windows_unwind(guest_np_partner_subscription_tests)
    add_test(NAME guest_np_partner_subscription COMMAND guest_np_partner_subscription_tests)
    set_tests_properties(guest_np_partner_subscription PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(guest_np_partner_subscription PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceNpPartnerSubscription>")
    endif()

    add_test_executable(guest_front_panel_display_tests ${CMAKE_CURRENT_SOURCE_DIR}/tests/GuestFrontPanelDisplay.cpp)
    target_include_directories(guest_front_panel_display_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_front_panel_display_tests PRIVATE libSceFrontPanelDisplay libc)
    configure_windows_unwind(guest_front_panel_display_tests)
    add_test(NAME guest_front_panel_display COMMAND guest_front_panel_display_tests)
    set_tests_properties(guest_front_panel_display PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(guest_front_panel_display PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceFrontPanelDisplay>")
    endif()

    add_test_executable(guest_app_checker_tests ${CMAKE_CURRENT_SOURCE_DIR}/tests/GuestAppChecker.cpp)
    target_include_directories(guest_app_checker_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_app_checker_tests PRIVATE libSceAppChecker libc)
    configure_windows_unwind(guest_app_checker_tests)
    add_test(NAME guest_app_checker COMMAND guest_app_checker_tests)
    set_tests_properties(guest_app_checker PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(guest_app_checker PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceAppChecker>")
    endif()

    add_test_executable(guest_hub_app_util_tests ${CMAKE_CURRENT_SOURCE_DIR}/tests/GuestHubAppUtil.cpp)
    target_include_directories(guest_hub_app_util_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(guest_hub_app_util_tests PRIVATE libSceHubAppUtil libc)
    configure_windows_unwind(guest_hub_app_util_tests)
    add_test(NAME guest_hub_app_util COMMAND guest_hub_app_util_tests live)
    set_tests_properties(guest_hub_app_util PROPERTIES TIMEOUT 20 PASS_REGULAR_EXPRESSION "\\[PPRBUG-22821\\] sceHubAppUtilDeeplinkToLiveDetailView\\(\\) is not available\\.")
    add_test(NAME guest_hub_app_util_ps_subscriptions COMMAND guest_hub_app_util_tests subscriptions)
    set_tests_properties(guest_hub_app_util_ps_subscriptions PROPERTIES TIMEOUT 20 PASS_REGULAR_EXPRESSION "\\[PPRBUG-22821\\] sceHubAppUtilDeeplinkToPSSubscriptions\\(\\) is not available\\.")
    add_test(NAME guest_hub_app_util_installation_status COMMAND guest_hub_app_util_tests status)
    set_tests_properties(guest_hub_app_util_installation_status PROPERTIES TIMEOUT 20 PASS_REGULAR_EXPRESSION "\\[PPRBUG-22821\\] sceHubAppUtilGetInstallationStatus\\(\\) is not available\\.")
    if(WIN32)
        set_tests_properties(guest_hub_app_util guest_hub_app_util_ps_subscriptions guest_hub_app_util_installation_status PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libSceHubAppUtil>")
    endif()
endif()

if(BUILD_TESTING)
    add_test_executable(dns_override_parser_tests ${LIBS_INCLUDE_DIR}/tests/DnsOverrideParser.cpp
        ${LIBS_INCLUDE_DIR}/common/DnsOverride.cpp)
    target_include_directories(dns_override_parser_tests PRIVATE ${LIBS_INCLUDE_DIR})
    configure_host_test_executable(dns_override_parser_tests)
    add_test(NAME dns_override_parser COMMAND dns_override_parser_tests)
    set_tests_properties(dns_override_parser PROPERTIES TIMEOUT 20)
endif()

if(BUILD_TESTING)
    add_test_executable(dns_override_lookup_tests ${LIBS_INCLUDE_DIR}/tests/DnsOverrideLookup.cpp
        ${LIBS_INCLUDE_DIR}/common/DnsOverride.cpp)
    target_include_directories(dns_override_lookup_tests PRIVATE ${LIBS_INCLUDE_DIR})
    configure_host_test_executable(dns_override_lookup_tests)
    add_test(NAME dns_override_lookup COMMAND dns_override_lookup_tests)
    set_tests_properties(dns_override_lookup PROPERTIES TIMEOUT 20)
endif()
