// 測試用的暫存目錄與檔案工具
#pragma once

#include "Common.h"

#include <string>
#include <string_view>
#include <vector>

namespace avtest
{
// 每個測試案例一個新的暫存目錄（結尾含 '\'）
inline std::wstring MakeTempDir()
{
    static int counter = 0;
    wchar_t tmp[MAX_PATH]{};
    GetTempPathW(MAX_PATH, tmp);
    std::wstring dir = std::format(L"{}AudioVisualizerTests-{}-{}\\", tmp, GetCurrentProcessId(), ++counter);
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir;
}

inline void WriteBytes(const std::wstring& path, const void* data, size_t size)
{
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE)
        return;
    DWORD written = 0;
    WriteFile(h, data, static_cast<DWORD>(size), &written, nullptr);
    CloseHandle(h);
}

inline void WriteUtf16(const std::wstring& path, std::wstring_view text)
{
    std::vector<BYTE> bytes{ 0xFF, 0xFE };
    const auto* p = reinterpret_cast<const BYTE*>(text.data());
    bytes.insert(bytes.end(), p, p + text.size() * sizeof(wchar_t));
    WriteBytes(path, bytes.data(), bytes.size());
}

inline void WriteUtf8(const std::wstring& path, std::wstring_view text, bool bom)
{
    int n = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    std::string utf8(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), utf8.data(), n, nullptr, nullptr);
    if (bom)
        utf8.insert(0, "\xEF\xBB\xBF");
    WriteBytes(path, utf8.data(), utf8.size());
}

inline std::vector<BYTE> ReadBytes(const std::wstring& path)
{
    std::vector<BYTE> data;
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE)
        return data;
    LARGE_INTEGER size{};
    GetFileSizeEx(h, &size);
    data.resize(static_cast<size_t>(size.QuadPart));
    DWORD read = 0;
    if (!data.empty())
        ReadFile(h, data.data(), static_cast<DWORD>(data.size()), &read, nullptr);
    CloseHandle(h);
    return data;
}

inline bool HasUtf16Bom(const std::wstring& path)
{
    auto b = ReadBytes(path);
    return b.size() >= 2 && b[0] == 0xFF && b[1] == 0xFE;
}

} // namespace avtest
