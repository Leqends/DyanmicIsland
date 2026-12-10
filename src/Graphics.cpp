#include "Graphics.h"

namespace {
ComPtr<ID2D1Factory1> g_d2d;
ComPtr<IDWriteFactory> g_dw;
ComPtr<IWICImagingFactory> g_wic;
ComPtr<ID2D1StrokeStyle> g_dash;
ComPtr<ID2D1StrokeStyle> g_round;
std::wstring g_uiFont = L"Segoe UI";
std::wstring g_iconFont = L"Segoe MDL2 Assets";

bool FontExists(const wchar_t* name)
{
    ComPtr<IDWriteFontCollection> fonts;
    if (FAILED(g_dw->GetSystemFontCollection(&fonts))) return false;
    UINT32 index = 0;
    BOOL exists = FALSE;
    fonts->FindFamilyName(name, &index, &exists);
    return exists != FALSE;
}

ComPtr<ID2D1DCRenderTarget> CreateDcTarget(bool software = false)
{
    ComPtr<ID2D1DCRenderTarget> rt;
    const auto props = D2D1::RenderTargetProperties(
        software ? D2D1_RENDER_TARGET_TYPE_SOFTWARE : D2D1_RENDER_TARGET_TYPE_DEFAULT,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
        96.f, 96.f);
    if (FAILED(g_d2d->CreateDCRenderTarget(&props, &rt))) return nullptr;
    // ClearType needs an opaque background; on a transparent surface use grayscale AA.
    rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    return rt;
}

HBITMAP CreateDib(HDC dc, int w, int h, void** bits)
{
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;  // top-down
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    return CreateDIBSection(dc, &bi, DIB_RGB_COLORS, bits, nullptr, 0);
}
}  // namespace

namespace gfx {

bool Init()
{
    D2D1_FACTORY_OPTIONS opts{};
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory1), &opts,
                                 reinterpret_cast<void**>(g_d2d.GetAddressOf()))))
        return false;
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                   reinterpret_cast<IUnknown**>(g_dw.GetAddressOf()))))
        return false;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&g_wic))))
        return false;

    const float dashes[] = {4.f, 4.f};
    static_cast<ID2D1Factory*>(g_d2d.Get())->CreateStrokeStyle(
        D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_FLAT, D2D1_CAP_STYLE_FLAT, D2D1_CAP_STYLE_FLAT,
                                    D2D1_LINE_JOIN_MITER, 10.f, D2D1_DASH_STYLE_CUSTOM, 0.f),
        dashes, 2, &g_dash);
    static_cast<ID2D1Factory*>(g_d2d.Get())->CreateStrokeStyle(
        D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
                                    D2D1_LINE_JOIN_ROUND),
        nullptr, 0, &g_round);

    if (FontExists(L"Segoe UI Variable Text")) g_uiFont = L"Segoe UI Variable Text";
    if (FontExists(L"Segoe Fluent Icons")) g_iconFont = L"Segoe Fluent Icons";
    return true;
}

void Shutdown()
{
    g_dash.Reset();
    g_round.Reset();
    g_wic.Reset();
    g_dw.Reset();
    g_d2d.Reset();
}

ID2D1Factory1* D2D() { return g_d2d.Get(); }
IDWriteFactory* DW() { return g_dw.Get(); }
IWICImagingFactory* WIC() { return g_wic.Get(); }
ID2D1StrokeStyle* DashStyle() { return g_dash.Get(); }
ID2D1StrokeStyle* RoundStyle() { return g_round.Get(); }
const wchar_t* UiFontFamily() { return g_uiFont.c_str(); }
const wchar_t* IconFontFamily() { return g_iconFont.c_str(); }

}  // namespace gfx

ImagePtr ImageFromWicSource(IWICImagingFactory* wic, IWICBitmapSource* src, UINT maxDim)
{
    if (!wic || !src) return nullptr;
    UINT w = 0, h = 0;
    if (FAILED(src->GetSize(&w, &h)) || !w || !h) return nullptr;

    ComPtr<IWICBitmapSource> cur = src;
    if (maxDim && (w > maxDim || h > maxDim)) {
        const float k = static_cast<float>(maxDim) / static_cast<float>(std::max(w, h));
        const UINT nw = std::max(1u, static_cast<UINT>(std::lround(w * k)));
        const UINT nh = std::max(1u, static_cast<UINT>(std::lround(h * k)));
        ComPtr<IWICBitmapScaler> scaler;
        if (SUCCEEDED(wic->CreateBitmapScaler(&scaler)) &&
            SUCCEEDED(scaler->Initialize(cur.Get(), nw, nh, WICBitmapInterpolationModeFant))) {
            cur = scaler;
            w = nw;
            h = nh;
        }
    }

    ComPtr<IWICFormatConverter> conv;
    if (FAILED(wic->CreateFormatConverter(&conv))) return nullptr;
    if (FAILED(conv->Initialize(cur.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0.0,
                                WICBitmapPaletteTypeMedianCut)))
        return nullptr;

    auto img = std::make_shared<Image>();
    img->w = w;
    img->h = h;
    img->px.resize(static_cast<size_t>(w) * h * 4);
    if (FAILED(conv->CopyPixels(nullptr, w * 4, static_cast<UINT>(img->px.size()), img->px.data()))) return nullptr;
    return img;
}

ImagePtr ImageFromHBitmap(HBITMAP hbmp)
{
    BITMAP bm{};
    if (!hbmp || !GetObjectW(hbmp, sizeof(bm), &bm)) return nullptr;
    const int w = bm.bmWidth;
    const int h = std::abs(bm.bmHeight);
    if (w <= 0 || h <= 0) return nullptr;

    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    auto img = std::make_shared<Image>();
    img->w = w;
    img->h = h;
    img->px.resize(static_cast<size_t>(w) * h * 4);
    HDC dc = GetDC(nullptr);
    const int lines = GetDIBits(dc, hbmp, 0, h, img->px.data(), &bi, DIB_RGB_COLORS);
    ReleaseDC(nullptr, dc);
    if (!lines) return nullptr;

    // Shell icons are usually premultiplied, but not always; normalise.
    bool anyAlpha = false, notPremultiplied = false;
    auto& p = img->px;
    for (size_t i = 0; i < p.size(); i += 4) {
        const BYTE a = p[i + 3];
        if (a) anyAlpha = true;
        if (p[i] > a || p[i + 1] > a || p[i + 2] > a) notPremultiplied = true;
    }
    if (!anyAlpha) {
        for (size_t i = 0; i < p.size(); i += 4) p[i + 3] = 255;
    } else if (notPremultiplied) {
        for (size_t i = 0; i < p.size(); i += 4) {
            const UINT a = p[i + 3];
            p[i] = static_cast<BYTE>(p[i] * a / 255);
            p[i + 1] = static_cast<BYTE>(p[i + 1] * a / 255);
            p[i + 2] = static_cast<BYTE>(p[i + 2] * a / 255);
        }
    }
    return img;
}

ImagePtr TrimTransparent(const ImagePtr& img)
{
    if (!img || img->px.empty()) return img;
    const int w = static_cast<int>(img->w), h = static_cast<int>(img->h);
    int l = w, t = h, r = -1, b = -1;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            if (img->px[(static_cast<size_t>(y) * w + x) * 4 + 3] > 8) {
                l = std::min(l, x); r = std::max(r, x);
                t = std::min(t, y); b = std::max(b, y);
            }
    if (r < 0) return img;  // fully transparent; leave alone

    // Square box around the content, centred on it, clamped to the image.
    const int side = std::min(std::max(r - l + 1, b - t + 1), std::min(w, h));
    if (side >= std::min(w, h) - 1) return img;  // nothing worth trimming
    int x0 = std::clamp((l + r + 1) / 2 - side / 2, 0, w - side);
    int y0 = std::clamp((t + b + 1) / 2 - side / 2, 0, h - side);

    auto out = std::make_shared<Image>();
    out->w = out->h = side;
    out->px.resize(static_cast<size_t>(side) * side * 4);
    for (int y = 0; y < side; ++y)
        memcpy(&out->px[static_cast<size_t>(y) * side * 4], &img->px[(static_cast<size_t>(y0 + y) * w + x0) * 4],
               static_cast<size_t>(side) * 4);
    return out;
}

ID2D1Bitmap* BitmapCache::Get(ID2D1RenderTarget* rt, UINT generation, const ImagePtr& img, UINT w, UINT h,
                              bool cropSquare)
{
    if (!rt || !img || img->px.empty() || !w || !h) return nullptr;
    if (m_bmp && m_src == img && m_w == w && m_h == h && m_gen == generation && m_crop == cropSquare)
        return m_bmp.Get();

    m_bmp.Reset();
    auto* wic = gfx::WIC();
    ComPtr<IWICBitmap> wb;
    if (FAILED(wic->CreateBitmapFromMemory(img->w, img->h, GUID_WICPixelFormat32bppPBGRA, img->w * 4,
                                           static_cast<UINT>(img->px.size()), const_cast<BYTE*>(img->px.data()),
                                           &wb)))
        return nullptr;

    ComPtr<IWICBitmapSource> src = wb;
    UINT sw = img->w, sh = img->h;
    if (cropSquare && sw != sh) {
        const UINT d = std::min(sw, sh);
        WICRect rc{static_cast<INT>((sw - d) / 2), static_cast<INT>((sh - d) / 2), static_cast<INT>(d),
                   static_cast<INT>(d)};
        ComPtr<IWICBitmapClipper> clip;
        if (SUCCEEDED(wic->CreateBitmapClipper(&clip)) && SUCCEEDED(clip->Initialize(src.Get(), &rc))) {
            src = clip;
            sw = sh = d;
        }
    }
    if (sw != w || sh != h) {
        // Fant is the cleanest downscaler; cubic looks best when enlarging.
        const auto mode = (w < sw) ? WICBitmapInterpolationModeFant : WICBitmapInterpolationModeHighQualityCubic;
        ComPtr<IWICBitmapScaler> scaler;
        if (SUCCEEDED(wic->CreateBitmapScaler(&scaler)) && SUCCEEDED(scaler->Initialize(src.Get(), w, h, mode)))
            src = scaler;
    }
    if (FAILED(rt->CreateBitmapFromWicBitmap(src.Get(), nullptr, &m_bmp))) return nullptr;

    m_src = img;
    m_w = w;
    m_h = h;
    m_gen = generation;
    m_crop = cropSquare;
    return m_bmp.Get();
}

LayeredSurface::~LayeredSurface()
{
    m_rt.Reset();
    FreeDib();
    if (m_dc) DeleteDC(m_dc);
}

void LayeredSurface::FreeDib()
{
    if (m_bmp) {
        SelectObject(m_dc, m_old);
        DeleteObject(m_bmp);
        m_bmp = nullptr;
    }
}

ID2D1RenderTarget* LayeredSurface::Begin(int w, int h)
{
    w = std::max(1, w);
    h = std::max(1, h);
    if (!m_dc) m_dc = CreateCompatibleDC(nullptr);
    if (!m_dc) return nullptr;

    if (!m_bmp || w != m_w || h != m_h) {
        FreeDib();
        void* bits = nullptr;
        m_bmp = CreateDib(m_dc, w, h, &bits);
        if (!m_bmp) return nullptr;
        m_old = SelectObject(m_dc, m_bmp);
        m_w = w;
        m_h = h;
    }
    if (!m_rt) {
        m_rt = CreateDcTarget(m_software);
        if (!m_rt) return nullptr;
        ++m_gen;
    }
    RECT rc{0, 0, w, h};
    if (FAILED(m_rt->BindDC(m_dc, &rc))) return nullptr;
    m_rt->BeginDraw();
    m_rt->SetTransform(D2D1::Matrix3x2F::Identity());
    m_rt->Clear(D2D1::ColorF(0, 0, 0, 0));
    return m_rt.Get();
}

bool LayeredSurface::End(HWND hwnd, POINT screenPos, BYTE alpha)
{
    if (!m_rt) return false;
    const HRESULT hr = m_rt->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET) {
        m_rt.Reset();
        return false;
    }
    if (FAILED(hr)) return true;  // nothing sensible to retry

    BLENDFUNCTION bf{AC_SRC_OVER, 0, alpha, AC_SRC_ALPHA};
    POINT src{0, 0};
    SIZE size{m_w, m_h};
    UpdateLayeredWindow(hwnd, nullptr, &screenPos, &size, m_dc, &src, 0, &bf, ULW_ALPHA);
    return true;
}

HICON CreateAppIcon(int size)
{
    size = std::max(16, size);
    HDC dc = CreateCompatibleDC(nullptr);
    void* bits = nullptr;
    HBITMAP bmp = CreateDib(dc, size, size, &bits);
    if (!bmp) {
        DeleteDC(dc);
        return nullptr;
    }
    HGDIOBJ old = SelectObject(dc, bmp);

    if (auto rt = CreateDcTarget()) {
        RECT rc{0, 0, size, size};
        rt->BindDC(dc, &rc);
        rt->BeginDraw();
        rt->Clear(D2D1::ColorF(0, 0, 0, 0));
        const float s = static_cast<float>(size);
        ComPtr<ID2D1SolidColorBrush> br;
        rt->CreateSolidColorBrush(Rgba(0x0E0E12), &br);

        D2D1_ROUNDED_RECT pill{{s * 0.03f, s * 0.24f, s * 0.97f, s * 0.76f}, s * 0.26f, s * 0.26f};
        rt->FillRoundedRectangle(pill, br.Get());
        br->SetColor(Rgba(0xFFFFFF, 0.35f));
        rt->DrawRoundedRectangle(pill, br.Get(), std::max(1.f, s / 32.f));

        br->SetColor(Rgba(0x8B5CF6));
        rt->FillRoundedRectangle({{s * 0.12f, s * 0.35f, s * 0.34f, s * 0.65f}, s * 0.06f, s * 0.06f}, br.Get());
        br->SetColor(Rgba(0xFFFFFF, 0.95f));
        rt->FillRoundedRectangle({{s * 0.41f, s * 0.38f, s * 0.70f, s * 0.47f}, s * 0.03f, s * 0.03f}, br.Get());
        br->SetColor(Rgba(0xFFFFFF, 0.55f));
        rt->FillRoundedRectangle({{s * 0.41f, s * 0.53f, s * 0.61f, s * 0.61f}, s * 0.03f, s * 0.03f}, br.Get());
        br->SetColor(Rgba(0x1DB954));
        rt->FillEllipse(D2D1::Ellipse({s * 0.83f, s * 0.5f}, s * 0.065f, s * 0.065f), br.Get());
        rt->EndDraw();
    }
    GdiFlush();

    // Icons want straight (non-premultiplied) alpha.
    auto* p = static_cast<BYTE*>(bits);
    for (int i = 0; i < size * size; ++i, p += 4) {
        const UINT a = p[3];
        if (a && a < 255) {
            p[0] = static_cast<BYTE>(std::min(255u, p[0] * 255u / a));
            p[1] = static_cast<BYTE>(std::min(255u, p[1] * 255u / a));
            p[2] = static_cast<BYTE>(std::min(255u, p[2] * 255u / a));
        }
    }
    SelectObject(dc, old);

    std::vector<BYTE> maskBits(static_cast<size_t>((size + 15) / 16) * 2 * size, 0);
    HBITMAP mask = CreateBitmap(size, size, 1, 1, maskBits.data());
    ICONINFO ii{TRUE, 0, 0, mask, bmp};
    HICON icon = CreateIconIndirect(&ii);
    DeleteObject(mask);
    DeleteObject(bmp);
    DeleteDC(dc);
    return icon;
}
