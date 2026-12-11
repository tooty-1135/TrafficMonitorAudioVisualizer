cmake_minimum_required(VERSION 3.20)
project(TrafficMonitorAudioVisualizer VERSION 0.1.0 LANGUAGES C CXX RC)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# 靜態連結 C++ Runtime（/MT），不依賴 VC++ 可轉散發套件
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

option(AV_BUILD_TESTS "建置單元測試" ON)
option(AV_BUILD_PROTOTYPE "建置宿主行為探測原型（第 11 節步驟 1）" ON)
option(AV_BUILD_TOOLS "建置測試工具（假的媒體來源）" OFF)

if(MSVC)
    # 只套用到 C++：rc.exe 不接受這些選項
    add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:/utf-8;/W4;/permissive-;/EHsc;/external:W0>")
    add_compile_definitions(UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()

# 第三方：KissFFT（BSD-3-Clause）
add_subdirectory(third_party/kissfft)

# 插件本體
add_subdirectory(src)

if(AV_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

# 第 11 節步驟 1：宿主行為探測原型（保留作為回歸測試工具）
if(AV_BUILD_PROTOTYPE)
    add_subdirectory(prototype)
endif()

# 第 9 節情境測試工具
if(AV_BUILD_TOOLS)
    add_subdirectory(tools/FakeMediaSource)
endif()
