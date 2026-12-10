#include "MediaService.h"

#include <shcore.h>
#include <tlhelp32.h>
#include <appmodel.h>

#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Media.Control.h>
#include <winrt/Windows.Storage.Streams.h>

using namespace winrt::Windows::Media::Control;
using namespace winrt::Windows::Storage::Streams;

namespace {

uint64_t HashImage(const ImagePtr& img)
{
    uint64_t h = 1469598103934665603ull;
    if (!img) return h;
    h = (h ^ img->w) * 1099511628211ull;
    h = (h ^ img->h) * 1099511628211ull;
    for (size_t i = 0; i < img->px.size(); i += 7) h = (h ^ img->px[i]) * 1099511628211ull;
    return h;
}

ImagePtr LoadThumbnail(IWICImagingFactory* wic, const IRandomAccessStreamReference& ref)
{
    if (!ref || !wic) return nullptr;
    try {
        auto stream = ref.OpenReadAsync().get();
        if (!stream || stream.Size() == 0) return nullptr;
        ComPtr<IStream> istream;
        if (FAILED(CreateStreamOverRandomAccessStream(winrt::get_unknown(stream), IID_PPV_ARGS(&istream))))
            return nullptr;
        ComPtr<IWICBitmapDecoder> decoder;
        if (FAILED(wic->CreateDecoderFromStream(istream.Get(), nullptr, WICDecodeMetadataCacheOnLoad, &decoder)))
            return nullptr;
        ComPtr<IWICBitmapFrameDecode> frame;
        if (FAILED(decoder->GetFrame(0, &frame))) return nullptr;
        return ImageFromWicSource(wic, frame.Get(), 512);
    } catch (...) {
        return nullptr;
    }
}

ImagePtr IconFromShellItem(IShellItem* item)
{
    ComPtr<IShellItemImageFactory> factory;
    if (FAILED(item->QueryInterface(IID_PPV_ARGS(&factory)))) return nullptr;
    HBITMAP hbmp = nullptr;
    if (FAILED(factory->GetImage({256, 256}, SIIGBF_ICONONLY | SIIGBF_BIGGERSIZEOK, &hbmp)) || !hbmp) return nullptr;
    auto img = TrimTransparent(ImageFromHBitmap(hbmp));
    DeleteObject(hbmp);
    return img;
}

std::wstring FileDescription(const std::wstring& path)
{
    DWORD handle = 0;
    const DWORD size = GetFileVersionInfoSizeW(path.c_str(), &handle);
    if (!size) return {};
    std::vector<BYTE> data(size);
    if (!GetFileVersionInfoW(path.c_str(), 0, size, data.data())) return {};
    struct Lang { WORD lang, cp; }* langs = nullptr;
    UINT len = 0;
    if (!VerQueryValueW(data.data(), L"\\VarFileInfo\\Translation", reinterpret_cast<void**>(&langs), &len) ||
        len < sizeof(Lang))
        return {};
    wchar_t key[64];
    swprintf_s(key, L"\\StringFileInfo\\%04x%04x\\FileDescription", langs[0].lang, langs[0].cp);
    wchar_t* value = nullptr;
    if (!VerQueryValueW(data.data(), key, reinterpret_cast<void**>(&value), &len) || !value || !len) return {};
    return value;
}

std::wstring FindProcessPath(const std::wstring& exeName)
{
    std::wstring result;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return result;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    for (BOOL ok = Process32FirstW(snap, &pe); ok && result.empty(); ok = Process32NextW(snap, &pe)) {
        if (_wcsicmp(pe.szExeFile, exeName.c_str()) != 0) continue;
        if (HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID)) {
            wchar_t path[MAX_PATH * 2];
            DWORD n = ARRAYSIZE(path);
            if (QueryFullProcessImageNameW(proc, 0, path, &n)) result.assign(path, n);
            CloseHandle(proc);
        }
    }
    CloseHandle(snap);
    return result;
}

bool EndsWithI(const std::wstring& s, const wchar_t* suffix)
{
    const size_t n = wcslen(suffix);
    return s.size() >= n && _wcsicmp(s.c_str() + s.size() - n, suffix) == 0;
}

std::wstring FallbackName(std::wstring id)
{
    if (EndsWithI(id, L".exe")) id.resize(id.size() - 4);
    // Packaged apps look like "SpotifyAB.SpotifyMusic_zpdnekdrzrea0!Spotify".
    if (auto bang = id.find(L'!'); bang != std::wstring::npos) id = id.substr(bang + 1);
    if (auto slash = id.find_last_of(L"\\/"); slash != std::wstring::npos) id = id.substr(slash + 1);
    if (!id.empty()) id[0] = static_cast<wchar_t>(towupper(id[0]));
    return id;
}

// Works out the app's icon and friendly name from its AppUserModelId.
void ResolveSource(const std::wstring& aumid, ImagePtr& icon, std::wstring& name)
{
    icon = nullptr;
    name.clear();
    if (aumid.empty()) return;

    // 1) Start-menu entry (covers Store apps and most installed desktop apps).
    ComPtr<IShellItem> item;
    const std::wstring appsPath = L"shell:AppsFolder\\" + aumid;
    if (SUCCEEDED(SHCreateItemFromParsingName(appsPath.c_str(), nullptr, IID_PPV_ARGS(&item)))) {
        icon = IconFromShellItem(item.Get());
        PWSTR dn = nullptr;
        if (icon && SUCCEEDED(item->GetDisplayName(SIGDN_NORMALDISPLAY, &dn)) && dn) name = dn;
        if (dn) CoTaskMemFree(dn);
    }

    // 2) A running process with that exe name (e.g. "Spotify.exe").
    if (!icon) {
        std::wstring path;
        if (aumid.find(L'\\') != std::wstring::npos)
            path = aumid;
        else
            path = FindProcessPath(EndsWithI(aumid, L".exe") ? aumid : aumid + L".exe");
        if (!path.empty()) {
            ComPtr<IShellItem> fileItem;
            if (SUCCEEDED(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(&fileItem))))
                icon = IconFromShellItem(fileItem.Get());
            if (name.empty()) name = FileDescription(path);
        }
    }

    if (name.empty()) name = FallbackName(aumid);
}

bool ProcessAlive(DWORD pid)
{
    if (!pid) return false;
    HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, pid);
    if (!h) return false;
    const bool alive = WaitForSingleObject(h, 0) == WAIT_TIMEOUT;
    CloseHandle(h);
    return alive;
}

// Finds the root process of the app behind a media session, so that audio capture can be
// restricted to that app's process tree (and nothing else on the system).
DWORD FindSourcePid(const std::wstring& aumid)
{
    if (aumid.empty()) return 0;
    const bool packaged = aumid.find(L'!') != std::wstring::npos;
    std::wstring exe = aumid;
    if (auto slash = exe.find_last_of(L"\\/"); slash != std::wstring::npos) exe = exe.substr(slash + 1);
    if (!EndsWithI(exe, L".exe")) exe += L".exe";

    struct Entry { DWORD pid, parent; };
    std::vector<Entry> all, matches;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe)) {
        all.push_back({pe.th32ProcessID, pe.th32ParentProcessID});
        bool match = false;
        if (packaged) {
            if (HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID)) {
                wchar_t id[APPLICATION_USER_MODEL_ID_MAX_LENGTH];
                UINT32 len = ARRAYSIZE(id);
                if (GetApplicationUserModelId(proc, &len, id) == ERROR_SUCCESS && _wcsicmp(id, aumid.c_str()) == 0)
                    match = true;
                CloseHandle(proc);
            }
        } else {
            match = _wcsicmp(pe.szExeFile, exe.c_str()) == 0;
        }
        if (match) matches.push_back({pe.th32ProcessID, pe.th32ParentProcessID});
    }
    CloseHandle(snap);

    // Prefer the process whose parent isn't part of the same app: capturing its tree
    // also covers helper/renderer processes that actually emit the audio.
    for (const auto& m : matches) {
        const bool parentMatches =
            std::any_of(matches.begin(), matches.end(), [&](const Entry& o) { return o.pid == m.parent; });
        if (!parentMatches) return m.pid;
    }
    return matches.empty() ? 0 : matches.front().pid;
}

}  // namespace

MediaService::~MediaService() { Stop(); }

void MediaService::Start(HWND notify)
{
    if (m_thread.joinable()) return;
    m_notify = notify;
    m_stop = false;
    m_wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    m_thread = std::thread([this] { Run(); });
}

void MediaService::Stop()
{
    if (!m_thread.joinable()) return;
    m_stop = true;
    SetEvent(m_wake);
    m_thread.join();
    CloseHandle(m_wake);
    m_wake = nullptr;
}

void MediaService::Send(MediaCommand cmd, double seconds)
{
    {
        std::lock_guard<std::mutex> lock(m_cmdMutex);
        m_cmds.emplace_back(cmd, seconds);
    }
    if (m_wake) SetEvent(m_wake);
}

void MediaService::Run()
{
    winrt::init_apartment(winrt::apartment_type::multi_threaded);
    {
        ComPtr<IWICImagingFactory> wic;
        CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic));

        GlobalSystemMediaTransportControlsSessionManager manager{nullptr};
        winrt::event_token sessionToken{};
        try {
            manager = GlobalSystemMediaTransportControlsSessionManager::RequestAsync().get();
            sessionToken = manager.CurrentSessionChanged([this](auto&&, auto&&) { SetEvent(m_wake); });
        } catch (...) {
        }

        GlobalSystemMediaTransportControlsSession subscribed{nullptr};
        winrt::event_token propsToken{}, playbackToken{};
        auto unsubscribe = [&] {
            if (!subscribed) return;
            try {
                subscribed.MediaPropertiesChanged(propsToken);
                subscribed.PlaybackInfoChanged(playbackToken);
            } catch (...) {
            }
            subscribed = nullptr;
        };

        MediaInfo last;
        bool first = true;
        std::wstring artKey, iconFor;
        int artRetries = 0;
        uint64_t artHash = 0;
        ImagePtr art, icon;
        std::wstring sourceName;
        std::wstring pidFor;
        DWORD sourcePid = 0;
        ULONGLONG pidTried = 0;

        while (!m_stop) {
            // Run queued transport commands against the session we're tracking.
            std::vector<std::pair<MediaCommand, double>> cmds;
            {
                std::lock_guard<std::mutex> lock(m_cmdMutex);
                cmds.swap(m_cmds);
            }
            for (const auto& [cmd, seconds] : cmds) {
                if (!subscribed) break;
                try {
                    switch (cmd) {
                    case MediaCommand::TogglePlayPause: subscribed.TryTogglePlayPauseAsync().get(); break;
                    case MediaCommand::Next: subscribed.TrySkipNextAsync().get(); break;
                    case MediaCommand::Previous: subscribed.TrySkipPreviousAsync().get(); break;
                    case MediaCommand::Seek: {
                        const auto start = subscribed.GetTimelineProperties().StartTime();
                        const auto target = start + std::chrono::duration_cast<winrt::Windows::Foundation::TimeSpan>(
                                                        std::chrono::duration<double>(seconds));
                        subscribed.TryChangePlaybackPositionAsync(target.count()).get();
                        break;
                    }
                    }
                } catch (...) {
                }
            }
            if (!cmds.empty()) first = true;  // always re-send state so optimistic UI gets corrected

            MediaInfo info;
            try {
                GlobalSystemMediaTransportControlsSession session = manager ? manager.GetCurrentSession() : nullptr;
                if (session != subscribed) {
                    unsubscribe();
                    if (session) {
                        subscribed = session;
                        propsToken = session.MediaPropertiesChanged([this](auto&&, auto&&) { SetEvent(m_wake); });
                        playbackToken = session.PlaybackInfoChanged([this](auto&&, auto&&) { SetEvent(m_wake); });
                    }
                }
                if (session) {
                    info.hasSession = true;
                    info.sourceId = session.SourceAppUserModelId().c_str();
                    if (auto pb = session.GetPlaybackInfo()) {
                        info.playing =
                            pb.PlaybackStatus() == GlobalSystemMediaTransportControlsSessionPlaybackStatus::Playing;
                        if (auto ctl = pb.Controls()) {
                            info.canPrev = ctl.IsPreviousEnabled();
                            info.canNext = ctl.IsNextEnabled();
                            info.canPlayPause = ctl.IsPlayPauseToggleEnabled() || ctl.IsPlayEnabled() || ctl.IsPauseEnabled();
                            info.canSeek = ctl.IsPlaybackPositionEnabled();
                        }
                    }

                    if (auto tl = session.GetTimelineProperties()) {
                        using secs = std::chrono::duration<double>;
                        const double dur = secs(tl.EndTime() - tl.StartTime()).count();
                        if (dur > 0.5) {
                            double pos = secs(tl.Position() - tl.StartTime()).count();
                            if (info.playing) {  // apps only report position occasionally; extrapolate
                                const double since = secs(winrt::clock::now() - tl.LastUpdatedTime()).count();
                                if (since > 0 && since < 6 * 3600) pos += since;
                            }
                            info.hasTimeline = true;
                            info.durationSec = dur;
                            info.positionSec = std::clamp(pos, 0.0, dur);
                            info.positionStamp = GetTickCount64();
                        }
                    }

                    if (auto props = session.TryGetMediaPropertiesAsync().get()) {
                        info.title = props.Title().c_str();
                        info.artist = props.Artist().c_str();
                        if (info.artist.empty()) info.artist = props.AlbumArtist().c_str();

                        // Apps often publish the title before the artwork (or briefly keep the old
                        // artwork), so keep re-reading it for a few updates after a track change.
                        const std::wstring key = info.TrackKey();
                        if (key != artKey) {
                            artKey = key;
                            artRetries = 6;
                            art = nullptr;
                            artHash = 0;
                        }
                        if (artRetries > 0) {
                            --artRetries;
                            if (auto img = LoadThumbnail(wic.Get(), props.Thumbnail())) {
                                const uint64_t h = HashImage(img);
                                if (h != artHash) {
                                    artHash = h;
                                    art = img;
                                }
                            }
                        }
                        info.art = art;
                    }

                    if (info.sourceId != iconFor) {
                        iconFor = info.sourceId;
                        ResolveSource(iconFor, icon, sourceName);
                    }
                    info.appIcon = icon;
                    info.sourceName = sourceName;

                    // Process to capture audio from. Re-resolve when the app changes or exits.
                    const ULONGLONG nowMs = GetTickCount64();
                    if (info.sourceId != pidFor || (sourcePid && !ProcessAlive(sourcePid)) ||
                        (!sourcePid && nowMs - pidTried > 5000)) {
                        pidFor = info.sourceId;
                        pidTried = nowMs;
                        sourcePid = FindSourcePid(pidFor);
                    }
                    info.sourcePid = sourcePid;
                }
            } catch (...) {
                // Session vanished mid-query; report what we have and try again shortly.
            }

            if (first || !info.SameAs(last)) {
                first = false;
                last = info;
                auto* msg = new MediaInfo(info);
                if (!PostMessageW(m_notify, WM_APP_MEDIA, 0, reinterpret_cast<LPARAM>(msg))) delete msg;
            }
            WaitForSingleObject(m_wake, artRetries > 0 ? 500 : 1000);
        }

        unsubscribe();
        if (manager) {
            try {
                manager.CurrentSessionChanged(sessionToken);
            } catch (...) {
            }
        }
    }
    winrt::uninit_apartment();
}
