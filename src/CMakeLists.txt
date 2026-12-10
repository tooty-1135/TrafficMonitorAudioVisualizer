configure_file(Version.h.in ${CMAKE_CURRENT_BINARY_DIR}/generated/Version.h @ONLY)

# 與宿主無關、可單元測試的部分（插件 DLL 與 tests 共用）
add_library(AudioVisualizerCore STATIC
    AppNameResolver.cpp
    AudioCapture.cpp
    AudioPipeline.cpp
    Common.cpp
    Config.cpp
    CoverDecoder.cpp
    DialogFields.cpp
    DrawContext.cpp
    Marquee.cpp
    MediaSession.cpp
    Renderer.cpp
    RepaintScheduler.cpp
    SliceLayout.cpp
    SpectrumAnalyzer.cpp
    TemplateEngine.cpp
)
target_include_directories(AudioVisualizerCore PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_BINARY_DIR}/generated
)
target_include_directories(AudioVisualizerCore SYSTEM PUBLIC ${PROJECT_SOURCE_DIR}/include)
# runtimeobject：C++/WinRT（GSMTC、AppInfo；只連結 combase 的 WinRT 函式，不用會改寫系統匯入的 windowsapp 總括程式庫）；shcore：CreateStreamOverRandomAccessStream；windowscodecs：WIC
target_link_libraries(AudioVisualizerCore PUBLIC kissfft gdiplus gdi32 user32 shell32 ole32 oleaut32 runtimeobject shcore windowscodecs)

# 插件 DLL
add_library(AudioVisualizer SHARED
    DllMain.cpp
    Plugin.cpp
    Items.cpp
    OptionsDialog.cpp
    HostWindows.cpp
    Strings.cpp
    AudioVisualizer.def
    AudioVisualizer.rc
)
target_link_libraries(AudioVisualizer PRIVATE AudioVisualizerCore comctl32 comdlg32 uxtheme)
set_target_properties(AudioVisualizer PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin
)
