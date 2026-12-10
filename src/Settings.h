#pragma once
#include "Common.h"

enum class CloseAction : int { Ask = 0, MinimizeToTray = 1, Exit = 2 };

enum class Preset : int { TopCenter = 0, TopLeft, TopRight, BottomCenter, BottomLeft, BottomRight, Center, Custom };
constexpr int kPresetCount = 8;

// Which side of its reserved area the island grows from when the song text changes.
enum class Anchor : int { Center = 0, Left = 1, Right = 2 };

struct MonitorConfig {
    bool enabled = false;
    float x = 0.5f;      // centre of the island's max-size box, as a fraction of monitor width
    float y = 0.03f;     // ...and of monitor height
    float scale = 1.f;   // user size multiplier (on top of the monitor's DPI scale)
    Preset preset = Preset::TopCenter;
    Anchor anchor = Anchor::Center;
    bool initialized = false;
};

// Persists to %APPDATA%\DynamicIsland\settings.ini
class Settings {
public:
    void Load();
    void Save() const;
    MonitorConfig& For(const std::wstring& monitorId);

    CloseAction closeAction = CloseAction::Ask;
    bool islandHidden = false;
    bool showWaves = true;  // audio-reactive waves behind the island content

private:
    static std::wstring Key(const std::wstring& id);
    std::wstring m_path;
    std::map<std::wstring, MonitorConfig> m_monitors;  // node-based: references stay valid
};
