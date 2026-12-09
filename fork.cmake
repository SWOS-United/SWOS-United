# fork.cmake -- SWOS United's own additions to the phone builds (OpenSWOS's
# packaging/mobile/CMakeLists.txt includes this file; docs/FORKING.md), as fork.mk is to the
# Makefile: SWOS-API's client (third_party/swos-api/client), the game's side of the online API.
file(GLOB SWOSAPI_SOURCES CONFIGURE_DEPENDS ${REPO}/third_party/swos-api/client/src/*.c)
if(NOT SWOSAPI_SOURCES)
    message(FATAL_ERROR "third_party/swos-api/client is empty: git submodule update --init third_party/swos-api")
endif()
list(APPEND FORK_SOURCES ${SWOSAPI_SOURCES})
list(APPEND FORK_INCLUDES ${REPO}/third_party/swos-api/client/include)

# The LZMA SDK's 7z decoder (third_party/lzma): SWOS 2020's custom challenges (.SCN).
file(GLOB LZMA_SOURCES CONFIGURE_DEPENDS ${REPO}/third_party/lzma/*.c)
list(APPEND FORK_SOURCES ${LZMA_SOURCES})
list(APPEND FORK_INCLUDES ${REPO}/third_party/lzma)

# mbedTLS (third_party/mbedtls): HTTPS -- the account log-in, the rankings, the leagues, the match
# results (SWOS-API's https_client.c), as fork.mk has it for every desktop build with online play.
# Without it a phone had online play but could not log in ("THIS BUILD CANNOT LOG IN (NO HTTPS)").
# The CA list (bin/cacert.pem) goes into the app with the game's own data: the Android project's
# stageGameData and this folder's CMakeLists.txt (iOS).
file(GLOB MBEDTLS_SOURCES CONFIGURE_DEPENDS ${REPO}/third_party/mbedtls/library/*.c)
if(NOT MBEDTLS_SOURCES)
    message(FATAL_ERROR "third_party/mbedtls/library is empty")
endif()
list(APPEND FORK_SOURCES ${MBEDTLS_SOURCES})
list(APPEND FORK_INCLUDES ${REPO}/third_party/mbedtls/include)
set_source_files_properties(${MBEDTLS_SOURCES} PROPERTIES COMPILE_OPTIONS "-w")   # (as upstream ships it)
add_compile_definitions(SWOS_HTTPS=1)
