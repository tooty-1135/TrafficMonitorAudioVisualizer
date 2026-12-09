// 文字跑馬燈（規格 A.5）
#pragma once

#include "Config.h"
#include "DrawContext.h"
#include "ItemKind.h"

#include <array>
#include <string>

namespace av
{
struct MarqueeParams
{
    double speedPx{};  // px/秒（已依 DPI 縮放）
    double pauseSec{}; // 起點停頓
    double gapPx{};    // 循環間距（已依 DPI 縮放）
};

MarqueeParams MakeMarqueeParams(const Config& cfg, int dpi);

// 捲動偏移（px，0 ≤ offset < textWidth + gap）。以經過時間計算，與幀率無關。
// 每個循環：在起點停頓 pauseSec，再以 speedPx 捲動 textWidth + gap，回到與起點相同的畫面。
// 文字放得下時為 0。
double MarqueeOffset(double elapsedMs, double textWidth, double availWidth, const MarqueeParams& p);

// 一段文字的捲動狀態。內容變更、或由「放得下」變成「放不下」時重置到起點。
struct MarqueeState
{
    std::wstring text;
    float fontSize{};      // 量測時的字型大小：字型改變就重新量測
    float textWidth{};     // 量測結果
    bool measured{};
    bool overflow{};
    double startMs{};      // 目前這一輪的起點時間
    long long lastFrame{ -1 };

    // 回傳 text 的捲動起點；內容改變時重置
    void Update(const std::wstring& newText, double frameTimeMs, long long frame);
};

// 每個繪圖情境 × 畫布擁有者（項目） × 行，各自獨立的捲動狀態（A.5、4.5）。只在 UI 執行緒使用。
// 已配對的切片共用上片的狀態，讓上下兩片同步。
class MarqueeStore
{
public:
    static constexpr int kRows = 2;
    MarqueeState& At(DrawTarget target, ItemKind owner, int row)
    {
        return m_states[Index(target)][Index(owner)][row < 0 ? 0 : (row >= kRows ? kRows - 1 : row)];
    }

private:
    std::array<std::array<std::array<MarqueeState, kRows>, kItemCount>, kDrawTargetCount> m_states{};
};

} // namespace av
