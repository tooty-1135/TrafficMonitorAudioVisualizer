#include "Marquee.h"

#include <cmath>

namespace av
{
MarqueeParams MakeMarqueeParams(const Config& cfg, int dpi)
{
    const double scale = (dpi > 0 ? dpi : 96) / 96.0;
    return { cfg.marqueeSpeed * scale, cfg.marqueePauseSec, cfg.marqueeGap * scale };
}

double MarqueeOffset(double elapsedMs, double textWidth, double availWidth, const MarqueeParams& p)
{
    if (textWidth <= availWidth || p.speedPx <= 0.0 || elapsedMs <= 0.0)
        return 0.0;
    const double distance = textWidth + (std::max)(p.gapPx, 0.0);
    const double pause = (std::max)(p.pauseSec, 0.0);
    const double period = pause + distance / p.speedPx;
    const double t = std::fmod(elapsedMs / 1000.0, period);
    if (t <= pause)
        return 0.0;
    return (std::min)((t - pause) * p.speedPx, distance);
}

void MarqueeState::Update(const std::wstring& newText, double frameTimeMs, long long frame)
{
    if (!measured || newText != text)
    {
        text = newText;
        measured = false;
        overflow = false;
        startMs = frameTimeMs;
    }
    lastFrame = frame;
}

} // namespace av
