// 模組 A：模板引擎（A.4）、App 名稱解析（A.3）、封面解碼（A.6）、繪圖端的媒體內容
#include "TestFramework.h"

#include "AppNameResolver.h"
#include "CoverDecoder.h"
#include "DrawContext.h"
#include "Renderer.h"
#include "TemplateEngine.h"

#include <shlwapi.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <cstdint>
#include <map>
#include <string>
#include <vector>

using namespace av;
using Microsoft::WRL::ComPtr;

namespace
{
// 以 map 提供欄位：不在 map 中的名稱視為不認得的佔位符
std::wstring Expand(std::wstring_view tmpl, const std::map<std::wstring, std::wstring>& fields)
{
    return ExpandTemplate(tmpl, [&](std::wstring_view name) -> std::optional<std::wstring>
    {
        auto it = fields.find(std::wstring(name));
        if (it == fields.end())
            return std::nullopt;
        return it->second;
    });
}

const std::map<std::wstring, std::wstring> kKnownEmpty{
    { L"title", L"" }, { L"artist", L"" }, { L"album", L"" }, { L"app", L"" }, { L"track", L"" }, { L"total_tracks", L"" },
};

std::map<std::wstring, std::wstring> Fields(std::initializer_list<std::pair<const std::wstring, std::wstring>> values)
{
    std::map<std::wstring, std::wstring> m = kKnownEmpty;
    for (const auto& [k, v] : values)
        m[k] = v;
    return m;
}

// 以 WIC 編碼一張 w × h 的 PNG 到記憶體串流（左半紅、右半藍）
ComPtr<IStream> MakePngStream(UINT w, UINT h)
{
    ComPtr<IWICImagingFactory> factory;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))))
        return nullptr;
    ComPtr<IStream> stream;
    stream.Attach(SHCreateMemStream(nullptr, 0));
    ComPtr<IWICBitmapEncoder> encoder;
    if (!stream || FAILED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder)) ||
        FAILED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache)))
        return nullptr;
    ComPtr<IWICBitmapFrameEncode> frame;
    if (FAILED(encoder->CreateNewFrame(&frame, nullptr)) || FAILED(frame->Initialize(nullptr)) ||
        FAILED(frame->SetSize(w, h)))
        return nullptr;
    WICPixelFormatGUID format = GUID_WICPixelFormat32bppBGRA;
    if (FAILED(frame->SetPixelFormat(&format)) || format != GUID_WICPixelFormat32bppBGRA)
        return nullptr;
    std::vector<std::uint32_t> pixels(static_cast<size_t>(w) * h);
    for (UINT y = 0; y < h; ++y)
        for (UINT x = 0; x < w; ++x)
            pixels[y * w + x] = x < w / 2 ? 0xFFFF0000u : 0xFF0000FFu; // ARGB：紅、藍
    if (FAILED(frame->WritePixels(h, w * 4, static_cast<UINT>(pixels.size() * 4),
                                  reinterpret_cast<BYTE*>(pixels.data()))) ||
        FAILED(frame->Commit()) || FAILED(encoder->Commit()))
        return nullptr;
    const LARGE_INTEGER zero{};
    stream->Seek(zero, STREAM_SEEK_SET, nullptr);
    return stream;
}

struct ComInit
{
    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ~ComInit()
    {
        if (SUCCEEDED(hr))
            CoUninitialize();
    }
};
} // namespace

// ---------------------------------------------------------------------------
// 模板引擎
// ---------------------------------------------------------------------------
TEST_CASE("Template: spec examples (A.4)")
{
    const auto full = Fields({ { L"title", L"Song" }, { L"artist", L"Singer" }, { L"album", L"Album" },
                               { L"app", L"Spotify" }, { L"track", L"3" }, { L"total_tracks", L"12" } });
    const auto bare = Fields({ { L"title", L"Song" }, { L"app", L"Spotify" } });

    CHECK(Expand(L"{title}[ - {artist}]", full) == L"Song - Singer");
    CHECK(Expand(L"{title}[ - {artist}]", bare) == L"Song");

    const wchar_t* t2 = L"[\\[{app}\\] ][{artist} - ]{title}[ ({album})]";
    CHECK(Expand(t2, full) == L"[Spotify] Singer - Song (Album)");
    CHECK(Expand(t2, bare) == L"[Spotify] Song");

    const wchar_t* t3 = L"{title}[ #{track}[/{total_tracks}]]";
    CHECK(Expand(t3, full) == L"Song #3/12");
    CHECK(Expand(t3, bare) == L"Song");
    CHECK(Expand(t3, Fields({ { L"title", L"Song" }, { L"track", L"3" } })) == L"Song #3");
}

TEST_CASE("Template: nested sections only look at their own placeholders")
{
    // 子區段的空值不會移除外層區段；外層的空值會連同子區段一起移除
    const auto f = Fields({ { L"title", L"T" }, { L"artist", L"A" } });
    CHECK(Expand(L"<[{artist}[ / {album}]]>", f) == L"<A>");
    CHECK(Expand(L"<[{album}[ / {artist}]]>", f) == L"<>");
    CHECK(Expand(L"[[[{title}]]]", f) == L"T");
    // 沒有佔位符的區段永遠保留
    CHECK(Expand(L"[abc]", f) == L"abc");
    // 最上層的空值不會移除任何東西
    CHECK(Expand(L"{album}|{title}", f) == L"|T");
}

TEST_CASE("Template: escapes and malformed input")
{
    const auto f = Fields({ { L"title", L"T" } });
    CHECK(Expand(L"\\[\\]\\{\\}\\\\", f) == L"[]{}\\");
    CHECK(Expand(L"\\{title\\}", f) == L"{title}");
    CHECK(Expand(L"a\\b", f) == L"a\\b");          // 其他字元前的 '\' 照原樣
    CHECK(Expand(L"trailing\\", f) == L"trailing\\");
    CHECK(Expand(L"x ] y", f) == L"x ] y");        // 多出來的 ']'
    CHECK(Expand(L"{title", f) == L"{title");      // 沒有對應 '}'
    CHECK(Expand(L"a[ - {title}", f) == L"a - T"); // 沒有對應 ']'：延伸到結尾
    CHECK(Expand(L"a[ - {album}", f) == L"a");
    CHECK(Expand(L"{titel}", f) == L"{titel}");    // 不認得的佔位符原樣輸出
    CHECK(Expand(L"[{titel} {title}]", f) == L"{titel} T"); // 而且不算空值
    CHECK(Expand(L"{}", f) == L"{}");
    CHECK(Expand(L"", f).empty());
}

TEST_CASE("Template: media fields and trimming")
{
    MediaSnapshot s;
    s.hasSession = true;
    s.title = L"Song";
    s.artist = L"Singer";
    s.albumArtist = L"Band";
    s.subtitle = L"Live";
    s.track = 0;
    s.totalTracks = 9;
    s.genres = { L"Pop", L"", L"Rock" };
    const MediaFieldValues v = MakeMediaFieldValues(s, L"Spotify", L"播放中");
    CHECK(v.track.empty());
    CHECK(v.totalTracks == L"9");
    CHECK(v.genres == L"Pop, Rock");

    CHECK(ExpandMediaTemplate(L"  {title} ", v) == L"Song");
    CHECK(ExpandMediaTemplate(L"[{album} - ]{title}", v) == L"Song");
    CHECK(ExpandMediaTemplate(L"{album_artist}|{subtitle}|{genres}|{app}|{status}", v) ==
          L"Band|Live|Pop, Rock|Spotify|播放中");
    CHECK(ExpandMediaTemplate(L"{title}[ #{track}]", v) == L"Song");
    CHECK(TrimWhitespace(L"\u3000 a b \t") == L"a b");

    // 沒有工作階段：所有欄位都是空的（App 名稱與狀態也一樣）
    MediaSnapshot none;
    const MediaFieldValues e = MakeMediaFieldValues(none, L"Spotify", L"已停止");
    CHECK(ExpandMediaTemplate(L"[{app}: ]{title}[ ({status})]", e).empty());
}

// ---------------------------------------------------------------------------
// App 名稱
// ---------------------------------------------------------------------------
TEST_CASE("AppName: builtin table, packaged name, exe and raw AUMID (A.3)")
{
    const AppNameTable none;
    CHECK(ResolveAppName(L"Spotify.exe", L"", none, false) == L"Spotify");
    CHECK(ResolveAppName(L"SpotifyAB.SpotifyMusic_zpdnekdrzrea0!Spotify", L"Spotify Music", none, false) == L"Spotify");
    CHECK(ResolveAppName(L"Chrome", L"", none, false) == L"Google Chrome");
    CHECK(ResolveAppName(L"MSEdge", L"", none, false) == L"Microsoft Edge");
    CHECK(ResolveAppName(L"308046B0AF4A39CB", L"", none, false) == L"Firefox");
    // PWA 比瀏覽器本身優先
    CHECK(ResolveAppName(L"Chrome._crx_cinhimbnkkaeohfgghhklpknlkffjgod", L"", none, false) == L"YouTube Music");
    CHECK(ResolveAppName(L"MSEdge._crx_cinhimbnkkaeohfgghhklpknlkffjgod", L"", none, false) == L"YouTube Music");
    // 依介面語言
    CHECK(ResolveAppName(L"cloudmusic.exe", L"", none, true) == L"網易雲音樂");
    CHECK(ResolveAppName(L"cloudmusic.exe", L"", none, false) == L"NetEase Cloud Music");
    CHECK(ResolveAppName(L"Microsoft.ZuneMusic_8wekyb3d8bbwe!Microsoft.ZuneMusic", L"Media Player", none, true) ==
          L"媒體播放器");
    // 不分大小寫
    CHECK(ResolveAppName(L"FOOBAR2000.EXE", L"", none, false) == L"foobar2000");

    // 第 2 步：封裝應用的顯示名稱
    CHECK(ResolveAppName(L"Contoso.Player_abc!App", L"Contoso Player", none, false) == L"Contoso Player");
    // 第 3 步：執行檔名（去掉路徑與副檔名、首字母大寫）
    CHECK(ResolveAppName(L"mpc-hc64.exe", L"", none, false) == L"Mpc-hc64");
    CHECK(ResolveAppName(L"C:\\Tools\\myplayer.EXE", L"", none, false) == L"Myplayer");
    CHECK(ExeDisplayName(L".exe").empty());
    CHECK(ExeDisplayName(L"player").empty());
    // 第 4 步：原始 AUMID
    CHECK(ResolveAppName(L"Contoso.Player_abc!App", L"", none, false) == L"Contoso.Player_abc!App");
    CHECK(ResolveAppName(L"", L"", none, false).empty());
}

TEST_CASE("AppName: user [AppNames] entries come first")
{
    const AppNameTable user{ { L"spotify", L"我的 Spotify" }, { L"mpc-hc", L"MPC-HC" }, { L"ignored", L"" } };
    CHECK(ResolveAppName(L"Spotify.exe", L"", user, false) == L"我的 Spotify");
    CHECK(ResolveAppName(L"mpc-hc64.exe", L"", user, false) == L"MPC-HC");
    CHECK(ResolveAppName(L"ignored.exe", L"", user, false) == L"Ignored"); // 空名稱不採用
    CHECK(ContainsNoCase(L"AbCdEf", L"cDe"));
    CHECK(!ContainsNoCase(L"abc", L""));
    CHECK(!ContainsNoCase(L"ab", L"abc"));
}

// ---------------------------------------------------------------------------
// 封面
// ---------------------------------------------------------------------------
TEST_CASE("Cover: WIC decode to PBGRA, downscale and compare")
{
    ComInit com;
    auto tiny = MakePngStream(40, 20);
    CHECK(tiny != nullptr);
    if (!tiny)
        return;
    auto image = DecodeCoverImage(tiny.Get(), 256);
    CHECK(image != nullptr);
    if (!image)
        return;
    CHECK(image->width == 40 && image->height == 20);
    CHECK(image->pixels.size() == 40u * 20u * 4u);
    // PBGRA：左上紅（B=0, G=0, R=255, A=255）、右下藍
    CHECK(image->pixels[0] == 0 && image->pixels[2] == 255 && image->pixels[3] == 255);
    const size_t last = image->pixels.size() - 4;
    CHECK(image->pixels[last] == 255 && image->pixels[last + 2] == 0);

    auto big = MakePngStream(600, 300);
    auto scaled = big ? DecodeCoverImage(big.Get(), 256) : nullptr;
    CHECK(scaled != nullptr);
    if (scaled)
        CHECK(scaled->width == 256 && scaled->height == 128);

    // 同一張圖解碼兩次：像素相同
    auto again = MakePngStream(40, 20);
    auto image2 = again ? DecodeCoverImage(again.Get(), 256) : nullptr;
    CHECK(SameCoverPixels(image.get(), image2.get()));
    CHECK(!SameCoverPixels(image.get(), scaled.get()));
    CHECK(!SameCoverPixels(image.get(), nullptr));
    CHECK(SameCoverPixels(nullptr, nullptr));

    // 不是圖片的串流
    ComPtr<IStream> junk;
    const BYTE bytes[]{ 1, 2, 3, 4, 5, 6, 7, 8 };
    junk.Attach(SHCreateMemStream(bytes, sizeof(bytes)));
    CHECK(DecodeCoverImage(junk.Get(), 256) == nullptr);
    CHECK(DecodeCoverImage(nullptr, 256) == nullptr);
}

TEST_CASE("Cover: cache scales once per size and evicts old entries")
{
    auto img = std::make_shared<CoverImage>();
    img->width = 8;
    img->height = 4;
    img->pixels.assign(8 * 4 * 4, 0xFF); // 不透明白色
    std::shared_ptr<const CoverImage> cover = img;

    CoverCache cache;
    Gdiplus::Bitmap* a = cache.Get(cover, 16, 0);
    CHECK(a != nullptr);
    CHECK(cache.Get(cover, 16, 0) == a); // 命中快取
    CHECK(cache.Size() == 1);
    if (a)
    {
        CHECK(a->GetWidth() == 16 && a->GetHeight() == 16);
        Gdiplus::Color c;
        a->GetPixel(8, 8, &c);
        CHECK(c.GetA() == 255 && c.GetR() == 255);
    }
    // 圓角：角落透明、中央不透明
    Gdiplus::Bitmap* r = cache.Get(cover, 16, 6);
    CHECK(r != nullptr && r != a);
    if (r)
    {
        Gdiplus::Color corner;
        Gdiplus::Color center;
        r->GetPixel(0, 0, &corner);
        r->GetPixel(8, 8, &center);
        CHECK(corner.GetA() < 40);
        CHECK(center.GetA() == 255);
    }
    for (int side = 20; side < 30; ++side)
        cache.Get(cover, side, 0);
    CHECK(cache.Size() <= 6);
    CHECK(cache.Get(nullptr, 16, 0) == nullptr);
    CHECK(cache.Get(cover, 0, 0) == nullptr);
}

// ---------------------------------------------------------------------------
// 繪圖端的媒體內容
// ---------------------------------------------------------------------------
TEST_CASE("MediaView: templates and no-media text")
{
    Config cfg;
    cfg.noMediaText = L"(nothing)";
    MediaSnapshot s;
    s.hasSession = true;
    s.status = PlaybackState::Paused;
    s.title = L"Song";
    s.artist = L"Singer";
    MediaView v = MakeMediaView(s, cfg, L"Spotify", L"Paused");
    CHECK(v.hasSession && v.status == PlaybackState::Paused);
    CHECK(v.single == L"Song - Singer");
    CHECK(v.line1 == L"Song");
    CHECK(v.line2 == L"Singer");

    // 第二行為空時不換成提示文字（第一行置中）
    s.artist.clear();
    v = MakeMediaView(s, cfg, L"Spotify", L"Paused");
    CHECK(v.line1 == L"Song" && v.line2.empty());

    // 沒有工作階段：單行與第一行顯示提示文字
    v = MakeMediaView(MediaSnapshot{}, cfg, L"", L"");
    CHECK(!v.hasSession);
    CHECK(v.single == L"(nothing)");
    CHECK(v.line1 == L"(nothing)" && v.line2.empty());
}

TEST_CASE("Renderer: status icons and cover fallback draw pixels")
{
    DibSurface target;
    CHECK(target.Ensure(64, 24));
    auto* px = static_cast<std::uint32_t*>(target.Bits());
    auto count_changed = [&]
    {
        GdiFlush();
        int changed = 0;
        for (int i = 0; i < 64 * 24; ++i)
            changed += px[i] != 0xFF000000u ? 1 : 0;
        return changed;
    };

    for (PlaybackState state : { PlaybackState::Playing, PlaybackState::Paused, PlaybackState::Stopped })
    {
        std::fill(px, px + 64 * 24, 0xFF000000u);
        {
            DibSurface scratch;
            PargbCanvas canvas(scratch, target.Dc(), 0, 0, 64, 24);
            CHECK(canvas.Ok());
            RenderStatusIcon(canvas.Graphics(), Gdiplus::RectF(2.0f, 2.0f, 20.0f, 20.0f), state, RGB(255, 255, 255));
        }
        const int changed = count_changed();
        CHECK(changed > 60);
        CHECK(px[23 * 64 + 63] == 0xFF000000u); // 圖示框外不受影響
    }

    // 沒有封面：音符圖示
    std::fill(px, px + 64 * 24, 0xFF000000u);
    {
        DibSurface scratch;
        PargbCanvas canvas(scratch, target.Dc(), 0, 0, 64, 24);
        ItemDrawInfo info;
        info.textColor = RGB(255, 255, 255);
        CoverCache covers;
        RenderCover(canvas.Graphics(), 2, 2, 20, MediaView{}, Config{}, info, covers);
    }
    CHECK(count_changed() > 200);
}
