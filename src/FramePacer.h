#pragma once
#include "Common.h"

struct IDXGIOutput;

// Delivers WM_APP_FRAME to a window once per refresh of a specific monitor, so an
// island animates at that monitor's own rate (e.g. 165 Hz on one, 75 Hz on another).
// It waits on the monitor's vertical blank via DXGI, falling back to a precise
// high-resolution timer at the monitor's refresh rate. Only runs while active.
class FramePacer {
public:
    FramePacer(HWND target, UINT message);
    ~FramePacer();
    FramePacer(const FramePacer&) = delete;
    FramePacer& operator=(const FramePacer&) = delete;

    void SetMonitor(HMONITOR monitor);  // call when the window's monitor changes
    void SetActive(bool active);        // start/stop ticking
    void FrameConsumed() { m_pending = false; }
    double RefreshHz() const { return m_hz.load(); }

private:
    void Run();
    void Resolve(IDXGIOutput** output);

    HWND m_hwnd;
    UINT m_msg;
    std::thread m_thread;
    HANDLE m_wake = nullptr;
    std::atomic<bool> m_stop{false}, m_active{false}, m_pending{false}, m_dirty{true};
    std::atomic<double> m_hz{60.0};
    std::mutex m_mutex;
    HMONITOR m_monitor = nullptr;
};
