#include "Monitors.h"

namespace {
BOOL CALLBACK EnumProc(HMONITOR h, HDC, LPRECT, LPARAM lp)
{
    auto& list = *reinterpret_cast<std::vector<MonitorInfo>*>(lp);
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(h, &mi)) return TRUE;

    MonitorInfo m;
    m.handle = h;
    m.rc = mi.rcMonitor;
    m.work = mi.rcWork;
    m.primary = (mi.dwFlags & MONITORINFOF_PRIMARY) != 0;
    m.device = mi.szDevice;

    UINT dx = 96, dy = 96;
    if (FAILED(GetDpiForMonitor(h, MDT_EFFECTIVE_DPI, &dx, &dy))) dx = 96;
    m.dpi = dx;

    DISPLAY_DEVICEW dd{};
    dd.cb = sizeof(dd);
    if (EnumDisplayDevicesW(mi.szDevice, 0, &dd, EDD_GET_DEVICE_INTERFACE_NAME) && dd.DeviceID[0])
        m.id = dd.DeviceID;
    else
        m.id = mi.szDevice;

    for (wchar_t c : m.device)
        if (iswdigit(c)) m.number = m.number * 10 + (c - L'0');

    list.push_back(std::move(m));
    return TRUE;
}
}  // namespace

std::wstring MonitorInfo::Title() const { return L"Display " + std::to_wstring(number); }

std::wstring MonitorInfo::Details() const
{
    wchar_t b[160];
    swprintf_s(b, L"%d × %d  ·  %d%% scale%s", Width(), Height(), MulDiv(dpi, 100, 96),
               primary ? L"  ·  Primary" : L"");
    return b;
}

std::vector<MonitorInfo> EnumerateMonitors()
{
    std::vector<MonitorInfo> list;
    EnumDisplayMonitors(nullptr, nullptr, EnumProc, reinterpret_cast<LPARAM>(&list));
    std::sort(list.begin(), list.end(), [](const MonitorInfo& a, const MonitorInfo& b) {
        if (a.number != b.number) return a.number < b.number;
        return a.rc.left < b.rc.left;
    });
    for (size_t i = 0; i < list.size(); ++i) {
        if (list[i].number == 0) list[i].number = static_cast<int>(i) + 1;
        for (size_t j = 0; j < i; ++j)  // keep ids unique so each display has its own settings
            if (list[j].id == list[i].id) list[i].id += L"#" + std::to_wstring(i);
    }
    return list;
}

IslandGeom ComputeGeom(const MonitorInfo& m, const MonitorConfig& c)
{
    IslandGeom g;
    g.s = c.scale * m.Dpi();
    g.maxW = island::kMaxWidth * g.s;
    g.h = island::kHeight * g.s;
    g.boxCx = c.x * m.Width();
    g.boxCy = c.y * m.Height();
    return g;
}

float PillLeft(const IslandGeom& g, Anchor a, float pillW)
{
    switch (a) {
    case Anchor::Left: return g.boxCx - g.maxW / 2;
    case Anchor::Right: return g.boxCx + g.maxW / 2 - pillW;
    default: return g.boxCx - pillW / 2;
    }
}

RECT WorkRel(const MonitorInfo& m)
{
    return {m.work.left - m.rc.left, m.work.top - m.rc.top, m.work.right - m.rc.left, m.work.bottom - m.rc.top};
}

D2D1_RECT_F SafeRect(const MonitorInfo& m)
{
    const RECT w = WorkRel(m);
    const float d = m.Dpi();
    return {w.left + 12 * d, w.top + 10 * d, w.right - 12 * d, w.bottom - 10 * d};
}

void SetBoxCenter(const MonitorInfo& m, MonitorConfig& c, float cx, float cy)
{
    const auto g = ComputeGeom(m, c);
    const float W = static_cast<float>(m.Width()), H = static_cast<float>(m.Height());
    cx = (g.maxW >= W) ? W / 2 : Clampf(cx, g.maxW / 2, W - g.maxW / 2);
    cy = (g.h >= H) ? H / 2 : Clampf(cy, g.h / 2, H - g.h / 2);
    c.x = cx / W;
    c.y = cy / H;
}

void ApplyPreset(const MonitorInfo& m, MonitorConfig& c, Preset p)
{
    c.preset = p;
    if (p == Preset::Custom) return;

    const auto g = ComputeGeom(m, c);
    const auto s = SafeRect(m);
    const bool top = p == Preset::TopCenter || p == Preset::TopLeft || p == Preset::TopRight;
    const bool bottom = p == Preset::BottomCenter || p == Preset::BottomLeft || p == Preset::BottomRight;
    const bool left = p == Preset::TopLeft || p == Preset::BottomLeft;
    const bool right = p == Preset::TopRight || p == Preset::BottomRight;

    float cx = m.Width() / 2.f;
    const float cy = top ? s.top + g.h / 2 : bottom ? s.bottom - g.h / 2 : (s.top + s.bottom) / 2;
    c.anchor = Anchor::Center;
    if (left) {
        cx = s.left + g.maxW / 2;
        c.anchor = Anchor::Left;
    } else if (right) {
        cx = s.right - g.maxW / 2;
        c.anchor = Anchor::Right;
    }
    SetBoxCenter(m, c, cx, cy);
}

const wchar_t* PresetName(Preset p)
{
    static const wchar_t* names[kPresetCount] = {L"Top center",    L"Top left",     L"Top right", L"Bottom center",
                                                 L"Bottom left",   L"Bottom right", L"Center",    L"Custom"};
    const int i = static_cast<int>(p);
    return (i >= 0 && i < kPresetCount) ? names[i] : L"Custom";
}

const wchar_t* AnchorName(Anchor a)
{
    switch (a) {
    case Anchor::Left: return L"grows right";
    case Anchor::Right: return L"grows left";
    default: return L"grows both ways";
    }
}
