set (_rade_build_opus_cmake "${CMAKE_CURRENT_SOURCE_DIR}/cmake/BuildOpus.cmake")
if (NOT EXISTS "${_rade_build_opus_cmake}")
  message (FATAL_ERROR "RADE BuildOpus.cmake was not found in the populated source")
endif ()

file (READ "${_rade_build_opus_cmake}" _rade_build_opus_text)
string (REPLACE "BUILD_COMMAND $(MAKE)" "BUILD_COMMAND make"
  _rade_build_opus_patched "${_rade_build_opus_text}")
string (REPLACE
  [=[set(CONFIGURE_COMMAND sh -c "test -f configure || ./autogen.sh" && ./configure --disable-maintainer-mode --with-pic --enable-osce --enable-dred --disable-shared --disable-doc --disable-extra-programs)]=]
  [=[if (WIN32)
set(CONFIGURE_COMMAND sh ./configure --disable-maintainer-mode --with-pic --enable-osce --enable-dred --disable-shared --disable-doc --disable-extra-programs)
else ()
set(CONFIGURE_COMMAND sh -c "test -f configure || ./autogen.sh" && ./configure --disable-maintainer-mode --with-pic --enable-osce --enable-dred --disable-shared --disable-doc --disable-extra-programs)
endif ()]=]
  _rade_build_opus_patched "${_rade_build_opus_patched}")
string (REPLACE
  "ExternalProject_Add(build_opus\n    DOWNLOAD_EXTRACT_TIMESTAMP YES\n    BUILD_IN_SOURCE 1\n    PATCH_COMMAND \${OPUS_PATCH_COMMAND}"
  "ExternalProject_Add(build_opus\n    DOWNLOAD_EXTRACT_TIMESTAMP YES\n    BUILD_IN_SOURCE 1\n    BUILD_BYPRODUCTS \"\${CMAKE_CURRENT_BINARY_DIR}/build_opus-prefix/src/build_opus/.libs/libopus\${CMAKE_STATIC_LIBRARY_SUFFIX}\"\n    PATCH_COMMAND \${OPUS_PATCH_COMMAND}"
  _rade_build_opus_patched "${_rade_build_opus_patched}")
if (NOT _rade_build_opus_text STREQUAL _rade_build_opus_patched)
  file (WRITE "${_rade_build_opus_cmake}" "${_rade_build_opus_patched}")
endif ()

unset (_rade_build_opus_cmake)
unset (_rade_build_opus_text)
unset (_rade_build_opus_patched)
