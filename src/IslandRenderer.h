#pragma once
#include "Common.h"
#include "Graphics.h"
#include "MediaService.h"

// Hit-test targets in the expanded island.
enum IslandHit {
    HitNone = -1,
    HitPrev = 0,       // previous track
    HitBack10 = 1,     // seek -10 s
    HitPlayPause = 2,
    HitFwd10 = 3,      // seek +10 s
    HitNext = 4,       // next track
    HitSeekBar = 5,
};
constexpr int kIslandButtonCount = 5;

// Interaction state passed to the renderer.
struct IslandVisual {
    float expand = 0.f;   // 0 = compact pill, 1 = fully expanded with controls
    int hover = HitNone;  // control under the mouse
    int pressed = HitNone;
    const float* bands = nullptr;  // kAudioBands smoothed levels (null = no waves)
    float phase[3]{};              // flow phase of the bass / mid / treble waves (radians)
    float waveLevel = 1.f;         // 1 = waves fully up, 0 = sunk out of view (song transitions)
    ImagePtr waveArt;              // artwork the wave colour comes from
    bool tintInstant = false;      // switch to waveArt's colour without a cross-fade
};

// Draws the island pill. Everything is laid out in DIPs and multiplied by `s`
// (user scale x monitor DPI), and text/artwork are rasterised at that exact
// pixel size, so it stays sharp at any size on any monitor.
class IslandRenderer {
public:
    // Width the compact pill wants for this media, in DIPs (clamped to the island's min/max).
    float DesiredWidth(const MediaInfo& m, float s);

    // pill: the (possibly mid-animation) pill rectangle in render-target pixels.
    // contentAlpha: fades the content (used for track-change transitions).
    // opacity: fades everything (used for the "hidden" preview in the editor).
    void Draw(ID2D1RenderTarget* rt, UINT generation, const D2D1_RECT_F& pill, float s, const MediaInfo& m,
              float contentAlpha = 1.f, float opacity = 1.f, const IslandVisual& v = {});

    // Which control (if any) is at (x, y). seekFraction receives 0..1 along the progress bar.
    IslandHit HitTest(const D2D1_RECT_F& pill, float s, float expand, float x, float y, float* seekFraction) const;

private:
    struct Layout {
        D2D1_RECT_F art{}, icon{};
        float artRadius = 0, cornerRadius = 0;
        float textLeft = 0, textRight = 0, textCy = 0;
        float extrasAlpha = 0;
        float rowProgress = 0;  // centre line of the time/progress row
        D2D1_POINT_2F buttons[kIslandButtonCount]{};
        float buttonRadius[kIslandButtonCount]{};
    };
    static Layout ComputeLayout(const D2D1_RECT_F& pill, float s, float t);
    void EnsureFormats(float s);
    void DrawIcon(ID2D1RenderTarget* rt, ID2D1SolidColorBrush* brush, int button, bool playing, D2D1_POINT_2F c,
                  float s);

    void DrawWaves(ID2D1RenderTarget* rt, ID2D1SolidColorBrush* brush, const D2D1_RECT_F& pill, float radius,
                   float s, float t, const MediaInfo& m, const IslandVisual& v, float alpha);
    D2D1_COLOR_F WaveTint(const ImagePtr& art, bool instant);

    ImagePtr m_tintFor;
    D2D1_COLOR_F m_tintFrom{}, m_tintTo{};  // wave colour cross-fade
    double m_tintStart = 0;
    bool m_tintValid = false;

    ComPtr<IDWriteTextFormat> m_title, m_artist, m_glyph, m_time, m_badge;
    ComPtr<IDWriteTypography> m_tabular;
    float m_fmtScale = -1.f;
    float m_capRatio = 0.f;  // UI font cap height / em
    BitmapCache m_art, m_icon;
    // The seek bar is placed from measured text, so remember where it was last drawn for hit-testing.
    D2D1_RECT_F m_barRect{};
    D2D1_RECT_F m_barPill{};
};
