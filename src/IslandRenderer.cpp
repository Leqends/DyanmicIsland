#include "IslandRenderer.h"
#include "Monitors.h"

namespace {
// Compact layout, in DIPs.
constexpr float kArt = 26.f;        // album art size
constexpr float kGapArt = 10.f;     // art -> text
constexpr float kGapIcon = 10.f;    // text -> source icon (same as art -> text)
// The source icon sits at the centre of the pill's rounded right end, so the gap
// between it and the curved edge is identical all the way round.
constexpr float kIcon = 22.f;
constexpr float kTextEndPad = 16.f; // right padding when there is no icon

// Expanded layout, in DIPs (relative to the pill's top-left).
constexpr float kExpPad = 14.f;       // side padding for the progress row
constexpr float kExpArtPad = 12.f;    // art inset
constexpr float kExpArt = 44.f;
constexpr float kExpRadius = 22.f;
constexpr float kRowProgress = 73.f;  // centre line of the time/progress row
constexpr float kRowButtons = 99.f;   // centre line of the button row
constexpr float kButtonPitch = 40.f;  // centre-to-centre spacing of transport buttons
constexpr float kButtonR = 14.f;      // hover circle radius
constexpr float kPlayR = 16.f;        // ...for the larger play/pause button
constexpr float kBarGap = 8.f;        // gap between each time label and the bar
constexpr float kBarH = 4.f;

constexpr wchar_t kGlyphMusic = 0xE8D6;
constexpr wchar_t kGlyphPause = 0xE769;
constexpr wchar_t kGlyphSpeaker = 0xE767;

float Lerp(float a, float b, float t) { return a + (b - a) * t; }

std::wstring TitleText(const MediaInfo& m)
{
    if (!m.hasSession) return L"Nothing playing";
    return m.title.empty() ? (m.sourceName.empty() ? L"Unknown title" : m.sourceName) : m.title;
}

std::wstring ArtistText(const MediaInfo& m) { return m.hasSession ? m.artist : std::wstring(); }

std::wstring FormatTime(double sec)
{
    const long long total = static_cast<long long>(std::max(0.0, sec));
    wchar_t b[32];
    if (total >= 3600)
        swprintf_s(b, L"%lld:%02lld:%02lld", total / 3600, (total / 60) % 60, total % 60);
    else
        swprintf_s(b, L"%lld:%02lld", total / 60, total % 60);
    return b;
}

ComPtr<IDWriteTextLayout> MakeLayout(const std::wstring& text, IDWriteTextFormat* fmt, float maxW, float maxH)
{
    ComPtr<IDWriteTextLayout> layout;
    if (text.empty() || !fmt) return layout;
    gfx::DW()->CreateTextLayout(text.c_str(), static_cast<UINT32>(text.size()), fmt, std::max(1.f, maxW),
                                std::max(1.f, maxH), &layout);
    return layout;
}

// Builds a closed polygon geometry.
ComPtr<ID2D1PathGeometry> Polygon(std::initializer_list<D2D1_POINT_2F> pts)
{
    ComPtr<ID2D1PathGeometry> geo;
    ComPtr<ID2D1GeometrySink> sink;
    if (FAILED(gfx::D2D()->CreatePathGeometry(&geo)) || FAILED(geo->Open(&sink))) return nullptr;
    auto it = pts.begin();
    sink->BeginFigure(*it, D2D1_FIGURE_BEGIN_FILLED);
    for (++it; it != pts.end(); ++it) sink->AddLine(*it);
    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
    sink->Close();
    return geo;
}

// Filled shape with softly rounded corners: fill, then stroke with round joins in the same colour.
void FillSoft(ID2D1RenderTarget* rt, ID2D1Geometry* geo, ID2D1Brush* b, float round)
{
    if (!geo) return;
    rt->FillGeometry(geo, b);
    rt->DrawGeometry(geo, b, round, gfx::RoundStyle());
}
}  // namespace

void IslandRenderer::EnsureFormats(float s)
{
    if (m_title && std::fabs(m_fmtScale - s) < 0.0005f) return;
    m_fmtScale = s;
    auto* dw = gfx::DW();
    const wchar_t* ui = gfx::UiFontFamily();
    auto make = [&](ComPtr<IDWriteTextFormat>& f, const wchar_t* family, DWRITE_FONT_WEIGHT w, float size) {
        f.Reset();
        dw->CreateTextFormat(family, nullptr, w, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, size * s, L"",
                             &f);
    };
    make(m_title, ui, DWRITE_FONT_WEIGHT_SEMI_BOLD, 12.5f);
    make(m_artist, ui, DWRITE_FONT_WEIGHT_NORMAL, 11.f);
    make(m_glyph, gfx::IconFontFamily(), DWRITE_FONT_WEIGHT_NORMAL, 14.f);
    make(m_time, ui, DWRITE_FONT_WEIGHT_NORMAL, 10.5f);
    make(m_badge, ui, DWRITE_FONT_WEIGHT_BOLD, 6.5f);  // the "10" inside the skip icons

    for (auto* fmt : {m_title.Get(), m_artist.Get()}) {
        if (!fmt) continue;
        fmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        ComPtr<IDWriteInlineObject> ellipsis;
        dw->CreateEllipsisTrimmingSign(fmt, &ellipsis);
        DWRITE_TRIMMING trim{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
        fmt->SetTrimming(&trim, ellipsis.Get());
    }
    for (auto* fmt : {m_glyph.Get(), m_badge.Get()}) {
        if (!fmt) continue;
        fmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        fmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }
    if (m_time) {
        m_time->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        // Top-anchored: the label is positioned precisely from its baseline below.
        m_time->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
    }
    // Real cap height of the UI font (digits are cap-height tall), as a fraction of the em size.
    if (m_capRatio <= 0.f) {
        m_capRatio = 0.7f;
        ComPtr<IDWriteFontCollection> fonts;
        ComPtr<IDWriteFontFamily> family;
        ComPtr<IDWriteFont> font;
        UINT32 index = 0;
        BOOL exists = FALSE;
        if (SUCCEEDED(dw->GetSystemFontCollection(&fonts)) && SUCCEEDED(fonts->FindFamilyName(ui, &index, &exists)) &&
            exists && SUCCEEDED(fonts->GetFontFamily(index, &family)) &&
            SUCCEEDED(family->GetFirstMatchingFont(DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                                   DWRITE_FONT_STYLE_NORMAL, &font))) {
            DWRITE_FONT_METRICS fm{};
            font->GetMetrics(&fm);
            if (fm.designUnitsPerEm && fm.capHeight)
                m_capRatio = static_cast<float>(fm.capHeight) / fm.designUnitsPerEm;
        }
    }
    // Tabular (fixed-width) digits so the clock doesn't jiggle as it counts.
    if (!m_tabular && SUCCEEDED(dw->CreateTypography(&m_tabular)))
        m_tabular->AddFontFeature({DWRITE_FONT_FEATURE_TAG_TABULAR_FIGURES, 1});
}

float IslandRenderer::DesiredWidth(const MediaInfo& m, float s)
{
    s = std::max(0.25f, s);
    EnsureFormats(s);
    auto measure = [&](IDWriteTextFormat* fmt, const std::wstring& text) -> float {
        auto layout = MakeLayout(text, fmt, 100000.f, 1000.f);
        if (!layout) return 0.f;
        DWRITE_TEXT_METRICS tm{};
        layout->GetMetrics(&tm);
        return tm.widthIncludingTrailingWhitespace;
    };
    const float textW =
        std::max(measure(m_title.Get(), TitleText(m)), measure(m_artist.Get(), ArtistText(m))) / s;
    const float artInset = (island::kHeight - kArt) / 2;
    const float w = artInset + kArt + kGapArt + std::ceil(textW) +
                    (m.hasSession ? kGapIcon + kIcon / 2 + island::kHeight / 2 : kTextEndPad);
    return Clampf(w, m.hasSession ? island::kMinWidth : island::kIdleWidth, island::kMaxWidth);
}

IslandRenderer::Layout IslandRenderer::ComputeLayout(const D2D1_RECT_F& pill, float s, float t)
{
    Layout L;
    const float pillH = pill.bottom - pill.top;
    L.cornerRadius = std::min(pillH / 2, Lerp(island::kHeight / 2, kExpRadius, t) * s);

    // Art grows from the compact size (centred in the left end cap) to the expanded size.
    const float inset = Lerp((island::kHeight - kArt) / 2, kExpArtPad, t) * s;
    const float art = std::round(Lerp(kArt, kExpArt, t) * s);
    const float ax = std::round(pill.left + inset), ay = std::round(pill.top + inset);
    L.art = {ax, ay, ax + art, ay + art};
    L.artRadius = Lerp(7.f, 10.f, t) * s;
    const float cy = ay + art / 2;

    // Source icon: centred in the right end cap when compact, top-right when expanded.
    const float iconSize = std::round(kIcon * s);
    const float icx = Lerp(pill.right - island::kHeight / 2 * s, pill.right - (kExpArtPad + kIcon / 2) * s, t);
    const float ix = std::round(icx - iconSize / 2), iy = std::round(cy - iconSize / 2);
    L.icon = {ix, iy, ix + iconSize, iy + iconSize};

    L.textLeft = ax + art + Lerp(kGapArt, kExpArtPad, t) * s;
    L.textRight = ix - kGapIcon * s;
    L.textCy = cy;

    // Controls fade + slide in during the second half of the expansion.
    L.extrasAlpha = EaseOut(Clampf((t - 0.35f) / 0.65f, 0.f, 1.f));
    const float slide = (1.f - L.extrasAlpha) * 8.f * s;
    L.rowProgress = std::round(pill.top + kRowProgress * s - slide);
    const float rowB = std::round(pill.top + kRowButtons * s - slide);
    const float cx = std::round((pill.left + pill.right) / 2);
    for (int i = 0; i < kIslandButtonCount; ++i) {
        L.buttons[i] = {cx + (i - 2) * kButtonPitch * s, rowB};
        L.buttonRadius[i] = (i == HitPlayPause ? kPlayR : kButtonR) * s;
    }
    return L;
}

IslandHit IslandRenderer::HitTest(const D2D1_RECT_F& pill, float s, float expand, float x, float y,
                                  float* seekFraction) const
{
    if (expand < 0.85f) return HitNone;
    const auto L = ComputeLayout(pill, s, expand);
    for (int i = 0; i < kIslandButtonCount; ++i) {
        const float dx = x - L.buttons[i].x, dy = y - L.buttons[i].y;
        if (dx * dx + dy * dy <= L.buttonRadius[i] * L.buttonRadius[i]) return static_cast<IslandHit>(i);
    }
    // The bar rect comes from the last draw (it depends on measured time text).
    const D2D1_RECT_F& bar = m_barRect;
    const float grab = 8.f * s;
    if (bar.right > bar.left && std::fabs(pill.left - m_barPill.left) < 1.f && x >= bar.left - grab &&
        x <= bar.right + grab && y >= bar.top - grab && y <= bar.bottom + grab) {
        if (seekFraction) *seekFraction = Clampf((x - bar.left) / std::max(1.f, bar.right - bar.left), 0.f, 1.f);
        return HitSeekBar;
    }
    return HitNone;
}

// Transport icons, drawn as vector shapes so they share one visual weight and stay crisp.
void IslandRenderer::DrawIcon(ID2D1RenderTarget* rt, ID2D1SolidColorBrush* b, int button, bool playing,
                              D2D1_POINT_2F c, float s)
{
    const float u = s;            // 1 DIP in px
    const float soft = 1.6f * u;  // corner rounding
    auto pt = [&](float x, float y) { return D2D1::Point2F(c.x + x * u, c.y + y * u); };

    switch (button) {
    case HitPlayPause:
        if (playing) {
            const float w = 4.f, h = 15.f, gap = 4.f;
            for (float x0 : {-gap / 2 - w, gap / 2})
                rt->FillRoundedRectangle({{c.x + x0 * u, c.y - h / 2 * u, c.x + (x0 + w) * u, c.y + h / 2 * u},
                                          1.4f * u, 1.4f * u},
                                         b);
        } else {
            // Optical centre of a triangle sits left of its box centre; nudge right.
            FillSoft(rt, Polygon({pt(-4.5f, -7.5f), pt(8.f, 0.f), pt(-4.5f, 7.5f)}).Get(), b, soft);
        }
        break;

    case HitPrev:
    case HitNext: {
        const float m = button == HitNext ? 1.f : -1.f;  // mirror for "previous"
        FillSoft(rt, Polygon({pt(m * -5.f, -6.f), pt(m * 3.5f, 0.f), pt(m * -5.f, 6.f)}).Get(), b, soft);
        const float bx = c.x + m * 5.5f * u;
        rt->FillRoundedRectangle({{bx - 1.25f * u, c.y - 6.5f * u, bx + 1.25f * u, c.y + 6.5f * u}, 1.2f * u, 1.2f * u},
                                 b);
        break;
    }

    case HitBack10:
    case HitFwd10: {
        // Circular arrow with "10" inside.
        //  Forward: turns clockwise (↻), the opening between arrowhead and tail is on the RIGHT.
        //  Back:    the exact mirror image (↺), opening on the LEFT.
        // Built for "forward" in local coords, then mirrored in x for "back" (m = -1).
        const float m = button == HitFwd10 ? 1.f : -1.f;
        constexpr float kPi = 3.14159265f;
        const float r = 8.f;                            // DIPs
        const float gapCentre = -25.f, gapSize = 75.f;  // degrees, clockwise from 3 o'clock (y is down)
        const float aStart = (gapCentre + gapSize / 2) * kPi / 180.f;            // tail end
        const float aEnd = (gapCentre + gapSize / 2 + 360.f - gapSize) * kPi / 180.f;  // arrowhead end
        auto local = [&](float lx, float ly) { return pt(m * lx, ly); };
        auto onCircle = [&](float a, float rad) { return local(rad * std::cos(a), rad * std::sin(a)); };

        ComPtr<ID2D1PathGeometry> arc;
        ComPtr<ID2D1GeometrySink> sink;
        if (SUCCEEDED(gfx::D2D()->CreatePathGeometry(&arc)) && SUCCEEDED(arc->Open(&sink))) {
            sink->BeginFigure(onCircle(aStart, r), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddArc(D2D1::ArcSegment(onCircle(aEnd, r), D2D1::SizeF(r * u, r * u), 0.f,
                                          m > 0 ? D2D1_SWEEP_DIRECTION_CLOCKWISE : D2D1_SWEEP_DIRECTION_COUNTER_CLOCKWISE,
                                          D2D1_ARC_SIZE_LARGE));
            sink->EndFigure(D2D1_FIGURE_END_OPEN);
            sink->Close();
            rt->DrawGeometry(arc.Get(), b, 1.7f * u, gfx::RoundStyle());
        }

        // Arrowhead at the end of the arc, aligned with the circle's tangent there,
        // so it continues the stroke exactly and points into the opening.
        const float ex = r * std::cos(aEnd), ey = r * std::sin(aEnd);
        const float tx = -std::sin(aEnd), ty = std::cos(aEnd);  // clockwise tangent (screen coords)
        const float nx = std::cos(aEnd), ny = std::sin(aEnd);   // outward normal
        const float len = 3.6f, half = 3.3f, back = 0.8f;
        FillSoft(rt,
                 Polygon({local(ex + tx * len, ey + ty * len),
                          local(ex + nx * half - tx * back, ey + ny * half - ty * back),
                          local(ex - nx * half - tx * back, ey - ny * half - ty * back)})
                     .Get(),
                 b, 1.0f * u);
        const wchar_t* ten = L"10";
        rt->DrawText(ten, 2, m_badge.Get(), {c.x - 8 * u, c.y - 6 * u + 0.5f * u, c.x + 8 * u, c.y + 6 * u + 0.5f * u},
                     b, D2D1_DRAW_TEXT_OPTIONS_NONE);
        break;
    }
    }
}

namespace {

// Smoothly interpolated spectrum level at d in [0, 1] (0 = lowest band).
float SpectrumAt(const float* bands, float d)
{
    const float pos = Clampf(d, 0.f, 1.f) * (kAudioBands - 1);
    const int i = std::min(static_cast<int>(pos), kAudioBands - 2);
    float f = pos - i;
    f = f * f * (3.f - 2.f * f);
    return bands[i] + (bands[i + 1] - bands[i]) * f;
}

}  // namespace

namespace {

// A vivid colour taken from the album art (weighted towards saturated pixels), so the waves
// match the track.
D2D1_COLOR_F ArtTint(const ImagePtr& art)
{
    const D2D1_COLOR_F fallback = Rgba(0x6E8BFF);
    if (!art || art->px.empty()) return fallback;

    double r = 0, g = 0, b = 0, wsum = 0;
    const auto& px = art->px;
    const size_t count = px.size() / 4;
    const size_t step = std::max<size_t>(1, count / 4096);
    for (size_t i = 0; i < count; i += step) {
        const BYTE* p = &px[i * 4];
        const float a = p[3] / 255.f;
        if (a < 0.5f) continue;
        const float B = p[0] / 255.f / a, G = p[1] / 255.f / a, R = p[2] / 255.f / a;
        const float mx = std::max({R, G, B}), mn = std::min({R, G, B});
        const float sat = mx > 0 ? (mx - mn) / mx : 0.f;
        const float w = sat * sat * mx + 0.01f;
        r += R * w;
        g += G * w;
        b += B * w;
        wsum += w;
    }
    if (wsum <= 0) return fallback;
    const float R = static_cast<float>(r / wsum), G = static_cast<float>(g / wsum), B = static_cast<float>(b / wsum);
    const float mx = std::max({R, G, B}), mn = std::min({R, G, B});
    if (mx < 1e-3f || (mx - mn) / mx < 0.12f) return D2D1::ColorF(0.78f, 0.82f, 0.95f);  // near-greyscale art
    // Stretch towards a bright, saturated version of the hue.
    const float lo = mn * 0.55f;
    auto boost = [&](float c) { return Clampf(0.22f + 0.78f * (c - lo) / (mx - lo), 0.f, 1.f); };
    return D2D1::ColorF(boost(R), boost(G), boost(B));
}

constexpr double kTintFadeSec = 1.6;  // how long the waves take to blend into the next song's colour

}  // namespace

// The wave colour, cross-fading smoothly from the previous song's colour when the artwork changes
// (or switching at once while the waves are sunk out of view between songs).
D2D1_COLOR_F IslandRenderer::WaveTint(const ImagePtr& art, bool instant)
{
    const double now = NowSec();
    auto current = [&] {
        const float k = static_cast<float>(std::clamp((now - m_tintStart) / kTintFadeSec, 0.0, 1.0));
        const float e = k * k * (3.f - 2.f * k);  // ease in and out
        return D2D1::ColorF(Lerp(m_tintFrom.r, m_tintTo.r, e), Lerp(m_tintFrom.g, m_tintTo.g, e),
                            Lerp(m_tintFrom.b, m_tintTo.b, e));
    };

    if (art && art != m_tintFor) {
        const D2D1_COLOR_F next = ArtTint(art);
        m_tintFrom = (m_tintValid && !instant) ? current() : next;  // start from whatever is on screen now
        m_tintTo = next;
        m_tintStart = now;
        m_tintFor = art;
        m_tintValid = true;
    } else if (!m_tintValid) {
        m_tintFrom = m_tintTo = ArtTint(nullptr);
        m_tintStart = now;
        m_tintValid = true;
    }
    return current();
}

// Three soft, glowing swells behind the content, like waves on water: a long bass wave at the back,
// a mid wave, and a shorter treble wave in front. Each one is a steady travelling sine (its shape
// never jumps around); the music only raises or lowers it, through its own part of the spectrum.
// The area under each crest is filled with a highlight that fades out towards the bottom.
void IslandRenderer::DrawWaves(ID2D1RenderTarget* rt, ID2D1SolidColorBrush* brush, const D2D1_RECT_F& pill,
                               float radius, float s, float t, const MediaInfo& m, const IslandVisual& v, float alpha)
{
    (void)s;
    (void)brush;
    (void)m;
    if (!v.bands || alpha <= 0.001f) return;
    const D2D1_COLOR_F tint = WaveTint(v.waveArt, v.tintInstant);  // keep the colour state current
    const float level = Clampf(v.waveLevel, 0.f, 1.f);
    if (level <= 0.001f) return;
    const float* bands = v.bands;
    float energy[3]{};
    for (int i = 0; i < kAudioBands; ++i) energy[i * 3 / kAudioBands] += bands[i];
    for (float& e : energy) e /= kAudioBands / 3.f;
    const float loudest = std::max({energy[0], energy[1], energy[2]});
    if (loudest < 0.004f) return;

    ComPtr<ID2D1Factory> factory;
    rt->GetFactory(&factory);
    ComPtr<ID2D1RoundedRectangleGeometry> clip;
    ComPtr<ID2D1Layer> layer;
    if (FAILED(factory->CreateRoundedRectangleGeometry({pill, radius, radius}, &clip)) ||
        FAILED(rt->CreateLayer(nullptr, &layer)))
        return;
    rt->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), clip.Get(), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE),
                  layer.Get());

    // cycles across the pill, highlight opacity, height gain, vertical offset (x pill height), whiten.
    struct WaveSpec { float cycles, alpha, gain, offset, whiten; };
    static constexpr WaveSpec kSpecs[3] = {
        {0.75f, 0.30f, 1.00f, -0.06f, 0.00f},
        {1.20f, 0.24f, 0.80f, 0.02f, 0.20f},
        {1.75f, 0.20f, 0.60f, 0.09f, 0.40f},
    };
    constexpr int N = 72;
    constexpr float kPi = 3.14159265f;

    const float w = pill.right - pill.left, h = pill.bottom - pill.top;
    // Centred when compact; when expanded the swell sits lower, flowing behind the seek bar and buttons.
    const float cy = pill.top + h * Lerp(0.5f, 0.64f, t);
    const float maxA = h * Lerp(0.30f, 0.22f, t);
    const float fade = alpha * level * Clampf(loudest * 6.f, 0.f, 1.f);  // flatten + fade into silence

    D2D1_POINT_2F pts[N + 1];
    for (int l = 0; l < 3; ++l) {  // back to front
        const WaveSpec& k = kSpecs[l];
        // sqrt lifts quiet passages so the waves keep moving without clipping loud ones.
        const float amp = maxA * k.gain * (0.35f + 0.65f * std::min(1.f, std::sqrt(energy[l]) * 1.2f)) *
                          Lerp(0.4f, 1.f, level);
        // Between songs the waves sink below the bottom edge (and fade) before rising again.
        const float base = cy + k.offset * h + (1.f - level) * h * 0.6f;
        for (int i = 0; i <= N; ++i) {
            const float u = static_cast<float>(i) / N;
            pts[i] = {pill.left + u * w, base - amp * std::sin(2.f * kPi * k.cycles * u - v.phase[l])};  // flows left to right
        }

        ComPtr<ID2D1PathGeometry> path;
        ComPtr<ID2D1GeometrySink> sink;
        if (FAILED(factory->CreatePathGeometry(&path)) || FAILED(path->Open(&sink))) continue;
        auto mid = [](D2D1_POINT_2F a, D2D1_POINT_2F b) { return D2D1::Point2F((a.x + b.x) / 2, (a.y + b.y) / 2); };
        sink->BeginFigure({pill.left, pill.bottom + 1}, D2D1_FIGURE_BEGIN_FILLED);
        sink->AddLine(pts[0]);
        for (int i = 1; i < N; ++i) sink->AddQuadraticBezier({pts[i], mid(pts[i], pts[i + 1])});
        sink->AddLine(pts[N]);
        sink->AddLine({pill.right, pill.bottom + 1});
        sink->EndFigure(D2D1_FIGURE_END_CLOSED);
        if (FAILED(sink->Close())) continue;

        // Brightest along the crest, fading away towards the bottom of the island.
        const float r = tint.r + (1.f - tint.r) * k.whiten, g = tint.g + (1.f - tint.g) * k.whiten,
                    b = tint.b + (1.f - tint.b) * k.whiten;
        const D2D1_GRADIENT_STOP stops[] = {
            {0.f, D2D1::ColorF(r, g, b, k.alpha * fade)},
            {0.45f, D2D1::ColorF(r, g, b, k.alpha * 0.45f * fade)},
            {1.f, D2D1::ColorF(r, g, b, 0.f)},
        };
        ComPtr<ID2D1GradientStopCollection> coll;
        ComPtr<ID2D1LinearGradientBrush> grad;
        if (FAILED(rt->CreateGradientStopCollection(stops, 3, &coll)) ||
            FAILED(rt->CreateLinearGradientBrush(
                D2D1::LinearGradientBrushProperties({0, base - amp}, {0, pill.bottom}), coll.Get(), &grad)))
            continue;
        rt->FillGeometry(path.Get(), grad.Get());
    }
    rt->PopLayer();
}

void IslandRenderer::Draw(ID2D1RenderTarget* rt, UINT gen, const D2D1_RECT_F& pill, float s, const MediaInfo& m,
                          float contentAlpha, float opacity, const IslandVisual& v)
{
    if (!rt) return;
    s = std::max(0.25f, s);
    EnsureFormats(s);

    const float t = Clampf(v.expand, 0.f, 1.f);
    const Layout L = ComputeLayout(pill, s, t);
    const float pillH = pill.bottom - pill.top;
    const float ca = contentAlpha * opacity;

    ComPtr<ID2D1SolidColorBrush> brush;
    if (FAILED(rt->CreateSolidColorBrush(Rgba(0x0A0A0C, opacity), &brush))) return;
    auto color = [&](uint32_t rgb, float a) -> ID2D1SolidColorBrush* {
        brush->SetColor(Rgba(rgb, a));
        return brush.Get();
    };
    auto glyph = [&](wchar_t ch, const D2D1_RECT_F& r, uint32_t rgb, float a) {
        rt->DrawText(&ch, 1, m_glyph.Get(), r, color(rgb, a), D2D1_DRAW_TEXT_OPTIONS_NONE);
    };

    // Body + hairline border so it reads on dark wallpapers too.
    const float R = L.cornerRadius;
    rt->FillRoundedRectangle({pill, R, R}, brush.Get());
    if (m.hasSession) {
        DrawWaves(rt, brush.Get(), pill, R, s, t, m, v, ca);
    }
    const float stroke = std::max(1.f, 0.75f * s);
    const D2D1_RECT_F inner{pill.left + stroke / 2, pill.top + stroke / 2, pill.right - stroke / 2,
                            pill.bottom - stroke / 2};
    rt->DrawRoundedRectangle({inner, R - stroke / 2, R - stroke / 2}, color(0xFFFFFF, 0.09f * opacity), stroke);

    // Album art, resampled to the exact pixel size and clipped to a rounded square.
    const D2D1_ROUNDED_RECT artRR{L.art, L.artRadius, L.artRadius};
    const auto artPx = static_cast<UINT>(L.art.right - L.art.left);
    ID2D1Bitmap* artBmp = m.art ? m_art.Get(rt, gen, m.art, artPx, artPx, true) : nullptr;
    if (artBmp) {
        ComPtr<ID2D1BitmapBrush> bb;
        rt->CreateBitmapBrush(artBmp, D2D1::BitmapBrushProperties(),
                              D2D1::BrushProperties(ca, D2D1::Matrix3x2F::Translation(L.art.left, L.art.top)), &bb);
        if (bb) rt->FillRoundedRectangle(artRR, bb.Get());
    } else {
        rt->FillRoundedRectangle(artRR, color(0x26262C, ca));
        glyph(kGlyphMusic, L.art, 0x9A9AA2, ca);
    }
    if (m.hasSession && !m.playing && t < 1.f) {  // compact paused hint (the play button takes over when expanded)
        const float a = ca * (1.f - t);
        rt->FillRoundedRectangle(artRR, color(0x000000, 0.45f * a));
        glyph(kGlyphPause, L.art, 0xFFFFFF, 0.95f * a);
    }

    // Source app icon.
    const bool showIcon = m.hasSession;
    if (showIcon) {
        const auto iconPx = static_cast<UINT>(L.icon.right - L.icon.left);
        ID2D1Bitmap* iconBmp = m.appIcon ? m_icon.Get(rt, gen, m.appIcon, iconPx, iconPx, false) : nullptr;
        if (iconBmp)
            rt->DrawBitmap(iconBmp, L.icon, ca, D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
        else
            glyph(kGlyphSpeaker, L.icon, 0x9A9AA2, ca);
    }

    // Title + artist, vertically centred on the art, trimmed with an ellipsis.
    const float tx = L.textLeft;
    const float tr = showIcon ? L.textRight : pill.right - kTextEndPad * s;
    const float tw = std::max(1.f, tr - tx);
    auto title = MakeLayout(TitleText(m), m_title.Get(), tw, pillH);
    auto artist = MakeLayout(ArtistText(m), m_artist.Get(), tw, pillH);
    DWRITE_TEXT_METRICS tmT{}, tmA{};
    if (title) title->GetMetrics(&tmT);
    if (artist) artist->GetMetrics(&tmA);
    const float overlap = artist ? 1.f * s : 0.f;
    const float block = tmT.height + (artist ? tmA.height - overlap : 0.f);
    const float ty = std::round(L.textCy - block / 2);
    const float textAlpha = (m.hasSession && !m.playing) ? Lerp(0.75f, 1.f, t) : 1.f;
    const auto opts = D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT;
    if (title)
        rt->DrawTextLayout({tx, ty}, title.Get(), color(m.hasSession ? 0xFFFFFF : 0xC8C8CE, 0.97f * ca * textAlpha),
                           opts);
    if (artist)
        rt->DrawTextLayout({tx, ty + tmT.height - overlap}, artist.Get(), color(0xA1A1AA, ca * textAlpha), opts);

    // ---- Expanded extras: progress row + transport buttons.
    m_barRect = {};
    const float ea = L.extrasAlpha * opacity;
    if (ea <= 0.01f || !m.hasSession) return;
    rt->PushAxisAlignedClip(pill, D2D1_ANTIALIAS_MODE_ALIASED);

    const float padX = kExpPad * s;
    const float rowY = L.rowProgress;
    if (m.hasTimeline) {
        const double pos = m.PositionNow();
        const float frac = static_cast<float>(m.durationSec > 0 ? pos / m.durationSec : 0.0);
        const std::wstring cur = FormatTime(pos), total = FormatTime(m.durationSec);

        // Measure both labels with tabular digits; give both the same slot width so the bar
        // sits exactly centred with identical gaps on each side.
        auto timeLayout = [&](const std::wstring& str) {
            auto l = MakeLayout(str, m_time.Get(), 1000.f * s, 20.f * s);
            if (l && m_tabular) l->SetTypography(m_tabular.Get(), {0, static_cast<UINT32>(str.size())});
            return l;
        };
        auto curL = timeLayout(cur), totL = timeLayout(total);
        DWRITE_TEXT_METRICS mc{}, mt{};
        if (curL) curL->GetMetrics(&mc);
        if (totL) totL->GetMetrics(&mt);
        const float slot = std::ceil(std::max(mc.width, mt.width));
        // Centre the digits themselves on the bar: place the baseline so that the digit
        // height (~cap height, 0.7 em in Segoe UI) is split evenly around the row line.
        float baseline = 0.f;
        if (curL) {
            DWRITE_LINE_METRICS lm{};
            UINT32 lines = 0;
            curL->GetLineMetrics(&lm, 1, &lines);
            baseline = lm.baseline;
        }
        const float digitH = m_capRatio * 10.5f * s;
        // Baseline sits half a digit-height below the bar's centre line -> digits centred on the bar.
        const float textTop = std::round(rowY + digitH / 2 - baseline);

        // Elapsed: right-aligned in the left slot; total: left-aligned in the right slot (both hug the bar).
        const float leftSlotR = pill.left + padX + slot;
        const float rightSlotL = pill.right - padX - slot;
        if (curL) rt->DrawTextLayout({leftSlotR - mc.width, textTop}, curL.Get(), color(0xA1A1AA, ea));
        if (totL) rt->DrawTextLayout({rightSlotL, textTop}, totL.Get(), color(0xA1A1AA, ea));

        const bool hot = m.canSeek && (v.hover == HitSeekBar || v.pressed == HitSeekBar);
        const float barH = (hot ? kBarH + 2.f : kBarH) * s;
        const D2D1_RECT_F bar{leftSlotR + kBarGap * s, rowY - barH / 2, rightSlotL - kBarGap * s, rowY + barH / 2};
        m_barRect = {bar.left, rowY - kBarH * s / 2, bar.right, rowY + kBarH * s / 2};
        m_barPill = pill;

        const float br = barH / 2;
        rt->FillRoundedRectangle({bar, br, br}, color(0xFFFFFF, 0.18f * ea));
        const float fx = bar.left + (bar.right - bar.left) * Clampf(frac, 0.f, 1.f);
        if (fx - bar.left > barH)
            rt->FillRoundedRectangle({{bar.left, bar.top, fx, bar.bottom}, br, br}, color(0xFFFFFF, 0.92f * ea));
        if (hot) {
            const float kr = 6.f * s;
            rt->FillEllipse(D2D1::Ellipse({fx, rowY}, kr, kr), color(0xFFFFFF, ea));
        }
    } else {
        const std::wstring live = L"Live";
        rt->DrawText(live.c_str(), static_cast<UINT32>(live.size()), m_time.Get(),
                     {pill.left + padX, rowY - 7.5f * s, pill.right - padX, rowY + 10 * s}, color(0xA1A1AA, ea));
    }

    const bool enabled[kIslandButtonCount] = {m.canPrev, m.canSeek && m.hasTimeline, m.canPlayPause,
                                              m.canSeek && m.hasTimeline, m.canNext};
    for (int i = 0; i < kIslandButtonCount; ++i) {
        const auto c = L.buttons[i];
        if (enabled[i] && (v.hover == i || v.pressed == i)) {
            const float r = L.buttonRadius[i];
            rt->FillEllipse(D2D1::Ellipse(c, r, r), color(0xFFFFFF, (v.pressed == i ? 0.22f : 0.11f) * ea));
        }
        brush->SetColor(Rgba(0xFFFFFF, (enabled[i] ? 1.f : 0.3f) * ea));
        DrawIcon(rt, brush.Get(), i, m.playing, c, s);
    }
    rt->PopAxisAlignedClip();
}
