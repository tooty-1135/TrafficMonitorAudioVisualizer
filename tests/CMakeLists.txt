add_executable(AudioVisualizerTests
    TestMain.cpp
    ConfigTests.cpp
    DrawContextTests.cpp
    RendererTests.cpp
    SpectrumTests.cpp
    AudioPipelineTests.cpp
)
target_link_libraries(AudioVisualizerTests PRIVATE AudioVisualizerCore)
set_target_properties(AudioVisualizerTests PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin
)
add_test(NAME AudioVisualizerTests COMMAND AudioVisualizerTests)
