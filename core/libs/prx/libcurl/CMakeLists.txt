include(ExternalProject)

get_filename_component(curlRepositoryRoot "${CMAKE_CURRENT_SOURCE_DIR}/../../../.." ABSOLUTE)
set(curlSourceDir ${curlRepositoryRoot}/3rdparty/curl)
set(curlBackendDir ${CMAKE_CURRENT_BINARY_DIR}/backend)
set(curlBackendArchive ${curlBackendDir}/lib/libcurl.a)

if(NOT TARGET mbedtls OR NOT TARGET mbedx509 OR NOT TARGET mbedcrypto OR NOT TARGET nghttp2_static)
    message(FATAL_ERROR "libcurl requires the bundled libSceSsl and libSceHttp2 backend targets")
endif()

get_target_property(curlMbedDefinitions mbedtls INTERFACE_COMPILE_DEFINITIONS)
if(NOT curlMbedDefinitions)
    set(curlMbedDefinitions "")
endif()
get_target_property(curlNgBinaryDir nghttp2_static BINARY_DIR)
set(curlProjectSetup "include([=[${curlRepositoryRoot}/cmake/FloatContraction.cmake]=])\ninclude([=[${CMAKE_CURRENT_SOURCE_DIR}/src/SocketBackend.cmake]=])\ninclude([=[${CMAKE_CURRENT_SOURCE_DIR}/src/FileBackend.cmake]=])\n")
if(DEFINED CMAKE_C_COMPILER_LAUNCHER)
    file(CONFIGURE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/CompilerLauncher.cmake
        CONTENT "set(CMAKE_C_COMPILER_LAUNCHER [=[@CMAKE_C_COMPILER_LAUNCHER@]=])\n" @ONLY)
    string(APPEND curlProjectSetup "include([=[${CMAKE_CURRENT_BINARY_DIR}/CompilerLauncher.cmake]=])\n")
endif()
string(APPEND curlProjectSetup "include([=[${CMAKE_CURRENT_SOURCE_DIR}/src/TlsBackend.cmake]=])\n")
set(curlEnvironmentDefinitions "")
if(NOT WIN32)
    set(curlEnvironmentDefinitions "add_compile_definitions(getenv=CurlGuestGetenv_nid_no_patch)\n")
endif()
file(GENERATE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/BackendOptions.cmake CONTENT
    "${curlProjectSetup}${curlEnvironmentDefinitions}add_compile_definitions([=[${curlMbedDefinitions}]=] MBEDTLS_ALLOW_PRIVATE_ACCESS NGHTTP2_STATICLIB curl_strequal=host_curl_strequal curl_strnequal=host_curl_strnequal curl_slist_append=host_curl_slist_append curl_slist_free_all=host_curl_slist_free_all curl_easy_escape=host_curl_easy_escape curl_escape=host_curl_escape curl_unescape=host_curl_unescape curl_easy_unescape=host_curl_easy_unescape curl_free=host_curl_free)\ninclude_directories([=[${curlNgBinaryDir}/includes]=])\nset(CMAKE_POSITION_INDEPENDENT_CODE ON)\nif(CMAKE_C_COMPILER_ID MATCHES \"GNU|Clang\")\n    string(APPEND CMAKE_C_FLAGS \" -Wno-error=incompatible-pointer-types -Wno-error=int-conversion -Wno-error=implicit-function-declaration\")\nendif()\n")

set(curlBackendOptions
    -DCMAKE_C_COMPILER:FILEPATH=${CMAKE_C_COMPILER}
    -DCMAKE_MAKE_PROGRAM:FILEPATH=${CMAKE_MAKE_PROGRAM}
    -DCMAKE_BUILD_TYPE:STRING=${CMAKE_BUILD_TYPE}
    -DCMAKE_DEBUG_POSTFIX:STRING=
    -DCMAKE_PROJECT_CURL_INCLUDE:FILEPATH=${CMAKE_CURRENT_BINARY_DIR}/BackendOptions.cmake
    -DCMAKE_POLICY_VERSION_MINIMUM:STRING=3.5
    -DBUILD_SHARED_LIBS:BOOL=OFF
    -DBUILD_CURL_EXE:BOOL=OFF
    -DBUILD_TESTING:BOOL=OFF
    -DCURL_ENABLE_EXPORT_TARGET:BOOL=OFF
    -DCURL_USE_MBEDTLS:BOOL=ON
    -DMBEDTLS_INCLUDE_DIRS:PATH=${curlRepositoryRoot}/3rdparty/mbedtls/include
    -DMBEDTLS_LIBRARY:FILEPATH=$<TARGET_FILE:mbedtls>
    -DMBEDX509_LIBRARY:FILEPATH=$<TARGET_FILE:mbedx509>
    -DMBEDCRYPTO_LIBRARY:FILEPATH=$<TARGET_FILE:mbedcrypto>
    -DUSE_NGHTTP2:BOOL=ON
    -DNGHTTP2_INCLUDE_DIR:PATH=${curlRepositoryRoot}/3rdparty/nghttp2/lib/includes
    -DNGHTTP2_LIBRARY:FILEPATH=$<TARGET_FILE:nghttp2_static>
    -DCMAKE_DISABLE_FIND_PACKAGE_Perl:BOOL=ON
    -DCMAKE_DISABLE_FIND_PACKAGE_ZLIB:BOOL=ON
    -DCURL_ZLIB:BOOL=OFF
    -DPICKY_COMPILER:BOOL=OFF
)
if(MINGW)
    file(GENERATE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/BackendResourceRule.cmake CONTENT
        "set(CMAKE_RC_COMPILE_OBJECT \"<CMAKE_RC_COMPILER> -O coff <DEFINES> <FLAGS> <SOURCE> <OBJECT>\")\n")
    list(APPEND curlBackendOptions -DCMAKE_PROJECT_INCLUDE:FILEPATH=${CMAKE_CURRENT_BINARY_DIR}/BackendResourceRule.cmake)
endif()
foreach(option CURL_USE_OPENSSL CURL_USE_SCHANNEL CURL_USE_SECTRANSP CURL_USE_BEARSSL CURL_USE_NSS CURL_USE_WOLFSSL
        CURL_USE_LIBSSH CURL_USE_LIBSSH2 CURL_USE_GSSAPI CURL_WINDOWS_SSPI USE_LIBIDN2 USE_WIN32_IDN
        CURL_BROTLI CURL_ZSTD ENABLE_ARES USE_NGTCP2 USE_QUICHE)
    list(APPEND curlBackendOptions -D${option}:BOOL=OFF)
endforeach()
foreach(protocol DICT FTP GOPHER IMAP LDAP LDAPS MQTT POP3 RTSP SMB SMTP TELNET TFTP)
    list(APPEND curlBackendOptions -DCURL_DISABLE_${protocol}:BOOL=ON)
endforeach()
if(CMAKE_TOOLCHAIN_FILE)
    list(APPEND curlBackendOptions -DCMAKE_TOOLCHAIN_FILE:FILEPATH=${CMAKE_TOOLCHAIN_FILE})
endif()
if(APPLE)
    string(REPLACE ";" "|" curlBackendArchitectures "${CMAKE_OSX_ARCHITECTURES}")
    list(APPEND curlBackendOptions -DCMAKE_OSX_ARCHITECTURES:STRING=${curlBackendArchitectures} -DHAVE_POLL_FINE:BOOL=ON)
endif()

ExternalProject_Add(anyps5_curl_build
    SOURCE_DIR ${curlSourceDir}
    BINARY_DIR ${curlBackendDir}
    DOWNLOAD_COMMAND ""
    UPDATE_COMMAND ""
    PATCH_COMMAND ""
    INSTALL_COMMAND ""
    LIST_SEPARATOR |
    CMAKE_ARGS ${curlBackendOptions}
    BUILD_ALWAYS TRUE
    BUILD_BYPRODUCTS ${curlBackendArchive}
    DEPENDS mbedtls mbedx509 mbedcrypto nghttp2_static
    EXCLUDE_FROM_ALL TRUE
)
add_library(anyps5_curl_tls STATIC EXCLUDE_FROM_ALL src/CurlTls.cpp)
set_target_properties(anyps5_curl_tls PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_link_libraries(anyps5_curl_tls PUBLIC mbedtls)
add_library(anyps5_curl_backend STATIC IMPORTED)
set_target_properties(anyps5_curl_backend PROPERTIES
    IMPORTED_LOCATION ${curlBackendArchive}
    INTERFACE_LINK_LIBRARIES "anyps5_curl_tls;mbedtls;mbedx509;mbedcrypto;nghttp2_static;${CMAKE_DL_LIBS}"
)
add_dependencies(anyps5_curl_backend anyps5_curl_build)
if(WIN32)
    set_property(TARGET anyps5_curl_backend APPEND PROPERTY INTERFACE_LINK_LIBRARIES ws2_32 winmm crypt32 bcrypt)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set_property(TARGET anyps5_curl_backend APPEND PROPERTY INTERFACE_LINK_LIBRARIES pthread)
elseif(APPLE)
    set_property(TARGET anyps5_curl_backend APPEND PROPERTY INTERFACE_LINK_LIBRARIES "-framework CoreFoundation" "-framework SystemConfiguration")
endif()

add_library(libcurl SHARED EXCLUDE_FROM_ALL
    Export.cpp
    src/CurlFiles.cpp
    src/CurlFormat.cpp
    src/CurlResolve.cpp
    src/CurlSockets.cpp
    src/FormFree.cpp
    ${LIBS_INCLUDE_DIR}/common/DnsOverride.cpp
)
if(WIN32)
    target_compile_definitions(libcurl PRIVATE FD_SETSIZE=1024)
endif()
target_include_directories(libcurl PUBLIC ${curlSourceDir}/include PRIVATE ${LIBS_INCLUDE_DIR})
target_link_libraries(libcurl PRIVATE libc libkernel anyps5_curl_backend)
if(MINGW OR CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_options(libcurl PRIVATE LINKER:--exclude-libs,ALL)
endif()
configure_windows_unwind(libcurl)
install(FILES ${curlSourceDir}/COPYING DESTINATION licenses/curl)

if(BUILD_TESTING)
    add_test_executable(guest_curl_tests ${LIBS_INCLUDE_DIR}/tests/GuestCurl.cpp)
    target_include_directories(guest_curl_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_curl_tests PRIVATE libcurl libc)
    configure_windows_unwind(guest_curl_tests)
    add_test(NAME guest_curl COMMAND guest_curl_tests)
    set_tests_properties(guest_curl PROPERTIES TIMEOUT 30)
    if(WIN32)
        set_tests_properties(guest_curl PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libcurl>")
    endif()

    add_test_executable(guest_curl_strings_tests ${LIBS_INCLUDE_DIR}/tests/GuestCurlStrings.cpp)
    target_include_directories(guest_curl_strings_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_curl_strings_tests PRIVATE libcurl libc)
    configure_windows_unwind(guest_curl_strings_tests)
    add_test(NAME guest_curl_strings COMMAND guest_curl_strings_tests)
    set_tests_properties(guest_curl_strings PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(guest_curl_strings PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libcurl>")
    endif()

    set(curlTestTopics Utility Url SlistMime Options Handles HandleReuse Transfers MimeCallback Allocators Sockets Format FormatStreams Https DnsOverride)
    foreach(test_topic IN LISTS curlTestTopics)
        set(test_name guest_curl_${test_topic}_tests)
        string(TOLOWER "${test_topic}" test_slug)
        add_test_executable(${test_name} tests/Curl${test_topic}.cpp)
        target_include_directories(${test_name} PRIVATE ${LIBS_INCLUDE_DIR})
        target_link_libraries(${test_name} PRIVATE libcurl libkernel libc)
        if(test_topic MATCHES "^(Transfers|MimeCallback)$")
            target_link_libraries(${test_name} PRIVATE anyps5_curl_backend)
        endif()
        if(test_topic STREQUAL "MimeCallback")
            target_link_libraries(${test_name} PRIVATE zarchive)
        endif()
        if(test_topic STREQUAL "Transfers" AND WIN32)
            target_sources(${test_name} PRIVATE src/CurlFiles.cpp)
        endif()
        if(test_topic MATCHES "^(Sockets|DnsOverride)$" AND WIN32)
            target_link_libraries(${test_name} PRIVATE ws2_32)
        endif()
        if(test_topic STREQUAL "Https")
            target_link_libraries(${test_name} PRIVATE anyps5_curl_tls mbedtls mbedx509 mbedcrypto)
            if(WIN32)
                target_link_libraries(${test_name} PRIVATE bcrypt ws2_32)
            endif()
        endif()
        configure_windows_unwind(${test_name})
        add_test(NAME guest_curl_${test_slug} COMMAND ${test_name})
        set_tests_properties(guest_curl_${test_slug} PROPERTIES TIMEOUT 30)
        if(WIN32)
            set_tests_properties(guest_curl_${test_slug} PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libcurl>")
        endif()
    endforeach()

    add_test_executable(guest_curl_Escape_tests tests/CurlEscape.cpp)
    target_include_directories(guest_curl_Escape_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(guest_curl_Escape_tests PRIVATE libcurl libkernel libc)
    configure_windows_unwind(guest_curl_Escape_tests)
    add_test(NAME guest_curl_escape COMMAND guest_curl_Escape_tests)
    set_tests_properties(guest_curl_escape PROPERTIES TIMEOUT 30)
    if(WIN32)
        set_tests_properties(guest_curl_escape PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libcurl>")
    endif()
endif()
