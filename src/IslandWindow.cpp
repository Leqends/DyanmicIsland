#include "IslandWindow.h"
#include "App.h"

namespace {
const wchar_t* kIslandClass = L"DynamicIsland.Island";
constexpr UINT_PTR kTimerTopmost = 2;
constexpr UINT_PTR kTimerExpand = 3;    // short hover-intent delay before expanding
constexpr UINT_PTR kTimerCollapse = 4;  // grace period after the mouse leaves
constexpr UINT_PTR kTimerProgress = 5;  // ticks the time/progress while expanded
constexpr double kFadeSec = 0.26;
constexpr double kAppearSec = 0.20;
constexpr UINT kExpandDelayMs = 90;
constexpr UINT kCollapseDelayMs = 350;

float Lerp(float a, float b, float t) { return a + (b - a) * t; }
}  // namespace

IslandWindow::~IslandWindow()
{
    m_pacer.reset();  // stop the vsync thread before the window goes away
    if (m_hwnd) {
        SetWindowLongPtrW(m_hwnd, GWLP_USERDATA, 0);
        DestroyWindow(m_hwnd);
    }
}

bool IslandWindow::Create(HINSTANCE inst)
{
    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW wc{sizeof(wc)};
        wc.style = CS_DBLCLKS;
        wc.lpfnWndProc = WndProcStatic;
        wc.hInstance = inst;
        wc.lpszClassName = kIslandClass;  // no class cursor: WM_SETCURSOR picks arrow or hand
        RegisterClassExW(&wc);
        registered = true;
    }
    m_hwnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE, kIslandClass,
                             L"Dynamic Island", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, inst, this);
    if (!m_hwnd) return false;
    SetTimer(m_hwnd, kTimerTopmost, 4000, nullptr);
    m_pacer = std::make_unique<FramePacer>(m_hwnd, WM_APP_FRAME);
    return true;
}

void IslandWindow::Relayout(const MonitorInfo& mon, MonitorConfig* cfg)
{
    m_mon = mon;
    m_cfg = cfg;
    if (m_pacer) m_pacer->SetMonitor(mon.handle);  // animate at this monitor's refresh rate
    const auto g = ComputeGeom(m_mon, *m_cfg);
    m_lastScale = g.s;

    // The window reserves room for the expanded size; transparent pixels are click-through.
    const int pad = island::kWindowPad;
    const float compactH = std::round(g.h);
    m_winW = static_cast<int>(std::ceil(g.maxW)) + 2 * pad;
    m_winH = static_cast<int>(std::ceil(island::kExpandedHeight * g.s)) + 2 * pad;
    m_expandDown = g.boxCy <= m_mon.Height() / 2.f;  // grow away from the nearest edge

    const int compactTop = static_cast<int>(std::lround(g.boxCy - compactH / 2));
    const int top = m_expandDown ? compactTop - pad : compactTop + static_cast<int>(compactH) + pad - m_winH;
    m_pos = {m_mon.rc.left + static_cast<int>(std::lround(g.boxCx - m_winW / 2.f)), m_mon.rc.top + top};

    m_targetW = m_renderer.DesiredWidth(m_media, g.s);
    m_curW = m_targetW;
    if (m_visible) Render();
}

void IslandWindow::SetMedia(const MediaInfo& m)
{
    const bool trackChanged = m.hasSession != m_media.hasSession || m.TrackKey() != m_media.TrackKey();
    if (trackChanged && m.hasSession && m_media.hasSession) {
        // Song change: let the old song's waves sink away before the next ones rise.
        m_waveState = WaveState::Sinking;
        m_waveStateStart = NowSec();
        m_waveLevelFrom = m_waveLevel;
        m_sinkArt = m_media.art;
    }
    m_media = m;
    // Outside a transition the colour follows the artwork directly (cross-faded by the renderer).
    if (m_waveState == WaveState::Normal && m_media.art) m_waveArt = m_media.art;
    if (!m_cfg) return;
    m_targetW = m_renderer.DesiredWidth(m_media, ComputeGeom(m_mon, *m_cfg).s);
    if (m_curW <= 0.f || !m_visible) m_curW = m_targetW;
    if (trackChanged) m_fadeStart = NowSec();
    if (!m_media.hasSession) SetExpandTarget(0.f);  // nothing to control
    if (m_visible) {
        StartAnimation();
        Render();
    }
}

void IslandWindow::SetVisible(bool visible)
{
    if (!m_hwnd || visible == m_visible) return;
    m_visible = visible;
    if (visible) {
        m_curW = m_targetW;
        m_appearStart = NowSec();
        Render();
        ShowWindow(m_hwnd, SW_SHOWNOACTIVATE);
        SetWindowPos(m_hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        StartAnimation();
    } else {
        for (UINT_PTR id : {kTimerExpand, kTimerCollapse, kTimerProgress}) KillTimer(m_hwnd, id);
        if (m_pacer) m_pacer->SetActive(false);
        m_animating = false;
        m_expand = m_expandTarget = 0.f;
        m_hover = false;
        m_hoverHit = m_pressHit = HitNone;
        ShowWindow(m_hwnd, SW_HIDE);
    }
}

float IslandWindow::ContentAlpha() const
{
    const double t = (NowSec() - m_fadeStart) / kFadeSec;
    return t >= 1.0 ? 1.f : 0.1f + 0.9f * EaseOut(static_cast<float>(t));
}

BYTE IslandWindow::WindowAlpha() const
{
    const double t = (NowSec() - m_appearStart) / kAppearSec;
    return t >= 1.0 ? 255 : static_cast<BYTE>(255.f * EaseOut(static_cast<float>(t)));
}

void IslandWindow::StartAnimation()
{
    if (!m_animating) m_lastTick = NowSec();
    m_animating = true;
    m_shapeMoving = true;  // re-evaluated on the next tick
    if (m_pacer) m_pacer->SetActive(true);  // frames now arrive on this monitor's vblank
}

void IslandWindow::SetExpandTarget(float target)
{
    if (m_expandTarget == target) return;
    m_expandTarget = target;
    if (target > 0.f) SetTimer(m_hwnd, kTimerProgress, 250, nullptr);
    if (m_visible) StartAnimation();
}

void IslandWindow::Tick()
{
    const double now = NowSec();
    const float dt = static_cast<float>(std::clamp(now - m_lastTick, 0.0, 0.05));
    m_lastTick = now;

    // Exponential ease towards the targets: fast start, soft landing.
    m_curW += (m_targetW - m_curW) * (1.f - std::exp(-dt * 13.f));
    const bool widthDone = std::fabs(m_targetW - m_curW) < 0.2f;
    if (widthDone) m_curW = m_targetW;

    m_expand += (m_expandTarget - m_expand) * (1.f - std::exp(-dt * 12.f));
    const bool expandDone = std::fabs(m_expandTarget - m_expand) < 0.002f;
    if (expandDone) m_expand = m_expandTarget;

    const bool fadeDone = now - m_fadeStart >= kFadeSec;
    const bool appearDone = now - m_appearStart >= kAppearSec;
    const bool wavesBusy = UpdateWaves(dt);
    m_shapeMoving = !(widthDone && expandDone);
    m_animating = wavesBusy || m_shapeMoving || !(fadeDone && appearDone);
    Render();
    if (!m_animating) {
        if (m_pacer) m_pacer->SetActive(false);
        if (m_expand == 0.f) KillTimer(m_hwnd, kTimerProgress);
    }
}

void IslandWindow::SetWavesEnabled(bool on)
{
    if (m_waves == on) return;
    m_waves = on;
    if (m_visible) StartAnimation();  // either start flowing or let the waves fade out
}

bool IslandWindow::UpdateWaves(float dt)
{
    float target[kAudioBands]{};
    if (m_waves && m_media.hasSession) App::Get().Audio().Snapshot(target);

    // Rise and fall smoothly, so the shape breathes instead of flickering.
    float peak = 0.f, energy = 0.f;
    for (int i = 0; i < kAudioBands; ++i) {
        // Slow, even response: the waves swell with the music rather than twitching on every beat.
        const float rate = target[i] > m_bands[i] ? 6.f : 2.5f;
        m_bands[i] += (target[i] - m_bands[i]) * (1.f - std::exp(-dt * rate));
        peak = std::max(peak, m_bands[i]);
        energy += m_bands[i];
    }
    energy /= kAudioBands;

    // Each wave travels at its own steady speed (long waves slower); loud music only nudges it.
    static constexpr float kSpeed[3] = {0.9f, 1.25f, 1.6f};
    const float drive = 0.85f + 0.4f * energy;
    for (int l = 0; l < 3; ++l) m_phase[l] = std::fmod(m_phase[l] + dt * kSpeed[l] * drive, 6.2831853f);

    if (peak < 0.004f) std::fill(std::begin(m_bands), std::end(m_bands), 0.f);

    // Song-change transition: sink + fade out, wait (hidden) for the new artwork, then rise.
    constexpr double kSinkSec = 0.9, kRiseSec = 1.3, kMaxWaitSec = 1.5;
    auto smooth = [](double k) {
        const float x = static_cast<float>(std::clamp(k, 0.0, 1.0));
        return x * x * (3.f - 2.f * x);
    };
    const double now = NowSec(), since = now - m_waveStateStart;
    switch (m_waveState) {
    case WaveState::Sinking:
        m_waveLevel = m_waveLevelFrom * (1.f - smooth(since / kSinkSec));
        if (since >= kSinkSec) {
            m_waveLevel = 0.f;
            m_waveState = WaveState::Waiting;
            m_waveStateStart = now;
        }
        break;
    case WaveState::Waiting: {
        // Apps often publish the artwork a little after the title; rise once it's here (or give up waiting).
        const bool artReady = m_media.art && m_media.art != m_sinkArt;
        if (artReady || since >= kMaxWaitSec || !m_media.hasSession) {
            if (m_media.art) m_waveArt = m_media.art;  // swap colour while nothing is visible
            m_tintInstant = true;
            m_waveState = WaveState::Rising;
            m_waveStateStart = now;
        }
        break;
    }
    case WaveState::Rising:
        m_waveLevel = smooth(since / kRiseSec);
        if (since >= kRiseSec) {
            m_waveLevel = 1.f;
            m_waveState = WaveState::Normal;
            if (m_media.art) m_waveArt = m_media.art;
        }
        break;
    case WaveState::Normal:
        m_waveLevel = 1.f;
        break;
    }

    return (m_waves && m_media.hasSession && m_media.playing) || peak >= 0.004f || m_waveState != WaveState::Normal;
}

void IslandWindow::Render()
{
    if (!m_hwnd || !m_cfg) return;
    const auto g = ComputeGeom(m_mon, *m_cfg);
    m_lastScale = g.s;
    const float e = m_expand;
    for (int attempt = 0; attempt < 2; ++attempt) {
        auto* rt = m_surface.Begin(m_winW, m_winH);
        if (!rt) return;

        float pillW = Lerp(m_curW, island::kExpandedWidth, e) * g.s;
        float pillH = Lerp(g.h, island::kExpandedHeight * g.s, e);
        const float boxLeft = m_winW / 2.f - g.maxW / 2;
        float left = m_cfg->anchor == Anchor::Left    ? boxLeft
                     : m_cfg->anchor == Anchor::Right ? boxLeft + g.maxW - pillW
                                                      : m_winW / 2.f - pillW / 2;
        if (!m_shapeMoving) {  // land on whole pixels when at rest for the crispest edges
            pillW = std::round(pillW);
            pillH = std::round(pillH);
            left = std::round(left);
        }
        const float pad = static_cast<float>(island::kWindowPad);
        const float top = m_expandDown ? pad : m_winH - pad - pillH;
        m_pill = {left, top, left + pillW, top + pillH};

        IslandVisual v;
        v.expand = e;
        v.hover = m_hoverHit;
        v.pressed = m_pressHit;
        v.bands = m_bands;
        for (int l = 0; l < 3; ++l) v.phase[l] = m_phase[l];
        v.waveLevel = m_waveLevel;
        v.waveArt = m_waveArt;
        v.tintInstant = m_tintInstant;
        m_tintInstant = false;
        m_renderer.Draw(rt, m_surface.Generation(), m_pill, g.s, m_media, ContentAlpha(), 1.f, v);
        if (m_surface.End(m_hwnd, m_pos, WindowAlpha())) return;
    }
}

// ---------------------------------------------------------------- interaction

IslandHit IslandWindow::Hit(float x, float y, float* seekFraction) const
{
    return m_renderer.HitTest(m_pill, m_lastScale, m_expand, x, y, seekFraction);
}

bool IslandWindow::CursorOverPill() const
{
    POINT pt;
    GetCursorPos(&pt);
    ScreenToClient(m_hwnd, &pt);
    return pt.x >= m_pill.left && pt.x < m_pill.right && pt.y >= m_pill.top && pt.y < m_pill.bottom;
}

void IslandWindow::OnMouseMove(float x, float y)
{
    if (!m_trackingMouse) {
        TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, m_hwnd, 0};
        TrackMouseEvent(&tme);
        m_trackingMouse = true;
    }
    KillTimer(m_hwnd, kTimerCollapse);
    if (!m_hover) {
        m_hover = true;
        if (m_media.hasSession) SetTimer(m_hwnd, kTimerExpand, kExpandDelayMs, nullptr);
    }
    const int hit = Hit(x, y);
    if (hit != m_hoverHit) {
        m_hoverHit = hit;
        Render();
    }
}

void IslandWindow::OnMouseLeave()
{
    m_trackingMouse = false;
    m_hover = false;
    KillTimer(m_hwnd, kTimerExpand);
    if (m_pressHit == HitNone) SetTimer(m_hwnd, kTimerCollapse, kCollapseDelayMs, nullptr);
    if (m_hoverHit != HitNone) {
        m_hoverHit = HitNone;
        Render();
    }
}

void IslandWindow::Execute(IslandHit hit, float seekFraction)
{
    auto& app = App::Get();
    const ULONGLONG now = GetTickCount64();
    switch (hit) {
    case HitPrev:
        if (m_media.canPrev) app.SendMediaCommand(MediaCommand::Previous);
        break;
    case HitNext:
        if (m_media.canNext) app.SendMediaCommand(MediaCommand::Next);
        break;
    case HitPlayPause:
        if (!m_media.canPlayPause) break;
        // Flip immediately so the button feels instant; the real state follows from the app.
        m_media.positionSec = m_media.PositionNow();
        m_media.positionStamp = now;
        m_media.playing = !m_media.playing;
        app.SendMediaCommand(MediaCommand::TogglePlayPause);
        break;
    case HitSeekBar:
    case HitBack10:
    case HitFwd10: {
        if (!m_media.canSeek || !m_media.hasTimeline) break;
        double target = seekFraction * m_media.durationSec;
        if (hit == HitBack10) target = m_media.PositionNow() - 10.0;
        if (hit == HitFwd10) target = m_media.PositionNow() + 10.0;
        target = std::clamp(target, 0.0, std::max(0.0, m_media.durationSec - 0.5));
        m_media.positionSec = target;  // move the bar right away
        m_media.positionStamp = now;
        app.SendMediaCommand(MediaCommand::Seek, target);
        break;
    }
    default:
        break;
    }
}

LRESULT CALLBACK IslandWindow::WndProcStatic(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
    }
    auto* self = reinterpret_cast<IslandWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    return self ? self->WndProc(hwnd, msg, wp, lp) : DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT IslandWindow::WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    const float x = static_cast<float>(GET_X_LPARAM(lp));
    const float y = static_cast<float>(GET_Y_LPARAM(lp));
    switch (msg) {
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;

    case WM_MOUSEMOVE:
        OnMouseMove(x, y);
        return 0;

    case WM_MOUSELEAVE:
        OnMouseLeave();
        return 0;

    case WM_SETCURSOR:
        SetCursor(LoadCursorW(nullptr, m_hoverHit != HitNone ? IDC_HAND : IDC_ARROW));
        return TRUE;

    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK: {
        const IslandHit hit = Hit(x, y);
        if (hit != HitNone) {
            m_pressHit = hit;
            SetCapture(hwnd);
            Render();
        } else if (msg == WM_LBUTTONDBLCLK) {
            App::Get().ShowControlPanel();
        }
        return 0;
    }

    case WM_LBUTTONUP:
        if (m_pressHit != HitNone) {
            const int pressed = m_pressHit;
            m_pressHit = HitNone;
            ReleaseCapture();
            float frac = 0.f;
            const IslandHit hit = Hit(x, y, &frac);
            if (hit == pressed) Execute(hit, frac);
            if (!CursorOverPill()) SetTimer(hwnd, kTimerCollapse, kCollapseDelayMs, nullptr);
            Render();
        }
        return 0;

    case WM_CAPTURECHANGED:
        if (m_pressHit != HitNone) {
            m_pressHit = HitNone;
            Render();
        }
        return 0;

    case WM_RBUTTONUP: {
        POINT pt;
        GetCursorPos(&pt);
        App::Get().ShowContextMenu(pt);
        return 0;
    }

    case WM_APP_FRAME:
        if (m_pacer) m_pacer->FrameConsumed();
        if (m_animating && m_visible) Tick();
        return 0;

    case WM_TIMER:
        switch (wp) {
        case kTimerTopmost:
            if (m_visible)
                SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0,
                             SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
            break;
        case kTimerExpand:
            KillTimer(hwnd, kTimerExpand);
            if (m_hover && m_media.hasSession) SetExpandTarget(1.f);
            break;
        case kTimerCollapse:
            KillTimer(hwnd, kTimerCollapse);
            if (!m_hover && m_pressHit == HitNone) SetExpandTarget(0.f);
            break;
        case kTimerProgress:
            if (m_expand > 0.f && !m_animating) Render();  // keep the clock/progress bar moving
            break;
        }
        return 0;

    case WM_DPICHANGED:
    case WM_DISPLAYCHANGE:
        App::Get().RequestMonitorRefresh();
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
