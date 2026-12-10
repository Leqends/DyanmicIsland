#pragma once
#include "Common.h"
#include "MediaService.h"

// The settings window: per-display toggles, position presets, size slider,
// the "Edit Overlay" button, and the close-behaviour preference.
class ControlPanel {
public:
    ~ControlPanel();
    bool Create(HINSTANCE inst, HICON bigIcon, HICON smallIcon);
    void Show();
    void Hide();
    bool IsVisible() const;
    HWND Hwnd() const { return m_hwnd; }

    void RefreshMonitors();   // rebuild the display list
    void RefreshSelection();  // refresh the right-hand controls for the selected display
    void RefreshMedia(const MediaInfo& m);

private:
    static LRESULT CALLBACK WndProcStatic(HWND, UINT, WPARAM, LPARAM);
    LRESULT WndProc(HWND, UINT, WPARAM, LPARAM);
    void CreateControls();
    void UpdateFonts();
    void Layout();
    void ResizeToContent(bool center);
    int Selected() const;
    void OnCommand(int id, int code);
    void OnSizeSlider();
    int S(int dip) const { return MulDiv(dip, static_cast<int>(m_dpi), 96); }

    HINSTANCE m_inst = nullptr;
    HWND m_hwnd = nullptr;
    HWND m_title = nullptr, m_now = nullptr, m_dispHdr = nullptr, m_list = nullptr, m_monInfo = nullptr,
         m_chkEnabled = nullptr, m_lblPos = nullptr, m_cmbPos = nullptr, m_lblSize = nullptr, m_trkSize = nullptr,
         m_lblSizeVal = nullptr, m_hint = nullptr, m_btnEdit = nullptr, m_chkHide = nullptr, m_chkWaves = nullptr, m_lblClose = nullptr,
         m_cmbClose = nullptr;
    HFONT m_font = nullptr, m_fontBold = nullptr, m_fontTitle = nullptr;
    UINT m_dpi = 96;
    bool m_updating = false;
    bool m_positioned = false;
};
