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
    c.doubleElements[0].placement = DoublePlacement::Right;
    c.doubleElements[2].width = 200;
    c.panelElements[3].width = 80;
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

TEST_CASE("Config: PanelElements width overrides")
{
    std::wstring path = MakeTempDir() + kConfigFileName;
    avtest::WriteUtf16(path, L"[Layout]\r\nPanelElements=cover@50,icon,text @ 200,-spectrum@80\r\n");
    Config c = LoadConfig(path);
    CHECK(c.panelElements[0] == (PanelElementSlot{ PanelElement::Cover, true, 0 })); // 封面沒有寬度覆寫
    CHECK(c.panelElements[2] == (PanelElementSlot{ PanelElement::Text, true, 200 }));
    CHECK(c.panelElements[3] == (PanelElementSlot{ PanelElement::Spectrum, false, 80 }));

    // 寬度超出範圍、單行清單帶位置 → 整個清單不採用
    for (const wchar_t* bad : { L"cover,icon,text@601,spectrum", L"cover,icon,text@x,spectrum",
                                L"cover:left,icon,text,spectrum" })
    {
        avtest::WriteUtf16(path, std::wstring(L"[Layout]\r\nPanelElements=") + bad + L"\r\n");
        CHECK(LoadConfig(path).panelElements == Config{}.panelElements);
    }

    std::wstring path2 = MakeTempDir() + kConfigFileName;
    CHECK(SaveConfig(path2, c));
    CHECK(LoadConfig(path2).panelElements == c.panelElements);
}

TEST_CASE("Config: DoubleElements placement, order and widths")
{
    // 預設值 = 封面左側跨兩行、第一行「圖示 + 第一行模板」、第二行「頻譜」
    const Config d;
    CHECK(d.doubleElements[0] == (DoubleElementSlot{ DoubleElement::Cover, DoublePlacement::Left }));
    CHECK(d.doubleElements[1] == (DoubleElementSlot{ DoubleElement::StatusIcon, DoublePlacement::Row1 }));
    CHECK(d.doubleElements[2] == (DoubleElementSlot{ DoubleElement::Line1, DoublePlacement::Row1 }));
    CHECK(d.doubleElements[3] == (DoubleElementSlot{ DoubleElement::Spectrum, DoublePlacement::Row2 }));
    CHECK(d.doubleElements[4] == (DoubleElementSlot{ DoubleElement::Line2, DoublePlacement::Hidden }));

    std::wstring path = MakeTempDir() + kConfigFileName;
    avtest::WriteUtf16(path, L"[Layout]\r\n"
                             L"DoubleElements=spectrum:RIGHT@60, line2:row2 , cover:hidden,line1:row1@180,icon:row1\r\n");
    Config c = LoadConfig(path);
    CHECK(c.doubleElements[0] == (DoubleElementSlot{ DoubleElement::Spectrum, DoublePlacement::Right, 60 }));
    CHECK(c.doubleElements[1] == (DoubleElementSlot{ DoubleElement::Line2, DoublePlacement::Row2, 0 }));
    CHECK(c.doubleElements[2] == (DoubleElementSlot{ DoubleElement::Cover, DoublePlacement::Hidden, 0 }));
    CHECK(c.doubleElements[3] == (DoubleElementSlot{ DoubleElement::Line1, DoublePlacement::Row1, 180 }));
    CHECK(c.doubleElements[4] == (DoubleElementSlot{ DoubleElement::StatusIcon, DoublePlacement::Row1, 0 }));

    std::wstring path2 = MakeTempDir() + kConfigFileName;
    CHECK(SaveConfig(path2, c));
    CHECK(LoadConfig(path2).doubleElements == c.doubleElements);

    // 缺少元素、重複、未知的位置、缺少位置、停用前綴 → 預設值
    for (const wchar_t* bad : { L"cover:left,icon:row1,line1:row1,spectrum:row2",
                                L"cover:left,icon:row1,line1:row1,spectrum:row2,line2:hidden,cover:right",
                                L"cover:top,icon:row1,line1:row1,spectrum:row2,line2:hidden",
                                L"cover,icon:row1,line1:row1,spectrum:row2,line2:hidden",
                                L"-cover:left,icon:row1,line1:row1,spectrum:row2,line2:hidden" })
    {
        avtest::WriteUtf16(path, std::wstring(L"[Layout]\r\nDoubleElements=") + bad + L"\r\n");
        CHECK(LoadConfig(path).doubleElements == d.doubleElements);
    }
}

TEST_CASE("Config: legacy two-line keys are converted and removed on save")
{
    std::wstring path = MakeTempDir() + kConfigFileName;
    avtest::WriteUtf16(path, L"[Layout]\r\nDoubleCover=right\r\nDoubleLine1=spectrum\r\nDoubleLine2=icon_line1\r\n");
    Config c = LoadConfig(path);
    CHECK(c.doubleElements[0] == (DoubleElementSlot{ DoubleElement::Cover, DoublePlacement::Right }));
    CHECK(c.doubleElements[1] == (DoubleElementSlot{ DoubleElement::Spectrum, DoublePlacement::Row1 }));
    CHECK(c.doubleElements[2] == (DoubleElementSlot{ DoubleElement::StatusIcon, DoublePlacement::Row2 }));
    CHECK(c.doubleElements[3] == (DoubleElementSlot{ DoubleElement::Line1, DoublePlacement::Row2 }));
    CHECK(c.doubleElements[4] == (DoubleElementSlot{ DoubleElement::Line2, DoublePlacement::Hidden }));

    // 舊版的預設組合 = 新版的預設值
    avtest::WriteUtf16(path, L"[Layout]\r\nDoubleCover=left\r\nDoubleLine1=icon_line1\r\nDoubleLine2=spectrum\r\n");
    CHECK(LoadConfig(path).doubleElements == Config{}.doubleElements);

    // 兩行選同一種內容：只保留第一行；只有部分鍵時其餘用舊版預設值
    avtest::WriteUtf16(path, L"[Layout]\r\nDoubleCover=none\r\nDoubleLine1=line2\r\nDoubleLine2=line2\r\n");
    c = LoadConfig(path);
    CHECK(c.doubleElements[0] == (DoubleElementSlot{ DoubleElement::Line2, DoublePlacement::Row1 }));
    for (int i = 1; i < kDoubleElementCount; ++i)
        CHECK(c.doubleElements[i].placement == DoublePlacement::Hidden);
    avtest::WriteUtf16(path, L"[Layout]\r\nDoubleLine2=line2\r\n");
    c = LoadConfig(path);
    CHECK(c.doubleElements[0] == (DoubleElementSlot{ DoubleElement::Cover, DoublePlacement::Left }));
    CHECK(c.doubleElements[3] == (DoubleElementSlot{ DoubleElement::Line2, DoublePlacement::Row2 }));
    CHECK(c.doubleElements[4] == (DoubleElementSlot{ DoubleElement::Spectrum, DoublePlacement::Hidden }));

    // 新舊並存時以 DoubleElements 為準；存檔後舊鍵被刪除
    avtest::WriteUtf16(path, L"[Layout]\r\nDoubleCover=right\r\n"
                             L"DoubleElements=cover:hidden,icon:row1,line1:row1,spectrum:row2,line2:hidden\r\n");
    c = LoadConfig(path);
    CHECK(c.doubleElements[0].placement == DoublePlacement::Hidden);
    CHECK(SaveConfig(path, c));
    wchar_t buf[64]{};
    GetPrivateProfileStringW(L"Layout", L"DoubleCover", L"<none>", buf, 64, path.c_str());
    CHECK(std::wstring(buf) == L"<none>");
    CHECK(LoadConfig(path).doubleElements == c.doubleElements);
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

TEST_CASE("Config: spectrum display settings round-trip; old files keep the defaults")
{
    std::wstring path = MakeTempDir() + kConfigFileName;
    Config c;
    c.style = SpectrumStyle::Spectrogram;
    c.minFreqHz = 50;
    c.maxFreqHz = 12000;
    c.freqScale = FreqScale::Mel;
    c.maxDb = -6.5;
    c.channels = ChannelLayout::LeftRight;
    c.barMirror = BarMirror::Horizontal;
    c.peakAverage = 8;
    c.ledEnabled = true;
    c.ledHeight = 3;
    c.ledGap = 2;
    c.minBarHeight = 1;
    c.lineMirror = true;
    c.lineFill = LineFill::Solid;
    c.lineFillAlpha = 70;
    c.lineWidth = 2.5;
    c.lineSmooth = false;
    c.spectrogramSeconds = 12.5;
    c.spectrogramColors = SpectrogramColors::Gray;
    c.spectrogramGamma = 0.6;
    c.spectrogramBackground = SpectrogramBackground::Opaque;
    c.waveLineWidth = 2.0;
    c.waveMs = 120;
    c.waveFill = true;
    c.waveFillAlpha = 25;
    CHECK(SaveConfig(path, c));
    CHECK(LoadConfig(path) == c);

    // 舊版設定檔沒有這些鍵：維持預設值（長條、24 條、雙色漸層）
    std::wstring old = MakeTempDir() + kConfigFileName;
    avtest::WriteUtf16(old, L"[Spectrum]\r\n"
                            L"Enabled=1\r\n"
                            L"Bands=24\r\n"
                            L"ColorMode=gradient\r\n");
    const Config loaded = LoadConfig(old);
    CHECK(loaded == Config{});
    CHECK(loaded.style == SpectrumStyle::Bars);
    CHECK(loaded.freqScale == FreqScale::Log);
    CHECK(loaded.channels == ChannelLayout::Mix);
}

TEST_CASE("Config: invalid spectrum display settings fall back to defaults")
{
    std::wstring path = MakeTempDir() + kConfigFileName;
    avtest::WriteUtf16(path, L"[Spectrum]\r\n"
                             L"Style=circle\r\n"
                             L"FreqScale=bark\r\n"
                             L"MaxDb=30\r\n"
                             L"PeakAverage=0\r\n"
                             L"LedHeight=50\r\n"
                             L"LineWidth=0.1\r\n"
                             L"SpectrogramGamma=9\r\n"
                             L"WaveMs=2000\r\n"
                             L"Channels=surround\r\n");
    CHECK(LoadConfig(path) == Config{});

    // 最高頻率不到最低頻率的兩倍：兩者都改回預設值
    avtest::WriteUtf16(path, L"[Spectrum]\r\n"
                             L"MinFreq=1500\r\n"
                             L"MaxFreq=2000\r\n"
                             L"Style=waveform\r\n");
    const Config c = LoadConfig(path);
    CHECK(c.minFreqHz == 30);
    CHECK(c.maxFreqHz == 16000);
    CHECK(c.style == SpectrumStyle::Waveform);
}
