#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef UNICODE
#define UNICODE
#endif

#include <windows.h>
#include <windowsx.h>
#include <unknwn.h>
#include <objbase.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <shlwapi.h>
#include <commctrl.h>
#include <shellscalingapi.h>
#include <dwmapi.h>
#include <d2d1_1.h>
#include <d2d1_1helper.h>
#include <dwrite.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

using Microsoft::WRL::ComPtr;

// Private window messages shared across the app.
constexpr UINT WM_APP_MEDIA     = WM_APP + 1;  // lParam = MediaInfo* (receiver deletes)
constexpr UINT WM_APP_TRAY      = WM_APP + 2;  // tray icon callback
constexpr UINT WM_APP_ENDEDIT   = WM_APP + 3;  // wParam = 1 save, 0 cancel
constexpr UINT WM_APP_SHOWPANEL = WM_APP + 4;  // second instance asks us to show the panel
constexpr UINT WM_APP_FRAME     = WM_APP + 5;  // vsync tick from a FramePacer

// Number of frequency bands produced by the audio analyser and drawn by the island.
constexpr int kAudioBands = 24;

// High-resolution monotonic clock in seconds (GetTickCount64 only ticks every ~15.6 ms,
// which is far too coarse for smooth animation at 144 Hz+).
inline double NowSec()
{
    static const double inv = [] {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        return 1.0 / static_cast<double>(f.QuadPart);
    }();
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return static_cast<double>(c.QuadPart) * inv;
}

inline float Clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

inline D2D1_COLOR_F Rgba(uint32_t rgb, float a = 1.f)
{
    return D2D1::ColorF(((rgb >> 16) & 0xFF) / 255.f, ((rgb >> 8) & 0xFF) / 255.f, (rgb & 0xFF) / 255.f, a);
}

inline float EaseOut(float t)
{
    t = Clampf(t, 0.f, 1.f);
    return 1.f - (1.f - t) * (1.f - t) * (1.f - t);
}
