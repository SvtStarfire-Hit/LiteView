#include "app.h"
#include "resource.h"

#include <windowsx.h>
#include <winreg.h>
#include <shlobj.h>
#include <shlwapi.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <thread>

namespace {

constexpr const wchar_t* kWindowClass = L"LiteViewMainWindow";
constexpr const wchar_t* kRegistryPath = L"Software\\LiteView";

struct ImageLoadPayload
{
    uint64_t generation = 0;
    std::wstring path;
    ImageLoadResult result;
    std::wstring error;
};

struct PrefetchPayload
{
    uint64_t serial = 0;
    std::wstring path;
    ImageLoadResult result;
    std::wstring error;
};

D2D1::Matrix3x2F MakeExifMatrix(int orientation, uint32_t w, uint32_t h)
{
    const float fw = static_cast<float>(w);
    const float fh = static_cast<float>(h);
    switch (orientation)
    {
    case 2: return D2D1::Matrix3x2F(-1.0f, 0.0f, 0.0f, 1.0f, fw, 0.0f);
    case 3: return D2D1::Matrix3x2F(-1.0f, 0.0f, 0.0f, -1.0f, fw, fh);
    case 4: return D2D1::Matrix3x2F(1.0f, 0.0f, 0.0f, -1.0f, 0.0f, fh);
    case 5: return D2D1::Matrix3x2F(0.0f, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f);
    case 6: return D2D1::Matrix3x2F(0.0f, 1.0f, -1.0f, 0.0f, fh, 0.0f);
    case 7: return D2D1::Matrix3x2F(0.0f, -1.0f, -1.0f, 0.0f, fh, fw);
    case 8: return D2D1::Matrix3x2F(0.0f, -1.0f, 1.0f, 0.0f, 0.0f, fw);
    default: return D2D1::Matrix3x2F::Identity();
    }
}

} // namespace

App::App(HINSTANCE hInstance, std::wstring initialPath)
    : hinst_(hInstance), initialPath_(std::move(initialPath))
{
    startupPlacement_.length = sizeof(startupPlacement_);
    savedPlacement_.length = sizeof(savedPlacement_);
}

App::~App()
{
    StopMedia();
    prefetchEntry_.reset();
    if (hwnd_ && IsWindow(hwnd_))
    {
        KillTimer(hwnd_, TimerToast);
        KillTimer(hwnd_, TimerTooltip);
        KillTimer(hwnd_, TimerSlideshow);
        KillTimer(hwnd_, TimerChrome);
        KillTimer(hwnd_, TimerMedia);
    }
    DestructUiResources();
}

bool App::Initialize()
{
    LoadSettings();

    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory), nullptr,
                                 reinterpret_cast<void**>(d2dFactory_.GetAddressOf()))))
    {
        return false;
    }
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                   reinterpret_cast<IUnknown**>(dwriteFactory_.GetAddressOf()))))
    {
        return false;
    }
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                __uuidof(IWICImagingFactory),
                                reinterpret_cast<void**>(wicFactory_.GetAddressOf()))))
    {
        return false;
    }

    cursorArrow_ = LoadCursorW(nullptr, IDC_ARROW);
    cursorHand_ = LoadCursorW(nullptr, IDC_HAND);
    cursorSizeAll_ = LoadCursorW(nullptr, IDC_SIZEALL);
    if (!cursorArrow_ || !cursorHand_ || !cursorSizeAll_)
    {
        return false;
    }

    if (!CreateMainWindow())
    {
        return false;
    }

    dpi_ = GetDpiForWindow(hwnd_);
    if (dpi_ == 0) dpi_ = 96;
    scale_ = static_cast<float>(dpi_) / 96.0f;
    toolbarHeight_ = S(46.0f);

    if (!CreateTextFormats())
    {
        return false;
    }

    ApplyDarkTitleBar();
    DragAcceptFiles(hwnd_, TRUE);
    ApplyStartupPlacement();

    if (!initialPath_.empty())
    {
        OpenInitialPath(initialPath_);
    }
    return true;
}

int App::Run()
{
    MSG msg{};
    while (true)
    {
        const BOOL result = GetMessageW(&msg, nullptr, 0, 0);
        if (result <= 0)
        {
            if (result < 0)
            {
                return 1;
            }
            break;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return static_cast<int>(msg.wParam);
}

bool App::CreateMainWindow()
{
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
    wc.lpfnWndProc = WindowProc;
    wc.hInstance = hinst_;
    wc.hIcon = LoadIconW(hinst_, MAKEINTRESOURCEW(IDI_APP_ICON));
    if (!wc.hIcon) wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    wc.hIconSm = static_cast<HICON>(LoadImageW(hinst_, MAKEINTRESOURCEW(IDI_APP_ICON), IMAGE_ICON,
                                               GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR));
    if (!wc.hIconSm) wc.hIconSm = wc.hIcon;
    wc.hCursor = cursorArrow_;
    wc.hbrBackground = nullptr;
    wc.lpszMenuName = nullptr;
    wc.lpszClassName = kWindowClass;

    if (!RegisterClassExW(&wc))
    {
        if (GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
        {
            return false;
        }
    }

    hwnd_ = CreateWindowExW(0, kWindowClass, L"LiteView", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                            CW_USEDEFAULT, CW_USEDEFAULT, 1180, 780, nullptr, nullptr, hinst_, this);
    return hwnd_ != nullptr;
}

void App::LoadSettings()
{
    startupPlacement_.length = sizeof(startupPlacement_);
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRegistryPath, 0, KEY_READ, &key) != ERROR_SUCCESS)
    {
        return;
    }

    WINDOWPLACEMENT wp{};
    wp.length = sizeof(wp);
    DWORD type = 0;
    DWORD size = sizeof(wp);
    if (RegQueryValueExW(key, L"WindowPlacement", nullptr, &type, reinterpret_cast<BYTE*>(&wp), &size) == ERROR_SUCCESS &&
        type == REG_BINARY && size == sizeof(wp) && wp.length == sizeof(wp))
    {
        startupPlacement_ = wp;
        hasStartupPlacement_ = true;
    }

    auto queryDword = [&](const wchar_t* name, DWORD fallback) -> DWORD {
        DWORD value = 0;
        DWORD valueType = 0;
        DWORD valueSize = sizeof(value);
        if (RegQueryValueExW(key, name, nullptr, &valueType, reinterpret_cast<BYTE*>(&value), &valueSize) == ERROR_SUCCESS &&
            valueType == REG_DWORD && valueSize == sizeof(value))
        {
            return value;
        }
        return fallback;
    };

    alwaysOnTop_ = queryDword(L"AlwaysOnTop", 0) != 0;
    infoVisible_ = queryDword(L"InfoVisible", 1) != 0;
    const DWORD interval = queryDword(L"SlideshowInterval", 3);
    if (interval == 2 || interval == 3 || interval == 5 || interval == 10)
    {
        slideshowIntervalSec_ = static_cast<int>(interval);
    }
    RegCloseKey(key);
}

void App::SaveSettings()
{
    if (!hwnd_ || !IsWindow(hwnd_))
    {
        return;
    }
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kRegistryPath, 0, nullptr, 0, KEY_WRITE, nullptr, &key, nullptr) != ERROR_SUCCESS)
    {
        return;
    }

    WINDOWPLACEMENT wp{};
    if (fullscreen_ && savedPlacement_.length == sizeof(WINDOWPLACEMENT))
    {
        wp = savedPlacement_;
    }
    else
    {
        wp.length = sizeof(wp);
        GetWindowPlacement(hwnd_, &wp);
    }
    wp.length = sizeof(wp);
    if (wp.showCmd == SW_SHOWMINIMIZED)
    {
        wp.showCmd = SW_SHOWNORMAL;
    }

    RegSetValueExW(key, L"WindowPlacement", 0, REG_BINARY, reinterpret_cast<const BYTE*>(&wp), sizeof(wp));
    DWORD value = alwaysOnTop_ ? 1 : 0;
    RegSetValueExW(key, L"AlwaysOnTop", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&value), sizeof(value));
    value = infoVisible_ ? 1 : 0;
    RegSetValueExW(key, L"InfoVisible", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&value), sizeof(value));
    value = static_cast<DWORD>(slideshowIntervalSec_);
    RegSetValueExW(key, L"SlideshowInterval", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&value), sizeof(value));
    RegCloseKey(key);
}

void App::ApplyDarkTitleBar()
{
    if (!hwnd_)
    {
        return;
    }
    BOOL dark = TRUE;
    DwmSetWindowAttribute(hwnd_, 20, &dark, sizeof(dark));
    DwmSetWindowAttribute(hwnd_, 19, &dark, sizeof(dark));
    const COLORREF caption = RGB(16, 17, 20);
    DwmSetWindowAttribute(hwnd_, 35, &caption, sizeof(caption));
    const COLORREF border = RGB(16, 17, 20);
    DwmSetWindowAttribute(hwnd_, 34, &border, sizeof(border));
}

void App::ApplyStartupPlacement()
{
    bool useSaved = false;
    if (hasStartupPlacement_)
    {
        const RECT& r = startupPlacement_.rcNormalPosition;
        if (r.right > r.left && r.bottom > r.top &&
            MonitorFromRect(&r, MONITOR_DEFAULTTONULL) != nullptr)
        {
            useSaved = true;
        }
    }

    if (useSaved)
    {
        startupPlacement_.length = sizeof(startupPlacement_);
        UINT show = startupPlacement_.showCmd;
        if (show == SW_SHOWMINIMIZED)
        {
            startupPlacement_.showCmd = SW_SHOWNORMAL;
            show = SW_SHOWNORMAL;
        }
        SetWindowPlacement(hwnd_, &startupPlacement_);
        ShowWindow(hwnd_, show == SW_SHOWMAXIMIZED ? SW_SHOWMAXIMIZED : SW_SHOW);
    }
    else
    {
        RECT work{};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
        const int workW = std::max(1, static_cast<int>(work.right - work.left));
        const int workH = std::max(1, static_cast<int>(work.bottom - work.top));
        int w = static_cast<int>(std::lround(1200.0f * scale_));
        int h = static_cast<int>(std::lround(820.0f * scale_));
        w = std::clamp(w, 640, workW);
        h = std::clamp(h, 420, workH);
        const int x = work.left + (workW - w) / 2;
        const int y = work.top + (workH - h) / 2;
        SetWindowPos(hwnd_, nullptr, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
        ShowWindow(hwnd_, SW_SHOW);
    }

    UpdateWindow(hwnd_);

    if (alwaysOnTop_)
    {
        SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
}

LRESULT CALLBACK App::WindowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    App* self = nullptr;
    if (msg == WM_NCCREATE)
    {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<App*>(cs->lpCreateParams);
        self->hwnd_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    else
    {
        self = reinterpret_cast<App*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }

    if (self)
    {
        return self->HandleMessage(msg, wParam, lParam);
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT App::HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg)
    {
    case WM_GETMINMAXINFO:
    {
        auto* info = reinterpret_cast<MINMAXINFO*>(lParam);
        if (!info)
        {
            return 0;
        }
        UINT dpi = hwnd_ ? GetDpiForWindow(hwnd_) : 0;
        if (!dpi)
        {
            dpi = dpi_ > 0 ? static_cast<UINT>(dpi_) : 96u;
        }
        LONG extraW = 0;
        LONG extraH = 0;
        RECT wr{};
        RECT cr{};
        if (hwnd_ && GetWindowRect(hwnd_, &wr) && GetClientRect(hwnd_, &cr))
        {
            extraW = std::max<LONG>(0, (wr.right - wr.left) - cr.right);
            extraH = std::max<LONG>(0, (wr.bottom - wr.top) - cr.bottom);
        }
        info->ptMinTrackSize.x = MulDiv(620, static_cast<int>(dpi), 96) + extraW;
        info->ptMinTrackSize.y = MulDiv(480, static_cast<int>(dpi), 96) + extraH;
        return 0;
    }
    case WM_NCCREATE:
        return TRUE;
    case WM_CREATE:
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
    {
        PAINTSTRUCT ps{};
        BeginPaint(hwnd_, &ps);
        Render();
        EndPaint(hwnd_, &ps);
        return 0;
    }
    case WM_SIZE:
    {
        if (wParam == SIZE_MINIMIZED)
        {
            return 0;
        }
        clientW_ = LOWORD(lParam);
        clientH_ = HIWORD(lParam);
        toolbarHeight_ = S(46.0f);
        if (renderTarget_ && clientW_ > 0 && clientH_ > 0)
        {
            renderTarget_->Resize(D2D1::SizeU(static_cast<UINT32>(clientW_), static_cast<UINT32>(clientH_)));
        }
        ComputeLayout();
        InvalidateRect(hwnd_, nullptr, FALSE);
        return 0;
    }
    case WM_DPICHANGED:
    {
        dpi_ = HIWORD(wParam);
        if (dpi_ == 0) dpi_ = 96;
        scale_ = static_cast<float>(dpi_) / 96.0f;
        CreateTextFormats();
        const RECT* suggested = reinterpret_cast<const RECT*>(lParam);
        if (fullscreen_)
        {
            MONITORINFO mi{};
            mi.cbSize = sizeof(mi);
            if (GetMonitorInfoW(MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST), &mi))
            {
                SetWindowPos(hwnd_, nullptr, mi.rcMonitor.left, mi.rcMonitor.top,
                             mi.rcMonitor.right - mi.rcMonitor.left, mi.rcMonitor.bottom - mi.rcMonitor.top,
                             SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
            }
        }
        else if (suggested && !IsZoomed(hwnd_) && !IsIconic(hwnd_))
        {
            SetWindowPos(hwnd_, nullptr, suggested->left, suggested->top,
                         suggested->right - suggested->left, suggested->bottom - suggested->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
        }
        toolbarHeight_ = S(46.0f);
        ComputeLayout();
        InvalidateRect(hwnd_, nullptr, FALSE);
        return 0;
    }
    case WM_TIMER:
    {
        switch (wParam)
        {
        case TimerMedia:
            OnMediaTimer();
            return 0;
        case TimerToast:
            if (NowSeconds() >= toastUntil_)
            {
                toastText_.clear();
                KillTimer(hwnd_, TimerToast);
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            else
            {
                const int remaining = static_cast<int>((toastUntil_ - NowSeconds()) * 1000.0) + 20;
                SetTimer(hwnd_, TimerToast, static_cast<UINT>(std::max(20, remaining)), nullptr);
            }
            return 0;
        case TimerTooltip:
            KillTimer(hwnd_, TimerTooltip);
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        case TimerSlideshow:
            OnSlideshowTimer();
            return 0;
        case TimerChrome:
            if (!fullscreen_ || !chromeVisible_)
            {
                KillTimer(hwnd_, TimerChrome);
                return 0;
            }
            if (overlay_ != OverlayKind::None || panning_ || progressDragging_)
            {
                chromeHideAt_ = NowSeconds() + 2.5;
                SetTimer(hwnd_, TimerChrome, 1000, nullptr);
                return 0;
            }
            if (NowSeconds() + 0.05 < chromeHideAt_)
            {
                const int remaining = static_cast<int>((chromeHideAt_ - NowSeconds()) * 1000.0) + 20;
                SetTimer(hwnd_, TimerChrome, static_cast<UINT>(std::max(50, remaining)), nullptr);
                return 0;
            }
            chromeVisible_ = false;
            hoverButton_ = ButtonId::None;
            HideTooltip();
            KillTimer(hwnd_, TimerChrome);
            {
                POINT p{};
                GetCursorPos(&p);
                RECT rc{};
                GetClientRect(hwnd_, &rc);
                ScreenToClient(hwnd_, &p);
                if (PtInRect(&rc, p))
                {
                    SetCursor(nullptr);
                }
            }
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        default:
            return 0;
        }
    }
    case WM_MOUSEMOVE:
    {
        const POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        if (!mouseTracking_)
        {
            TRACKMOUSEEVENT tme{};
            tme.cbSize = sizeof(tme);
            tme.dwFlags = TME_LEAVE;
            tme.hwndTrack = hwnd_;
            if (TrackMouseEvent(&tme))
            {
                mouseTracking_ = true;
            }
        }
        if (fullscreen_)
        {
            ShowChromeTemporarily();
        }
        if (panning_)
        {
            panX_ = panStartX_ + static_cast<double>(pt.x - panStartMouse_.x);
            panY_ = panStartY_ + static_cast<double>(pt.y - panStartMouse_.y);
            ComputeViewMetrics();
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }
        if (progressDragging_)
        {
            progressDragPos_ = ProgressTimeAtX(static_cast<float>(pt.x));
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }
        UpdateHover(pt);
        return 0;
    }
    case WM_MOUSELEAVE:
        mouseTracking_ = false;
        if (hoverButton_ != ButtonId::None)
        {
            hoverButton_ = ButtonId::None;
            HideTooltip();
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
        return 0;
    case WM_LBUTTONDOWN:
    {
        const POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        if (overlay_ != OverlayKind::None)
        {
            overlay_ = OverlayKind::None;
            HideTooltip();
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }
        if (fullscreen_ && !chromeVisible_)
        {
            ShowChromeTemporarily();
            return 0;
        }
        bool enabled = false;
        const ButtonId id = HitTestButton(pt, enabled);
        if (id != ButtonId::None)
        {
            if (enabled)
            {
                pressedButton_ = id;
                SetCapture(hwnd_);
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        }
        if (HitTestProgress(pt))
        {
            progressDragging_ = true;
            progressDragPos_ = ProgressTimeAtX(static_cast<float>(pt.x));
            SetCapture(hwnd_);
            HideTooltip();
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }
        if (HasDisplayableMedia())
        {
            ComputeViewMetrics();
            panning_ = true;
            panStartMouse_ = pt;
            panStartX_ = panX_;
            panStartY_ = panY_;
            SetCapture(hwnd_);
            HideTooltip();
        }
        return 0;
    }
    case WM_LBUTTONUP:
    {
        const POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        if (pressedButton_ != ButtonId::None)
        {
            const ButtonId id = pressedButton_;
            pressedButton_ = ButtonId::None;
            bool enabled = false;
            const ButtonId over = HitTestButton(pt, enabled);
            ReleaseCapture();
            if (over == id && enabled)
            {
                ExecuteButton(id);
            }
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }
        if (progressDragging_)
        {
            progressDragging_ = false;
            const double t = ProgressTimeAtX(static_cast<float>(pt.x));
            ReleaseCapture();
            SeekTo(t);
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }
        if (panning_)
        {
            panning_ = false;
            ReleaseCapture();
            UpdateHover(pt);
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }
        return 0;
    }
    case WM_LBUTTONDBLCLK:
    {
        const POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        if (overlay_ != OverlayKind::None)
        {
            overlay_ = OverlayKind::None;
            HideTooltip();
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }
        if (fullscreen_ && !chromeVisible_)
        {
            ShowChromeTemporarily();
            return 0;
        }
        bool enabled = false;
        const ButtonId id = HitTestButton(pt, enabled);
        if (id != ButtonId::None)
        {
            if (enabled)
            {
                pressedButton_ = id;
                SetCapture(hwnd_);
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        }
        if (HitTestProgress(pt))
        {
            progressDragging_ = true;
            progressDragPos_ = ProgressTimeAtX(static_cast<float>(pt.x));
            SetCapture(hwnd_);
            HideTooltip();
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }
        ToggleFullscreen();
        return 0;
    }
    case WM_RBUTTONUP:
    {
        if (overlay_ != OverlayKind::None)
        {
            overlay_ = OverlayKind::None;
            HideTooltip();
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }
        if (fullscreen_)
        {
            ShowChromeTemporarily();
        }
        POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        ClientToScreen(hwnd_, &pt);
        ShowContextMenu(pt);
        return 0;
    }
    case WM_CONTEXTMENU:
    {
        if (overlay_ != OverlayKind::None)
        {
            overlay_ = OverlayKind::None;
            HideTooltip();
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }
        POINT screen{};
        if (lParam == -1)
        {
            RECT rc{};
            GetWindowRect(hwnd_, &rc);
            screen.x = (rc.left + rc.right) / 2;
            screen.y = (rc.top + rc.bottom) / 2;
        }
        else
        {
            screen.x = GET_X_LPARAM(lParam);
            screen.y = GET_Y_LPARAM(lParam);
        }
        ShowContextMenu(screen);
        return 0;
    }
    case WM_MOUSEWHEEL:
    {
        if (overlay_ != OverlayKind::None)
        {
            return 0;
        }
        POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        ScreenToClient(hwnd_, &pt);
        if (fullscreen_)
        {
            ShowChromeTemporarily();
        }
        const short delta = GET_WHEEL_DELTA_WPARAM(wParam);
        if (delta == 0)
        {
            return 0;
        }
        if (GetKeyState(VK_CONTROL) & 0x8000)
        {
            if (HasDisplayableMedia())
            {
                ZoomAt(pt, delta > 0 ? 1.25 : 0.8);
            }
        }
        else
        {
            const int notches = delta > 0 ? 1 : -1;
            if (notches > 0) GoPrev(); else GoNext();
        }
        return 0;
    }
    case WM_SETCURSOR:
    {
        if (LOWORD(lParam) == HTCLIENT)
        {
            if (fullscreen_ && !chromeVisible_)
            {
                SetCursor(nullptr);
                return TRUE;
            }
            if (overlay_ != OverlayKind::None)
            {
                SetCursor(cursorArrow_);
                return TRUE;
            }
            POINT pt{};
            GetCursorPos(&pt);
            ScreenToClient(hwnd_, &pt);
            bool enabled = false;
            const ButtonId id = HitTestButton(pt, enabled);
            if ((id != ButtonId::None && enabled) || HitTestProgress(pt))
            {
                SetCursor(cursorHand_);
            }
            else if (panning_)
            {
                SetCursor(cursorSizeAll_);
            }
            else
            {
                SetCursor(cursorArrow_);
            }
            return TRUE;
        }
        return DefWindowProcW(hwnd_, msg, wParam, lParam);
    }
    case WM_CAPTURECHANGED:
        if (pressedButton_ != ButtonId::None || panning_ || progressDragging_)
        {
            pressedButton_ = ButtonId::None;
            panning_ = false;
            progressDragging_ = false;
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
        return 0;
    case WM_KEYDOWN:
    {
        if (overlay_ != OverlayKind::None)
        {
            overlay_ = OverlayKind::None;
            HideTooltip();
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }
        const bool repeat = (lParam & (1 << 30)) != 0;
        const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
        const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
        const bool alt = (GetKeyState(VK_MENU) & 0x8000) != 0;

        if (ctrl && !alt)
        {
            if (wParam == 'O')
            {
                if (!repeat) OpenFileDialog(shift);
                return 0;
            }
            if (wParam == 'C')
            {
                if (!repeat)
                {
                    if (shift) CopyFilePath(); else CopyImageToClipboard();
                }
                return 0;
            }
        }

        switch (wParam)
        {
        case VK_LEFT:
        case VK_PRIOR:
            GoPrev();
            return 0;
        case VK_RIGHT:
        case VK_NEXT:
            GoNext();
            return 0;
        case VK_HOME:
            GoFirst();
            return 0;
        case VK_END:
            GoLast();
            return 0;
        case VK_SPACE:
            if (!repeat)
            {
                if (IsVideoMode()) TogglePlay(); else ToggleSlideshow();
            }
            return 0;
        case 'S':
            if (!repeat) ToggleSlideshow();
            return 0;
        case 'F':
        case VK_F11:
            if (!repeat) ToggleFullscreen();
            return 0;
        case '0':
            SetFitMode();
            return 0;
        case '1':
            SetActualSize();
            return 0;
        case VK_OEM_PLUS:
        case VK_ADD:
            ZoomBy(1.25);
            return 0;
        case VK_OEM_MINUS:
        case VK_SUBTRACT:
            ZoomBy(0.8);
            return 0;
        case 'R':
            if (!repeat && IsImageMode()) Rotate(shift ? -1 : 1);
            return 0;
        case 'H':
            if (!repeat && IsImageMode()) Flip(!shift);
            return 0;
        case 'T':
            if (!repeat) ToggleAlwaysOnTop();
            return 0;
        case 'I':
            if (!repeat) ToggleInfo();
            return 0;
        case 'L':
            if (!repeat) ToggleLoop();
            return 0;
        case 'E':
            if (!repeat) RevealInExplorer();
            return 0;
        case VK_DELETE:
            if (!repeat) DeleteCurrent();
            return 0;
        case VK_ESCAPE:
            if (fullscreen_)
            {
                ToggleFullscreen();
            }
            else if (slideshowActive_)
            {
                StopSlideshow();
            }
            else if (!fitMode_)
            {
                SetFitMode();
            }
            return 0;
        case VK_F1:
            if (!repeat)
            {
                overlay_ = OverlayKind::Help;
                HideTooltip();
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        case VK_OEM_2:
            if (shift && !repeat)
            {
                overlay_ = OverlayKind::Help;
                HideTooltip();
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        default:
            break;
        }
        return DefWindowProcW(hwnd_, msg, wParam, lParam);
    }
    case WM_SYSKEYDOWN:
    {
        if (wParam == VK_RETURN && (lParam & (1 << 29)))
        {
            if ((lParam & (1 << 30)) == 0)
            {
                ToggleFullscreen();
            }
            return 0;
        }
        return DefWindowProcW(hwnd_, msg, wParam, lParam);
    }
    case WM_DROPFILES:
    {
        HDROP drop = reinterpret_cast<HDROP>(wParam);
        const UINT count = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
        std::vector<std::wstring> paths;
        paths.reserve(count);
        for (UINT i = 0; i < count; ++i)
        {
            const UINT len = DragQueryFileW(drop, i, nullptr, 0);
            if (len == 0) continue;
            std::vector<wchar_t> buf(static_cast<size_t>(len) + 1, L'\0');
            DragQueryFileW(drop, i, buf.data(), len + 1);
            paths.emplace_back(buf.data());
        }
        DragFinish(drop);
        OpenDroppedPaths(paths);
        return 0;
    }
    case WM_APP_LOAD_DONE:
        HandleImageLoadDone(wParam, lParam);
        return 0;
    case WM_APP_LOAD_FAILED:
        HandleImageLoadFailed(wParam, lParam);
        return 0;
    case WM_APP_PREFETCH_DONE:
        HandlePrefetchDone(wParam, lParam);
        return 0;
    case WM_CLOSE:
        SaveSettings();
        DestroyWindow(hwnd_);
        return 0;
    case WM_DESTROY:
        KillTimer(hwnd_, TimerMedia);
        KillTimer(hwnd_, TimerToast);
        KillTimer(hwnd_, TimerTooltip);
        KillTimer(hwnd_, TimerSlideshow);
        KillTimer(hwnd_, TimerChrome);
        StopMedia();
        prefetchEntry_.reset();
        ++prefetchSerial_;
        ++loadGeneration_;
        PostQuitMessage(0);
        return 0;
    default:
        return DefWindowProcW(hwnd_, msg, wParam, lParam);
    }
}

// ---------------------------------------------------------------------------
// File utilities
// ---------------------------------------------------------------------------

std::wstring App::MakeFullPath(const std::wstring& path)
{
    if (path.empty())
    {
        return path;
    }
    std::error_code ec;
    std::filesystem::path p(path);
    const std::filesystem::path absolute = std::filesystem::absolute(p, ec);
    if (ec)
    {
        return path;
    }
    return absolute.lexically_normal().wstring();
}

bool App::SamePath(const std::wstring& a, const std::wstring& b)
{
    return _wcsicmp(a.c_str(), b.c_str()) == 0;
}

bool App::FileExists(const std::wstring& path)
{
    return !path.empty() && GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}

uint64_t App::FileSizeOf(const std::wstring& path)
{
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data))
    {
        return 0;
    }
    return (static_cast<uint64_t>(data.nFileSizeHigh) << 32) | data.nFileSizeLow;
}

bool App::IsImageFile(const std::wstring& path) const
{
    const std::wstring ext = ExtensionOf(path);
    return IsSupportedExtension(ext) && !IsVideoExtension(ext);
}

bool App::IsSupportedCurrent() const
{
    return !currentPath_.empty() && IsSupportedFile(currentPath_);
}

void App::UpdateTitle()
{
    if (!hwnd_)
    {
        return;
    }
    if (currentPath_.empty())
    {
        SetWindowTextW(hwnd_, L"LiteView");
    }
    else
    {
        const std::wstring title = FileNameOf(currentPath_) + L" - LiteView";
        SetWindowTextW(hwnd_, title.c_str());
    }
}

// ---------------------------------------------------------------------------
// Loading
// ---------------------------------------------------------------------------

void App::OpenFileByIndex(size_t index, bool fromSlideshow)
{
    if (files_.empty())
    {
        return;
    }
    if (index >= files_.size())
    {
        index %= files_.size();
    }
    if (!fromSlideshow)
    {
        StopSlideshow();
    }

    currentIndex_ = index;
    currentPath_ = files_[index];
    const uint64_t generation = ++loadGeneration_;
    ++prefetchSerial_;

    ImageLoadResult cached;
    const bool hasCached = TakePrefetched(currentPath_, cached);
    prefetchEntry_.reset();

    StopMedia();
    errorText_.clear();
    loading_ = true;
    ResetViewTransform();
    UpdateTitle();
    ComputeLayout();
    InvalidateRect(hwnd_, nullptr, FALSE);

    LogLine(L"OpenFile idx=%zu/%zu path=%s cached=%d", currentIndex_, files_.size(), currentPath_.c_str(),
            hasCached ? 1 : 0);

    if (IsVideoExtension(ExtensionOf(currentPath_)))
    {
        kind_ = MediaKind::Video;
        loading_ = true;
        video_ = std::make_unique<VideoPlayer>(currentPath_);
        video_->SetLoop(videoLoop_);
        video_->Start();
        UpdateMediaTimer();
        if (slideshowActive_ && fromSlideshow)
        {
            SetTimer(hwnd_, TimerSlideshow, static_cast<UINT>(slideshowIntervalSec_) * 1000u, nullptr);
        }
        return;
    }

    if (hasCached)
    {
        ApplyImageResult(std::move(cached));
        if (slideshowActive_ && fromSlideshow)
        {
            SetTimer(hwnd_, TimerSlideshow, static_cast<UINT>(slideshowIntervalSec_) * 1000u, nullptr);
        }
        return;
    }

    StartImageLoad(currentPath_, generation);
    if (slideshowActive_ && fromSlideshow)
    {
        SetTimer(hwnd_, TimerSlideshow, static_cast<UINT>(slideshowIntervalSec_) * 1000u, nullptr);
    }
}

void App::StartImageLoad(const std::wstring& path, uint64_t generation)
{
    HWND hwnd = hwnd_;
    std::thread([hwnd, path, generation]() {
        auto* payload = new ImageLoadPayload();
        payload->generation = generation;
        payload->path = path;
        if (!DecodeImageFirstFrame(path, payload->result, payload->error))
        {
            if (payload->error.empty())
            {
                payload->error = L"无法解码该文件";
            }
        }
        const bool ok = payload->error.empty();
        const UINT msg = ok ? WM_APP_LOAD_DONE : WM_APP_LOAD_FAILED;
        if (!PostPayload(hwnd, msg, static_cast<WPARAM>(generation), payload))
        {
            delete payload;
        }
    }).detach();
}

void App::HandleImageLoadDone(WPARAM generation, LPARAM payloadPtr)
{
    std::unique_ptr<ImageLoadPayload> payload(reinterpret_cast<ImageLoadPayload*>(payloadPtr));
    if (!payload)
    {
        return;
    }
    if (static_cast<uint64_t>(generation) != loadGeneration_)
    {
        return;
    }
    if (!SamePath(payload->path, currentPath_))
    {
        return;
    }
    ApplyImageResult(std::move(payload->result));
}

void App::HandleImageLoadFailed(WPARAM generation, LPARAM payloadPtr)
{
    std::unique_ptr<ImageLoadPayload> payload(reinterpret_cast<ImageLoadPayload*>(payloadPtr));
    if (!payload)
    {
        return;
    }
    if (static_cast<uint64_t>(generation) != loadGeneration_)
    {
        return;
    }
    if (!SamePath(payload->path, currentPath_))
    {
        return;
    }
    LogLine(L"Load failed path=%s error=%s", payload->path.c_str(), payload->error.c_str());
    kind_ = MediaKind::None;
    loading_ = false;
    errorText_ = payload->error.empty() ? L"无法解码该文件" : payload->error;
    UpdateMediaTimer();
    ComputeLayout();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void App::ApplyImageResult(ImageLoadResult&& result)
{
    StopMedia();
    kind_ = MediaKind::Image;
    loading_ = false;
    errorText_.clear();
    meta_ = std::move(result.meta);
    imageFrame_ = std::move(result.firstFrame);
    if (imageFrame_.width <= 0 || imageFrame_.height <= 0)
    {
        kind_ = MediaKind::None;
        loading_ = false;
        errorText_ = L"图片数据为空";
        ComputeLayout();
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }

    sourceW_ = imageFrame_.width;
    sourceH_ = imageFrame_.height;
    DisplayedSizeForOrientation(meta_.exifOrientation, static_cast<uint32_t>(sourceW_), static_cast<uint32_t>(sourceH_),
                                displayW_, displayH_);
    if (displayW_ == 0 || displayH_ == 0)
    {
        displayW_ = static_cast<uint32_t>(sourceW_);
        displayH_ = static_cast<uint32_t>(sourceH_);
    }
    displayMatrix_ = MakeExifMatrix(meta_.exifOrientation, static_cast<uint32_t>(sourceW_), static_cast<uint32_t>(sourceH_));
    fitMode_ = true;
    zoom_ = 1.0;
    panX_ = 0.0;
    panY_ = 0.0;
    effectiveZoom_ = 1.0;
    bitmapDirty_ = true;

    if (meta_.animated && meta_.frameCount > 1)
    {
        animation_ = std::make_unique<AnimationStream>(currentPath_);
        animation_->Start();
        animNextDue_ = NowSeconds() + std::max(1, meta_.firstDelayMs) / 1000.0;
        animErrorShown_ = false;
        LogLine(L"Image loaded animated path=%s frames=%d", currentPath_.c_str(), meta_.frameCount);
    }
    else
    {
        LogLine(L"Image loaded path=%s %dx%d format=%s", currentPath_.c_str(), sourceW_, sourceH_, meta_.format.c_str());
    }

    UpdateMediaTimer();
    ComputeLayout();
    InvalidateRect(hwnd_, nullptr, FALSE);
    SchedulePrefetch();
}

bool App::TakePrefetched(const std::wstring& path, ImageLoadResult& out)
{
    if (prefetchEntry_ && SamePath(prefetchEntry_->path, path))
    {
        out = std::move(prefetchEntry_->result);
        prefetchEntry_.reset();
        return true;
    }
    return false;
}

void App::SchedulePrefetch()
{
    if (!IsImageMode() || meta_.animated || files_.size() < 2)
    {
        return;
    }
    const size_t next = (currentIndex_ + 1) % files_.size();
    if (next == currentIndex_)
    {
        return;
    }
    const std::wstring nextPath = files_[next];
    if (IsVideoExtension(ExtensionOf(nextPath)) || !FileExists(nextPath))
    {
        return;
    }
    if (FileSizeOf(nextPath) > 80ull * 1024 * 1024)
    {
        return;
    }

    const uint64_t serial = ++prefetchSerial_;
    prefetchEntry_.reset();
    HWND hwnd = hwnd_;
    LogLine(L"Prefetch start path=%s serial=%llu", nextPath.c_str(), static_cast<unsigned long long>(serial));
    std::thread([hwnd, nextPath, serial]() {
        auto* payload = new PrefetchPayload();
        payload->serial = serial;
        payload->path = nextPath;
        if (!DecodeImageFirstFrame(nextPath, payload->result, payload->error))
        {
            if (payload->error.empty()) payload->error = L"无法解码该文件";
        }
        if (!PostPayload(hwnd, WM_APP_PREFETCH_DONE, static_cast<WPARAM>(serial), payload))
        {
            delete payload;
        }
    }).detach();
}

void App::HandlePrefetchDone(WPARAM serial, LPARAM payloadPtr)
{
    std::unique_ptr<PrefetchPayload> payload(reinterpret_cast<PrefetchPayload*>(payloadPtr));
    if (!payload)
    {
        return;
    }
    if (static_cast<uint64_t>(serial) != prefetchSerial_)
    {
        return;
    }
    if (!payload->error.empty())
    {
        LogLine(L"Prefetch failed path=%s error=%s", payload->path.c_str(), payload->error.c_str());
        return;
    }
    auto entry = std::make_unique<PrefetchEntry>();
    entry->path = std::move(payload->path);
    entry->result = std::move(payload->result);
    prefetchEntry_ = std::move(entry);
    LogLine(L"Prefetch ready path=%s", prefetchEntry_->path.c_str());
}

void App::StopMedia()
{
    if (animation_)
    {
        animation_->Stop();
        animation_.reset();
    }
    if (video_)
    {
        video_->Stop();
        video_.reset();
    }
    videoFrame_.reset();
    imageFrame_ = FrameBuffer{};
    meta_ = ImageMeta{};
    videoState_ = VideoState{};
    kind_ = MediaKind::None;
    loading_ = false;
    animNextDue_ = 0.0;
    animErrorShown_ = false;
    progressDragging_ = false;
    progressDragPos_ = 0.0;
    sourceW_ = 0;
    sourceH_ = 0;
    displayW_ = 0;
    displayH_ = 0;
    displayMatrix_ = D2D1::Matrix3x2F::Identity();
    imageBitmap_.Reset();
    bitmapDirty_ = true;
    bitmapW_ = 0;
    bitmapH_ = 0;
    UpdateMediaTimer();
}

void App::ResetViewTransform()
{
    fitMode_ = true;
    zoom_ = 1.0;
    panX_ = 0.0;
    panY_ = 0.0;
    effectiveZoom_ = 1.0;
    displayMatrix_ = D2D1::Matrix3x2F::Identity();
}

void App::UpdateMediaTimer()
{
    if (!hwnd_ || !IsWindow(hwnd_))
    {
        return;
    }
    if (video_)
    {
        SetTimer(hwnd_, TimerMedia, 16, nullptr);
    }
    else if (animation_)
    {
        SetTimer(hwnd_, TimerMedia, 10, nullptr);
    }
    else
    {
        KillTimer(hwnd_, TimerMedia);
    }
}

void App::OnMediaTimer()
{
    if (animation_ && !video_)
    {
        const double now = NowSeconds();
        if (now >= animNextDue_)
        {
            FrameBuffer next;
            if (animation_->TryPop(next))
            {
                imageFrame_ = std::move(next);
                animNextDue_ = now + std::max(1, imageFrame_.delayMs) / 1000.0;
                bitmapDirty_ = true;
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            if (animation_->HasError())
            {
                const std::wstring err = animation_->ErrorText();
                animation_->Stop();
                animation_.reset();
                UpdateMediaTimer();
                if (!animErrorShown_)
                {
                    animErrorShown_ = true;
                    ShowToast(L"动画播放中断：" + (err.empty() ? std::wstring(L"解码失败") : err), 3000);
                }
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
        }
        return;
    }

    if (!video_)
    {
        return;
    }

    VideoState state;
    video_->GetState(state);
    const VideoState previous = videoState_;
    videoState_ = state;

    if (!state.error.empty())
    {
        LogLine(L"Video error: %s", state.error.c_str());
        errorText_ = state.error;
        StopMedia();
        UpdateTitle();
        ComputeLayout();
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }

    bool newFrame = false;
    std::shared_ptr<const VideoFrame> frame;
    while (video_ && video_->TryPopFrame(frame))
    {
        if (frame)
        {
            videoFrame_ = frame;
            newFrame = true;
        }
    }

    if (newFrame && videoFrame_)
    {
        if (sourceW_ != videoFrame_->width || sourceH_ != videoFrame_->height)
        {
            sourceW_ = videoFrame_->width;
            sourceH_ = videoFrame_->height;
            displayW_ = static_cast<uint32_t>(sourceW_);
            displayH_ = static_cast<uint32_t>(sourceH_);
            displayMatrix_ = D2D1::Matrix3x2F::Identity();
        }
        loading_ = false;
        bitmapDirty_ = true;
    }

    const bool stateChanged =
        previous.ready != state.ready || previous.playing != state.playing || previous.ended != state.ended ||
        previous.hasAudio != state.hasAudio || previous.hasAudioStream != state.hasAudioStream ||
        previous.duration != state.duration || previous.width != state.width || previous.height != state.height ||
        previous.loop != state.loop;

    if (stateChanged)
    {
        ComputeLayout();
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
    else if (newFrame || state.playing)
    {
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void App::OnSlideshowTimer()
{
    if (!slideshowActive_)
    {
        return;
    }
    if (files_.empty())
    {
        StopSlideshow();
        return;
    }
    const size_t next = FindNextImageIndex();
    if (next >= files_.size())
    {
        StopSlideshow();
        return;
    }
    if (next == currentIndex_)
    {
        return;
    }
    OpenFileByIndex(next, true);
}
