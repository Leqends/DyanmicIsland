#pragma once
#include "Common.h"

// Process-wide graphics factories (created on the UI thread).
namespace gfx {
bool Init();
void Shutdown();
ID2D1Factory1* D2D();
IDWriteFactory* DW();
IWICImagingFactory* WIC();
ID2D1StrokeStyle* DashStyle();
ID2D1StrokeStyle* RoundStyle();  // round caps + joins (icons)
const wchar_t* UiFontFamily();
const wchar_t* IconFontFamily();
}

// A decoded image: 32bpp premultiplied BGRA, top-down. Immutable once built,
// so it can be handed safely from the media thread to the UI thread.
struct Image {
    UINT w = 0, h = 0;
    std::vector<BYTE> px;
};
using ImagePtr = std::shared_ptr<const Image>;

ImagePtr ImageFromWicSource(IWICImagingFactory* wic, IWICBitmapSource* src, UINT maxDim);
ImagePtr ImageFromHBitmap(HBITMAP hbmp);
// Crops away fully transparent margins, keeping the result square and centred.
ImagePtr TrimTransparent(const ImagePtr& img);

// Caches one Direct2D bitmap resampled to an exact pixel size, so artwork is
// always drawn 1:1 with the screen (no blurry GPU stretching).
class BitmapCache {
public:
    ID2D1Bitmap* Get(ID2D1RenderTarget* rt, UINT generation, const ImagePtr& img, UINT w, UINT h, bool cropSquare);
    void Reset() { m_bmp.Reset(); m_src.reset(); }

private:
    ComPtr<ID2D1Bitmap> m_bmp;
    ImagePtr m_src;
    UINT m_w = 0, m_h = 0, m_gen = 0;
    bool m_crop = false;
};

// Renders with Direct2D into a 32-bit DIB and pushes it to a layered window with
// per-pixel alpha. Fully transparent pixels are click-through automatically.
class LayeredSurface {
public:
    // software: rasterise on the CPU. For small surfaces redrawn every frame this avoids a
    // GPU->GDI readback stall per frame and gives steadier frame times.
    explicit LayeredSurface(bool software = false) : m_software(software) {}
    ~LayeredSurface();
    LayeredSurface(const LayeredSurface&) = delete;
    LayeredSurface& operator=(const LayeredSurface&) = delete;

    // Returns a render target in BeginDraw state, cleared to transparent. Units are physical pixels.
    ID2D1RenderTarget* Begin(int w, int h);
    // Ends drawing and updates the window. Returns false if the device was lost (call again).
    bool End(HWND hwnd, POINT screenPos, BYTE alpha = 255);
    // Changes whenever the render target is recreated (device-dependent caches must be rebuilt).
    UINT Generation() const { return m_gen; }

private:
    void FreeDib();
    HDC m_dc = nullptr;
    HBITMAP m_bmp = nullptr;
    HGDIOBJ m_old = nullptr;
    int m_w = 0, m_h = 0;
    ComPtr<ID2D1DCRenderTarget> m_rt;
    UINT m_gen = 0;
    bool m_software = false;
};

// Draws the app's icon (a little island pill) at the requested pixel size.
HICON CreateAppIcon(int size);
