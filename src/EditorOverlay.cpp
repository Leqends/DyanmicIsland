#include "EditorOverlay.h"
#include "App.h"

namespace {
const wchar_t* kOverlayClass = L"DynamicIsland.Editor";
constexpr uint32_t kAccent = 0x3D8BFF;
enum { BTN_TOGGLE = 1, BTN_RESET = 2, BTN_CANCEL = 3, BTN_SAVE = 4 };

D2D1_RECT_F Inflate(const D2D1_RECT_F& r, float d) { return {r.left - d, r.top - d, r.right + d, r.bottom + d}; }
bool Contains(const D2D1_RECT_F& r, float x, float y) { return x >= r.left && x < r.right && y >= r.top && y < r.bottom; }
bool Intersects(const D2D1_RECT_F& a, const D2D1_RECT_F& b)
{
    return a.left < b.right && b.left < a.right && a.top < b.bottom && b.top < a.bottom;
}
D2D1_RECT_F HalfPixel(const D2D1_RECT_F& r)
{
    return {std::floor(r.left) + 0.5f, std::floor(r.top) + 0.5f, std::floor(r.right) - 0.5f,
            std::floor(r.bottom) - 0.5f};
}
}  // namespace

EditorOverlay::EditorOverlay(int monitorIndex) : m_index(monitorIndex) {}

EditorOverlay::~EditorOverlay()
{
    if (m_hwnd) {
        SetWindowLongPtrW(m_hwnd, GWLP_USERDATA, 0);
        DestroyWindow(m_hwnd);
    }
}

const MonitorInfo& EditorOverlay::Mon() const { return App::Get().Monitors()[m_index]; }
MonitorConfig& EditorOverlay::Cfg() const { return App::Get().Config(m_index); }

bool EditorOverlay::Create(HINSTANCE inst)
{
    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW wc{sizeof(wc)};
        wc.lpfnWndProc = WndProcStatic;
        wc.hInstance = inst;
        wc.lpszClassName = kOverlayClass;
        RegisterClassExW(&wc);
        registered = true;
    }
    const auto& m = Mon();
    m_hwnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TOPMOST, kOverlayClass,
                             L"Dynamic Island - Edit Overlay", WS_POPUP, m.rc.left, m.rc.top, m.Width(), m.Height(),
                             nullptr, nullptr, inst, this);
    if (!m_hwnd) return false;
    Render();
    ShowWindow(m_hwnd, SW_SHOW);
    return true;
}

// ---------------------------------------------------------------- geometry

float EditorOverlay::PillWidthPx()
{
    const auto g = ComputeGeom(Mon(), Cfg());
    return std::round(m_renderer.DesiredWidth(App::Get().Media(), g.s) * g.s);
}

D2D1_RECT_F EditorOverlay::PillRect()
{
    const auto g = ComputeGeom(Mon(), Cfg());
    const float w = PillWidthPx();
    const float h = std::round(g.h);
    const float l = std::round(PillLeft(g, Cfg().anchor, w));
    const float t = std::round(g.boxCy - h / 2);
    return {l, t, l + w, t + h};
}

D2D1_RECT_F EditorOverlay::BoxRect()
{
    const auto g = ComputeGeom(Mon(), Cfg());
    const float h = std::round(g.h);
    const float t = std::round(g.boxCy - h / 2);
    return {std::round(g.boxCx - g.maxW / 2), t, std::round(g.boxCx + g.maxW / 2), t + h};
}

int EditorOverlay::HitHandle(float x, float y)
{
    const float d = Mon().Dpi();
    const auto sel = Inflate(PillRect(), 3 * d);
    const D2D1_POINT_2F pts[4] = {{sel.left, sel.top}, {sel.right, sel.top}, {sel.right, sel.bottom},
                                  {sel.left, sel.bottom}};
    const float r = 9 * d;
    for (int i = 0; i < 4; ++i) {
        const float dx = x - pts[i].x, dy = y - pts[i].y;
        if (dx * dx + dy * dy <= r * r) return i;
    }
    return -1;
}

int EditorOverlay::HitButton(float x, float y) const
{
    for (size_t i = 0; i < m_buttons.size(); ++i)
        if (Contains(m_buttons[i].rc, x, y)) return static_cast<int>(i);
    return -1;
}

// ---------------------------------------------------------------- text + toolbar

void EditorOverlay::EnsureFormats(float d)
{
    if (m_fmtBold && std::fabs(m_fmtDpi - d) < 0.001f) return;
    m_fmtDpi = d;
    auto* dw = gfx::DW();
    const wchar_t* ui = gfx::UiFontFamily();
    auto make = [&](ComPtr<IDWriteTextFormat>& f, DWRITE_FONT_WEIGHT w, float size, bool center) {
        f.Reset();
        dw->CreateTextFormat(ui, nullptr, w, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, size * d, L"", &f);
        if (!f) return;
        f->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        f->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        if (center) f->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
    };
    make(m_fmtBold, DWRITE_FONT_WEIGHT_SEMI_BOLD, 13.f, false);
    make(m_fmtBtn, DWRITE_FONT_WEIGHT_SEMI_BOLD, 12.5f, true);
    make(m_fmtSmall, DWRITE_FONT_WEIGHT_NORMAL, 12.f, true);
    make(m_fmtChip, DWRITE_FONT_WEIGHT_NORMAL, 11.5f, true);
    make(m_fmtBig, DWRITE_FONT_WEIGHT_SEMI_BOLD, 26.f, false);
    make(m_fmtSub, DWRITE_FONT_WEIGHT_NORMAL, 13.f, false);
}

float EditorOverlay::Measure(IDWriteTextFormat* fmt, const std::wstring& text) const
{
    ComPtr<IDWriteTextLayout> layout;
    if (!fmt || FAILED(gfx::DW()->CreateTextLayout(text.c_str(), static_cast<UINT32>(text.size()), fmt, 100000.f,
                                                   1000.f, &layout)))
        return 0.f;
    DWRITE_TEXT_METRICS tm{};
    layout->GetMetrics(&tm);
    return std::ceil(tm.widthIncludingTrailingWhitespace);
}

void EditorOverlay::LayoutToolbar()
{
    const auto& m = Mon();
    const auto& c = Cfg();
    const float d = m.Dpi();
    EnsureFormats(d);

    m_buttons.clear();
    m_buttons.push_back({BTN_TOGGLE, c.enabled ? L"Visible on this display" : L"Hidden on this display", {}, false,
                         c.enabled});
    m_buttons.push_back({BTN_RESET, L"Reset", {}, false, false});
    m_buttons.push_back({BTN_CANCEL, L"Cancel", {}, false, false});
    m_buttons.push_back({BTN_SAVE, L"Save & Finish", {}, true, false});

    m_title = m.Title() + (m.primary ? L" (Primary)" : L"");
    const float titleW = Measure(m_fmtBold.Get(), m_title);
    const float bh = std::round(30 * d), padX = 14 * d, gap = 8 * d, pad = 8 * d;

    float width = 16 * d + titleW + 18 * d;
    std::vector<float> bw;
    for (auto& b : m_buttons) {
        bw.push_back(std::ceil(Measure(m_fmtBtn.Get(), b.text) + 2 * padX));
        width += bw.back();
    }
    width += gap * (m_buttons.size() - 1) + pad;
    const float height = bh + 2 * pad;

    const RECT w = WorkRel(m);
    const float left = std::round((w.left + w.right) / 2.f - width / 2);
    float top = std::round(w.bottom - 40 * d - height);
    m_toolbarAtTop = false;
    // Keep the toolbar (and its hint line) clear of the island.
    if (Intersects(Inflate(BoxRect(), 16 * d), {left, top - 30 * d, left + width, top + height})) {
        top = std::round(w.top + 40 * d);
        m_toolbarAtTop = true;
    }
    m_toolbar = {left, top, left + width, top + height};
    m_titleRect = {left + 16 * d, top, left + 16 * d + titleW, top + height};

    float x = m_titleRect.right + 18 * d;
    for (size_t i = 0; i < m_buttons.size(); ++i) {
        m_buttons[i].rc = {x, top + pad, x + bw[i], top + pad + bh};
        x += bw[i] + gap;
    }
}

// ---------------------------------------------------------------- rendering

void EditorOverlay::Render()
{
    if (!m_hwnd) return;
    const auto& m = Mon();
    auto& c = Cfg();
    const float d = m.Dpi();
    const float W = static_cast<float>(m.Width()), H = static_cast<float>(m.Height());
    LayoutToolbar();

    for (int attempt = 0; attempt < 2; ++attempt) {
        auto* rt = m_surface.Begin(m.Width(), m.Height());
        if (!rt) return;
        ComPtr<ID2D1SolidColorBrush> br;
        rt->CreateSolidColorBrush(Rgba(0), &br);
        auto color = [&](uint32_t rgb, float a) -> ID2D1SolidColorBrush* {
            br->SetColor(Rgba(rgb, a));
            return br.Get();
        };
        auto text = [&](IDWriteTextFormat* f, const std::wstring& s, const D2D1_RECT_F& r, uint32_t rgb, float a) {
            rt->DrawText(s.c_str(), static_cast<UINT32>(s.size()), f, r, color(rgb, a));
        };

        // Dimmed desktop + grid.
        rt->FillRectangle({0, 0, W, H}, color(0x05070C, 0.58f));
        const float step = std::round(32 * d);
        for (float x = step; x < W; x += step) rt->DrawLine({x + 0.5f, 0}, {x + 0.5f, H}, color(0xFFFFFF, 0.045f), 1.f);
        for (float y = step; y < H; y += step) rt->DrawLine({0, y + 0.5f}, {W, y + 0.5f}, color(0xFFFFFF, 0.045f), 1.f);

        // Taskbar / non-work area.
        const RECT wr = WorkRel(m);
        const D2D1_RECT_F work{static_cast<float>(wr.left), static_cast<float>(wr.top), static_cast<float>(wr.right),
                               static_cast<float>(wr.bottom)};
        auto* shade = color(0xFFFFFF, 0.05f);
        if (work.top > 0) rt->FillRectangle({0, 0, W, work.top}, shade);
        if (work.bottom < H) rt->FillRectangle({0, work.bottom, W, H}, shade);
        if (work.left > 0) rt->FillRectangle({0, work.top, work.left, work.bottom}, shade);
        if (work.right < W) rt->FillRectangle({work.right, work.top, W, work.bottom}, shade);

        // Centre crosshair and safe-area constraint.
        const float cx = std::floor(W / 2) + 0.5f, cy = std::floor(H / 2) + 0.5f;
        rt->DrawLine({cx, 0}, {cx, H}, color(0xFFFFFF, 0.16f), 1.f, gfx::DashStyle());
        rt->DrawLine({0, cy}, {W, cy}, color(0xFFFFFF, 0.16f), 1.f, gfx::DashStyle());
        const auto safe = SafeRect(m);
        rt->DrawRectangle(HalfPixel(safe), color(0xFFFFFF, 0.28f), 1.f, gfx::DashStyle());
        text(m_fmtSub.Get(), L"Safe area", {safe.left + 8 * d, safe.bottom - 24 * d, safe.left + 200 * d, safe.bottom - 4 * d},
             0xFFFFFF, 0.35f);

        // Display label.
        const float lx = safe.left + 20 * d, ly = safe.top + 18 * d;
        text(m_fmtBig.Get(), m.Title(), {lx, ly, lx + 600 * d, ly + 36 * d}, 0xFFFFFF, 0.92f);
        text(m_fmtSub.Get(), m.Details(), {lx, ly + 36 * d, lx + 600 * d, ly + 58 * d}, 0xFFFFFF, 0.6f);

        // Active snap guides.
        for (const auto& gd : m_guides) {
            const float p = std::floor(gd.pos) + 0.5f;
            if (gd.vertical)
                rt->DrawLine({p, 0}, {p, H}, color(kAccent, 1.f), 1.5f * d);
            else
                rt->DrawLine({0, p}, {W, p}, color(kAccent, 1.f), 1.5f * d);
        }

        // Max-size box: how far the island can grow for long song titles.
        const auto g = ComputeGeom(m, c);
        const auto box = BoxRect();
        const float boxR = (box.bottom - box.top) / 2;
        rt->DrawRoundedRectangle({HalfPixel(Inflate(box, 3 * d)), boxR + 3 * d, boxR + 3 * d},
                                 color(kAccent, 0.45f), 1.f * d, gfx::DashStyle());

        // The island itself.
        const auto pill = PillRect();
        m_renderer.Draw(rt, m_surface.Generation(), pill, g.s, App::Get().Media(), 1.f, c.enabled ? 1.f : 0.45f);

        // Selection outline + corner handles.
        const auto sel = Inflate(pill, 3 * d);
        const float selR = (sel.bottom - sel.top) / 2;
        rt->DrawRoundedRectangle({sel, selR, selR}, color(kAccent, 1.f), 1.5f * d);
        const D2D1_POINT_2F corners[4] = {{sel.left, sel.top}, {sel.right, sel.top}, {sel.right, sel.bottom},
                                          {sel.left, sel.bottom}};
        for (int i = 0; i < 4; ++i) {
            const bool hot = i == m_hoverHandle || (m_drag == Drag::Scale);
            const float r = (hot ? 6.f : 4.5f) * d;
            rt->FillEllipse(D2D1::Ellipse(corners[i], r, r), color(0xFFFFFF, 1.f));
            rt->DrawEllipse(D2D1::Ellipse(corners[i], r, r), color(kAccent, 1.f), 1.5f * d);
        }

        // Info chip under (or over) the island.
        wchar_t info[200];
        swprintf_s(info, L"%sX %d  ·  Y %d  ·  %d%%  ·  %s", c.enabled ? L"" : L"Hidden  ·  ",
                   static_cast<int>(std::lround(g.boxCx)), static_cast<int>(std::lround(g.boxCy)),
                   static_cast<int>(std::lround(c.scale * 100)), AnchorName(c.anchor));
        const float chipW = Measure(m_fmtChip.Get(), info) + 22 * d, chipH = std::round(24 * d);
        float chipY = sel.bottom + 10 * d;
        if (chipY + chipH > H - 8 * d) chipY = sel.top - 10 * d - chipH;
        const float chipX = Clampf((pill.left + pill.right) / 2 - chipW / 2, 8 * d, W - chipW - 8 * d);
        const D2D1_RECT_F chip{chipX, chipY, chipX + chipW, chipY + chipH};
        rt->FillRoundedRectangle({chip, chipH / 2, chipH / 2}, color(0x1B1B20, 0.95f));
        text(m_fmtChip.Get(), info, chip, 0xFFFFFF, 0.85f);

        // Toolbar.
        const float tbR = 12 * d;
        rt->FillRoundedRectangle({m_toolbar, tbR, tbR}, color(0x1B1B20, 0.97f));
        rt->DrawRoundedRectangle({HalfPixel(m_toolbar), tbR, tbR}, color(0xFFFFFF, 0.10f), 1.f);
        text(m_fmtBold.Get(), m_title, m_titleRect, 0xFFFFFF, 0.92f);
        for (size_t i = 0; i < m_buttons.size(); ++i) {
            const auto& b = m_buttons[i];
            const bool hover = static_cast<int>(i) == m_hoverBtn;
            const bool pressed = hover && static_cast<int>(i) == m_pressBtn;
            uint32_t bg = pressed ? 0x3A3A44 : hover ? 0x34343C : 0x2A2A31;
            if (b.primary) bg = pressed ? 0x2F6FD6 : hover ? 0x5A9CFF : kAccent;
            else if (b.toggled) bg = pressed ? 0x1A3150 : hover ? 0x274A78 : 0x1F3B60;
            const float r = 7 * d;
            rt->FillRoundedRectangle({b.rc, r, r}, color(bg, 1.f));
            text(m_fmtBtn.Get(), b.text, b.rc, 0xFFFFFF, 1.f);
        }

        // Shortcut hint.
        const std::wstring hint =
            L"Drag to move  ·  Drag a corner to resize  ·  Arrow keys nudge (Shift = 10px)  ·  "
            L"+/- resize  ·  Hold Ctrl to disable snapping  ·  Enter saves, Esc cancels";
        const float hy = m_toolbarAtTop ? m_toolbar.bottom + 8 * d : m_toolbar.top - 28 * d;
        text(m_fmtSmall.Get(), hint, {0, hy, W, hy + 20 * d}, 0xFFFFFF, 0.6f);

        if (m_surface.End(m_hwnd, {m.rc.left, m.rc.top})) return;
    }
}

// ---------------------------------------------------------------- interaction

void EditorOverlay::MoveTo(float pcx, float pcy, bool snap)
{
    const auto& m = Mon();
    auto& c = Cfg();
    const auto g = ComputeGeom(m, c);
    const float pw = PillWidthPx();
    const float W = static_cast<float>(m.Width()), H = static_cast<float>(m.Height());
    const auto sr = SafeRect(m);
    const float thr = 8 * m.Dpi();

    m_guides.clear();
    Anchor anchor = Anchor::Center;
    float bcx = pcx, bcy = pcy;
    bool snappedX = false;

    if (snap) {
        // Horizontal: centre of screen, or pill edge against a safe-area edge.
        const float dx[3] = {std::fabs(pcx - W / 2), std::fabs(pcx - pw / 2 - sr.left), std::fabs(pcx + pw / 2 - sr.right)};
        int best = -1;
        float bestD = thr;
        for (int i = 0; i < 3; ++i)
            if (dx[i] < bestD) { bestD = dx[i]; best = i; }
        if (best == 0) { bcx = W / 2; m_guides.push_back({true, W / 2}); }
        if (best == 1) { anchor = Anchor::Left; bcx = sr.left + g.maxW / 2; m_guides.push_back({true, sr.left}); }
        if (best == 2) { anchor = Anchor::Right; bcx = sr.right - g.maxW / 2; m_guides.push_back({true, sr.right}); }
        snappedX = best >= 0;

        // Vertical: centre of screen, or top/bottom against the safe area.
        const float dy[3] = {std::fabs(pcy - H / 2), std::fabs(pcy - g.h / 2 - sr.top), std::fabs(pcy + g.h / 2 - sr.bottom)};
        best = -1;
        bestD = thr;
        for (int i = 0; i < 3; ++i)
            if (dy[i] < bestD) { bestD = dy[i]; best = i; }
        if (best == 0) { bcy = H / 2; m_guides.push_back({false, H / 2}); }
        if (best == 1) { bcy = sr.top + g.h / 2; m_guides.push_back({false, sr.top}); }
        if (best == 2) { bcy = sr.bottom - g.h / 2; m_guides.push_back({false, sr.bottom}); }
    }
    if (!snappedX) {
        // Near a screen edge, grow away from it so long titles never run off-screen.
        if (pcx - g.maxW / 2 < 0) {
            anchor = Anchor::Left;
            bcx = std::max(0.f, pcx - pw / 2) + g.maxW / 2;
        } else if (pcx + g.maxW / 2 > W) {
            anchor = Anchor::Right;
            bcx = std::min(W, pcx + pw / 2) - g.maxW / 2;
        }
    }
    c.anchor = anchor;
    c.preset = Preset::Custom;
    SetBoxCenter(m, c, bcx, bcy);
}

void EditorOverlay::ScaleTo(float x, float y, bool snap)
{
    const auto& m = Mon();
    auto& c = Cfg();
    const float dx = m_cornerPt.x - m_anchorPt.x, dy = m_cornerPt.y - m_anchorPt.y;
    const float len2 = dx * dx + dy * dy;
    if (len2 < 1.f) return;

    // Project the mouse onto the diagonal: uniform scale, like dragging a corner.
    const float r = ((x - m_anchorPt.x) * dx + (y - m_anchorPt.y) * dy) / len2;
    float ns = Clampf(m_scale0 * r, 0.5f, 3.f);
    if (snap && std::fabs(ns - 1.f) < 0.04f) ns = 1.f;
    ns = std::round(ns * 100.f) / 100.f;
    c.scale = ns;

    const float k = ns / m_scale0;
    const float x1 = m_anchorPt.x + dx * k, y1 = m_anchorPt.y + dy * k;
    const float pl = std::min(m_anchorPt.x, x1), pr = std::max(m_anchorPt.x, x1);
    const float pt = std::min(m_anchorPt.y, y1), pb = std::max(m_anchorPt.y, y1);
    const auto g = ComputeGeom(m, c);
    const float bcx = c.anchor == Anchor::Left ? pl + g.maxW / 2 : c.anchor == Anchor::Right ? pr - g.maxW / 2 : (pl + pr) / 2;
    c.preset = Preset::Custom;
    SetBoxCenter(m, c, bcx, (pt + pb) / 2);
    m_guides.clear();
}

void EditorOverlay::ChangeScale(float delta)
{
    const auto pill = PillRect();
    const float pcx = (pill.left + pill.right) / 2, pcy = (pill.top + pill.bottom) / 2;
    Cfg().scale = Clampf(std::round((Cfg().scale + delta) * 100.f) / 100.f, 0.5f, 3.f);
    MoveTo(pcx, pcy, false);
    m_guides.clear();
}

void EditorOverlay::UpdateCursor(float x, float y)
{
    LPCWSTR cur = IDC_ARROW;
    const int h = (m_drag == Drag::Scale) ? -2 : HitHandle(x, y);
    if (m_drag == Drag::Move) cur = IDC_SIZEALL;
    else if (m_drag == Drag::Scale) cur = (m_cornerPt.x - m_anchorPt.x) * (m_cornerPt.y - m_anchorPt.y) > 0 ? IDC_SIZENWSE : IDC_SIZENESW;
    else if (HitButton(x, y) >= 0) cur = IDC_HAND;
    else if (h == 0 || h == 2) cur = IDC_SIZENWSE;
    else if (h == 1 || h == 3) cur = IDC_SIZENESW;
    else if (Contains(Inflate(PillRect(), 4 * Mon().Dpi()), x, y)) cur = IDC_SIZEALL;
    m_cursor = cur;
    SetCursor(LoadCursorW(nullptr, cur));
}

void EditorOverlay::OnMouseDown(float x, float y)
{
    const int b = HitButton(x, y);
    if (b >= 0) {
        m_pressBtn = b;
        SetCapture(m_hwnd);
        Render();
        return;
    }
    const auto pill = PillRect();
    const int h = HitHandle(x, y);
    if (h >= 0) {
        const D2D1_POINT_2F pts[4] = {{pill.left, pill.top}, {pill.right, pill.top}, {pill.right, pill.bottom},
                                      {pill.left, pill.bottom}};
        m_cornerPt = pts[h];
        m_anchorPt = pts[(h + 2) % 4];
        m_scale0 = Cfg().scale;
        m_drag = Drag::Scale;
        SetCapture(m_hwnd);
    } else if (Contains(Inflate(pill, 4 * Mon().Dpi()), x, y)) {
        m_offX = x - (pill.left + pill.right) / 2;
        m_offY = y - (pill.top + pill.bottom) / 2;
        m_drag = Drag::Move;
        SetCapture(m_hwnd);
    }
    UpdateCursor(x, y);
    Render();
}

void EditorOverlay::OnMouseMove(float x, float y)
{
    const bool snap = (GetKeyState(VK_CONTROL) & 0x8000) == 0;
    if (m_drag == Drag::Move) {
        MoveTo(x - m_offX, y - m_offY, snap);
        Render();
        return;
    }
    if (m_drag == Drag::Scale) {
        ScaleTo(x, y, snap);
        Render();
        return;
    }
    const int hb = HitButton(x, y);
    const int hh = HitHandle(x, y);
    const bool hp = Contains(PillRect(), x, y);
    if (hb != m_hoverBtn || hh != m_hoverHandle || hp != m_hoverPill) {
        m_hoverBtn = hb;
        m_hoverHandle = hh;
        m_hoverPill = hp;
        Render();
    }
    UpdateCursor(x, y);
}

void EditorOverlay::OnMouseUp(float x, float y)
{
    if (m_pressBtn >= 0) {
        const int pressed = m_pressBtn;
        m_pressBtn = -1;
        ReleaseCapture();
        if (HitButton(x, y) == pressed) {
            Execute(m_buttons[pressed].id);
            return;  // may have ended edit mode
        }
        Render();
        return;
    }
    if (m_drag != Drag::None) {
        m_drag = Drag::None;
        m_guides.clear();
        ReleaseCapture();
        Render();
    }
    UpdateCursor(x, y);
}

void EditorOverlay::OnKey(WPARAM vk)
{
    const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
    const float step = shift ? 10.f : 1.f;
    auto nudge = [&](float dx, float dy) {
        const auto pill = PillRect();
        MoveTo((pill.left + pill.right) / 2 + dx, (pill.top + pill.bottom) / 2 + dy, false);
        m_guides.clear();
        Render();
    };
    switch (vk) {
    case VK_ESCAPE: App::Get().RequestEndEdit(false); break;
    case VK_RETURN: App::Get().RequestEndEdit(true); break;
    case VK_LEFT: nudge(-step, 0); break;
    case VK_RIGHT: nudge(step, 0); break;
    case VK_UP: nudge(0, -step); break;
    case VK_DOWN: nudge(0, step); break;
    case VK_OEM_PLUS:
    case VK_ADD: ChangeScale(0.05f); Render(); break;
    case VK_OEM_MINUS:
    case VK_SUBTRACT: ChangeScale(-0.05f); Render(); break;
    }
}

void EditorOverlay::Execute(int id)
{
    auto& c = Cfg();
    switch (id) {
    case BTN_TOGGLE: c.enabled = !c.enabled; break;
    case BTN_RESET:
        c.scale = 1.f;
        ApplyPreset(Mon(), c, Preset::TopCenter);
        break;
    case BTN_CANCEL: App::Get().RequestEndEdit(false); return;
    case BTN_SAVE: App::Get().RequestEndEdit(true); return;
    }
    Render();
}

LRESULT CALLBACK EditorOverlay::WndProcStatic(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
    }
    auto* self = reinterpret_cast<EditorOverlay*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    return self ? self->WndProc(hwnd, msg, wp, lp) : DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT EditorOverlay::WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    const float x = static_cast<float>(GET_X_LPARAM(lp));
    const float y = static_cast<float>(GET_Y_LPARAM(lp));
    switch (msg) {
    case WM_LBUTTONDOWN: OnMouseDown(x, y); return 0;
    case WM_MOUSEMOVE: OnMouseMove(x, y); return 0;
    case WM_LBUTTONUP: OnMouseUp(x, y); return 0;
    case WM_KEYDOWN: OnKey(wp); return 0;
    case WM_CAPTURECHANGED:
        if (m_drag != Drag::None || m_pressBtn >= 0) {
            m_drag = Drag::None;
            m_pressBtn = -1;
            m_guides.clear();
            Render();
        }
        return 0;
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT) {
            SetCursor(LoadCursorW(nullptr, m_cursor));
            return TRUE;
        }
        break;
    case WM_CLOSE:  // Alt+F4 cancels the edit session
        App::Get().RequestEndEdit(false);
        return 0;
    case WM_DPICHANGED:
        return 0;  // position is managed explicitly per monitor
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
