# KissFFT 131.1.0（https://github.com/mborgerding/kissfft，BSD-3-Clause，見 COPYING 與 LICENSES/）
# 原始檔未修改；只取浮點版的複數 FFT 與實數 FFT。
add_library(kissfft STATIC
    kiss_fft.c
    kiss_fftr.c
)
target_include_directories(kissfft SYSTEM PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
if(MSVC)
    # 第三方原始碼：不套用本專案的 /W4
    target_compile_options(kissfft PRIVATE /W0)
endif()
