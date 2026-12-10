#pragma once

#include "Common.h"

// Captures the audio of ONE process tree (the app that owns the current media session) using
// Windows' per-process loopback capture, and turns it into kAudioBands smoothed spectrum levels
// in [0, 1]. Sound from any other app (games, calls, notifications) never reaches the analyser.
class AudioVisualizer {
public:
    AudioVisualizer() = default;
    ~AudioVisualizer();
    AudioVisualizer(const AudioVisualizer&) = delete;
    AudioVisualizer& operator=(const AudioVisualizer&) = delete;

    void Start();
    void Stop();

    // Process whose audio to analyse (0 = none). Cheap; may be called often.
    void SetTarget(DWORD pid);

    // Copies the latest band levels into out. Returns false (and zeros) when there is no audio.
    bool Snapshot(float out[kAudioBands]) const;

private:
    void Run();

    std::thread m_thread;
    std::atomic<bool> m_stop{false};
    std::atomic<DWORD> m_target{0};
    HANDLE m_wake = nullptr;

    mutable std::mutex m_mutex;
    float m_bands[kAudioBands]{};
    double m_lastData = 0;  // NowSec() of the last captured packet
};
