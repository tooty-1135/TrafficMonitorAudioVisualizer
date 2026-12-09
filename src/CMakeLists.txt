configure_file(Version.h.in ${CMAKE_CURRENT_BINARY_DIR}/generated/Version.h @ONLY)

# 與宿主無關、可單元測試的部分（插件 DLL 與 tests 共用）
add_library(AudioVisualizerCore STATIC
    AudioCapture.cpp
    AudioPipeline.cpp
    Common.cpp
    Config.cpp
    DrawContext.cpp
    Renderer.cpp
    RepaintScheduler.cpp
    SpectrumAnalyzer.cpp
)
target_include_directories(AudioVisualizerCore PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_BINARY_DIR}/generated
)
target_include_directories(AudioVisualizerCore SYSTEM PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(AudioVisualizerCore PUBLIC kissfft gdiplus gdi32 user32 shell32 ole32)

# 插件 DLL
add_library(AudioVisualizer SHARED
    DllMain.cpp
    Plugin.cpp
    Items.cpp
    HostWindows.cpp
    Strings.cpp
    AudioVisualizer.def
    AudioVisualizer.rc
)
target_link_libraries(AudioVisualizer PRIVATE AudioVisualizerCore)
set_target_properties(AudioVisualizer PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin
)
