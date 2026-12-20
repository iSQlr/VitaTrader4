cmake_minimum_required(VERSION 3.16)
set(CMAKE_TOOLCHAIN_FILE "$ENV{VITASDK}/share/vita.toolchain.cmake")
project(VitaTrader4 C CXX)
include("$ENV{VITASDK}/share/vita.cmake" REQUIRED)
add_library(VitaMT4Engine STATIC VitaMT4Engine/wss.cpp VitaMT4Engine/session.cpp VitaMT4Engine/tls.cpp VitaMT4Engine/net.cpp VitaMT4Engine/vault.cpp)
target_compile_features(VitaMT4Engine PUBLIC cxx_std_17)
target_compile_options(VitaMT4Engine PRIVATE -Wall -Wextra -Werror)
target_link_libraries(VitaMT4Engine PUBLIC curl mbedtls mbedx509 mbedcrypto ssl crypto z zstd SceRtc_stub SceSysmem_stub SceKernelModulemgr_stub SceIofilemgr_stub SceProcessmgr_stub SceLibKernel_stub SceSysmodule_stub stdc++ pthread SceNet_stub SceNetCtl_stub SceKernelThreadMgr_stub)
add_executable(vt4 main.cpp)
target_link_options(vt4 PRIVATE -Wl,-z,noexecstack)
target_compile_features(vt4 PRIVATE cxx_std_17)
target_compile_options(vt4 PRIVATE -O2 -Wall -Wextra -Werror)
target_link_libraries(vt4 -Wl,--whole-archive VitaMT4Engine -Wl,--no-whole-archive vita2d png jpeg z m SceDisplay_stub SceGxm_stub SceSysmodule_stub SceCtrl_stub SceTouch_stub SceIofilemgr_stub ScePgf_stub ScePvf_stub SceCommonDialog_stub SceAppMgr_stub SceNotificationUtil_stub SceAppUtil_stub SceLibKernel_stub)
vita_create_self(vt4.self vt4)
vita_create_vpk(VitaTrader4.vpk VTRD00001 vt4.self VERSION 00.60 NAME "VT4 Practice"
 FILE sce_sys/icon0.png sce_sys/icon0.png
 FILE sce_sys/livearea/contents/bg.png sce_sys/livearea/contents/bg.png
 FILE sce_sys/livearea/contents/startup.png sce_sys/livearea/contents/startup.png
 FILE sce_sys/livearea/contents/template.xml sce_sys/livearea/contents/template.xml)
