#include "App.h"
#include "ControlPanel.h"
#include "EditorOverlay.h"
#include "Graphics.h"
#include "IslandWindow.h"

namespace {
const wchar_t* kHostClass = L"DynamicIsland.Host";
constexpr UINT_PTR kTimerSave = 1;
constexpr UINT_PTR kTimerMonitors = 2;
enum { ID_OPEN = 1001, ID_EDIT, ID_HIDE, ID_EXIT };
}  // namespace

App& App::Get()
{
    static App app;
    return app;
}

App::App() = default;
App::~App() = default;

int App::Run(HINSTANCE inst, bool startInTray)
{
    m_inst = inst;
    m_settings.Load();
    m_iconBig = CreateAppIcon(GetSystemMetrics(SM_CXICON));
    m_iconSmall = CreateAppIcon(GetSystemMetrics(SM_CXSMICON));

    WNDCLASSEXW wc{sizeof(wc)};
    wc.lpfnWndProc = HostProcStatic;
    wc.hInstance = inst;
    wc.lpszClassName = kHostClass;
    RegisterClassExW(&wc);
    // A hidden top-level window (not message-only) so it also receives broadcasts
    // such as WM_DISPLAYCHANGE and TaskbarCreated.
    m_host = CreateWindowExW(WS_EX_TOOLWINDOW, kHostClass, L"Dynamic Island", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr,
                             inst, this);
    if (!m_host) return 1;
    m_taskbarCreatedMsg = RegisterWindowMessageW(L"TaskbarCreated");

    m_panel = std::make_unique<ControlPanel>();
    m_panel->Create(inst, m_iconBig, m_iconSmall);

    RefreshMonitors();
    AddTray();
    m_audio.Start();
    m_mediaService.Start(m_host);
    if (!startInTray) ShowControlPanel();

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        if (m_panel && m_panel->Hwnd() && IsDialogMessageW(m_panel->Hwnd(), &msg)) continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    m_mediaService.Stop();
    m_audio.Stop();
    m_overlays.clear();
    m_islands.clear();
    m_panel.reset();
    RemoveTray();
    m_settings.Save();
    DestroyWindow(m_host);
    m_host = nullptr;
    if (m_iconBig) DestroyIcon(m_iconBig);
    if (m_iconSmall) DestroyIcon(m_iconSmall);
    return static_cast<int>(msg.wParam);
}

// ---------------------------------------------------------------- monitors + islands

void App::RefreshMonitors()
{
    if (Editing()) EndEdit(false);

    m_monitors = EnumerateMonitors();
    m_configs.clear();
    for (const auto& m : m_monitors) {
        auto& c = m_settings.For(m.id);
        if (!c.initialized) {
            c.enabled = m.primary;  // new displays start with the island on the primary only
            c.scale = 1.f;
            ApplyPreset(m, c, Preset::TopCenter);
            c.initialized = true;
        } else if (c.preset != Preset::Custom) {
            ApplyPreset(m, c, c.preset);  // resolution/DPI/taskbar may have changed
        } else {
            SetBoxCenter(m, c, c.x * m.Width(), c.y * m.Height());
        }
        m_configs.push_back(&c);
    }

    m_islands.clear();
    for (size_t i = 0; i < m_monitors.size(); ++i) {
        auto w = std::make_unique<IslandWindow>();
        if (!w->Create(m_inst)) continue;
        w->Relayout(m_monitors[i], m_configs[i]);
        w->SetWavesEnabled(m_settings.showWaves);
        w->SetMedia(m_media);
        m_islands.push_back(std::move(w));
    }
    if (m_islands.size() != m_monitors.size()) m_islands.resize(0);  // creation failed; don't misalign indices

    UpdateIslandVisibility();
    if (m_panel) m_panel->RefreshMonitors();
    m_settings.Save();
}

void App::UpdateIslandVisibility()
{
    for (size_t i = 0; i < m_islands.size(); ++i)
        m_islands[i]->SetVisible(m_configs[i]->enabled && !m_settings.islandHidden && !Editing());
}

void App::OnConfigChanged(int index)
{
    if (index < 0 || index >= static_cast<int>(m_islands.size())) return;
    m_islands[index]->Relayout(m_monitors[index], m_configs[index]);
    UpdateIslandVisibility();
    SaveSoon();
}

void App::SetIslandHidden(bool hidden)
{
    m_settings.islandHidden = hidden;
    UpdateIslandVisibility();
    if (m_panel) m_panel->RefreshSelection();
    SaveSoon();
}

void App::SetWavesEnabled(bool on)
{
    m_settings.showWaves = on;
    UpdateAudioTarget();
    for (auto& w : m_islands) w->SetWavesEnabled(on);
    SaveSoon();
}

// Only the app that owns the current media session is captured: never the whole system mix.
void App::UpdateAudioTarget()
{
    m_audio.SetTarget(m_settings.showWaves && m_media.hasSession ? m_media.sourcePid : 0);
}

void App::SaveSoon() { SetTimer(m_host, kTimerSave, 400, nullptr); }
void App::RequestMonitorRefresh() { SetTimer(m_host, kTimerMonitors, 600, nullptr); }

// ---------------------------------------------------------------- edit mode

void App::BeginEdit()
{
    if (Editing() || m_monitors.empty()) return;
    m_editBackup.clear();
    for (auto* c : m_configs) m_editBackup.push_back(*c);

    m_panelWasVisible = m_panel && m_panel->IsVisible();
    if (m_panel) m_panel->Hide();

    for (size_t i = 0; i < m_monitors.size(); ++i) {
        auto o = std::make_unique<EditorOverlay>(static_cast<int>(i));
        if (o->Create(m_inst)) m_overlays.push_back(std::move(o));
    }
    UpdateIslandVisibility();
    for (auto& o : m_overlays)
        if (m_monitors[o->MonitorIndex()].primary) SetForegroundWindow(o->Hwnd());
}

void App::RequestEndEdit(bool save) { PostMessageW(m_host, WM_APP_ENDEDIT, save ? 1 : 0, 0); }

void App::EndEdit(bool save)
{
    if (!Editing()) return;
    if (!save)
        for (size_t i = 0; i < m_configs.size() && i < m_editBackup.size(); ++i) *m_configs[i] = m_editBackup[i];
    m_overlays.clear();
    m_settings.Save();
    for (size_t i = 0; i < m_islands.size(); ++i) m_islands[i]->Relayout(m_monitors[i], m_configs[i]);
    UpdateIslandVisibility();
    if (m_panel) {
        m_panel->RefreshMonitors();
        if (m_panelWasVisible) m_panel->Show();
    }
}

// ---------------------------------------------------------------- panel, tray, exit

void App::ShowControlPanel()
{
    if (Editing() || !m_panel) return;
    m_panel->Show();
}

void App::RequestClosePanel()
{
    CloseAction action = m_settings.closeAction;
    if (action == CloseAction::Ask) {
        TASKDIALOG_BUTTON buttons[] = {
            {100, L"Minimize to tray\nKeep the island running. Reopen this window from the tray icon."},
            {101, L"Close the app\nQuit Dynamic Island and remove the island from every display."},
        };
        TASKDIALOGCONFIG cfg{sizeof(cfg)};
        cfg.hwndParent = m_panel->Hwnd();
        cfg.hInstance = m_inst;
        cfg.dwFlags = TDF_USE_COMMAND_LINKS | TDF_ALLOW_DIALOG_CANCELLATION | TDF_POSITION_RELATIVE_TO_WINDOW |
                      TDF_USE_HICON_MAIN;
        cfg.dwCommonButtons = TDCBF_CANCEL_BUTTON;
        cfg.hMainIcon = m_iconBig;
        cfg.pszWindowTitle = L"Dynamic Island";
        cfg.pszMainInstruction = L"Minimize to tray or close the app?";
        cfg.pszContent = L"You can change this later under “When I close this window”.";
        cfg.pButtons = buttons;
        cfg.cButtons = ARRAYSIZE(buttons);
        cfg.nDefaultButton = 100;
        cfg.pszVerificationText = L"Remember my choice";

        int button = 0;
        BOOL remember = FALSE;
        if (FAILED(TaskDialogIndirect(&cfg, &button, nullptr, &remember))) return;
        if (button == 100)
            action = CloseAction::MinimizeToTray;
        else if (button == 101)
            action = CloseAction::Exit;
        else
            return;  // cancelled
        if (remember) {
            m_settings.closeAction = action;
            m_settings.Save();
            m_panel->RefreshSelection();
        }
    }
    if (action == CloseAction::MinimizeToTray)
        m_panel->Hide();
    else
        ExitApp();
}

void App::ExitApp()
{
    if (m_panel) m_panel->Hide();
    for (auto& w : m_islands) w->SetVisible(false);
    PostQuitMessage(0);
}

void App::ShowContextMenu(POINT pt)
{
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, ID_OPEN, L"Open Dynamic Island");
    AppendMenuW(menu, MF_STRING | (Editing() ? MF_GRAYED : 0), ID_EDIT, L"Edit Overlay");
    AppendMenuW(menu, MF_STRING | (m_settings.islandHidden ? MF_CHECKED : 0), ID_HIDE, L"Hide island");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, ID_EXIT, L"Exit");
    SetMenuDefaultItem(menu, ID_OPEN, FALSE);

    SetForegroundWindow(m_host);
    const int cmd = TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY, pt.x, pt.y, m_host, nullptr);
    PostMessageW(m_host, WM_NULL, 0, 0);
    DestroyMenu(menu);

    switch (cmd) {
    case ID_OPEN: ShowControlPanel(); break;
    case ID_EDIT: BeginEdit(); break;
    case ID_HIDE: SetIslandHidden(!m_settings.islandHidden); break;
    case ID_EXIT: ExitApp(); break;
    }
}

void App::AddTray()
{
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = m_host;
    nid.uID = 1;
    nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP | NIF_SHOWTIP;
    nid.uCallbackMessage = WM_APP_TRAY;
    nid.hIcon = m_iconSmall;
    wcscpy_s(nid.szTip, L"Dynamic Island");
    Shell_NotifyIconW(NIM_ADD, &nid);
    nid.uVersion = NOTIFYICON_VERSION_4;
    Shell_NotifyIconW(NIM_SETVERSION, &nid);
    UpdateTrayTip();
}

void App::RemoveTray()
{
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = m_host;
    nid.uID = 1;
    Shell_NotifyIconW(NIM_DELETE, &nid);
}

void App::UpdateTrayTip()
{
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = m_host;
    nid.uID = 1;
    nid.uFlags = NIF_TIP | NIF_SHOWTIP;
    std::wstring tip = L"Dynamic Island";
    if (m_media.hasSession && !m_media.title.empty()) {
        tip += L"\n" + m_media.title;
        if (!m_media.artist.empty()) tip += L" — " + m_media.artist;
    }
    wcsncpy_s(nid.szTip, tip.c_str(), _TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY, &nid);
}

// ---------------------------------------------------------------- host window

LRESULT CALLBACK App::HostProcStatic(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    return Get().HostProc(hwnd, msg, wp, lp);
}

LRESULT App::HostProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (m_taskbarCreatedMsg && msg == m_taskbarCreatedMsg) {  // Explorer restarted
        AddTray();
        return 0;
    }
    switch (msg) {
    case WM_APP_MEDIA: {
        std::unique_ptr<MediaInfo> info(reinterpret_cast<MediaInfo*>(lp));
        if (!info) return 0;
        m_media = *info;
        UpdateAudioTarget();
        for (auto& w : m_islands) w->SetMedia(m_media);
        for (auto& o : m_overlays) o->Render();
        if (m_panel) m_panel->RefreshMedia(m_media);
        UpdateTrayTip();
        return 0;
    }
    case WM_APP_TRAY:
        switch (LOWORD(lp)) {
        case NIN_SELECT:
        case NIN_KEYSELECT:
            ShowControlPanel();
            break;
        case WM_CONTEXTMENU:
            ShowContextMenu({GET_X_LPARAM(wp), GET_Y_LPARAM(wp)});
            break;
        }
        return 0;
    case WM_APP_ENDEDIT:
        EndEdit(wp != 0);
        return 0;
    case WM_APP_SHOWPANEL:
        ShowControlPanel();
        return 0;
    case WM_TIMER:
        KillTimer(hwnd, wp);
        if (wp == kTimerSave) m_settings.Save();
        if (wp == kTimerMonitors) RefreshMonitors();
        return 0;
    case WM_DISPLAYCHANGE:
    case WM_DPICHANGED:
        RequestMonitorRefresh();
        return 0;
    case WM_SETTINGCHANGE:
        if (wp == SPI_SETWORKAREA) RequestMonitorRefresh();
        break;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
