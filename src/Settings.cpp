#include "Settings.h"

namespace {
std::wstring ReadStr(const std::wstring& path, const wchar_t* sec, const wchar_t* key, const wchar_t* def)
{
    wchar_t buf[256]{};
    GetPrivateProfileStringW(sec, key, def, buf, 256, path.c_str());
    return buf;
}

int ReadInt(const std::wstring& path, const wchar_t* sec, const wchar_t* key, int def)
{
    return static_cast<int>(GetPrivateProfileIntW(sec, key, def, path.c_str()));
}

float ReadFloat(const std::wstring& path, const wchar_t* sec, const wchar_t* key, float def)
{
    const auto s = ReadStr(path, sec, key, L"");
    if (s.empty()) return def;
    wchar_t* end = nullptr;
    const float v = wcstof(s.c_str(), &end);
    return (end == s.c_str() || !std::isfinite(v)) ? def : v;
}

void Write(const std::wstring& path, const wchar_t* sec, const wchar_t* key, const std::wstring& v)
{
    WritePrivateProfileStringW(sec, key, v.c_str(), path.c_str());
}

std::wstring F(float v)
{
    wchar_t b[32];
    swprintf_s(b, L"%.5f", v);
    return b;
}
}  // namespace

std::wstring Settings::Key(const std::wstring& id)
{
    std::wstring k;
    k.reserve(id.size());
    for (wchar_t c : id) k += iswalnum(c) ? c : L'_';
    return k;
}

void Settings::Load()
{
    PWSTR p = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &p))) {
        const std::wstring dir = std::wstring(p) + L"\\DynamicIsland";
        CreateDirectoryW(dir.c_str(), nullptr);
        m_path = dir + L"\\settings.ini";
    }
    if (p) CoTaskMemFree(p);
    if (m_path.empty()) return;

    closeAction = static_cast<CloseAction>(std::clamp(ReadInt(m_path, L"General", L"CloseAction", 0), 0, 2));
    islandHidden = ReadInt(m_path, L"General", L"IslandHidden", 0) != 0;
    showWaves = ReadInt(m_path, L"General", L"AudioWaves", 1) != 0;

    std::vector<wchar_t> names(65536, 0);
    GetPrivateProfileSectionNamesW(names.data(), static_cast<DWORD>(names.size()), m_path.c_str());
    const std::wstring prefix = L"Monitor.";
    for (const wchar_t* s = names.data(); *s; s += wcslen(s) + 1) {
        const std::wstring sec = s;
        if (sec.rfind(prefix, 0) != 0) continue;
        MonitorConfig c;
        c.initialized = true;
        c.enabled = ReadInt(m_path, sec.c_str(), L"Enabled", 0) != 0;
        c.x = Clampf(ReadFloat(m_path, sec.c_str(), L"X", 0.5f), 0.f, 1.f);
        c.y = Clampf(ReadFloat(m_path, sec.c_str(), L"Y", 0.03f), 0.f, 1.f);
        c.scale = Clampf(ReadFloat(m_path, sec.c_str(), L"Scale", 1.f), 0.5f, 3.f);
        c.preset = static_cast<Preset>(std::clamp(ReadInt(m_path, sec.c_str(), L"Preset", 0), 0, kPresetCount - 1));
        c.anchor = static_cast<Anchor>(std::clamp(ReadInt(m_path, sec.c_str(), L"Anchor", 0), 0, 2));
        m_monitors[sec.substr(prefix.size())] = c;
    }
}

void Settings::Save() const
{
    if (m_path.empty()) return;
    Write(m_path, L"General", L"CloseAction", std::to_wstring(static_cast<int>(closeAction)));
    Write(m_path, L"General", L"IslandHidden", islandHidden ? L"1" : L"0");
    Write(m_path, L"General", L"AudioWaves", showWaves ? L"1" : L"0");
    for (const auto& [key, c] : m_monitors) {
        if (!c.initialized) continue;
        const std::wstring sec = L"Monitor." + key;
        Write(m_path, sec.c_str(), L"Enabled", c.enabled ? L"1" : L"0");
        Write(m_path, sec.c_str(), L"X", F(c.x));
        Write(m_path, sec.c_str(), L"Y", F(c.y));
        Write(m_path, sec.c_str(), L"Scale", F(c.scale));
        Write(m_path, sec.c_str(), L"Preset", std::to_wstring(static_cast<int>(c.preset)));
        Write(m_path, sec.c_str(), L"Anchor", std::to_wstring(static_cast<int>(c.anchor)));
    }
}

MonitorConfig& Settings::For(const std::wstring& monitorId) { return m_monitors[Key(monitorId)]; }
