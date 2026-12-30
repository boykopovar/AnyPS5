add_compile_definitions(Curl_rename=CurlRename_nid_no_patch)
if(WIN32)
    add_compile_definitions(unlink=CurlUnlink_nid_no_patch)
endif()
function(configureCurlFiles)
    set(library "${CMAKE_CURRENT_SOURCE_DIR}/lib")
    set_source_files_properties("${library}/rename.c"
        DIRECTORY "${library}"
        PROPERTIES COMPILE_OPTIONS "-UCurl_rename;-DCurl_rename=CurlHostRename_nid_no_patch")
    set_source_files_properties("${library}/http.c"
        DIRECTORY "${library}"
        PROPERTIES COMPILE_DEFINITIONS "Curl_getformdata=CurlFormData_nid_no_patch")
    set_source_files_properties("${library}/formdata.c"
        DIRECTORY "${library}"
        PROPERTIES COMPILE_DEFINITIONS "curl_mime_filedata=CurlFormFile_nid_no_patch")
    if(WIN32)
        set_source_files_properties("${library}/rename.c" "${library}/curl_multibyte.c"
            DIRECTORY "${library}"
            PROPERTIES COMPILE_DEFINITIONS "UNICODE;_UNICODE")
        set_source_files_properties("${library}/netrc.c"
            DIRECTORY "${library}"
            PROPERTIES COMPILE_DEFINITIONS "curl_getenv=CurlHostEnvironment_nid_no_patch")
        set_source_files_properties("${library}/vtls/mbedtls.c"
            DIRECTORY "${library}"
            PROPERTIES COMPILE_DEFINITIONS "mbedtls_x509_crt_parse_file=CurlParseCertificateFile_nid_no_patch;mbedtls_x509_crt_parse_path=CurlParseCertificateDirectory_nid_no_patch;mbedtls_x509_crl_parse_file=CurlParseRevocationFile_nid_no_patch;mbedtls_pk_parse_keyfile=CurlParseKeyFile_nid_no_patch")
    endif()
endfunction()
cmake_language(DEFER CALL configureCurlFiles)
