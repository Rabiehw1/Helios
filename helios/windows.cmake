add_dependencies(sunshine sunshinesvc)
set_target_properties(sunshine PROPERTIES OUTPUT_NAME "${HELIOS_BINARY}-host")
# Some MinGW installations expose libcurl.pc but omit static dependencies.
if(NOT CURL_STATIC_LIBRARIES)
    target_link_libraries(sunshine libcurl.a wldap32 secur32 ssh2 bcrypt z brotlidec brotlicommon zstd psl idn2 unistring iconv)
endif()
target_link_libraries(sunshine crypt32 ws2_32 iphlpapi)
target_link_libraries(sunshine gdiplus comctl32)
target_compile_definitions(sunshine PRIVATE HELIOS_PRODUCT="${HELIOS_PRODUCT}")
