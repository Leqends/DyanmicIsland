#pragma once
#include "Common.h"
#include "AudioVisualizer.h"
#include "MediaService.h"
#include "Monitors.h"
#include "Settings.h"

class IslandWindow;
class EditorOverlay;
class ControlPanel;

class App {
public:
    static App& Get();
    int Run(HINSTANCE inst, bool startInTray);

    HINSTANCE Instance() const { return m_inst; }
    const std::vector<MonitorInfo>& Monitors() const { return m_monitors; }
    MonitorConfig& Config(int index) { return *m_configs[index]; }
    const MediaInfo& Media() const { return m_media; }
    Settings& Prefs() { return m_settings; }

    void OnConfigChanged(int index);  // a display's settings changed: re-place its island, save soon
    void SetIslandHidden(bool hidden);
    void BeginEdit();
    void RequestEndEdit(bool save);
    bool Editing() const { return !m_overlays.empty(); }
    void ShowControlPanel();
    void RequestClosePanel();
    void ExitApp();
    void ShowContextMenu(POINT pt);
    void SaveSoon();
    void SendMediaCommand(MediaCommand cmd, double seconds = 0) { m_mediaService.Send(cmd, seconds); }
    void RequestMonitorRefresh();
    void SetWavesEnabled(bool on);
    bool WavesEnabled() const { return m_settings.showWaves; }
    const AudioVisualizer& Audio() const { return m_audio; }

private:
    App();
    ~App();
    static LRESULT CALLBACK HostProcStatic(HWND, UINT, WPARAM, LPARAM);
    LRESULT HostProc(HWND, UINT, WPARAM, LPARAM);
    void RefreshMonitors();
    void UpdateIslandVisibility();
    void EndEdit(bool save);
    void AddTray();
    void RemoveTray();
    void UpdateTrayTip();
    void UpdateAudioTarget();

    HINSTANCE m_inst = nullptr;
    HWND m_host = nullptr;
    UINT m_taskbarCreatedMsg = 0;
    HICON m_iconBig = nullptr, m_iconSmall = nullptr;

    Settings m_settings;
    std::vector<MonitorInfo> m_monitors;
    std::vector<MonitorConfig*> m_configs;
    std::vector<MonitorConfig> m_editBackup;
    std::vector<std::unique_ptr<IslandWindow>> m_islands;
    std::vector<std::unique_ptr<EditorOverlay>> m_overlays;
    std::unique_ptr<ControlPanel> m_panel;
    MediaService m_mediaService;
    AudioVisualizer m_audio;
    MediaInfo m_media;
    bool m_panelWasVisible = false;
};
