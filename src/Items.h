// 6 個 IPluginItem（規格 2.3）
#pragma once

#include "Common.h"
#include "ItemKind.h"

#include <atomic>

#include "PluginInterface.h"

namespace av
{
class VisualizerItem final : public IPluginItem
{
public:
    explicit VisualizerItem(ItemKind kind) : m_kind(kind) {}
    VisualizerItem(const VisualizerItem&) = delete;
    VisualizerItem& operator=(const VisualizerItem&) = delete;

    const wchar_t* GetItemName() const override;
    const wchar_t* GetItemId() const override { return ItemId(m_kind); }
    const wchar_t* GetItemLableText() const override { return L""; }
    const wchar_t* GetItemValueText() const override { return L""; }
    const wchar_t* GetItemValueSampleText() const override { return L""; }
    bool IsCustomDraw() const override { return true; }
    int GetItemWidth() const override;
    void DrawItem(void* hDC, int x, int y, int w, int h, bool dark_mode) override;
    int GetItemWidthEx(void* hDC) const override;
    int OnMouseEvent(MouseEventType type, int x, int y, void* hWnd, int flag) override;
    int IsDrawResourceUsageGraph() const override { return 0; }
    int IsDoubleLineExclusive() const override;
    // DrawItemEx：不覆寫。master 宿主會在 DrawItem 之後「再」呼叫它而且不看回傳值，
    // 預設實作什麼都不畫，正好符合需求（HB「其他行為」）。

    ItemKind Kind() const { return m_kind; }
    // UI 執行緒：在工作列繪製時記錄高度與 DPI
    void RecordTaskbarHeight(int heightPx, int dpi);
    // UI 執行緒：在工作列繪製時記錄是否使用雙行版面（MediaPanel / MediaInfo 的寬度依此計算）
    void RecordTaskbarDoubleLine(bool doubleLine) { m_lastTaskbarDoubleLine = doubleLine; }

private:
    int TaskbarHeightPx(int taskbarDpi) const;

    const ItemKind m_kind;
    // 最近一次在工作列繪製時的高度（px）與 DPI：GetItemWidth 用來計算依高度而定的封面寬度
    std::atomic<int> m_lastTaskbarHeightPx{ 0 };
    std::atomic<int> m_lastTaskbarDpi{ 0 };
    std::atomic<bool> m_lastTaskbarDoubleLine{ false };
};

} // namespace av
