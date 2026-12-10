#pragma once
#include "Common.h"
#include "Settings.h"

struct MonitorInfo {
    HMONITOR handle = nullptr;
    std::wstring id;      // stable device-interface path, used as the settings key
    std::wstring device;  // \\.\DISPLAYn
    RECT rc{};            // full monitor bounds (virtual-screen px)
    RECT work{};          // work area (excludes the taskbar)
    UINT dpi = 96;
    bool primary = false;
    int number = 0;       // the "n" in "Display n"

    int Width() const { return rc.right - rc.left; }
    int Height() const { return rc.bottom - rc.top; }
    float Dpi() const { return dpi / 96.f; }
    std::wstring Title() const;
    std::wstring Details() const;
};

std::vector<MonitorInfo> EnumerateMonitors();

// Island design metrics, in DIPs at 100% size.
namespace island {
constexpr float kHeight = 38.f;
constexpr float kMinWidth = 176.f;
constexpr float kIdleWidth = 150.f;
constexpr float kMaxWidth = 340.f;
constexpr float kExpandedWidth = 320.f;   // size when hovered (shows controls)
constexpr float kExpandedHeight = 120.f;
constexpr int kWindowPad = 2;  // px of transparent margin around the pill for anti-aliasing
}

// Island placement on a monitor, in monitor-relative physical pixels.
struct IslandGeom {
    float s = 1.f;      // DIP -> px multiplier (user scale x monitor DPI)
    float boxCx = 0;    // centre of the max-size box
    float boxCy = 0;
    float maxW = 0;     // box width (largest the pill can grow)
    float h = 0;        // pill height
};

IslandGeom ComputeGeom(const MonitorInfo& m, const MonitorConfig& c);
float PillLeft(const IslandGeom& g, Anchor a, float pillW);
RECT WorkRel(const MonitorInfo& m);
D2D1_RECT_F SafeRect(const MonitorInfo& m);
void SetBoxCenter(const MonitorInfo& m, MonitorConfig& c, float cx, float cy);  // clamps on-screen
void ApplyPreset(const MonitorInfo& m, MonitorConfig& c, Preset p);
const wchar_t* PresetName(Preset p);
const wchar_t* AnchorName(Anchor a);
