#include "FramePacer.h"

#include <dxgi.h>

FramePacer::FramePacer(HWND target, UINT message) : m_hwnd(target), m_msg(message)
{
    m_wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    m_thread = std::thread([this] { Run(); });
}

FramePacer::~FramePacer()
{
    m_stop = true;
    SetEvent(m_wake);
    if (m_thread.joinable()) m_thread.join();
    CloseHandle(m_wake);
}

void FramePacer::SetMonitor(HMONITOR monitor)
{
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (monitor == m_monitor) return;
        m_monitor = monitor;
    }
    m_dirty = true;
}

void FramePacer::SetActive(bool active)
{
    if (m_active.exchange(active) == active) return;
    if (active) {
        m_pending = false;
        SetEvent(m_wake);
    }
}

void FramePacer::Resolve(IDXGIOutput** output)
{
    HMONITOR mon;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        mon = m_monitor;
    }
    *output = nullptr;
    if (!mon) return;

    // Refresh rate of this monitor.
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    double hz = 60.0;
    if (GetMonitorInfoW(mon, &mi)) {
        DEVMODEW dm{};
        dm.dmSize = sizeof(dm);
        if (EnumDisplaySettingsW(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm) && dm.dmDisplayFrequency > 1)
            hz = static_cast<double>(dm.dmDisplayFrequency);
    }
    m_hz = hz;

    // The DXGI output driving it (search every adapter: hybrid-GPU laptops have several).
    ComPtr<IDXGIFactory1> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return;
    ComPtr<IDXGIAdapter1> adapter;
    for (UINT a = 0; factory->EnumAdapters1(a, &adapter) != DXGI_ERROR_NOT_FOUND; ++a) {
        ComPtr<IDXGIOutput> out;
        for (UINT o = 0; adapter->EnumOutputs(o, &out) != DXGI_ERROR_NOT_FOUND; ++o) {
            DXGI_OUTPUT_DESC desc{};
            if (SUCCEEDED(out->GetDesc(&desc)) && desc.Monitor == mon) {
                *output = out.Detach();
                return;
            }
        }
    }
}

void FramePacer::Run()
{
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
    HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    ComPtr<IDXGIOutput> output;
    double last = NowSec();

    auto sleepFor = [&](double seconds) {
        if (seconds <= 0) return;
        if (timer) {
            LARGE_INTEGER due;
            due.QuadPart = -static_cast<LONGLONG>(seconds * 1e7);  // relative, 100 ns units
            if (SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE)) {
                WaitForSingleObject(timer, INFINITE);
                return;
            }
        }
        Sleep(static_cast<DWORD>(seconds * 1000));
    };

    while (!m_stop) {
        if (!m_active) {
            WaitForSingleObject(m_wake, INFINITE);
            last = NowSec();
            continue;
        }
        if (m_dirty.exchange(false)) {
            output.Reset();
            Resolve(output.GetAddressOf());
        }

        const double period = 1.0 / std::max(24.0, m_hz.load());
        bool synced = false;
        if (output) {
            const HRESULT hr = output->WaitForVBlank();
            synced = SUCCEEDED(hr);
            if (!synced) m_dirty = true;  // output went away (display change); re-resolve next frame
        }
        // Guard against outputs that return immediately (monitor asleep, remote session, ...).
        const double elapsed = NowSec() - last;
        if (!synced || elapsed < period * 0.5) sleepFor(period - elapsed);
        last = NowSec();

        if (!m_stop && m_active && !m_pending.exchange(true)) PostMessageW(m_hwnd, m_msg, 0, 0);
    }
    if (timer) CloseHandle(timer);
}
