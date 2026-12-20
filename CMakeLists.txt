# VitaTrader4 - practice simulator and OANDA v20 client for the PS Vita, drawn with Astro.
#   Vita:     cmake -S . -B build && cmake --build build      (needs VITASDK; VitaTrader4.vpk)
#   Desktop:  cmake -S . -B build-desktop -DVT_DESKTOP=ON && cmake --build build-desktop
#             (preview and screenshots: VT_SHOT=out.png ASTRO_SHOT=1 ./vt4; needs SDL2, SDL2_ttf, libcurl)
cmake_minimum_required(VERSION 3.16)
option(VT_DESKTOP "Desktop preview build" OFF)
if(NOT VT_DESKTOP AND NOT DEFINED CMAKE_TOOLCHAIN_FILE)
  set(CMAKE_TOOLCHAIN_FILE "$ENV{VITASDK}/share/vita.toolchain.cmake")
endif()
project(VitaTrader4 C CXX)
set(ASTRO_GALLERY OFF CACHE BOOL "" FORCE)
set(ASTRO_DESKTOP ${VT_DESKTOP} CACHE BOOL "" FORCE)
add_subdirectory(third_party/astro astro)

set(ENGINE VitaMT4Engine/session.cpp VitaMT4Engine/net.cpp VitaMT4Engine/vault.cpp
  VitaMT4Engine/json.cpp VitaMT4Engine/oanda.cpp VitaMT4Engine/https.cpp VitaMT4Engine/broker.cpp
  VitaMT4Engine/ctrader.cpp VitaMT4Engine/ctbroker.cpp VitaMT4Engine/wsjson.cpp)

if(VT_DESKTOP)
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(CURL REQUIRED IMPORTED_TARGET libcurl)
  find_package(OpenSSL REQUIRED)
  # the engine's Vita-only parts (OpenPSID, SceNet) are left out under HOST_TEST
  add_library(engine_desktop STATIC ${ENGINE})
  target_compile_features(engine_desktop PUBLIC cxx_std_17)
  target_compile_definitions(engine_desktop PRIVATE HOST_TEST)
  target_link_libraries(engine_desktop PUBLIC PkgConfig::CURL OpenSSL::Crypto pthread)
  add_executable(vt4 main.cpp)
  target_compile_features(vt4 PRIVATE cxx_std_17)
  target_compile_definitions(vt4 PRIVATE VT_DESKTOP)
  target_compile_options(vt4 PRIVATE -O1 -g -Wall -Wextra -Wno-missing-field-initializers)
  target_link_libraries(vt4 engine_desktop astro)
  return()
endif()

include("$ENV{VITASDK}/share/vita.cmake" REQUIRED)
add_library(VitaMT4Engine STATIC ${ENGINE} VitaMT4Engine/wss.cpp VitaMT4Engine/tls.cpp)
target_compile_features(VitaMT4Engine PUBLIC cxx_std_17)
target_compile_options(VitaMT4Engine PRIVATE -Wall -Wextra -Werror)
target_link_libraries(VitaMT4Engine PUBLIC curl mbedtls mbedx509 mbedcrypto ssl crypto z zstd
  SceRtc_stub SceSysmem_stub SceKernelModulemgr_stub SceIofilemgr_stub SceProcessmgr_stub
  SceLibKernel_stub SceSysmodule_stub stdc++ SceNet_stub SceNetCtl_stub SceKernelThreadMgr_stub)
add_executable(vt4 main.cpp)
target_link_options(vt4 PRIVATE -Wl,-z,noexecstack -Wl,--defsym,__sce_headroom=0x2000) # room for vita-elf-create's SCE data
target_compile_features(vt4 PRIVATE cxx_std_17)
target_compile_options(vt4 PRIVATE -O2 -Wall -Wextra -Werror -Wno-missing-field-initializers)
target_link_libraries(vt4 VitaMT4Engine astro
  SceNotificationUtil_stub SceAppUtil_stub SceCommonDialog_stub SceIme_stub SceLibKernel_stub)
vita_create_self(eboot.bin vt4)
set(VPK_FILES
  ${CMAKE_CURRENT_SOURCE_DIR}/sce_sys/icon0.png sce_sys/icon0.png
  ${CMAKE_CURRENT_SOURCE_DIR}/sce_sys/livearea/contents/bg.png sce_sys/livearea/contents/bg.png
  ${CMAKE_CURRENT_SOURCE_DIR}/sce_sys/livearea/contents/startup.png sce_sys/livearea/contents/startup.png
  ${CMAKE_CURRENT_SOURCE_DIR}/sce_sys/livearea/contents/template.xml sce_sys/livearea/contents/template.xml
  ${CMAKE_CURRENT_SOURCE_DIR}/assets/cacert.pem assets/cacert.pem)
astro_add_assets(VPK_FILES)
astro_create_vpk(VitaTrader4.vpk VTRD00001 "VitaTrader4" 00.95 eboot.bin ${VPK_FILES})
