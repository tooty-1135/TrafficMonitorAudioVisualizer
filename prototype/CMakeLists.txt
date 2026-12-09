add_library(AudioVisualizerProbe SHARED
    Probe.cpp
    Probe.def
)
target_include_directories(AudioVisualizerProbe SYSTEM PRIVATE ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(AudioVisualizerProbe PRIVATE gdiplus msimg32 shell32 user32 gdi32)
