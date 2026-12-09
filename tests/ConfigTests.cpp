#include "TestFramework.h"
#include "TestUtil.h"

#include "Config.h"

using namespace av;
using avtest::MakeTempDir;

TEST_CASE("Config: missing file gives defaults")
{
    Config c = LoadConfig(MakeTempDir() + L"does-not-exist.ini");
    CHECK(c == Config{});
    CHECK(c.fps == 30);
    CHECK(c.templateSingle == L"{title}[ - {artist}]");
    CHECK(c.gradientTop == RGB(0xB4, 0x4C, 0xFF));
}

TEST_CASE("Config: save creates UTF-16 LE file with BOM and round-trips")
{
    std::wstring path = MakeTempDir() + kConfigFileName;
    Config c;
    c.fps = 60;
    c.language = LanguageSetting::English;
    c.customTextColorEnabled = true;
    c.customTextColor = RGB(0x12, 0x34, 0x56);
    c.templateSingle = L"  [{artist} - ]{title}  "; // 前後空白必須保留
    c.noMediaText = L"沒有播放中的媒體";
    c.marqueePauseSec = 2.25;
    c.items[Index(ItemKind::MediaInfo)].mode = LayoutMode::Double;
    c.items[Index(ItemKind::AudioSpectrum)].doubleLineExclusive = true;
    c.items[Index(ItemKind::MediaPanelTop)].padding = 7;
    c.doubleCover = DoubleCoverPosition::Right;
    c.doubleLine2 = DoubleLineContent::Line2;
    c.sliceGap = SliceGapMode::Skip;
    c.gain = 3.5;
    c.noiseFloorDb = -82.5;
    c.colorMode = SpectrumColorMode::FollowText;
    c.idleBehavior = IdleBehavior::Hide;
    c.appNames = { { L"MyPlayer.exe", L"我的播放器" } };

    CHECK(SaveConfig(path, c));
    CHECK(avtest::HasUtf16Bom(path));
    Config loaded = LoadConfig(path);
    CHECK(loaded == c);
    CHECK(loaded.templateSingle == L"  [{artist} - ]{title}  ");
    CHECK(loaded.noMediaText == L"沒有播放中的媒體");
}

TEST_CASE("Config: invalid values fall back to per-field defaults")
{
    std::wstring path = MakeTempDir() + kConfigFileName;
    avtest::WriteUtf16(path, L"[General]\r\n"
                             L"Fps=45\r\n"
                             L"Language=klingon\r\n"
                             L"CustomTextColor=#12345\r\n"
                             L"DoubleClickOpensSettings=false\r\n"
                             L"[Media]\r\n"
                             L"TextMaxWidth=39\r\n"
                             L"MarqueePause=abc\r\n"
                             L"CoverRadius=20\r\n"
                             L"[Spectrum]\r\n"
                             L"Bands=64\r\n"
                             L"Gain=0.05\r\n"
                             L"NoiseFloorDb=-80.5\r\n"
                             L"ColorMode=SOLID\r\n"
                             L"BarWidth=3x\r\n"
                             L"DecayMs=99999999999999999999\r\n"
                             L"[Layout]\r\n"
                             L"PanelElements=cover,icon,text\r\n"
                             L"[Item.MediaInfo]\r\n"
                             L"LayoutMode=double\r\n"
                             L"Padding=21\r\n");
    Config c = LoadConfig(path);
    const Config d;
    CHECK(c.fps == d.fps);                   // 只接受 15/30/60
    CHECK(c.language == d.language);         // 未知的列舉值
    CHECK(c.customTextColor == d.customTextColor);
    CHECK(c.doubleClickOpensSettings == false);
    CHECK(c.textMaxWidth == d.textMaxWidth); // 低於下限
    CHECK(c.marqueePauseSec == d.marqueePauseSec);
    CHECK(c.coverRadius == 20);              // 上限本身合法
    CHECK(c.bands == 64);
    CHECK(c.gain == d.gain);
    CHECK(c.noiseFloorDb == -80.5);
    CHECK(c.colorMode == SpectrumColorMode::Solid); // 列舉名稱不分大小寫
    CHECK(c.barWidth == d.barWidth);
    CHECK(c.decayMs == d.decayMs); // 溢位
    CHECK(c.panelElements == d.panelElements); // 缺少元素
    CHECK(c.Layout(ItemKind::MediaInfo).mode == LayoutMode::Double);
    CHECK(c.Layout(ItemKind::MediaInfo).padding == d.Layout(ItemKind::MediaInfo).padding);
}

TEST_CASE("Config: PanelElements order and disabled flags")
{
    std::wstring path = MakeTempDir() + kConfigFileName;
    avtest::WriteUtf16(path, L"[Layout]\r\nPanelElements= spectrum, -cover ,text,-icon\r\n");
    Config c = LoadConfig(path);
    CHECK(c.panelElements[0] == (PanelElementSlot{ PanelElement::Spectrum, true }));
    CHECK(c.panelElements[1] == (PanelElementSlot{ PanelElement::Cover, false }));
    CHECK(c.panelElements[2] == (PanelElementSlot{ PanelElement::Text, true }));
    CHECK(c.panelElements[3] == (PanelElementSlot{ PanelElement::StatusIcon, false }));

    // 重複的元素 → 預設值
    avtest::WriteUtf16(path, L"[Layout]\r\nPanelElements=cover,cover,text,icon\r\n");
    CHECK(LoadConfig(path).panelElements == Config{}.panelElements);

    // 存檔後讀回
    std::wstring path2 = MakeTempDir() + kConfigFileName;
    CHECK(SaveConfig(path2, c));
    CHECK(LoadConfig(path2).panelElements == c.panelElements);
}

TEST_CASE("Config: [AppNames] section")
{
    std::wstring path = MakeTempDir() + kConfigFileName;
    avtest::WriteUtf16(path, L"[AppNames]\r\n"
                             L"; 註解\r\n"
                             L"Spotify.exe = Spotify Premium\r\n"
                             L"\"Quoted\"=\"網易雲音樂\"\r\n"
                             L"no-equals-sign\r\n"
                             L"Empty=\r\n");
    Config c = LoadConfig(path);
    CHECK(c.appNames.size() == 2);
    if (c.appNames.size() == 2)
    {
        CHECK(c.appNames[0].first == L"Spotify.exe");
        CHECK(c.appNames[0].second == L"Spotify Premium");
        CHECK(c.appNames[1].first == L"Quoted");
        CHECK(c.appNames[1].second == L"網易雲音樂");
    }

    // 已存在的檔案：存檔不改動 [AppNames]
    Config other;
    other.fps = 15;
    CHECK(SaveConfig(path, other));
    Config reloaded = LoadConfig(path);
    CHECK(reloaded.fps == 15);
    CHECK(reloaded.appNames == c.appNames);
}

TEST_CASE("Config: UTF-8 files are converted to UTF-16 LE")
{
    for (bool bom : { false, true })
    {
        std::wstring path = MakeTempDir() + kConfigFileName;
        avtest::WriteUtf8(path, L"[Media]\r\nNoMediaText=沒有媒體 ♪\r\n[General]\r\nFps=15\r\n", bom);
        Config c = LoadConfig(path);
        CHECK(c.noMediaText == L"沒有媒體 ♪");
        CHECK(c.fps == 15);
        CHECK(avtest::HasUtf16Bom(path));
        // 之後的存檔也必須是 Unicode
        c.noMediaText = L"暫停中";
        CHECK(SaveConfig(path, c));
        CHECK(LoadConfig(path).noMediaText == L"暫停中");
    }
}

TEST_CASE("Config: hex colors")
{
    CHECK(ParseHexColor(L"#3FA9F5") == RGB(0x3F, 0xA9, 0xF5));
    CHECK(ParseHexColor(L"#b44cff") == RGB(0xB4, 0x4C, 0xFF));
    CHECK(!ParseHexColor(L"3FA9F5"));
    CHECK(!ParseHexColor(L"#3FA9F"));
    CHECK(!ParseHexColor(L"#3FA9FG"));
    CHECK(!ParseHexColor(L""));
    CHECK(FormatHexColor(RGB(0x3F, 0xA9, 0xF5)) == L"#3FA9F5");
}

TEST_CASE("ConfigStore: creates file, detects external edits, ignores own saves")
{
    std::wstring path = MakeTempDir() + kConfigFileName;
    ConfigStore store;
    store.CheckExternalChange(); // 初始化前呼叫不應有作用
    CHECK(!store.ReloadIfChanged());

    store.Initialize(path);
    CHECK(GetFileWriteTime(path).has_value());
    CHECK(*store.Get() == Config{});
    CHECK(store.Path() == path);

    store.CheckExternalChange();
    CHECK(!store.ReloadIfChanged());

    // 外部修改（例如使用者用記事本編輯）
    Sleep(30);
    Config edited;
    edited.fps = 60;
    CHECK(SaveConfig(path, edited));
    store.CheckExternalChange();
    CHECK(store.ReloadIfChanged());
    CHECK(store.Get()->fps == 60);
    CHECK(!store.ReloadIfChanged());

    // 自己存檔（設定視窗的「套用」）不觸發重新載入
    Sleep(30);
    Config applied = *store.Get();
    applied.bands = 32;
    CHECK(store.Apply(applied));
    CHECK(store.Get()->bands == 32);
    store.CheckExternalChange();
    CHECK(!store.ReloadIfChanged());
    CHECK(LoadConfig(path).bands == 32);

    // 修改時間改變但內容相同：不算變更
    Sleep(30);
    CHECK(SaveConfig(path, applied));
    store.CheckExternalChange();
    CHECK(!store.ReloadIfChanged());
}

TEST_CASE("Config: ResolveConfigDirectory")
{
    std::wstring dir = MakeTempDir();
    CHECK(ResolveConfigDirectory(dir) == dir);
    std::wstring no_slash = dir.substr(0, dir.size() - 1);
    CHECK(ResolveConfigDirectory(no_slash) == dir);

    // 宿主目錄無法使用 → 退回模組所在目錄（測試中是測試執行檔的目錄）
    std::wstring fallback = ResolveConfigDirectory(L"Q:\\no\\such\\dir\\");
    CHECK(!fallback.empty());
    CHECK(fallback != L"Q:\\no\\such\\dir\\");
    CHECK(fallback.back() == L'\\');
}
