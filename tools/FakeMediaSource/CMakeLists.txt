# 假的媒體來源：向 SMTC 發布媒體資訊，用於切歌、來源關閉與多來源的情境測試（第 9 節）
add_executable(FakeMediaSource FakeMediaSource.cpp)
target_link_libraries(FakeMediaSource PRIVATE runtimeobject shcore shlwapi shell32 ole32 propsys user32)
set_target_properties(FakeMediaSource PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin
)
