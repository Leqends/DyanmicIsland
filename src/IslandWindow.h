#pragma once
#include "Common.h"
#include "Graphics.h"
#include "IslandRenderer.h"
#include "MediaService.h"
#include "Monitors.h"
#include "FramePacer.h"

// The always-on-top island on one monitor. A layered, non-activating, tool window
// that never steals focus and doesn't show in the taskbar or Alt+Tab.
// Hovering it expands it to show media controls and the track timeline.
class IslandWindow {
public:
    IslandWindow() = default;
    ~IslandWindow();
    IslandWindow(const IslandWindow&) = delete;
    IslandWindow& operator=(const IslandWindow&) = delete;

    bool Create(HINSTANCE inst);
    void Relayout(const MonitorInfo& mon, MonitorConfig* cfg);
    void SetMedia(const MediaInfo& m);
    void SetVisible(bool visible);
    void SetWavesEnabled(bool on);
    HWND Hwnd() const { return m_hwnd; }

private:
    static LRESULT CALLBACK WndProcStatic(HWND, UINT, WPARAM, LPARAM);
    LRESULT WndProc(HWND, UINT, WPARAM, LPARAM);
    void Render();
    void StartAnimation();
    void Tick();
    float ContentAlpha() const;
    BYTE WindowAlpha() const;

    void OnMouseMove(float x, float y);
    void OnMouseLeave();
    void SetExpandTarget(float target);
    IslandHit Hit(float x, float y, float* seekFraction = nullptr) const;
    void Execute(IslandHit hit, float seekFraction);
    bool CursorOverPill() const;

    HWND m_hwnd = nullptr;
    MonitorInfo m_mon;
    MonitorConfig* m_cfg = nullptr;
    LayeredSurface m_surface{true};  // small + redrawn per frame: CPU raster is steadier
    IslandRenderer m_renderer;
    MediaInfo m_media;

    int m_winW = 1, m_winH = 1;
    POINT m_pos{};
    bool m_expandDown = true;             // grows downward (island in the top half) or upward
    float m_curW = 0.f, m_targetW = 0.f;  // compact pill width in DIPs (animated)
    float m_expand = 0.f, m_expandTarget = 0.f;
    D2D1_RECT_F m_pill{};                 // last drawn pill, window px
    float m_lastScale = 1.f;
    double m_fadeStart = -100.0, m_appearStart = -100.0, m_lastTick = 0.0;  // NowSec() seconds
    std::unique_ptr<FramePacer> m_pacer;
    bool m_animating = false;
    bool m_shapeMoving = false;  // width/expansion still animating (waves alone don't count)
    bool m_visible = false;

    // Audio waves: smoothed band levels and flow phases, advanced every frame.
    bool m_waves = true;
    float m_bands[kAudioBands]{};
    float m_phase[3]{};
    bool UpdateWaves(float dt);  // true while the waves still need frames

    // Song-change transition: the waves sink and fade out, then rise again in the new song's colour.
    enum class WaveState { Normal, Sinking, Waiting, Rising };
    WaveState m_waveState = WaveState::Normal;
    double m_waveStateStart = 0;
    float m_waveLevel = 1.f, m_waveLevelFrom = 1.f;  // 1 = fully up, 0 = sunk out of view
    ImagePtr m_waveArt;   // artwork the wave colour comes from
    ImagePtr m_sinkArt;   // artwork of the song that is leaving
    bool m_tintInstant = false;

    bool m_trackingMouse = false;
    bool m_hover = false;
    int m_hoverHit = HitNone, m_pressHit = HitNone;
};
