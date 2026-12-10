#include "ControlPanel.h"
#include "App.h"

namespace {
const wchar_t* kPanelClass = L"DynamicIsland.ControlPanel";
constexpr DWORD kStyle = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;
constexpr DWORD kExStyle = WS_EX_CONTROLPARENT;
constexpr int kClientW = 520, kClientH = 396;

enum {
    CP_LIST = 101,
    CP_ENABLED,
    CP_PRESET,
    CP_SIZE,
    CP_EDIT,
    CP_HIDE,
    CP_CLOSEACT,
    CP_WAVES,
};
}  // namespace

ControlPanel::~ControlPanel()
{
    if (m_hwnd) {
        SetWindowLongPtrW(m_hwnd, GWLP_USERDATA, 0);
        DestroyWindow(m_hwnd);
    }
    for (HFONT f : {m_font, m_fontBold, m_fontTitle})
        if (f) DeleteObject(f);
}

bool ControlPanel::Create(HINSTANCE inst, HICON bigIcon, HICON smallIcon)
{
    m_inst = inst;
    WNDCLASSEXW wc{sizeof(wc)};
    wc.lpfnWndProc = WndProcStatic;
    wc.hInstance = inst;
    wc.hIcon = bigIcon;
    wc.hIconSm = smallIcon;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    wc.lpszClassName = kPanelClass;
    RegisterClassExW(&wc);

    m_hwnd = CreateWindowExW(kExStyle, kPanelClass, L"Dynamic Island", kStyle, CW_USEDEFAULT, CW_USEDEFAULT, 400, 300,
                             nullptr, nullptr, inst, this);
    return m_hwnd != nullptr;
}

void ControlPanel::CreateControls()
{
    auto mk = [&](const wchar_t* cls, const wchar_t* text, DWORD style, int id, DWORD ex = 0) {
        return CreateWindowExW(ex, cls, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 10, 10, m_hwnd,
                               reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), m_inst, nullptr);
    };
    m_title = mk(L"STATIC", L"Dynamic Island", SS_LEFT, 0);
    m_now = mk(L"STATIC", L"Nothing is playing right now", SS_LEFT | SS_ENDELLIPSIS | SS_NOPREFIX, 0);
    m_dispHdr = mk(L"STATIC", L"Displays", SS_LEFT, 0);
    m_list = mk(L"LISTBOX", L"", LBS_NOTIFY | LBS_NOINTEGRALHEIGHT | WS_VSCROLL | WS_TABSTOP, CP_LIST,
                WS_EX_CLIENTEDGE);
    m_monInfo = mk(L"STATIC", L"", SS_LEFT | SS_NOPREFIX | SS_ENDELLIPSIS, 0);
    m_chkEnabled = mk(L"BUTTON", L"Show island on this display", BS_AUTOCHECKBOX | WS_TABSTOP, CP_ENABLED);
    m_lblPos = mk(L"STATIC", L"Position", SS_LEFT, 0);
    m_cmbPos = mk(WC_COMBOBOXW, L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, CP_PRESET);
    m_lblSize = mk(L"STATIC", L"Size", SS_LEFT, 0);
    m_trkSize = mk(TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_NOTICKS | WS_TABSTOP, CP_SIZE);
    m_lblSizeVal = mk(L"STATIC", L"100%", SS_LEFT, 0);
    m_hint = mk(L"STATIC",
                L"Edit Overlay shows every display at once: drag the island anywhere (it snaps to centre and "
                L"edges) and drag a corner to resize it.",
                SS_LEFT, 0);
    m_btnEdit = mk(L"BUTTON", L"Edit Overlay", BS_DEFPUSHBUTTON | WS_TABSTOP, CP_EDIT);
    m_chkHide = mk(L"BUTTON", L"Hide the island for now", BS_AUTOCHECKBOX | WS_TABSTOP, CP_HIDE);
    m_chkWaves = mk(L"BUTTON", L"Audio waves", BS_AUTOCHECKBOX | WS_TABSTOP, CP_WAVES);
    m_lblClose = mk(L"STATIC", L"When I close this window", SS_LEFT, 0);
    m_cmbClose = mk(WC_COMBOBOXW, L"", CBS_DROPDOWNLIST | WS_TABSTOP, CP_CLOSEACT);

    for (int i = 0; i < kPresetCount; ++i)
        SendMessageW(m_cmbPos, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(PresetName(static_cast<Preset>(i))));
    for (const wchar_t* s : {L"Ask me every time", L"Minimize to tray", L"Close the app"})
        SendMessageW(m_cmbClose, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(s));

    SendMessageW(m_trkSize, TBM_SETRANGE, TRUE, MAKELPARAM(50, 300));
    SendMessageW(m_trkSize, TBM_SETLINESIZE, 0, 5);
    SendMessageW(m_trkSize, TBM_SETPAGESIZE, 0, 25);
    SendMessageW(m_trkSize, TBM_SETPOS, TRUE, 100);
}

void ControlPanel::UpdateFonts()
{
    for (HFONT f : {m_font, m_fontBold, m_fontTitle})
        if (f) DeleteObject(f);
    NONCLIENTMETRICSW ncm{};
    ncm.cbSize = sizeof(ncm);
    SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0, m_dpi);
    LOGFONTW lf = ncm.lfMessageFont;
    m_font = CreateFontIndirectW(&lf);
    lf.lfWeight = FW_SEMIBOLD;
    m_fontBold = CreateFontIndirectW(&lf);
    lf.lfHeight = -MulDiv(20, static_cast<int>(m_dpi), 96);
    m_fontTitle = CreateFontIndirectW(&lf);

    for (HWND h = GetWindow(m_hwnd, GW_CHILD); h; h = GetWindow(h, GW_HWNDNEXT))
        SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(m_font), TRUE);
    SendMessageW(m_title, WM_SETFONT, reinterpret_cast<WPARAM>(m_fontTitle), TRUE);
    SendMessageW(m_dispHdr, WM_SETFONT, reinterpret_cast<WPARAM>(m_fontBold), TRUE);
}

void ControlPanel::Layout()
{
    auto place = [&](HWND h, int x, int y, int w, int hgt) {
        SetWindowPos(h, nullptr, S(x), S(y), S(w), S(hgt), SWP_NOZORDER | SWP_NOACTIVATE);
    };
    place(m_title, 20, 14, 480, 32);
    place(m_now, 20, 50, 480, 20);
    place(m_dispHdr, 20, 86, 200, 20);
    place(m_list, 20, 110, 210, 130);
    place(m_monInfo, 248, 110, 256, 20);
    place(m_chkEnabled, 248, 136, 256, 24);
    place(m_lblPos, 248, 174, 60, 20);
    place(m_cmbPos, 312, 170, 190, 300);
    place(m_lblSize, 248, 212, 60, 20);
    place(m_trkSize, 304, 206, 150, 30);
    place(m_lblSizeVal, 458, 212, 46, 20);
    place(m_hint, 20, 254, 484, 40);
    place(m_btnEdit, 20, 302, 160, 34);
    place(m_chkHide, 196, 307, 164, 24);
    place(m_chkWaves, 366, 307, 138, 24);
    place(m_lblClose, 20, 356, 170, 20);
    place(m_cmbClose, 196, 352, 210, 200);
}

void ControlPanel::ResizeToContent(bool center)
{
    RECT r{0, 0, S(kClientW), S(kClientH)};
    AdjustWindowRectExForDpi(&r, kStyle, FALSE, kExStyle, m_dpi);
    const int w = r.right - r.left, h = r.bottom - r.top;
    if (center) {
        POINT origin{0, 0};
        HMONITOR mon = MonitorFromPoint(origin, MONITOR_DEFAULTTOPRIMARY);
        MONITORINFO mi{sizeof(mi)};
        GetMonitorInfoW(mon, &mi);
        const RECT& wa = mi.rcWork;
        SetWindowPos(m_hwnd, nullptr, wa.left + (wa.right - wa.left - w) / 2, wa.top + (wa.bottom - wa.top - h) / 2, w, h,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        // Moving onto a monitor with a different DPI triggers WM_DPICHANGED, which re-sizes us.
    } else {
        SetWindowPos(m_hwnd, nullptr, 0, 0, w, h, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
}

void ControlPanel::Show()
{
    if (!m_hwnd) return;
    if (!m_positioned) {
        m_positioned = true;
        m_dpi = GetDpiForWindow(m_hwnd);
        ResizeToContent(true);
    }
    ShowWindow(m_hwnd, IsIconic(m_hwnd) ? SW_RESTORE : SW_SHOW);
    SetForegroundWindow(m_hwnd);
}

void ControlPanel::Hide()
{
    if (m_hwnd) ShowWindow(m_hwnd, SW_HIDE);
}

bool ControlPanel::IsVisible() const { return m_hwnd && IsWindowVisible(m_hwnd); }

int ControlPanel::Selected() const
{
    const int i = static_cast<int>(SendMessageW(m_list, LB_GETCURSEL, 0, 0));
    return (i >= 0 && i < static_cast<int>(App::Get().Monitors().size())) ? i : -1;
}

void ControlPanel::RefreshMonitors()
{
    if (!m_hwnd) return;
    m_updating = true;
    const int prev = Selected();
    SendMessageW(m_list, LB_RESETCONTENT, 0, 0);
    const auto& mons = App::Get().Monitors();
    for (size_t i = 0; i < mons.size(); ++i) {
        const auto& m = mons[i];
        std::wstring s = m.Title() + (m.primary ? L" (Primary)" : L"") +
                         (App::Get().Config(static_cast<int>(i)).enabled ? L"   —  On" : L"   —  Off");
        SendMessageW(m_list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(s.c_str()));
    }
    int sel = prev;
    if (sel < 0 || sel >= static_cast<int>(mons.size())) sel = mons.empty() ? -1 : 0;
    SendMessageW(m_list, LB_SETCURSEL, sel, 0);
    m_updating = false;
    RefreshSelection();
}

void ControlPanel::RefreshSelection()
{
    if (!m_hwnd) return;
    m_updating = true;
    auto& app = App::Get();
    const int i = Selected();
    const bool has = i >= 0;
    for (HWND h : {m_chkEnabled, m_cmbPos, m_trkSize, m_lblPos, m_lblSize, m_lblSizeVal}) EnableWindow(h, has);
    if (has) {
        const auto& m = app.Monitors()[i];
        const auto& c = app.Config(i);
        SetWindowTextW(m_monInfo, m.Details().c_str());
        Button_SetCheck(m_chkEnabled, c.enabled ? BST_CHECKED : BST_UNCHECKED);
        SendMessageW(m_cmbPos, CB_SETCURSEL, static_cast<int>(c.preset), 0);
        const int pct = static_cast<int>(std::lround(c.scale * 100));
        SendMessageW(m_trkSize, TBM_SETPOS, TRUE, pct);
        SetWindowTextW(m_lblSizeVal, (std::to_wstring(pct) + L"%").c_str());
    } else {
        SetWindowTextW(m_monInfo, L"");
    }
    Button_SetCheck(m_chkHide, app.Prefs().islandHidden ? BST_CHECKED : BST_UNCHECKED);
    Button_SetCheck(m_chkWaves, app.Prefs().showWaves ? BST_CHECKED : BST_UNCHECKED);
    SendMessageW(m_cmbClose, CB_SETCURSEL, static_cast<int>(app.Prefs().closeAction), 0);
    m_updating = false;
}

void ControlPanel::RefreshMedia(const MediaInfo& m)
{
    if (!m_now) return;
    std::wstring s;
    if (!m.hasSession) {
        s = L"Nothing is playing right now";
    } else {
        s = L"Now playing:  " + (m.title.empty() ? std::wstring(L"Unknown title") : m.title);
        if (!m.artist.empty()) s += L"  —  " + m.artist;
        if (!m.sourceName.empty()) s += L"   (" + m.sourceName + L")";
    }
    SetWindowTextW(m_now, s.c_str());
}

void ControlPanel::OnSizeSlider()
{
    const int i = Selected();
    if (i < 0) return;
    auto& app = App::Get();
    const auto& m = app.Monitors()[i];
    auto& c = app.Config(i);
    const int pct = static_cast<int>(SendMessageW(m_trkSize, TBM_GETPOS, 0, 0));
    const float pillCx = c.x * m.Width();  // keep the island where it is while resizing
    const float pillCy = c.y * m.Height();
    c.scale = pct / 100.f;
    if (c.preset != Preset::Custom)
        ApplyPreset(m, c, c.preset);
    else
        SetBoxCenter(m, c, pillCx, pillCy);
    SetWindowTextW(m_lblSizeVal, (std::to_wstring(pct) + L"%").c_str());
    app.OnConfigChanged(i);
}

void ControlPanel::OnCommand(int id, int code)
{
    if (m_updating) return;
    auto& app = App::Get();
    const int i = Selected();
    switch (id) {
    case CP_LIST:
        if (code == LBN_SELCHANGE) RefreshSelection();
        break;
    case CP_ENABLED:
        if (code == BN_CLICKED && i >= 0) {
            app.Config(i).enabled = Button_GetCheck(m_chkEnabled) == BST_CHECKED;
            app.OnConfigChanged(i);
            RefreshMonitors();
        }
        break;
    case CP_PRESET:
        if (code == CBN_SELCHANGE && i >= 0) {
            const auto p = static_cast<Preset>(SendMessageW(m_cmbPos, CB_GETCURSEL, 0, 0));
            if (p != Preset::Custom) {
                ApplyPreset(app.Monitors()[i], app.Config(i), p);
                app.OnConfigChanged(i);
            } else {
                app.Config(i).preset = Preset::Custom;
            }
        }
        break;
    case CP_EDIT:
        if (code == BN_CLICKED) app.BeginEdit();
        break;
    case CP_HIDE:
        if (code == BN_CLICKED) app.SetIslandHidden(Button_GetCheck(m_chkHide) == BST_CHECKED);
        break;
    case CP_WAVES:
        if (code == BN_CLICKED) app.SetWavesEnabled(Button_GetCheck(m_chkWaves) == BST_CHECKED);
        break;
    case CP_CLOSEACT:
        if (code == CBN_SELCHANGE) {
            app.Prefs().closeAction =
                static_cast<CloseAction>(std::clamp(static_cast<int>(SendMessageW(m_cmbClose, CB_GETCURSEL, 0, 0)), 0, 2));
            app.SaveSoon();
        }
        break;
    }
}

LRESULT CALLBACK ControlPanel::WndProcStatic(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        auto* self = static_cast<ControlPanel*>(cs->lpCreateParams);
        self->m_hwnd = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    auto* self = reinterpret_cast<ControlPanel*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    return self ? self->WndProc(hwnd, msg, wp, lp) : DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT ControlPanel::WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_CREATE:
        m_dpi = GetDpiForWindow(hwnd);
        CreateControls();
        UpdateFonts();
        Layout();
        ResizeToContent(false);
        return 0;

    case WM_DPICHANGED: {
        m_dpi = HIWORD(wp);
        UpdateFonts();
        Layout();
        const RECT* r = reinterpret_cast<RECT*>(lp);
        SetWindowPos(hwnd, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        ResizeToContent(false);
        return 0;
    }

    case WM_CTLCOLORSTATIC: {
        HDC dc = reinterpret_cast<HDC>(wp);
        HWND ctl = reinterpret_cast<HWND>(lp);
        SetBkColor(dc, GetSysColor(COLOR_WINDOW));
        if (ctl == m_now || ctl == m_monInfo || ctl == m_hint)
            SetTextColor(dc, RGB(96, 96, 104));
        else
            SetTextColor(dc, GetSysColor(COLOR_WINDOWTEXT));
        return reinterpret_cast<LRESULT>(GetSysColorBrush(COLOR_WINDOW));
    }

    case WM_COMMAND:
        OnCommand(LOWORD(wp), HIWORD(wp));
        return 0;

    case WM_HSCROLL:
        if (reinterpret_cast<HWND>(lp) == m_trkSize && !m_updating) OnSizeSlider();
        return 0;

    case DM_GETDEFID:
        return MAKELRESULT(CP_EDIT, DC_HASDEFID);

    case WM_CLOSE:
        App::Get().RequestClosePanel();
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
