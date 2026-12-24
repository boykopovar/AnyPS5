add_compile_definitions(
    mbedtls_ctr_drbg_seed=CurlTlsSeed_nid_no_patch
    mbedtls_ssl_setup=CurlTlsSetup_nid_no_patch
    Curl_ssl_connect_nonblocking=CurlTlsConnect_nid_no_patch
)
set(curlTlsConnectSource "${CMAKE_CURRENT_LIST_DIR}/CurlTlsConnect.c")
function(configureCurlTls)
    set_source_files_properties("${CMAKE_CURRENT_SOURCE_DIR}/lib/vtls/vtls.c"
        DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/lib"
        PROPERTIES COMPILE_OPTIONS "-UCurl_ssl_connect_nonblocking;-DCurl_ssl_connect_nonblocking=CurlHostTlsConnect_nid_no_patch")
    target_sources(libcurl PRIVATE "${curlTlsConnectSource}")
endfunction()
cmake_language(DEFER CALL configureCurlTls)
