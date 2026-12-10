#include "AudioVisualizer.h"

#include <mmdeviceapi.h>
#include <audioclient.h>
#include <audioclientactivationparams.h>
#include <wrl/implements.h>

#include <complex>

using namespace Microsoft::WRL;

namespace {

constexpr int kFftSize = 2048;
constexpr int kHop = 512;
constexpr float kMinFreq = 50.f;
constexpr float kMaxFreq = 14000.f;
constexpr float kRangeDb = 50.f;     // dynamic range mapped onto 0..1
constexpr float kPeakFloorDb = -48.f;  // never amplify quieter than this
constexpr double kSilenceAfter = 0.15;

// Completion handler for ActivateAudioInterfaceAsync. Must be agile (FtmBase).
class ActivationHandler
    : public RuntimeClass<RuntimeClassFlags<ClassicCom>, FtmBase, IActivateAudioInterfaceCompletionHandler> {
public:
    ActivationHandler() { m_done = CreateEventW(nullptr, TRUE, FALSE, nullptr); }
    ~ActivationHandler() override { CloseHandle(m_done); }

    STDMETHODIMP ActivateCompleted(IActivateAudioInterfaceAsyncOperation* op) override
    {
        HRESULT hr = E_FAIL;
        ComPtr<IUnknown> unk;
        if (SUCCEEDED(op->GetActivateResult(&hr, &unk)) && SUCCEEDED(hr)) unk.As(&m_client);
        m_hr = m_client ? S_OK : (FAILED(hr) ? hr : E_FAIL);
        SetEvent(m_done);
        return S_OK;
    }

    HANDLE done() const { return m_done; }
    HRESULT result() const { return m_hr; }
    ComPtr<IAudioClient> client() const { return m_client; }

private:
    HANDLE m_done = nullptr;
    HRESULT m_hr = E_PENDING;
    ComPtr<IAudioClient> m_client;
};

ComPtr<IAudioClient> ActivateProcessLoopback(DWORD pid)
{
    AUDIOCLIENT_ACTIVATION_PARAMS params{};
    params.ActivationType = AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK;
    params.ProcessLoopbackParams.TargetProcessId = pid;
    params.ProcessLoopbackParams.ProcessLoopbackMode = PROCESS_LOOPBACK_MODE_INCLUDE_TARGET_PROCESS_TREE;

    PROPVARIANT pv{};
    pv.vt = VT_BLOB;
    pv.blob.cbSize = sizeof(params);
    pv.blob.pBlobData = reinterpret_cast<BYTE*>(&params);

    auto handler = Make<ActivationHandler>();
    ComPtr<IActivateAudioInterfaceAsyncOperation> op;
    if (FAILED(ActivateAudioInterfaceAsync(VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK, __uuidof(IAudioClient), &pv,
                                           handler.Get(), &op)))
        return nullptr;
    if (WaitForSingleObject(handler->done(), 5000) != WAIT_OBJECT_0) return nullptr;
    return SUCCEEDED(handler->result()) ? handler->client() : nullptr;
}

// In-place iterative radix-2 FFT.
class Fft {
public:
    explicit Fft(int n) : m_n(n), m_rev(n), m_tw(n / 2)
    {
        int bits = 0;
        while ((1 << bits) < n) ++bits;
        for (int i = 0; i < n; ++i) {
            int r = 0;
            for (int b = 0; b < bits; ++b)
                if (i & (1 << b)) r |= 1 << (bits - 1 - b);
            m_rev[i] = r;
        }
        for (int i = 0; i < n / 2; ++i) {
            const double a = -2.0 * 3.14159265358979323846 * i / n;
            m_tw[i] = {static_cast<float>(std::cos(a)), static_cast<float>(std::sin(a))};
        }
    }

    void Run(std::vector<std::complex<float>>& x) const
    {
        for (int i = 0; i < m_n; ++i)
            if (i < m_rev[i]) std::swap(x[i], x[m_rev[i]]);
        for (int len = 2; len <= m_n; len <<= 1) {
            const int half = len / 2, step = m_n / len;
            for (int i = 0; i < m_n; i += len) {
                for (int j = 0; j < half; ++j) {
                    const auto t = m_tw[j * step] * x[i + j + half];
                    x[i + j + half] = x[i + j] - t;
                    x[i + j] += t;
                }
            }
        }
    }

private:
    int m_n;
    std::vector<int> m_rev;
    std::vector<std::complex<float>> m_tw;
};

// Turns blocks of mono samples into band levels.
class Analyser {
public:
    explicit Analyser(int sampleRate) : m_fft(kFftSize), m_ring(kFftSize, 0.f), m_buf(kFftSize), m_window(kFftSize)
    {
        for (int i = 0; i < kFftSize; ++i)
            m_window[i] = 0.5f - 0.5f * static_cast<float>(std::cos(2.0 * 3.14159265358979323846 * i / (kFftSize - 1)));

        const float binHz = static_cast<float>(sampleRate) / kFftSize;
        for (int b = 0; b < kAudioBands; ++b) {
            const float f0 = kMinFreq * std::pow(kMaxFreq / kMinFreq, static_cast<float>(b) / kAudioBands);
            const float f1 = kMinFreq * std::pow(kMaxFreq / kMinFreq, static_cast<float>(b + 1) / kAudioBands);
            int lo = static_cast<int>(std::floor(f0 / binHz + 0.5f));
            int hi = static_cast<int>(std::floor(f1 / binHz + 0.5f));
            lo = std::clamp(lo, 1, kFftSize / 2 - 1);
            hi = std::clamp(std::max(hi, lo + 1), lo + 1, kFftSize / 2);
            m_lo[b] = lo;
            m_hi[b] = hi;
            // Music is louder in the bass; tilt +2 dB/octave so every band gets to move.
            m_tilt[b] = 2.f * std::log2(std::sqrt(f0 * f1) / 1000.f);
        }
    }

    // Returns true when a new set of levels was produced.
    bool Push(const float* mono, size_t count, double dtPerSample, float out[kAudioBands])
    {
        bool produced = false;
        for (size_t i = 0; i < count; ++i) {
            m_ring[m_pos] = mono[i];
            m_pos = (m_pos + 1) % kFftSize;
            if (++m_pending >= kHop) {
                m_pending = 0;
                Analyse(kHop * dtPerSample, out);
                produced = true;
            }
        }
        return produced;
    }

private:
    void Analyse(double dt, float out[kAudioBands])
    {
        double energy = 0;
        for (int i = 0; i < kFftSize; ++i) {
            const float s = m_ring[(m_pos + i) % kFftSize];
            energy += static_cast<double>(s) * s;
            m_buf[i] = {s * m_window[i], 0.f};
        }
        const double rms = std::sqrt(energy / kFftSize);
        m_fft.Run(m_buf);

        float db[kAudioBands];
        float maxDb = -200.f;
        const float norm = 2.f / (kFftSize * 0.5f);  // amplitude of a full-scale sine ~ 1
        for (int b = 0; b < kAudioBands; ++b) {
            float p = 0;
            for (int k = m_lo[b]; k < m_hi[b]; ++k) p += std::norm(m_buf[k] * norm);
            p /= static_cast<float>(m_hi[b] - m_lo[b]);
            db[b] = 10.f * std::log10(p + 1e-12f) + m_tilt[b];
            maxDb = std::max(maxDb, db[b]);
        }

        // Adaptive gain: follow the loudest band, decaying slowly so quiet passages still move.
        m_peak = std::max(maxDb, m_peak - static_cast<float>(dt) * 8.f);
        m_peak = std::max(m_peak, kPeakFloorDb);

        const bool silent = rms < 1e-4;  // ~ -80 dBFS
        for (int b = 0; b < kAudioBands; ++b) {
            float v = silent ? 0.f : Clampf((db[b] - (m_peak - kRangeDb)) / kRangeDb, 0.f, 1.f);
            out[b] = v * v * (3.f - 2.f * v);  // smoothstep: calmer floor, punchier peaks
        }
    }

    Fft m_fft;
    std::vector<float> m_ring;
    std::vector<std::complex<float>> m_buf;
    std::vector<float> m_window;
    size_t m_pos = 0;
    int m_pending = 0;
    int m_lo[kAudioBands]{}, m_hi[kAudioBands]{};
    float m_tilt[kAudioBands]{};
    float m_peak = kPeakFloorDb;
};

}  // namespace

AudioVisualizer::~AudioVisualizer() { Stop(); }

void AudioVisualizer::Start()
{
    if (m_thread.joinable()) return;
    m_stop = false;
    m_wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    m_thread = std::thread([this] { Run(); });
}

void AudioVisualizer::Stop()
{
    if (!m_thread.joinable()) return;
    m_stop = true;
    SetEvent(m_wake);
    m_thread.join();
    CloseHandle(m_wake);
    m_wake = nullptr;
}

void AudioVisualizer::SetTarget(DWORD pid)
{
    if (m_target.exchange(pid) != pid && m_wake) SetEvent(m_wake);
}

bool AudioVisualizer::Snapshot(float out[kAudioBands]) const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const bool live = m_target.load() != 0 && NowSec() - m_lastData < kSilenceAfter;
    for (int i = 0; i < kAudioBands; ++i) out[i] = live ? m_bands[i] : 0.f;
    return live;
}

void AudioVisualizer::Run()
{
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    {
        DWORD activePid = 0;
        double retryAt = 0;
        ComPtr<IAudioClient> client;
        ComPtr<IAudioCaptureClient> capture;
        HANDLE audioEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        std::unique_ptr<Analyser> analyser;
        int channels = 2;
        double dtPerSample = 1.0 / 48000;
        std::vector<float> mono;

        auto teardown = [&] {
            if (client) client->Stop();
            capture.Reset();
            client.Reset();
            analyser.reset();
            activePid = 0;
            std::lock_guard<std::mutex> lock(m_mutex);
            std::fill(std::begin(m_bands), std::end(m_bands), 0.f);
        };

        auto activate = [&](DWORD pid) -> bool {
            for (DWORD rate : {48000u, 44100u}) {
                auto c = ActivateProcessLoopback(pid);
                if (!c) return false;
                WAVEFORMATEX fmt{};
                fmt.wFormatTag = WAVE_FORMAT_PCM;
                fmt.nChannels = 2;
                fmt.nSamplesPerSec = rate;
                fmt.wBitsPerSample = 16;
                fmt.nBlockAlign = fmt.nChannels * fmt.wBitsPerSample / 8;
                fmt.nAvgBytesPerSec = fmt.nSamplesPerSec * fmt.nBlockAlign;
                const DWORD flags = AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_EVENTCALLBACK |
                                    AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
                if (FAILED(c->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, 200000, 0, &fmt, nullptr))) continue;
                if (FAILED(c->SetEventHandle(audioEvent))) continue;
                ComPtr<IAudioCaptureClient> cap;
                if (FAILED(c->GetService(IID_PPV_ARGS(&cap)))) continue;
                if (FAILED(c->Start())) continue;
                client = c;
                capture = cap;
                channels = fmt.nChannels;
                dtPerSample = 1.0 / rate;
                analyser = std::make_unique<Analyser>(static_cast<int>(rate));
                activePid = pid;
                return true;
            }
            return false;
        };

        while (!m_stop) {
            const DWORD want = m_target.load();
            if (want != activePid) {
                teardown();
                retryAt = 0;
            }
            if (want && !client && NowSec() >= retryAt) {
                if (!activate(want)) retryAt = NowSec() + 1.5;  // app may not have opened audio yet
            }

            if (!client) {
                WaitForSingleObject(m_wake, want ? 500 : INFINITE);
                continue;
            }

            HANDLE waits[] = {m_wake, audioEvent};
            WaitForMultipleObjects(2, waits, FALSE, 100);

            float bands[kAudioBands];
            bool produced = false;
            bool got = false;
            UINT32 packet = 0;
            while (capture && SUCCEEDED(capture->GetNextPacketSize(&packet)) && packet > 0) {
                BYTE* data = nullptr;
                UINT32 frames = 0;
                DWORD flags = 0;
                if (FAILED(capture->GetBuffer(&data, &frames, &flags, nullptr, nullptr))) break;
                mono.resize(frames);
                if ((flags & AUDCLNT_BUFFERFLAGS_SILENT) || !data) {
                    std::fill(mono.begin(), mono.end(), 0.f);
                } else {
                    const auto* s = reinterpret_cast<const int16_t*>(data);
                    for (UINT32 i = 0; i < frames; ++i) {
                        int sum = 0;
                        for (int c = 0; c < channels; ++c) sum += s[i * channels + c];
                        mono[i] = static_cast<float>(sum) / (32768.f * channels);
                    }
                }
                capture->ReleaseBuffer(frames);
                got = true;
                if (analyser->Push(mono.data(), mono.size(), dtPerSample, bands)) produced = true;
            }

            if (got || produced) {
                std::lock_guard<std::mutex> lock(m_mutex);
                if (got) m_lastData = NowSec();
                if (produced) std::copy(std::begin(bands), std::end(bands), std::begin(m_bands));
            }
        }

        teardown();
        CloseHandle(audioEvent);
    }
    CoUninitialize();
}
