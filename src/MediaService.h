#pragma once
#include "Common.h"
#include "Graphics.h"

struct MediaInfo {
    bool hasSession = false;
    bool playing = false;
    std::wstring title, artist;
    std::wstring sourceId;    // AppUserModelId of the app playing the media
    std::wstring sourceName;  // e.g. "Spotify", "Google Chrome"
    ImagePtr art;             // album art (may be null)
    ImagePtr appIcon;         // icon of the source app (may be null)
    DWORD sourcePid = 0;      // root process of the source app (0 = unknown); used for per-app audio

    // Which controls the app currently accepts.
    bool canPrev = false, canNext = false, canPlayPause = false, canSeek = false;

    // Timeline: position was `positionSec` at GetTickCount64() == `positionStamp`.
    bool hasTimeline = false;
    double durationSec = 0, positionSec = 0;
    ULONGLONG positionStamp = 0;

    double PositionNow() const
    {
        double p = positionSec;
        if (playing) p += (GetTickCount64() - positionStamp) / 1000.0;
        return std::clamp(p, 0.0, durationSec);
    }

    std::wstring TrackKey() const { return sourceId + L'\x1f' + title + L'\x1f' + artist; }
    bool SameAs(const MediaInfo& o) const
    {
        if (!(hasSession == o.hasSession && playing == o.playing && title == o.title && artist == o.artist &&
              sourceId == o.sourceId && sourceName == o.sourceName && art == o.art && appIcon == o.appIcon &&
              sourcePid == o.sourcePid &&
              canPrev == o.canPrev && canNext == o.canNext && canPlayPause == o.canPlayPause &&
              canSeek == o.canSeek && hasTimeline == o.hasTimeline))
            return false;
        if (!hasTimeline) return true;
        if (std::fabs(durationSec - o.durationSec) > 0.5) return false;
        // Same if the old timeline, extrapolated to now, still agrees with the new one.
        const double predicted = o.positionSec + (o.playing ? (positionStamp - o.positionStamp) / 1000.0 : 0.0);
        return std::fabs(predicted - positionSec) < 1.5;
    }
};

enum class MediaCommand { TogglePlayPause, Next, Previous, Seek };

// Watches the Windows "now playing" session (the same one the volume flyout uses)
// on a background thread and posts WM_APP_MEDIA to the notify window on change.
class MediaService {
public:
    ~MediaService();
    void Start(HWND notify);
    void Stop();
    // Queue a transport command; it runs on the media thread against the current session.
    void Send(MediaCommand cmd, double seconds = 0);

private:
    void Run();
    std::mutex m_cmdMutex;
    std::vector<std::pair<MediaCommand, double>> m_cmds;
    std::thread m_thread;
    std::atomic<bool> m_stop{false};
    HANDLE m_wake = nullptr;
    HWND m_notify = nullptr;
};
