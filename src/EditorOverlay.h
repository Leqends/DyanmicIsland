#pragma once
#include "Common.h"
#include "Graphics.h"
#include "IslandRenderer.h"
#include "Monitors.h"

// Full-screen edit surface for one monitor. Dims the desktop, draws a grid,
// the safe-area / work-area constraints and centre guides, and lets the user
// drag the island (with snapping) and resize it uniformly from any corner.
class EditorOverlay {
public:
    explicit EditorOverlay(int monitorIndex);
    ~EditorOverlay();
    EditorOverlay(const EditorOverlay&) = delete;
    EditorOverlay& operator=(const EditorOverlay&) = delete;

    bool Create(HINSTANCE inst);
    void Render();
    HWND Hwnd() const { return m_hwnd; }
    int MonitorIndex() const { return m_index; }

private:
    enum class Drag { None, Move, Scale };
    struct Guide { bool vertical; float pos; };
    struct Button { int id; std::wstring text; D2D1_RECT_F rc; bool primary; bool toggled; };

    static LRESULT CALLBACK WndProcStatic(HWND, UINT, WPARAM, LPARAM);
    LRESULT WndProc(HWND, UINT, WPARAM, LPARAM);

    const MonitorInfo& Mon() const;
    MonitorConfig& Cfg() const;
    float PillWidthPx();
    D2D1_RECT_F PillRect();
    D2D1_RECT_F BoxRect();
    int HitHandle(float x, float y);
    int HitButton(float x, float y) const;
    void EnsureFormats(float d);
    float Measure(IDWriteTextFormat* fmt, const std::wstring& text) const;
    void LayoutToolbar();

    void OnMouseDown(float x, float y);
    void OnMouseMove(float x, float y);
    void OnMouseUp(float x, float y);
    void OnKey(WPARAM vk);
    void MoveTo(float pillCx, float pillCy, bool snap);
    void ScaleTo(float x, float y, bool snap);
    void ChangeScale(float delta);
    void Execute(int id);
    void UpdateCursor(float x, float y);

    int m_index;
    HWND m_hwnd = nullptr;
    LayeredSurface m_surface;
    IslandRenderer m_renderer;

    Drag m_drag = Drag::None;
    float m_offX = 0, m_offY = 0;
    D2D1_POINT_2F m_anchorPt{}, m_cornerPt{};
    float m_scale0 = 1.f;
    std::vector<Guide> m_guides;

    std::vector<Button> m_buttons;
    D2D1_RECT_F m_toolbar{}, m_titleRect{};
    std::wstring m_title;
    bool m_toolbarAtTop = false;
    int m_hoverBtn = -1, m_pressBtn = -1, m_hoverHandle = -1;
    bool m_hoverPill = false;
    LPCWSTR m_cursor = IDC_ARROW;

    ComPtr<IDWriteTextFormat> m_fmtBold, m_fmtBtn, m_fmtSmall, m_fmtChip, m_fmtBig, m_fmtSub;
    float m_fmtDpi = 0.f;
};
