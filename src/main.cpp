#include "App.h"
#include "Graphics.h"

#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "dwrite.lib")
#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "shcore.lib")
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "windowsapp.lib")
#pragma comment(lib, "version.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "mmdevapi.lib")

// Common Controls v6 (modern look + TaskDialog).
#pragma comment(linker, "\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' " \
                        "version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

int APIENTRY wWinMain(_In_ HINSTANCE inst, _In_opt_ HINSTANCE, _In_ LPWSTR cmdLine, _In_ int)
{
    // Per-monitor DPI awareness: every window renders at the native pixel density
    // of the display it is on, so nothing is bitmap-stretched by Windows.
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    HANDLE mutex = CreateMutexW(nullptr, TRUE, L"Local\\DynamicIsland.SingleInstance");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        if (HWND host = FindWindowW(L"DynamicIsland.Host", nullptr)) {
            DWORD pid = 0;
            GetWindowThreadProcessId(host, &pid);
            AllowSetForegroundWindow(pid);
            PostMessageW(host, WM_APP_SHOWPANEL, 0, 0);
        }
        if (mutex) CloseHandle(mutex);
        return 0;
    }

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_STANDARD_CLASSES | ICC_BAR_CLASSES};
    InitCommonControlsEx(&icc);

    int result = 1;
    if (gfx::Init()) {
        const bool startInTray = cmdLine && wcsstr(cmdLine, L"--tray");
        result = App::Get().Run(inst, startInTray);
    } else {
        MessageBoxW(nullptr, L"Couldn't initialise Direct2D.", L"Dynamic Island", MB_ICONERROR);
    }
    gfx::Shutdown();
    CoUninitialize();
    if (mutex) CloseHandle(mutex);
    return result;
}
