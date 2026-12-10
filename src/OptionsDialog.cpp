#include "OptionsDialog.h"

#include "DrawContext.h"
#include "ItemKind.h"
#include "Renderer.h"
#include "resource.h"

#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <uxtheme.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <span>
#include <vector>

namespace av
{
namespace
{
enum Page
{
    kGeneral,
    kMedia,
    kLayout,
    kSpectrum,
    kIdle,
    kPageCount,
};

constexpr int kPageTemplates[kPageCount]{ IDD_PAGE_GENERAL, IDD_PAGE_MEDIA, IDD_PAGE_LAYOUT, IDD_PAGE_SPECTRUM,
                                          IDD_PAGE_IDLE };
constexpr unsigned kTabTitles[kPageCount]{ IDS_TAB_GENERAL, IDS_TAB_MEDIA, IDS_TAB_LAYOUT, IDS_TAB_SPECTRUM,
                                           IDS_TAB_IDLE };

// 控制項 ID 的百位數決定所在分頁（resource.h）
int PageOfControl(int id)
{
    switch (id / 100)
    {
    case 20: return kGeneral;
    case 21: return kMedia;
    case 22: return kLayout;
    case 23:
    case 25: return kSpectrum; // 25xx：頻譜分頁的第二段 ID
    case 24: return kIdle;
    default: return -1;
    }
}

struct ColorButton
{
    int id;
    COLORREF Config::*field;
};
constexpr ColorButton kColorButtons[]{
    { IDC_GEN_TEXTCOLOR_BTN, &Config::customTextColor }, { IDC_SPE_SOLID_BTN, &Config::solidColor },
    { IDC_SPE_BOTTOM_BTN, &Config::gradientBottom },     { IDC_SPE_TOP_BTN, &Config::gradientTop },
    { IDC_SPE_PEAKCOLOR_BTN, &Config::peakColor },
};

// 「插入」按鈕 → 對應的模板編輯框
struct InsertButton
{
    int button;
    int edit;
};
constexpr InsertButton kInsertButtons[]{
    { IDC_MED_SINGLE_INS, IDC_MED_SINGLE },
    { IDC_MED_LINE1_INS, IDC_MED_LINE1 },
    { IDC_MED_LINE2_INS, IDC_MED_LINE2 },
};

// 依「顯示種類」顯示的控制項（其他種類的控制項隱藏）
constexpr int kBarsControls[]{
    IDC_SPE_BARW_LABEL,    IDC_SPE_BARW,    IDC_SPE_BARW_UNIT,    IDC_SPE_BARGAP_LABEL, IDC_SPE_BARGAP,
    IDC_SPE_BARGAP_UNIT,   IDC_SPE_RADIUS_LABEL, IDC_SPE_RADIUS, IDC_SPE_RADIUS_UNIT, IDC_SPE_MINBAR_LABEL,
    IDC_SPE_MINBAR,        IDC_SPE_MINBAR_UNIT, IDC_SPE_MIRROR_LABEL, IDC_SPE_MIRROR, IDC_SPE_PEAKAVG_LABEL,
    IDC_SPE_PEAKAVG,       IDC_SPE_PEAKAVG_UNIT, IDC_SPE_LED,      IDC_SPE_LEDH_LABEL,  IDC_SPE_LEDH,
    IDC_SPE_LEDH_UNIT,     IDC_SPE_LEDGAP_LABEL, IDC_SPE_LEDGAP,  IDC_SPE_LEDGAP_UNIT,
};
constexpr int kLineControls[]{
    IDC_SPE_LINEW_LABEL, IDC_SPE_LINEW,      IDC_SPE_LINEW_UNIT, IDC_SPE_SMOOTH_LABEL, IDC_SPE_SMOOTH,
    IDC_SPE_LINEMIRROR,  IDC_SPE_FILL_LABEL, IDC_SPE_FILL,       IDC_SPE_FILLA_LABEL,  IDC_SPE_FILLA,
    IDC_SPE_FILLA_UNIT,
};
constexpr int kSpectrogramControls[]{
    IDC_SPE_SGSEC_LABEL, IDC_SPE_SGSEC,      IDC_SPE_SGSEC_UNIT, IDC_SPE_SGCOLOR_LABEL, IDC_SPE_SGCOLOR,
    IDC_SPE_GAMMA_LABEL, IDC_SPE_GAMMA,      IDC_SPE_GAMMA_UNIT, IDC_SPE_SGBG_LABEL,    IDC_SPE_SGBG,
};
constexpr int kWaveformControls[]{
    IDC_SPE_WAVEW_LABEL, IDC_SPE_WAVEW,      IDC_SPE_WAVEW_UNIT,  IDC_SPE_WAVEMS_LABEL, IDC_SPE_WAVEMS,
    IDC_SPE_WAVEMS_UNIT, IDC_SPE_WAVEFILL,   IDC_SPE_WAVEFA_LABEL, IDC_SPE_WAVEFA,      IDC_SPE_WAVEFA_UNIT,
};
// 頻譜分頁中所有可停用的控制項（「顯示頻譜」以外）
constexpr int kSpectrumFirstId = IDC_SPE_BANDS_LABEL;
constexpr int kSpectrumLastId = IDC_SPE_PEAKCOLOR_BTN;
constexpr int kSpectrumFirstId2 = IDC_SPE_STYLE_LABEL;
constexpr int kSpectrumLastId2 = IDC_SPE_WAVEFA_UNIT;

constexpr int kPlaceholderCount = 10; // IDS_PH_FIRST … IDS_PH_FIRST + 9
constexpr UINT kMenuSection = 100;
constexpr UINT_PTR kRefreshTimer = 1;
constexpr UINT kRefreshMs = 1000;
constexpr UINT kMsgRelayout = WM_APP + 1;

HWND g_dialog = nullptr; // 只在 UI 執行緒存取

COLORREF Blend(COLORREF a, COLORREF b)
{
    return RGB((GetRValue(a) + GetRValue(b)) / 2, (GetGValue(a) + GetGValue(b)) / 2, (GetBValue(a) + GetBValue(b)) / 2);
}

class OptionsDialog
{
public:
    explicit OptionsDialog(const OptionsDialogHost& host)
        : m_host(host), m_work(*host.currentConfig()), m_lang(host.resolveLanguage(m_work))
    {
        m_customColors.fill(RGB(255, 255, 255));
    }

    bool Run(HWND parent)
    {
        INITCOMMONCONTROLSEX icc{ sizeof(icc), ICC_TAB_CLASSES | ICC_LISTVIEW_CLASSES | ICC_STANDARD_CLASSES };
        InitCommonControlsEx(&icc);
        DialogBoxParamW(ThisModule(), MAKEINTRESOURCEW(IDD_OPTIONS), parent, &MainProc,
                        reinterpret_cast<LPARAM>(this));
        return m_applied;
    }

private:
    // ---------------------------------------------------------------------
    // 視窗程序
    // ---------------------------------------------------------------------
    static INT_PTR CALLBACK MainProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
    {
        if (msg == WM_INITDIALOG)
            SetWindowLongPtrW(hwnd, DWLP_USER, lp);
        auto* self = reinterpret_cast<OptionsDialog*>(GetWindowLongPtrW(hwnd, DWLP_USER));
        if (self == nullptr)
            return FALSE;
        return Guarded<INT_PTR>(FALSE, [&] { return self->OnMain(hwnd, msg, wp, lp); });
    }

    static INT_PTR CALLBACK PageProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
    {
        if (msg == WM_INITDIALOG)
        {
            SetWindowLongPtrW(hwnd, DWLP_USER, lp);
            return FALSE;
        }
        auto* self = reinterpret_cast<OptionsDialog*>(GetWindowLongPtrW(hwnd, DWLP_USER));
        if (self == nullptr)
            return FALSE;
        return Guarded<INT_PTR>(FALSE, [&] { return self->OnPage(msg, wp, lp); });
    }

    INT_PTR OnMain(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
    {
        switch (msg)
        {
        case WM_INITDIALOG: OnInit(hwnd); return TRUE;
        case WM_COMMAND:
            switch (LOWORD(wp))
            {
            case IDOK:
                if (!m_dirty || Apply())
                    EndDialog(hwnd, IDOK);
                return TRUE;
            case IDCANCEL: EndDialog(hwnd, IDCANCEL); return TRUE;
            case IDC_APPLY: Apply(); return TRUE;
            default: return FALSE;
            }
        case WM_NOTIFY:
        {
            const auto* hdr = reinterpret_cast<const NMHDR*>(lp);
            if (hdr->hwndFrom == m_tab && hdr->code == TCN_SELCHANGE)
            {
                ShowPage(TabCtrl_GetCurSel(m_tab));
                return TRUE;
            }
            return FALSE;
        }
        case WM_TIMER:
            if (wp == kRefreshTimer)
                RefreshDynamic();
            return TRUE;
        case WM_DPICHANGED:
            // 預設處理（Per-Monitor v2 對話框自動縮放）完成之後，再重新放置分頁
            PostMessageW(hwnd, kMsgRelayout, 0, 0);
            return FALSE;
        case kMsgRelayout:
            LayoutPages();
            AutosizeLists();
            return TRUE;
        case WM_DESTROY:
            KillTimer(hwnd, kRefreshTimer);
            g_dialog = nullptr;
            return FALSE;
        default: return FALSE;
        }
    }

    INT_PTR OnPage(UINT msg, WPARAM wp, LPARAM lp)
    {
        switch (msg)
        {
        case WM_COMMAND: return OnPageCommand(LOWORD(wp), HIWORD(wp)) ? TRUE : FALSE;
        case WM_NOTIFY:
        {
            const auto* hdr = reinterpret_cast<const NMHDR*>(lp);
            if (hdr->idFrom == IDC_LAY_PANEL_LIST && hdr->code == LVN_ITEMCHANGED)
            {
                OnPanelListChanged(*reinterpret_cast<const NMLISTVIEW*>(lp));
                return TRUE;
            }
            if (hdr->idFrom == IDC_LAY_DLIST && hdr->code == LVN_ITEMCHANGED)
            {
                OnDoubleListChanged(*reinterpret_cast<const NMLISTVIEW*>(lp));
                return TRUE;
            }
            return FALSE;
        }
        case WM_DRAWITEM:
        {
            const auto* d = reinterpret_cast<const DRAWITEMSTRUCT*>(lp);
            if (d->CtlType == ODT_BUTTON)
            {
                DrawColorButton(*d);
                return TRUE;
            }
            if (d->CtlType == ODT_STATIC && d->CtlID == IDC_LAY_PREVIEW)
            {
                DrawLayoutPreview(*d);
                return TRUE;
            }
            return FALSE;
        }
        default: return FALSE;
        }
    }

    bool OnPageCommand(int id, int code)
    {
        if (m_loading)
            return false;
        if (code == BN_CLICKED)
        {
            for (const ColorButton& b : kColorButtons)
                if (b.id == id)
                {
                    PickColor(b);
                    return true;
                }
            for (const InsertButton& b : kInsertButtons)
                if (b.button == id)
                {
                    InsertPlaceholder(b);
                    return true;
                }
            switch (id)
            {
            case IDC_GEN_OPEN_INI:
                if (!m_host.configPath.empty())
                    ShellExecuteW(m_hwnd, L"open", m_host.configPath.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                return true;
            case IDC_LAY_UP: MovePanelElement(-1); return true;
            case IDC_LAY_DOWN: MovePanelElement(+1); return true;
            case IDC_LAY_DUP: MoveDoubleElement(-1); return true;
            case IDC_LAY_DDOWN: MoveDoubleElement(+1); return true;
            default:
                // 核取方塊
                MarkDirty();
                UpdateEnables();
                if (id == IDC_MED_TEXT)
                    UpdatePreview();
                return true;
            }
        }
        if (code == EN_CHANGE)
        {
            MarkDirty();
            if (id == IDC_MED_SINGLE || id == IDC_MED_LINE1 || id == IDC_MED_LINE2)
                UpdatePreview();
            if (id == IDC_LAY_SWIDTH || id == IDC_LAY_DWIDTH)
                OnWidthEdited(id);
            return true;
        }
        if (code == CBN_SELCHANGE)
        {
            if (id == IDC_LAY_ITEM)
                SwitchLayoutItem();
            else
                MarkDirty();
            if (id == IDC_SPE_STYLE)
                ShowStyleControls();
            if (id == IDC_LAY_DPOS)
                OnPlacementChanged();
            UpdateEnables();
            return true;
        }
        return false;
    }

    // ---------------------------------------------------------------------
    // 初始化與版面
    // ---------------------------------------------------------------------
    void OnInit(HWND hwnd)
    {
        m_hwnd = hwnd;
        g_dialog = hwnd;
        m_tab = GetDlgItem(hwnd, IDC_TAB);
        // 分頁是 Tab 控制項的子視窗：讓 Tab 鍵能進入分頁、避免 Tab 控制項重畫時蓋過分頁
        SetWindowLongPtrW(m_tab, GWL_EXSTYLE, GetWindowLongPtrW(m_tab, GWL_EXSTYLE) | WS_EX_CONTROLPARENT);
        SetWindowLongPtrW(m_tab, GWL_STYLE, GetWindowLongPtrW(m_tab, GWL_STYLE) | WS_CLIPCHILDREN);

        for (int i = 0; i < kPageCount; ++i)
        {
            TCITEMW item{};
            item.mask = TCIF_TEXT;
            item.pszText = const_cast<wchar_t*>(L"");
            TabCtrl_InsertItem(m_tab, i, &item);
            m_pages[i] = CreateDialogParamW(ThisModule(), MAKEINTRESOURCEW(kPageTemplates[i]), m_tab, &PageProc,
                                            reinterpret_cast<LPARAM>(this));
            if (m_pages[i] != nullptr)
                EnableThemeDialogTexture(m_pages[i], ETDT_ENABLETAB);
        }

        // 單行元素：勾選 = 顯示；欄位：名稱、寬度。雙行元素：名稱、位置、寬度
        auto setup_list = [](HWND list, DWORD extra, int columns)
        {
            ListView_SetExtendedListViewStyle(list, extra | LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
            for (int i = 0; i < columns; ++i)
            {
                LVCOLUMNW col{};
                col.mask = LVCF_WIDTH;
                col.cx = 60;
                ListView_InsertColumn(list, i, &col);
            }
        };
        setup_list(Ctl(IDC_LAY_PANEL_LIST), LVS_EX_CHECKBOXES, 2);
        setup_list(Ctl(IDC_LAY_DLIST), 0, 3);

        m_loading = true;
        ApplyTexts();
        LoadAll();
        m_loading = false;
        UpdateEnables();
        RefreshDynamic();
        LayoutPages();
        AutosizeLists();
        ShowPage(0);
        SetDirty(false);
        SetTimer(hwnd, kRefreshTimer, kRefreshMs, nullptr);
    }

    void LayoutPages()
    {
        RECT rc{};
        GetClientRect(m_tab, &rc);
        TabCtrl_AdjustRect(m_tab, FALSE, &rc);
        for (HWND page : m_pages)
            if (page != nullptr)
                SetWindowPos(page, nullptr, rc.left, rc.top, rc.right - rc.left, rc.bottom - rc.top,
                             SWP_NOZORDER | SWP_NOACTIVATE);
    }

    void ShowPage(int index)
    {
        if (index < 0 || index >= kPageCount)
            return;
        if (TabCtrl_GetCurSel(m_tab) != index)
            TabCtrl_SetCurSel(m_tab, index);
        for (int i = 0; i < kPageCount; ++i)
            if (m_pages[i] != nullptr)
                ShowWindow(m_pages[i], i == index ? SW_SHOW : SW_HIDE);
    }

    // 依目前的介面語言設定所有控制項文字（字串 ID = 控制項 ID；下拉選單以 '|' 分隔項目）
    void ApplyTexts()
    {
        const bool was_loading = m_loading;
        m_loading = true;
        SetWindowTextW(m_hwnd, Str(IDS_SETTINGS_TITLE, m_lang).c_str());
        SetDlgItemTextW(m_hwnd, IDOK, Str(IDS_OK, m_lang).c_str());
        SetDlgItemTextW(m_hwnd, IDCANCEL, Str(IDS_CANCEL, m_lang).c_str());
        SetDlgItemTextW(m_hwnd, IDC_APPLY, Str(IDC_APPLY, m_lang).c_str());
        for (int i = 0; i < kPageCount; ++i)
        {
            TCITEMW item{};
            item.mask = TCIF_TEXT;
            item.pszText = const_cast<wchar_t*>(Str(kTabTitles[i], m_lang).c_str());
            TabCtrl_SetItem(m_tab, i, &item);
        }
        for (HWND page : m_pages)
        {
            if (page == nullptr)
                continue;
            for (HWND child = GetWindow(page, GW_CHILD); child != nullptr; child = GetWindow(child, GW_HWNDNEXT))
            {
                const int id = GetDlgCtrlID(child);
                wchar_t cls[32]{};
                GetClassNameW(child, cls, static_cast<int>(std::size(cls)));
                if (_wcsicmp(cls, WC_COMBOBOXW) == 0)
                {
                    std::vector<std::wstring> items;
                    if (id == IDC_LAY_ITEM)
                    {
                        for (int k = 0; k < kItemCount; ++k)
                            items.push_back(Str(IDS_ITEM_FIRST + k, m_lang));
                    }
                    else
                    {
                        items = SplitComboItems(Str(id, m_lang));
                    }
                    FillCombo(child, items);
                }
                else if (const std::wstring& text = Str(id, m_lang); !text.empty())
                {
                    SetWindowTextW(child, text.c_str());
                }
            }
        }
        FillPanelList(-1);
        FillDoubleList(-1);
        LoadElementEditors();
        ShowStyleControls();
        m_loading = was_loading;
    }

    // 頻譜分頁：只顯示目前「顯示種類」的設定，群組標題跟著換
    void ShowStyleControls()
    {
        const int style = std::clamp(Combo(IDC_SPE_STYLE), 0, static_cast<int>(SpectrumStyle::Waveform));
        auto show = [&](std::span<const int> ids, SpectrumStyle s)
        {
            for (int id : ids)
                ShowWindow(Ctl(id), style == static_cast<int>(s) ? SW_SHOWNA : SW_HIDE);
        };
        show(kBarsControls, SpectrumStyle::Bars);
        show(kLineControls, SpectrumStyle::Line);
        show(kSpectrogramControls, SpectrumStyle::Spectrogram);
        show(kWaveformControls, SpectrumStyle::Waveform);
        const std::vector<std::wstring> titles = SplitComboItems(Str(IDC_SPE_KIND_GROUP, m_lang));
        if (style < static_cast<int>(titles.size()))
            SetText(IDC_SPE_KIND_GROUP, titles[static_cast<size_t>(style)]);
    }

    static void FillCombo(HWND combo, const std::vector<std::wstring>& items)
    {
        LRESULT sel = SendMessageW(combo, CB_GETCURSEL, 0, 0);
        SendMessageW(combo, CB_RESETCONTENT, 0, 0);
        int widest = 0;
        HDC dc = GetDC(combo);
        HGDIOBJ old_font = SelectObject(dc, reinterpret_cast<HFONT>(SendMessageW(combo, WM_GETFONT, 0, 0)));
        for (const std::wstring& s : items)
        {
            SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(s.c_str()));
            SIZE size{};
            GetTextExtentPoint32W(dc, s.c_str(), static_cast<int>(s.size()), &size);
            widest = std::max(widest, static_cast<int>(size.cx));
        }
        SelectObject(dc, old_font);
        ReleaseDC(combo, dc);
        SendMessageW(combo, CB_SETCURSEL, sel >= 0 ? sel : 0, 0);
        // 下拉清單至少要放得下最長的項目（收合時的寬度維持版面設計）
        const UINT dpi = GetDpiForWindow(combo);
        const int padding = MulDiv(12, dpi != 0 ? static_cast<int>(dpi) : 96, 96) + GetSystemMetrics(SM_CXVSCROLL);
        SendMessageW(combo, CB_SETDROPPEDWIDTH, widest + padding, 0);
    }

    // ---------------------------------------------------------------------
    // 控制項存取
    // ---------------------------------------------------------------------
    HWND Ctl(int id) const
    {
        const int page = PageOfControl(id);
        return page >= 0 && m_pages[page] != nullptr ? GetDlgItem(m_pages[page], id) : nullptr;
    }
    void SetCheck(int id, bool v) const { SendMessageW(Ctl(id), BM_SETCHECK, v ? BST_CHECKED : BST_UNCHECKED, 0); }
    bool Check(int id) const { return SendMessageW(Ctl(id), BM_GETCHECK, 0, 0) == BST_CHECKED; }
    void SetText(int id, const std::wstring& s) const
    {
        if (Text(id) != s)
            SetWindowTextW(Ctl(id), s.c_str());
    }
    std::wstring Text(int id) const
    {
        HWND h = Ctl(id);
        const int n = GetWindowTextLengthW(h);
        std::wstring s(static_cast<size_t>(n) + 1, L'\0');
        s.resize(static_cast<size_t>(GetWindowTextW(h, s.data(), n + 1)));
        return s;
    }
    void SetInt(int id, int v) const { SetText(id, std::to_wstring(v)); }
    void SetDouble(int id, double v) const { SetText(id, FormatDoubleField(v)); }
    void SetCombo(int id, int index) const { SendMessageW(Ctl(id), CB_SETCURSEL, index, 0); }
    int Combo(int id) const
    {
        const auto i = static_cast<int>(SendMessageW(Ctl(id), CB_GETCURSEL, 0, 0));
        return i < 0 ? 0 : i;
    }
    template <class E>
    E ComboEnum(int id, E last) const
    {
        return static_cast<E>(std::clamp(Combo(id), 0, static_cast<int>(last)));
    }
    void Enable(int id, bool on) const { EnableWindow(Ctl(id), on ? TRUE : FALSE); }
    void EnableRange(int first, int last, bool on) const
    {
        for (int id = first; id <= last; ++id)
            Enable(id, on);
    }

    // 數值欄位：不合法時切到該分頁、選取內容並顯示提示
    bool ReadInt(int id, IntRange r, int& out)
    {
        if (auto v = ParseIntField(Text(id), r))
        {
            out = *v;
            return true;
        }
        ReportInvalid(id, std::to_wstring(r.lo), std::to_wstring(r.hi));
        return false;
    }
    bool ReadDouble(int id, DoubleRange r, double& out)
    {
        if (auto v = ParseDoubleField(Text(id), r))
        {
            out = *v;
            return true;
        }
        ReportInvalid(id, FormatDoubleField(r.lo), FormatDoubleField(r.hi));
        return false;
    }
    void ReportInvalid(int id, std::wstring lo, std::wstring hi)
    {
        ShowPage(PageOfControl(id));
        HWND edit = Ctl(id);
        SetFocus(edit);
        SendMessageW(edit, EM_SETSEL, 0, -1);
        const std::wstring msg = std::vformat(Str(IDS_INVALID_VALUE, m_lang), std::make_wformat_args(lo, hi));
        EDITBALLOONTIP tip{};
        tip.cbStruct = sizeof(tip);
        tip.pszTitle = L"";
        tip.pszText = msg.c_str();
        tip.ttiIcon = TTI_NONE;
        if (!Edit_ShowBalloonTip(edit, &tip))
            MessageBoxW(m_hwnd, msg.c_str(), Str(IDS_SETTINGS_TITLE, m_lang).c_str(), MB_OK | MB_ICONWARNING);
        else
            MessageBeep(MB_ICONWARNING);
    }

    // ---------------------------------------------------------------------
    // 設定 ↔ 控制項
    // ---------------------------------------------------------------------
    void LoadAll()
    {
        const bool was_loading = m_loading;
        m_loading = true;
        const Config& c = m_work;
        // 一般
        SetCheck(IDC_GEN_DBLCLICK, c.doubleClickOpensSettings);
        SetCombo(IDC_GEN_FPS, FpsToIndex(c.fps));
        SetCombo(IDC_GEN_LANG, static_cast<int>(c.language));
        SetCheck(IDC_GEN_TEXTCOLOR, c.customTextColorEnabled);
        // 媒體資訊
        SetCheck(IDC_MED_TEXT, c.textEnabled);
        SetText(IDC_MED_SINGLE, c.templateSingle);
        SetText(IDC_MED_LINE1, c.templateLine1);
        SetText(IDC_MED_LINE2, c.templateLine2);
        SetText(IDC_MED_NOMEDIA, c.noMediaText);
        SetInt(IDC_MED_MAXW, c.textMaxWidth);
        SetInt(IDC_MED_SPEED, c.marqueeSpeed);
        SetDouble(IDC_MED_PAUSE, c.marqueePauseSec);
        SetInt(IDC_MED_GAP, c.marqueeGap);
        SetCheck(IDC_MED_FADE, c.marqueeFadeEdges);
        SetCheck(IDC_MED_COVER, c.coverEnabled);
        SetInt(IDC_MED_RADIUS, c.coverRadius);
        SetCheck(IDC_MED_ICON, c.statusIconEnabled);
        SetCombo(IDC_MED_ICONCOLOR, static_cast<int>(c.statusIconColor));
        // 版面
        SetCombo(IDC_LAY_ITEM, m_layoutItem);
        LoadLayoutItem();
        FillPanelList(-1);
        FillDoubleList(-1);
        LoadElementEditors();
        SetCombo(IDC_LAY_GAP, static_cast<int>(c.sliceGap));
        // 頻譜
        SetCheck(IDC_SPE_ENABLE, c.spectrumEnabled);
        SetInt(IDC_SPE_BANDS, c.bands);
        SetInt(IDC_SPE_BARW, c.barWidth);
        SetInt(IDC_SPE_BARGAP, c.barGap);
        SetInt(IDC_SPE_RADIUS, c.barRadius);
        SetInt(IDC_SPE_MAXW, c.spectrumMaxWidth);
        SetDouble(IDC_SPE_GAIN, c.gain);
        SetDouble(IDC_SPE_FLOOR, c.noiseFloorDb);
        SetInt(IDC_SPE_ATTACK, c.attackMs);
        SetInt(IDC_SPE_DECAY, c.decayMs);
        SetCombo(IDC_SPE_BANDVALUE, static_cast<int>(c.bandValue));
        SetCheck(IDC_SPE_PEAK, c.peakEnabled);
        SetInt(IDC_SPE_HOLD, c.peakHoldMs);
        SetDouble(IDC_SPE_FALL, c.peakFallSpeed);
        SetCombo(IDC_SPE_COLORMODE, static_cast<int>(c.colorMode));
        SetCombo(IDC_SPE_PEAKCOLOR, static_cast<int>(c.peakColorMode));
        SetCombo(IDC_SPE_STYLE, static_cast<int>(c.style));
        SetDouble(IDC_SPE_MAXDB, c.maxDb);
        SetInt(IDC_SPE_MINFREQ, c.minFreqHz);
        SetInt(IDC_SPE_MAXFREQ, c.maxFreqHz);
        SetCombo(IDC_SPE_SCALE, static_cast<int>(c.freqScale));
        SetCombo(IDC_SPE_CHANNELS, static_cast<int>(c.channels));
        SetCombo(IDC_SPE_MIRROR, static_cast<int>(c.barMirror));
        SetInt(IDC_SPE_PEAKAVG, c.peakAverage);
        SetCheck(IDC_SPE_LED, c.ledEnabled);
        SetInt(IDC_SPE_LEDH, c.ledHeight);
        SetInt(IDC_SPE_LEDGAP, c.ledGap);
        SetInt(IDC_SPE_MINBAR, c.minBarHeight);
        SetDouble(IDC_SPE_LINEW, c.lineWidth);
        SetCombo(IDC_SPE_SMOOTH, c.lineSmooth ? 1 : 0);
        SetCheck(IDC_SPE_LINEMIRROR, c.lineMirror);
        SetCombo(IDC_SPE_FILL, static_cast<int>(c.lineFill));
        SetInt(IDC_SPE_FILLA, c.lineFillAlpha);
        SetDouble(IDC_SPE_SGSEC, c.spectrogramSeconds);
        SetCombo(IDC_SPE_SGCOLOR, static_cast<int>(c.spectrogramColors));
        SetDouble(IDC_SPE_GAMMA, c.spectrogramGamma);
        SetCombo(IDC_SPE_SGBG, static_cast<int>(c.spectrogramBackground));
        SetDouble(IDC_SPE_WAVEW, c.waveLineWidth);
        SetInt(IDC_SPE_WAVEMS, c.waveMs);
        SetCheck(IDC_SPE_WAVEFILL, c.waveFill);
        SetInt(IDC_SPE_WAVEFA, c.waveFillAlpha);
        ShowStyleControls();
        // 閒置
        SetCombo(IDC_IDL_COND, static_cast<int>(c.idleCondition));
        SetDouble(IDC_IDL_THRESH, c.silenceThresholdDb);
        SetInt(IDC_IDL_DELAY, c.idleDelaySec);
        SetCombo(IDC_IDL_BEHAVIOR, static_cast<int>(c.idleBehavior));

        for (const ColorButton& b : kColorButtons)
            InvalidateRect(Ctl(b.id), nullptr, FALSE);
        InvalidateLayoutPreview();
        m_loading = was_loading;
    }

    void LoadLayoutItem()
    {
        const bool was_loading = m_loading;
        m_loading = true;
        const ItemLayoutConfig& item = m_work.items[m_layoutItem];
        SetCheck(IDC_LAY_EXCL, item.doubleLineExclusive);
        SetCombo(IDC_LAY_MODE, static_cast<int>(item.mode));
        SetInt(IDC_LAY_PAD, item.padding);
        SetInt(IDC_LAY_SPACE, item.spacing);
        m_loading = was_loading;
    }

    // 目前選擇的 Item 的版面設定 → cfg
    bool StoreLayoutItem(Config& cfg)
    {
        const auto kind = static_cast<ItemKind>(m_layoutItem);
        ItemLayoutConfig item = cfg.items[m_layoutItem];
        if (!IsSlice(kind))
            item.doubleLineExclusive = Check(IDC_LAY_EXCL);
        if (kind == ItemKind::MediaPanel || kind == ItemKind::MediaInfo)
            item.mode = ComboEnum(IDC_LAY_MODE, LayoutMode::Double);
        if (!ReadInt(IDC_LAY_PAD, limits::kPadding, item.padding) ||
            !ReadInt(IDC_LAY_SPACE, limits::kSpacing, item.spacing))
            return false;
        cfg.items[m_layoutItem] = item;
        return true;
    }

    void SwitchLayoutItem()
    {
        const int next = Combo(IDC_LAY_ITEM);
        if (next == m_layoutItem)
            return;
        Config cfg = m_work;
        if (!StoreLayoutItem(cfg))
        {
            m_loading = true;
            SetCombo(IDC_LAY_ITEM, m_layoutItem); // 目前的值不合法：留在原本的項目
            m_loading = false;
            return;
        }
        m_work = std::move(cfg);
        m_layoutItem = std::clamp(next, 0, kItemCount - 1);
        LoadLayoutItem();
    }

    // 所有控制項 → m_work（顏色與元素清單在變更時已直接寫入 m_work）
    bool StoreAll()
    {
        Config c = m_work;
        // 一般
        c.doubleClickOpensSettings = Check(IDC_GEN_DBLCLICK);
        c.fps = IndexToFps(Combo(IDC_GEN_FPS));
        c.language = ComboEnum(IDC_GEN_LANG, LanguageSetting::English);
        c.customTextColorEnabled = Check(IDC_GEN_TEXTCOLOR);
        // 媒體資訊
        c.textEnabled = Check(IDC_MED_TEXT);
        c.templateSingle = Text(IDC_MED_SINGLE);
        c.templateLine1 = Text(IDC_MED_LINE1);
        c.templateLine2 = Text(IDC_MED_LINE2);
        c.noMediaText = Text(IDC_MED_NOMEDIA);
        if (!ReadInt(IDC_MED_MAXW, limits::kTextMaxWidth, c.textMaxWidth) ||
            !ReadInt(IDC_MED_SPEED, limits::kMarqueeSpeed, c.marqueeSpeed) ||
            !ReadDouble(IDC_MED_PAUSE, limits::kMarqueePause, c.marqueePauseSec) ||
            !ReadInt(IDC_MED_GAP, limits::kMarqueeGap, c.marqueeGap))
            return false;
        c.marqueeFadeEdges = Check(IDC_MED_FADE);
        c.coverEnabled = Check(IDC_MED_COVER);
        if (!ReadInt(IDC_MED_RADIUS, limits::kCoverRadius, c.coverRadius))
            return false;
        c.statusIconEnabled = Check(IDC_MED_ICON);
        c.statusIconColor = ComboEnum(IDC_MED_ICONCOLOR, StatusIconColorSource::Spectrum);
        // 版面（元素清單在變更時已直接寫入 m_work；這裡只檢查寬度欄位）
        if (!StoreLayoutItem(c) || !StoreElementWidths(c))
            return false;
        c.sliceGap = ComboEnum(IDC_LAY_GAP, SliceGapMode::Skip);
        // 頻譜
        c.spectrumEnabled = Check(IDC_SPE_ENABLE);
        if (!ReadInt(IDC_SPE_BANDS, limits::kBands, c.bands) ||
            !ReadInt(IDC_SPE_BARW, limits::kBarWidth, c.barWidth) ||
            !ReadInt(IDC_SPE_BARGAP, limits::kBarGap, c.barGap) ||
            !ReadInt(IDC_SPE_RADIUS, limits::kBarRadius, c.barRadius) ||
            !ReadInt(IDC_SPE_MAXW, limits::kSpectrumMaxWidth, c.spectrumMaxWidth) ||
            !ReadDouble(IDC_SPE_GAIN, limits::kGain, c.gain) ||
            !ReadDouble(IDC_SPE_FLOOR, limits::kNoiseFloorDb, c.noiseFloorDb) ||
            !ReadInt(IDC_SPE_ATTACK, limits::kAttackMs, c.attackMs) ||
            !ReadInt(IDC_SPE_DECAY, limits::kDecayMs, c.decayMs))
            return false;
        c.bandValue = ComboEnum(IDC_SPE_BANDVALUE, BandValueMode::Rms);
        c.peakEnabled = Check(IDC_SPE_PEAK);
        if (!ReadInt(IDC_SPE_HOLD, limits::kPeakHoldMs, c.peakHoldMs) ||
            !ReadDouble(IDC_SPE_FALL, limits::kPeakFallSpeed, c.peakFallSpeed))
            return false;
        c.colorMode = ComboEnum(IDC_SPE_COLORMODE, SpectrumColorMode::FollowText);
        c.peakColorMode = ComboEnum(IDC_SPE_PEAKCOLOR, PeakColorMode::Custom);
        c.style = ComboEnum(IDC_SPE_STYLE, SpectrumStyle::Waveform);
        if (!ReadDouble(IDC_SPE_MAXDB, limits::kMaxDb, c.maxDb) ||
            !ReadInt(IDC_SPE_MINFREQ, limits::kMinFreqHz, c.minFreqHz) ||
            !ReadInt(IDC_SPE_MAXFREQ, limits::kMaxFreqHz, c.maxFreqHz))
            return false;
        if (c.maxFreqHz < 2 * c.minFreqHz)
        {
            // 最高頻率至少是最低頻率的兩倍
            ReportInvalid(IDC_SPE_MAXFREQ, std::to_wstring((std::max)(2 * c.minFreqHz, limits::kMaxFreqHz.lo)),
                          std::to_wstring(limits::kMaxFreqHz.hi));
            return false;
        }
        c.freqScale = ComboEnum(IDC_SPE_SCALE, FreqScale::Linear);
        c.channels = ComboEnum(IDC_SPE_CHANNELS, ChannelLayout::LeftRight);
        c.barMirror = ComboEnum(IDC_SPE_MIRROR, BarMirror::Horizontal);
        c.ledEnabled = Check(IDC_SPE_LED);
        if (!ReadInt(IDC_SPE_PEAKAVG, limits::kPeakAverage, c.peakAverage) ||
            !ReadInt(IDC_SPE_LEDH, limits::kLedHeight, c.ledHeight) ||
            !ReadInt(IDC_SPE_LEDGAP, limits::kLedGap, c.ledGap) ||
            !ReadInt(IDC_SPE_MINBAR, limits::kMinBarHeight, c.minBarHeight) ||
            !ReadDouble(IDC_SPE_LINEW, limits::kLineWidth, c.lineWidth) ||
            !ReadInt(IDC_SPE_FILLA, limits::kFillAlpha, c.lineFillAlpha) ||
            !ReadDouble(IDC_SPE_SGSEC, limits::kSpectrogramSeconds, c.spectrogramSeconds) ||
            !ReadDouble(IDC_SPE_GAMMA, limits::kSpectrogramGamma, c.spectrogramGamma) ||
            !ReadDouble(IDC_SPE_WAVEW, limits::kLineWidth, c.waveLineWidth) ||
            !ReadInt(IDC_SPE_WAVEMS, limits::kWaveMs, c.waveMs) ||
            !ReadInt(IDC_SPE_WAVEFA, limits::kFillAlpha, c.waveFillAlpha))
            return false;
        c.lineSmooth = Combo(IDC_SPE_SMOOTH) == 1;
        c.lineMirror = Check(IDC_SPE_LINEMIRROR);
        c.lineFill = ComboEnum(IDC_SPE_FILL, LineFill::Gradient);
        c.spectrogramColors = ComboEnum(IDC_SPE_SGCOLOR, SpectrogramColors::Spectrum);
        c.spectrogramBackground = ComboEnum(IDC_SPE_SGBG, SpectrogramBackground::Opaque);
        c.waveFill = Check(IDC_SPE_WAVEFILL);
        // 閒置
        c.idleCondition = ComboEnum(IDC_IDL_COND, IdleCondition::Both);
        if (!ReadDouble(IDC_IDL_THRESH, limits::kSilenceThresholdDb, c.silenceThresholdDb) ||
            !ReadInt(IDC_IDL_DELAY, limits::kIdleDelaySec, c.idleDelaySec))
            return false;
        c.idleBehavior = ComboEnum(IDC_IDL_BEHAVIOR, IdleBehavior::Hide);

        m_work = std::move(c);
        return true;
    }

    bool Apply()
    {
        if (!StoreAll())
            return false;
        const bool saved = m_host.apply(m_work);
        m_applied = true;

        const UiLanguage lang = m_host.resolveLanguage(m_work);
        if (lang != m_lang)
        {
            m_lang = lang;
            ApplyTexts();
        }
        LoadAll(); // 顯示正規化後的數值（例如 1.50 → 1.5）
        UpdateEnables();
        RefreshDynamic();
        SetDirty(false);
        if (!saved)
        {
            std::wstring path = m_host.configPath;
            const std::wstring msg = std::vformat(Str(IDS_SAVE_FAILED, m_lang), std::make_wformat_args(path));
            MessageBoxW(m_hwnd, msg.c_str(), Str(IDS_SETTINGS_TITLE, m_lang).c_str(), MB_OK | MB_ICONWARNING);
        }
        return true;
    }

    void MarkDirty()
    {
        if (!m_loading)
            SetDirty(true);
    }
    void SetDirty(bool dirty)
    {
        m_dirty = dirty;
        EnableWindow(GetDlgItem(m_hwnd, IDC_APPLY), dirty ? TRUE : FALSE);
    }

    // 依其他控制項的狀態啟用／停用
    void UpdateEnables()
    {
        // 一般
        Enable(IDC_GEN_TEXTCOLOR_BTN, Check(IDC_GEN_TEXTCOLOR));
        // 媒體資訊
        EnableRange(IDC_MED_SINGLE_LABEL, IDC_MED_FADE, Check(IDC_MED_TEXT));
        EnableRange(IDC_MED_RADIUS_LABEL, IDC_MED_RADIUS_UNIT, Check(IDC_MED_COVER));
        EnableRange(IDC_MED_ICONCOLOR_LABEL, IDC_MED_ICONCOLOR, Check(IDC_MED_ICON));
        // 版面
        const auto kind = static_cast<ItemKind>(m_layoutItem);
        const bool api8 = m_host.hostApi >= 1;
        Enable(IDC_LAY_EXCL, api8 && !IsSlice(kind));
        SetText(IDC_LAY_EXCL_NOTE, Str(IsSlice(kind) ? IDS_EXCL_SLICE
                                       : api8        ? IDS_EXCL_API8
                                                     : IDS_EXCL_LEGACY,
                                       m_lang));
        const bool has_mode = kind == ItemKind::MediaPanel || kind == ItemKind::MediaInfo;
        EnableRange(IDC_LAY_MODE_LABEL, IDC_LAY_MODE, has_mode);
        const int sel = SelectedPanelElement();
        Enable(IDC_LAY_UP, sel > 0);
        Enable(IDC_LAY_DOWN, sel >= 0 && sel < kPanelElementCount - 1);
        const bool swidth = sel >= 0 && HasWidthOverride(m_work.panelElements[sel].element);
        EnableRange(IDC_LAY_SWIDTH_LABEL, IDC_LAY_SWIDTH_UNIT, swidth);
        const int dsel = SelectedDoubleElement();
        Enable(IDC_LAY_DUP, dsel > 0);
        Enable(IDC_LAY_DDOWN, dsel >= 0 && dsel < kDoubleElementCount - 1);
        EnableRange(IDC_LAY_DPOS_LABEL, IDC_LAY_DPOS, dsel >= 0);
        const bool dwidth = dsel >= 0 && HasWidthOverride(m_work.doubleElements[dsel].element) &&
                            m_work.doubleElements[dsel].placement != DoublePlacement::Hidden;
        EnableRange(IDC_LAY_DWIDTH_LABEL, IDC_LAY_DWIDTH_UNIT, dwidth);
        // 頻譜
        const bool spectrum = Check(IDC_SPE_ENABLE);
        EnableRange(kSpectrumFirstId, kSpectrumLastId, spectrum);
        EnableRange(kSpectrumFirstId2, kSpectrumLastId2, spectrum);
        const auto style = static_cast<SpectrumStyle>(Combo(IDC_SPE_STYLE));
        const bool bars = style == SpectrumStyle::Bars;
        const bool line = style == SpectrumStyle::Line;
        const bool waveform = style == SpectrumStyle::Waveform;
        // 示波器不做頻譜分析：頻段、dB 範圍、平滑與頻率範圍都用不到
        const bool analysis = spectrum && !waveform;
        EnableRange(IDC_SPE_BANDS_LABEL, IDC_SPE_BANDS_UNIT, analysis);
        EnableRange(IDC_SPE_FLOOR_LABEL, IDC_SPE_DECAY_UNIT, analysis);
        EnableRange(IDC_SPE_BANDVALUE_LABEL, IDC_SPE_BANDVALUE, analysis);
        EnableRange(IDC_SPE_MAXDB_LABEL, IDC_SPE_SCALE, analysis);
        // 峰值只有長條（峰值點）與線條（峰值線）會畫
        const bool peak_style = spectrum && (bars || line);
        Enable(IDC_SPE_PEAK, peak_style);
        const bool peak = peak_style && Check(IDC_SPE_PEAK);
        EnableRange(IDC_SPE_HOLD_LABEL, IDC_SPE_FALL_UNIT, peak);
        EnableRange(IDC_SPE_PEAKCOLOR_LABEL, IDC_SPE_PEAKCOLOR, peak);
        Enable(IDC_SPE_PEAKCOLOR_BTN, peak && Combo(IDC_SPE_PEAKCOLOR) == static_cast<int>(PeakColorMode::Custom));
        EnableRange(IDC_SPE_PEAKAVG_LABEL, IDC_SPE_PEAKAVG_UNIT, peak && bars);
        const int mode = Combo(IDC_SPE_COLORMODE);
        const bool solid = spectrum && mode == static_cast<int>(SpectrumColorMode::Solid);
        const bool gradient = spectrum && mode == static_cast<int>(SpectrumColorMode::Gradient);
        EnableRange(IDC_SPE_SOLID_LABEL, IDC_SPE_SOLID_BTN, solid);
        EnableRange(IDC_SPE_BOTTOM_LABEL, IDC_SPE_TOP_BTN, gradient);
        // 各種類自己的設定
        EnableRange(IDC_SPE_LEDH_LABEL, IDC_SPE_LEDGAP_UNIT, spectrum && Check(IDC_SPE_LED));
        EnableRange(IDC_SPE_FILLA_LABEL, IDC_SPE_FILLA_UNIT,
                    spectrum && Combo(IDC_SPE_FILL) != static_cast<int>(LineFill::None));
        EnableRange(IDC_SPE_WAVEFA_LABEL, IDC_SPE_WAVEFA_UNIT, spectrum && Check(IDC_SPE_WAVEFILL));
        // 閒置
        EnableRange(IDC_IDL_THRESH_LABEL, IDC_IDL_THRESH_UNIT,
                    Combo(IDC_IDL_COND) != static_cast<int>(IdleCondition::NoMedia));
    }

    // 每秒更新：資訊、切片配對狀態、模板預覽（媒體可能已變更）
    void RefreshDynamic()
    {
        if (m_host.infoText)
            SetInfoText(m_host.infoText(m_lang));
        if (m_host.sliceStatus)
            SetText(IDC_LAY_STATUS, m_host.sliceStatus(m_lang));
        UpdatePreview();
        InvalidateLayoutPreview(); // 媒體可能已變更
    }

    // 唯讀多行編輯框：換行要用 \r\n；每秒更新時保留捲動位置
    void SetInfoText(const std::wstring& text) const
    {
        std::wstring crlf;
        crlf.reserve(text.size() + 16);
        for (wchar_t ch : text)
        {
            if (ch == L'\n')
                crlf += L'\r';
            crlf += ch;
        }
        if (Text(IDC_GEN_INFO) == crlf)
            return;
        HWND edit = Ctl(IDC_GEN_INFO);
        const auto first = static_cast<int>(SendMessageW(edit, EM_GETFIRSTVISIBLELINE, 0, 0));
        SetWindowTextW(edit, crlf.c_str());
        if (first > 0)
            SendMessageW(edit, EM_LINESCROLL, 0, first);
    }

    void UpdatePreview()
    {
        std::optional<MediaFieldValues> fields;
        if (m_host.mediaFields)
            fields = m_host.mediaFields(m_work, m_lang);
        if (!fields)
        {
            SetText(IDC_MED_PREVIEW, Str(IDS_PREVIEW_NO_MEDIA, m_lang));
            return;
        }
        auto expand = [&](int id)
        {
            std::wstring s = ExpandMediaTemplate(Text(id), *fields);
            return s.empty() ? Str(IDS_PREVIEW_EMPTY, m_lang) : s;
        };
        std::wstring single = expand(IDC_MED_SINGLE);
        std::wstring line1 = expand(IDC_MED_LINE1);
        std::wstring line2 = expand(IDC_MED_LINE2);
        SetText(IDC_MED_PREVIEW,
                std::vformat(Str(IDS_PREVIEW_FORMAT, m_lang), std::make_wformat_args(single, line1, line2)));
    }

    // ---------------------------------------------------------------------
    // 媒體面板的元素清單：單行（順序 + 開關 + 寬度）與雙行版面（順序 + 位置 + 寬度）
    // ---------------------------------------------------------------------
    template <class E>
    std::wstring WidthText(E element, int width) const
    {
        if (!HasWidthOverride(element))
            return {};
        return width > 0 ? std::to_wstring(width) + L" px" : Str(IDS_WIDTH_DEFAULT, m_lang);
    }

    static void SetCell(HWND list, int row, int col, const std::wstring& text)
    {
        ListView_SetItemText(list, row, col, const_cast<wchar_t*>(text.c_str()));
    }

    void FillPanelList(int select)
    {
        HWND list = Ctl(IDC_LAY_PANEL_LIST);
        if (list == nullptr)
            return;
        const bool was_loading = m_loading;
        m_loading = true;
        if (select < 0)
            select = SelectedPanelElement();
        ListView_DeleteAllItems(list);
        for (int i = 0; i < kPanelElementCount; ++i)
        {
            const PanelElementSlot& slot = m_work.panelElements[i];
            LVITEMW item{};
            item.mask = LVIF_TEXT;
            item.iItem = i;
            item.pszText = const_cast<wchar_t*>(Str(IDS_ELEM_FIRST + static_cast<int>(slot.element), m_lang).c_str());
            ListView_InsertItem(list, &item);
            ListView_SetCheckState(list, i, slot.enabled ? TRUE : FALSE);
            SetCell(list, i, 1, WidthText(slot.element, slot.width));
        }
        if (select >= 0)
            ListView_SetItemState(list, select, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        AutosizeLists();
        m_loading = was_loading;
    }

    void FillDoubleList(int select)
    {
        HWND list = Ctl(IDC_LAY_DLIST);
        if (list == nullptr)
            return;
        const bool was_loading = m_loading;
        m_loading = true;
        if (select < 0)
            select = SelectedDoubleElement();
        ListView_DeleteAllItems(list);
        for (int i = 0; i < kDoubleElementCount; ++i)
        {
            LVITEMW item{};
            item.mask = LVIF_TEXT;
            item.iItem = i;
            item.pszText = const_cast<wchar_t*>(L"");
            ListView_InsertItem(list, &item);
            UpdateDoubleRow(i);
        }
        if (select >= 0)
            ListView_SetItemState(list, select, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        AutosizeLists();
        m_loading = was_loading;
    }

    void UpdateDoubleRow(int i) const
    {
        HWND list = Ctl(IDC_LAY_DLIST);
        const DoubleElementSlot& slot = m_work.doubleElements[i];
        const std::vector<std::wstring> places = SplitComboItems(Str(IDC_LAY_DPOS, m_lang));
        const auto place = static_cast<size_t>(slot.placement);
        SetCell(list, i, 0, Str(IDS_DELEM_FIRST + static_cast<int>(slot.element), m_lang));
        SetCell(list, i, 1, place < places.size() ? places[place] : std::wstring());
        SetCell(list, i, 2,
                slot.placement == DoublePlacement::Hidden ? std::wstring() : WidthText(slot.element, slot.width));
    }

    // 欄寬：名稱欄填滿，寬度欄固定；雙行清單的名稱與位置平分
    void AutosizeLists() const
    {
        auto fit = [](HWND list, int columns)
        {
            if (list == nullptr)
                return;
            RECT rc{};
            GetClientRect(list, &rc);
            const UINT dpi = GetDpiForWindow(list);
            const int width_col = MulDiv(48, dpi != 0 ? static_cast<int>(dpi) : 96, 96);
            const int rest = (std::max)(0, static_cast<int>(rc.right - rc.left) - width_col);
            if (columns == 2)
            {
                ListView_SetColumnWidth(list, 0, rest);
            }
            else
            {
                ListView_SetColumnWidth(list, 0, rest - rest / 2);
                ListView_SetColumnWidth(list, 1, rest / 2);
            }
            ListView_SetColumnWidth(list, columns - 1, width_col);
        };
        fit(Ctl(IDC_LAY_PANEL_LIST), 2);
        fit(Ctl(IDC_LAY_DLIST), 3);
    }

    int SelectedPanelElement() const
    {
        HWND list = Ctl(IDC_LAY_PANEL_LIST);
        return list != nullptr ? ListView_GetNextItem(list, -1, LVNI_SELECTED) : -1;
    }

    int SelectedDoubleElement() const
    {
        HWND list = Ctl(IDC_LAY_DLIST);
        return list != nullptr ? ListView_GetNextItem(list, -1, LVNI_SELECTED) : -1;
    }

    // 選取的元素 → 寬度欄位與位置下拉選單
    void LoadElementEditors()
    {
        const bool was_loading = m_loading;
        m_loading = true;
        const int sel = SelectedPanelElement();
        SetText(IDC_LAY_SWIDTH, sel >= 0 && HasWidthOverride(m_work.panelElements[sel].element)
                                    ? std::to_wstring(m_work.panelElements[sel].width)
                                    : std::wstring());
        const int dsel = SelectedDoubleElement();
        if (dsel >= 0)
        {
            const DoubleElementSlot& slot = m_work.doubleElements[dsel];
            SetCombo(IDC_LAY_DPOS, static_cast<int>(slot.placement));
            SetText(IDC_LAY_DWIDTH, HasWidthOverride(slot.element) ? std::to_wstring(slot.width) : std::wstring());
        }
        else
        {
            SetCombo(IDC_LAY_DPOS, -1);
            SetText(IDC_LAY_DWIDTH, {});
        }
        m_loading = was_loading;
    }

    // 寬度欄位：合法時立即寫入 m_work（清單與預覽跟著更新）；不合法的值在「套用」時提示
    void OnWidthEdited(int id)
    {
        const auto v = ParseIntField(Text(id), limits::kElementWidth);
        if (!v)
            return;
        if (id == IDC_LAY_SWIDTH)
        {
            const int sel = SelectedPanelElement();
            if (sel < 0 || !HasWidthOverride(m_work.panelElements[sel].element))
                return;
            m_work.panelElements[sel].width = *v;
            SetCell(Ctl(IDC_LAY_PANEL_LIST), sel, 1, WidthText(m_work.panelElements[sel].element, *v));
        }
        else
        {
            const int sel = SelectedDoubleElement();
            if (sel < 0 || !HasWidthOverride(m_work.doubleElements[sel].element))
                return;
            m_work.doubleElements[sel].width = *v;
            UpdateDoubleRow(sel);
        }
        InvalidateLayoutPreview();
    }

    // 「套用」時檢查目前顯示中的寬度欄位
    bool StoreElementWidths(Config& cfg)
    {
        int v = 0;
        const int sel = SelectedPanelElement();
        if (sel >= 0 && HasWidthOverride(cfg.panelElements[sel].element))
        {
            if (!ReadInt(IDC_LAY_SWIDTH, limits::kElementWidth, v))
                return false;
            cfg.panelElements[sel].width = v;
        }
        const int dsel = SelectedDoubleElement();
        if (dsel >= 0 && HasWidthOverride(cfg.doubleElements[dsel].element) &&
            cfg.doubleElements[dsel].placement != DoublePlacement::Hidden)
        {
            if (!ReadInt(IDC_LAY_DWIDTH, limits::kElementWidth, v))
                return false;
            cfg.doubleElements[dsel].width = v;
        }
        return true;
    }

    void OnPanelListChanged(const NMLISTVIEW& nm)
    {
        if (m_loading || !(nm.uChanged & LVIF_STATE) || nm.iItem < 0 || nm.iItem >= kPanelElementCount)
            return;
        if ((nm.uNewState ^ nm.uOldState) & LVIS_STATEIMAGEMASK)
        {
            const bool checked = ((nm.uNewState & LVIS_STATEIMAGEMASK) >> 12) == 2;
            if (m_work.panelElements[nm.iItem].enabled != checked)
            {
                m_work.panelElements[nm.iItem].enabled = checked;
                MarkDirty();
                InvalidateLayoutPreview();
            }
        }
        if ((nm.uNewState ^ nm.uOldState) & LVIS_SELECTED)
        {
            LoadElementEditors();
            UpdateEnables();
        }
    }

    void OnDoubleListChanged(const NMLISTVIEW& nm)
    {
        if (m_loading || !(nm.uChanged & LVIF_STATE) || nm.iItem < 0 || nm.iItem >= kDoubleElementCount)
            return;
        if ((nm.uNewState ^ nm.uOldState) & LVIS_SELECTED)
        {
            LoadElementEditors();
            UpdateEnables();
        }
    }

    void OnPlacementChanged()
    {
        const int sel = SelectedDoubleElement();
        if (sel < 0)
            return;
        m_work.doubleElements[sel].placement = ComboEnum(IDC_LAY_DPOS, DoublePlacement::Hidden);
        UpdateDoubleRow(sel);
        LoadElementEditors();
        InvalidateLayoutPreview();
    }

    void MovePanelElement(int delta)
    {
        const int from = SelectedPanelElement();
        const int to = from + delta;
        if (from < 0 || to < 0 || to >= kPanelElementCount)
            return;
        std::swap(m_work.panelElements[from], m_work.panelElements[to]);
        FillPanelList(to);
        MarkDirty();
        UpdateEnables();
        InvalidateLayoutPreview();
        SetFocus(Ctl(IDC_LAY_PANEL_LIST));
    }

    void MoveDoubleElement(int delta)
    {
        const int from = SelectedDoubleElement();
        const int to = from + delta;
        if (from < 0 || to < 0 || to >= kDoubleElementCount)
            return;
        std::swap(m_work.doubleElements[from], m_work.doubleElements[to]);
        FillDoubleList(to);
        MarkDirty();
        UpdateEnables();
        InvalidateLayoutPreview();
        SetFocus(Ctl(IDC_LAY_DLIST));
    }

    // ---------------------------------------------------------------------
    // 版面預覽：以目前的設定實際繪製媒體面板（上：單行；下：雙行），深色背景模擬工作列
    // ---------------------------------------------------------------------
    void InvalidateLayoutPreview() const
    {
        if (HWND preview = Ctl(IDC_LAY_PREVIEW); preview != nullptr && IsWindowVisible(preview))
            InvalidateRect(preview, nullptr, FALSE);
    }

    MediaView PreviewMedia(const Config& cfg) const
    {
        MediaView media;
        media.hasSession = true;
        media.status = PlaybackState::Playing;
        std::optional<MediaFieldValues> fields;
        if (m_host.mediaFields)
            fields = m_host.mediaFields(cfg, m_lang);
        if (fields)
        {
            // 模板以「媒體資訊」分頁目前的內容展開（尚未套用也能看到效果）
            media.single = ExpandMediaTemplate(Text(IDC_MED_SINGLE), *fields);
            media.line1 = ExpandMediaTemplate(Text(IDC_MED_LINE1), *fields);
            media.line2 = ExpandMediaTemplate(Text(IDC_MED_LINE2), *fields);
            if (m_host.mediaCover)
                media.cover = m_host.mediaCover();
        }
        else
        {
            media.single = Str(IDS_SAMPLE_SINGLE, m_lang);
            media.line1 = Str(IDS_SAMPLE_LINE1, m_lang);
            media.line2 = Str(IDS_SAMPLE_LINE2, m_lang);
        }
        return media;
    }

    void DrawLayoutPreview(const DRAWITEMSTRUCT& d)
    {
        const RECT rc = d.rcItem;
        const int w = rc.right - rc.left;
        const int h = rc.bottom - rc.top;
        if (w <= 0 || h <= 0 || !m_previewSurface.Ensure(w, h))
            return;
        constexpr uint32_t kBackground = 0xFF202020;
        auto* px = static_cast<uint32_t*>(m_previewSurface.Bits());
        std::fill_n(px, static_cast<size_t>(w) * h, kBackground);
        GdiFlush();

        const UINT raw_dpi = GetDpiForWindow(d.hwndItem);
        const int dpi = raw_dpi != 0 ? static_cast<int>(raw_dpi) : 96;
        Config cfg = m_work;
        const MediaView media = PreviewMedia(cfg);
        SpectrumView spectrum;
        spectrum.bands = cfg.bands;
        for (int b = 0; b < cfg.bands && b < kMaxBands; ++b)
        {
            spectrum.levels[b] = 0.2f + 0.65f * static_cast<float>(std::fabs(std::sin(b * 0.55 + 0.4)));
            spectrum.peaks[b] = (std::min)(1.0f, spectrum.levels[b] + 0.1f);
        }

        const int single_h = ScalePx(kEstimatedItemHeight96, dpi);
        const int double_h = 2 * single_h;
        const int gap = (std::max)(0, (h - single_h - double_h) / 3);
        const int x = ScalePx(4, dpi);
        int y = gap;
        for (const bool two_lines : { false, true })
        {
            const int item_h = two_lines ? double_h : single_h;
            cfg.items[Index(ItemKind::MediaPanel)].mode = two_lines ? LayoutMode::Double : LayoutMode::Single;
            const int item_w = (std::min)(ComputeItemWidthPx(ItemKind::MediaPanel, cfg, item_h, dpi, false, two_lines),
                                          w - 2 * x);
            if (item_w > 2 && y + item_h <= h)
            {
                ItemDrawInfo info;
                info.target = DrawTarget::SkinPreview;
                info.hdc = m_previewSurface.Dc();
                info.rect = RECT{ x, y, x + item_w, y + item_h };
                info.textColor = RGB(255, 255, 255);
                info.dpi = dpi;
                const RenderInputs in{ .cfg = cfg, .spectrum = spectrum, .media = media, .covers = m_previewCovers };
                {
                    PargbCanvas canvas(m_previewScratch, m_previewSurface.Dc(), x, y, item_w, item_h);
                    if (canvas.Ok())
                        RenderItem(canvas.Graphics(), ItemKind::MediaPanel, info, in);
                }
                // 項目範圍（回報給宿主的寬度）
                RECT frame{ x - 1, y - 1, x + item_w + 1, y + item_h + 1 };
                if (HBRUSH brush = CreateSolidBrush(RGB(0x60, 0x60, 0x60)))
                {
                    FrameRect(m_previewSurface.Dc(), &frame, brush);
                    DeleteObject(brush);
                }
            }
            y += item_h + gap;
        }
        BitBlt(d.hDC, rc.left, rc.top, w, h, m_previewSurface.Dc(), 0, 0, SRCCOPY);
    }

    // ---------------------------------------------------------------------
    // 顏色按鈕
    // ---------------------------------------------------------------------
    void PickColor(const ColorButton& b)
    {
        CHOOSECOLORW cc{};
        cc.lStructSize = sizeof(cc);
        cc.hwndOwner = m_hwnd;
        cc.rgbResult = m_work.*(b.field);
        cc.lpCustColors = m_customColors.data();
        cc.Flags = CC_RGBINIT | CC_FULLOPEN;
        if (!ChooseColorW(&cc) || cc.rgbResult == m_work.*(b.field))
            return;
        m_work.*(b.field) = cc.rgbResult;
        InvalidateRect(Ctl(b.id), nullptr, FALSE);
        MarkDirty();
    }

    void DrawColorButton(const DRAWITEMSTRUCT& d) const
    {
        const ColorButton* button = nullptr;
        for (const ColorButton& b : kColorButtons)
            if (static_cast<int>(d.CtlID) == b.id)
                button = &b;
        if (button == nullptr)
            return;
        const bool disabled = (d.itemState & ODS_DISABLED) != 0;
        RECT rc = d.rcItem;
        DrawFrameControl(d.hDC, &rc, DFC_BUTTON,
                         DFCS_BUTTONPUSH | ((d.itemState & ODS_SELECTED) ? DFCS_PUSHED : 0) |
                             (disabled ? DFCS_INACTIVE : 0));
        const UINT dpi = GetDpiForWindow(d.hwndItem);
        const int inset = MulDiv(4, dpi != 0 ? static_cast<int>(dpi) : 96, 96);
        RECT swatch = rc;
        InflateRect(&swatch, -inset, -inset);
        COLORREF color = m_work.*(button->field);
        if (disabled)
            color = Blend(color, GetSysColor(COLOR_BTNFACE));
        if (HBRUSH brush = CreateSolidBrush(color))
        {
            FillRect(d.hDC, &swatch, brush);
            DeleteObject(brush);
        }
        FrameRect(d.hDC, &swatch, GetSysColorBrush(disabled ? COLOR_GRAYTEXT : COLOR_BTNTEXT));
        if (d.itemState & ODS_FOCUS)
        {
            RECT focus = rc;
            InflateRect(&focus, -inset / 2, -inset / 2);
            DrawFocusRect(d.hDC, &focus);
        }
    }

    // ---------------------------------------------------------------------
    // 插入佔位符
    // ---------------------------------------------------------------------
    void InsertPlaceholder(const InsertButton& b)
    {
        HMENU menu = CreatePopupMenu();
        if (menu == nullptr)
            return;
        for (int i = 0; i < kPlaceholderCount; ++i)
            AppendMenuW(menu, MF_STRING, static_cast<UINT_PTR>(i) + 1, Str(IDS_PH_FIRST + i, m_lang).c_str());
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, kMenuSection, Str(IDS_PH_SECTION, m_lang).c_str());
        RECT rc{};
        GetWindowRect(Ctl(b.button), &rc);
        const UINT cmd = static_cast<UINT>(TrackPopupMenu(menu, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN | TPM_NONOTIFY,
                                                          rc.left, rc.bottom, 0, m_hwnd, nullptr));
        DestroyMenu(menu);
        if (cmd == 0)
            return;

        HWND edit = Ctl(b.edit);
        DWORD start = 0;
        DWORD end = 0;
        SendMessageW(edit, EM_GETSEL, reinterpret_cast<WPARAM>(&start), reinterpret_cast<LPARAM>(&end));
        std::wstring insert;
        if (cmd == kMenuSection)
        {
            const std::wstring text = Text(b.edit);
            const size_t s = std::min<size_t>(start, text.size());
            const size_t e = std::clamp<size_t>(end, s, text.size());
            insert = L"[" + text.substr(s, e - s) + L"]";
        }
        else
        {
            const std::wstring& label = Str(IDS_PH_FIRST + static_cast<int>(cmd) - 1, m_lang);
            insert = label.substr(0, label.find(L'\t'));
        }
        SetFocus(edit);
        SendMessageW(edit, EM_SETSEL, start, end);
        SendMessageW(edit, EM_REPLACESEL, TRUE, reinterpret_cast<LPARAM>(insert.c_str()));
    }

    const OptionsDialogHost& m_host;
    Config m_work;
    UiLanguage m_lang;
    HWND m_hwnd{};
    HWND m_tab{};
    std::array<HWND, kPageCount> m_pages{};
    std::array<COLORREF, 16> m_customColors{};
    int m_layoutItem{ 0 };
    DibSurface m_previewSurface;
    DibSurface m_previewScratch;
    CoverCache m_previewCovers;
    bool m_loading{ false }; // 程式自己填入控制項時，不把變更通知當成使用者修改
    bool m_dirty{ false };
    bool m_applied{ false };
};

} // namespace

bool RunOptionsDialog(HWND parent, const OptionsDialogHost& host)
{
    if (g_dialog != nullptr)
    {
        // 三個入口共用同一個對話框：已開啟時帶到前景
        if (IsIconic(g_dialog))
            ShowWindow(g_dialog, SW_RESTORE);
        SetForegroundWindow(g_dialog);
        return false;
    }
    OptionsDialog dialog(host);
    return dialog.Run(parent);
}

bool IsOptionsDialogOpen()
{
    return g_dialog != nullptr;
}

} // namespace av
