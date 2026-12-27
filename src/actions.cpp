#include "app.h"
#include "resource.h"

#include <windowsx.h>
#include <objbase.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <shlwapi.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>

namespace {

bool IsDirectoryPath(const std::wstring& path)
{
    const DWORD attr = GetFileAttributesW(path.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

bool PointInRect(const D2D1_RECT_F& rect, POINT pt)
{
    return pt.x >= rect.left && pt.x < rect.right && pt.y >= rect.top && pt.y < rect.bottom;
}

bool OpenClipboardRetry(HWND hwnd)
{
    for (int i = 0; i < 6; ++i)
    {
        if (OpenClipboard(hwnd))
        {
            return true;
        }
        Sleep(12);
    }
    return false;
}

bool SetClipboardText(HWND hwnd, const std::wstring& text)
{
    if (!OpenClipboardRetry(hwnd))
    {
        return false;
    }
    if (!EmptyClipboard())
    {
        CloseClipboard();
        return false;
    }
    const size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!mem)
    {
        CloseClipboard();
        return false;
    }
    void* data = GlobalLock(mem);
    if (!data)
    {
        GlobalFree(mem);
        CloseClipboard();
        return false;
    }
    std::memcpy(data, text.c_str(), bytes);
    GlobalUnlock(mem);
    if (!SetClipboardData(CF_UNICODETEXT, mem))
    {
        GlobalFree(mem);
        CloseClipboard();
        return false;
    }
    CloseClipboard();
    return true;
}

bool SetClipboardImage(HWND hwnd, const FrameBuffer& frame)
{
    if (frame.width <= 0 || frame.height <= 0)
    {
        return false;
    }
    const size_t pixelCount = static_cast<size_t>(frame.width) * static_cast<size_t>(frame.height);
    if (pixelCount > (static_cast<size_t>(-1) - sizeof(BITMAPV5HEADER)) / 4)
    {
        return false;
    }
    if (frame.pixels.size() < pixelCount * 4)
    {
        return false;
    }
    if (!OpenClipboardRetry(hwnd))
    {
        return false;
    }
    if (!EmptyClipboard())
    {
        CloseClipboard();
        return false;
    }

    const size_t imageBytes = pixelCount * 4;
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, sizeof(BITMAPV5HEADER) + imageBytes);
    if (!mem)
    {
        CloseClipboard();
        return false;
    }
    auto* base = static_cast<uint8_t*>(GlobalLock(mem));
    if (!base)
    {
        GlobalFree(mem);
        CloseClipboard();
        return false;
    }

    auto* header = reinterpret_cast<BITMAPV5HEADER*>(base);
    std::memset(header, 0, sizeof(BITMAPV5HEADER));
    header->bV5Size = sizeof(BITMAPV5HEADER);
    header->bV5Width = frame.width;
    header->bV5Height = -frame.height;
    header->bV5Planes = 1;
    header->bV5BitCount = 32;
    header->bV5Compression = BI_BITFIELDS;
    header->bV5SizeImage = static_cast<DWORD>(imageBytes);
    header->bV5RedMask = 0x00FF0000;
    header->bV5GreenMask = 0x0000FF00;
    header->bV5BlueMask = 0x000000FF;
    header->bV5AlphaMask = 0xFF000000;
    header->bV5CSType = LCS_sRGB;
    header->bV5Intent = LCS_GM_IMAGES;

    uint8_t* dst = base + sizeof(BITMAPV5HEADER);
    const uint8_t* src = frame.pixels.data();
    for (size_t i = 0; i < pixelCount; ++i)
    {
        uint8_t b = src[i * 4 + 0];
        uint8_t g = src[i * 4 + 1];
        uint8_t r = src[i * 4 + 2];
        const uint8_t a = src[i * 4 + 3];
        if (a != 0 && a != 255)
        {
            const unsigned int alpha = a;
            r = static_cast<uint8_t>(std::min<unsigned int>(255, (static_cast<unsigned int>(r) * 255u) / alpha));
            g = static_cast<uint8_t>(std::min<unsigned int>(255, (static_cast<unsigned int>(g) * 255u) / alpha));
            b = static_cast<uint8_t>(std::min<unsigned int>(255, (static_cast<unsigned int>(b) * 255u) / alpha));
        }
        dst[i * 4 + 0] = b;
        dst[i * 4 + 1] = g;
        dst[i * 4 + 2] = r;
        dst[i * 4 + 3] = a;
    }
    GlobalUnlock(mem);

    if (!SetClipboardData(CF_DIBV5, mem))
    {
        GlobalFree(mem);
        CloseClipboard();
        return false;
    }
    CloseClipboard();
    return true;
}

FrameBuffer FlipHorizontalFrame(const FrameBuffer& src)
{
    FrameBuffer dst;
    dst.width = src.width;
    dst.height = src.height;
    dst.delayMs = src.delayMs;
    dst.pixels.resize(static_cast<size_t>(src.width) * static_cast<size_t>(src.height) * 4);
    const size_t rowBytes = static_cast<size_t>(src.width) * 4;
    for (int y = 0; y < src.height; ++y)
    {
        const uint8_t* inRow = src.pixels.data() + static_cast<size_t>(y) * rowBytes;
        uint8_t* outRow = dst.pixels.data() + static_cast<size_t>(y) * rowBytes;
        for (int x = 0; x < src.width; ++x)
        {
            std::memcpy(outRow + static_cast<size_t>(x) * 4,
                        inRow + static_cast<size_t>(src.width - 1 - x) * 4, 4);
        }
    }
    return dst;
}

FrameBuffer FlipVerticalFrame(const FrameBuffer& src)
{
    FrameBuffer dst;
    dst.width = src.width;
    dst.height = src.height;
    dst.delayMs = src.delayMs;
    dst.pixels.resize(static_cast<size_t>(src.width) * static_cast<size_t>(src.height) * 4);
    const size_t rowBytes = static_cast<size_t>(src.width) * 4;
    for (int y = 0; y < src.height; ++y)
    {
        std::memcpy(dst.pixels.data() + static_cast<size_t>(y) * rowBytes,
                    src.pixels.data() + static_cast<size_t>(src.height - 1 - y) * rowBytes, rowBytes);
    }
    return dst;
}

FrameBuffer RotateCWFrame(const FrameBuffer& src)
{
    FrameBuffer dst;
    dst.width = src.height;
    dst.height = src.width;
    dst.delayMs = src.delayMs;
    dst.pixels.resize(static_cast<size_t>(src.width) * static_cast<size_t>(src.height) * 4);
    const size_t srcRow = static_cast<size_t>(src.width) * 4;
    const size_t dstRow = static_cast<size_t>(dst.width) * 4;
    for (int y = 0; y < src.height; ++y)
    {
        const uint8_t* inRow = src.pixels.data() + static_cast<size_t>(y) * srcRow;
        for (int x = 0; x < src.width; ++x)
        {
            const int nx = src.height - 1 - y;
            const int ny = x;
            std::memcpy(dst.pixels.data() + static_cast<size_t>(ny) * dstRow + static_cast<size_t>(nx) * 4,
                        inRow + static_cast<size_t>(x) * 4, 4);
        }
    }
    return dst;
}

FrameBuffer RotateCCWFrame(const FrameBuffer& src)
{
    FrameBuffer dst;
    dst.width = src.height;
    dst.height = src.width;
    dst.delayMs = src.delayMs;
    dst.pixels.resize(static_cast<size_t>(src.width) * static_cast<size_t>(src.height) * 4);
    const size_t srcRow = static_cast<size_t>(src.width) * 4;
    const size_t dstRow = static_cast<size_t>(dst.width) * 4;
    for (int y = 0; y < src.height; ++y)
    {
        const uint8_t* inRow = src.pixels.data() + static_cast<size_t>(y) * srcRow;
        for (int x = 0; x < src.width; ++x)
        {
            const int nx = y;
            const int ny = src.width - 1 - x;
            std::memcpy(dst.pixels.data() + static_cast<size_t>(ny) * dstRow + static_cast<size_t>(nx) * 4,
                        inRow + static_cast<size_t>(x) * 4, 4);
        }
    }
    return dst;
}

} // namespace

// ---------------------------------------------------------------------------
// Opening / file selection
// ---------------------------------------------------------------------------

void App::OpenInitialPath(const std::wstring& path)
{
    std::wstring full = MakeFullPath(path);
    if (full.empty())
    {
        return;
    }
    if (IsDirectoryPath(full))
    {
        OpenFolderPath(full);
        return;
    }
    if (!FileExists(full))
    {
        files_.clear();
        currentIndex_ = 0;
        currentPath_ = full;
        ++loadGeneration_;
        ++prefetchSerial_;
        prefetchEntry_.reset();
        StopMedia();
        errorText_ = L"文件不存在或无法访问";
        loading_ = false;
        UpdateTitle();
        ComputeLayout();
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }
    if (!IsSupportedFile(full))
    {
        files_.clear();
        currentIndex_ = 0;
        currentPath_ = full;
        ++loadGeneration_;
        ++prefetchSerial_;
        prefetchEntry_.reset();
        StopMedia();
        errorText_ = L"不支持的文件格式";
        loading_ = false;
        UpdateTitle();
        ComputeLayout();
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }
    OpenSinglePath(full);
}

void App::OpenDroppedPaths(const std::vector<std::wstring>& paths)
{
    if (paths.empty())
    {
        return;
    }
    for (const std::wstring& path : paths)
    {
        const std::wstring full = MakeFullPath(path);
        if (IsDirectoryPath(full))
        {
            OpenFolderPath(full);
            return;
        }
    }

    std::vector<std::wstring> supported;
    supported.reserve(paths.size());
    for (const std::wstring& path : paths)
    {
        const std::wstring full = MakeFullPath(path);
        if (FileExists(full) && IsSupportedFile(full))
        {
            supported.push_back(full);
        }
    }
    if (supported.empty())
    {
        ShowToast(L"不支持的文件格式", 2200);
        return;
    }
    if (supported.size() == 1)
    {
        OpenSinglePath(supported[0]);
        return;
    }
    files_ = std::move(supported);
    currentIndex_ = 0;
    StopSlideshow();
    OpenFileByIndex(0);
}

void App::OpenSinglePath(const std::wstring& fullPath)
{
    const std::wstring full = MakeFullPath(fullPath);
    if (full.empty())
    {
        return;
    }
    if (!FileExists(full))
    {
        ShowToast(L"文件不存在或无法访问", 2200);
        return;
    }
    if (!IsSupportedFile(full))
    {
        ShowToast(L"不支持的文件格式", 2200);
        return;
    }

    const std::wstring dir = ParentDirectory(full);
    if (!dir.empty() && IsDirectoryPath(dir))
    {
        FillFilesFromDirectory(dir);
    }
    if (files_.empty())
    {
        files_.push_back(full);
    }

    auto it = std::find_if(files_.begin(), files_.end(), [&](const std::wstring& p) { return SamePath(p, full); });
    if (it == files_.end())
    {
        files_.clear();
        files_.push_back(full);
        it = files_.begin();
    }
    OpenFileByIndex(static_cast<size_t>(it - files_.begin()));
}

bool App::FillFilesFromDirectory(const std::wstring& directory)
{
    std::wstring base = directory;
    while (base.size() > 3 && (base.back() == L'\\' || base.back() == L'/'))
    {
        base.pop_back();
    }
    if (base.empty())
    {
        return false;
    }

    std::wstring pattern = base;
    if (pattern.back() != L'\\' && pattern.back() != L'/')
    {
        pattern.push_back(L'\\');
    }
    pattern.push_back(L'*');

    WIN32_FIND_DATAW data{};
    HANDLE find = FindFirstFileW(pattern.c_str(), &data);
    if (find == INVALID_HANDLE_VALUE)
    {
        return false;
    }

    std::vector<std::wstring> found;
    do
    {
        if ((data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0)
        {
            continue;
        }
        const std::wstring name = data.cFileName;
        if (!IsSupportedFile(name))
        {
            continue;
        }
        std::wstring full = MakeFullPath(base + L"\\" + name);
        if (!full.empty())
        {
            found.push_back(std::move(full));
        }
    } while (FindNextFileW(find, &data));
    FindClose(find);

    if (found.empty())
    {
        return false;
    }
    std::sort(found.begin(), found.end(), [](const std::wstring& a, const std::wstring& b) {
        return _wcsicmp(a.c_str(), b.c_str()) < 0;
    });
    files_.swap(found);
    return true;
}

void App::OpenFolderPath(const std::wstring& directory)
{
    const std::wstring full = MakeFullPath(directory);
    if (full.empty() || !IsDirectoryPath(full))
    {
        return;
    }
    StopSlideshow();
    if (FillFilesFromDirectory(full))
    {
        OpenFileByIndex(0);
        return;
    }

    files_.clear();
    currentIndex_ = 0;
    currentPath_.clear();
    ++loadGeneration_;
    ++prefetchSerial_;
    prefetchEntry_.reset();
    StopMedia();
    errorText_.clear();
    loading_ = false;
    ResetViewTransform();
    UpdateTitle();
    ComputeLayout();
    InvalidateRect(hwnd_, nullptr, FALSE);
    ShowToast(L"文件夹中没有可显示的图片或视频", 2600);
}

void App::OpenFileDialog(bool folderPage)
{
    StopSlideshow();

    ComPtr<IFileOpenDialog> dialog;
    HRESULT hr = CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                  __uuidof(IFileOpenDialog), reinterpret_cast<void**>(dialog.GetAddressOf()));
    if (FAILED(hr))
    {
        ShowToast(L"无法打开文件选择器", 2200);
        return;
    }

    DWORD options = 0;
    dialog->GetOptions(&options);
    options |= FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST;
    if (folderPage)
    {
        options |= FOS_PICKFOLDERS;
        dialog->SetOptions(options);
        dialog->SetTitle(L"选择图片文件夹");
    }
    else
    {
        options &= ~static_cast<DWORD>(FOS_PICKFOLDERS);
        options |= FOS_FILEMUSTEXIST;
        dialog->SetOptions(options);
        dialog->SetTitle(L"打开图片或视频");
        COMDLG_FILTERSPEC filters[] = {
            {L"支持的图片和视频", L"*.jpg;*.jpeg;*.jpe;*.jfif;*.png;*.gif;*.webp;*.webm;*.mp4;*.bmp;*.tif;*.tiff;*.ico"},
            {L"图片", L"*.jpg;*.jpeg;*.jpe;*.jfif;*.png;*.gif;*.webp;*.bmp;*.tif;*.tiff;*.ico"},
            {L"视频（WebM / MP4）", L"*.webm;*.mp4"},
            {L"所有文件", L"*.*"},
        };
        dialog->SetFileTypes(static_cast<UINT>(std::size(filters)), filters);
        dialog->SetFileTypeIndex(1);
    }

    if (FAILED(dialog->Show(hwnd_)))
    {
        return;
    }

    ComPtr<IShellItem> item;
    if (FAILED(dialog->GetResult(item.GetAddressOf())) || !item)
    {
        return;
    }
    PWSTR displayName = nullptr;
    if (FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &displayName)) || !displayName)
    {
        return;
    }
    std::wstring selected = displayName;
    CoTaskMemFree(displayName);

    if (folderPage)
    {
        OpenFolderPath(selected);
    }
    else
    {
        OpenSinglePath(selected);
    }
}

// ---------------------------------------------------------------------------
// Navigation / slideshow
// ---------------------------------------------------------------------------

void App::GoPrev(bool fromSlideshow)
{
    if (files_.size() < 2)
    {
        return;
    }
    const size_t next = currentIndex_ == 0 ? files_.size() - 1 : currentIndex_ - 1;
    OpenFileByIndex(next, fromSlideshow);
}

void App::GoNext(bool fromSlideshow)
{
    if (files_.size() < 2)
    {
        return;
    }
    const size_t next = (currentIndex_ + 1) % files_.size();
    OpenFileByIndex(next, fromSlideshow);
}

void App::GoFirst()
{
    if (files_.empty())
    {
        return;
    }
    OpenFileByIndex(0);
}

void App::GoLast()
{
    if (files_.empty())
    {
        return;
    }
    OpenFileByIndex(files_.size() - 1);
}

bool App::HasImageFiles() const
{
    for (const std::wstring& path : files_)
    {
        if (IsImageFile(path) && FileExists(path))
        {
            return true;
        }
    }
    return false;
}

size_t App::FindNextImageIndex() const
{
    const size_t count = files_.size();
    if (count == 0)
    {
        return std::wstring::npos;
    }
    for (size_t step = 1; step < count; ++step)
    {
        const size_t idx = (currentIndex_ + step) % count;
        if (IsImageFile(files_[idx]) && FileExists(files_[idx]))
        {
            return idx;
        }
    }
    return std::wstring::npos;
}

void App::StartSlideshow()
{
    if (!HasImageFiles())
    {
        ShowToast(L"当前文件夹没有可播放的图片", 2200);
        return;
    }
    const size_t next = FindNextImageIndex();
    if (next == std::wstring::npos)
    {
        ShowToast(L"没有其他可播放的图片", 2200);
        return;
    }
    slideshowActive_ = true;
    SetTimer(hwnd_, TimerSlideshow, static_cast<UINT>(slideshowIntervalSec_) * 1000u, nullptr);
    ShowToast(L"幻灯片播放中（空格或 S 停止）", 1800);
    InvalidateRect(hwnd_, nullptr, FALSE);
    if (!IsImageMode())
    {
        OnSlideshowTimer();
    }
}

void App::StopSlideshow()
{
    if (!slideshowActive_)
    {
        if (hwnd_ && IsWindow(hwnd_))
        {
            KillTimer(hwnd_, TimerSlideshow);
        }
        return;
    }
    slideshowActive_ = false;
    if (hwnd_ && IsWindow(hwnd_))
    {
        KillTimer(hwnd_, TimerSlideshow);
    }
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void App::ToggleSlideshow()
{
    if (slideshowActive_)
    {
        StopSlideshow();
        ShowToast(L"幻灯片已停止", 1400);
    }
    else
    {
        StartSlideshow();
    }
}

// ---------------------------------------------------------------------------
// Window modes
// ---------------------------------------------------------------------------

void App::ToggleFullscreen()
{
    if (!fullscreen_)
    {
        savedStyle_ = GetWindowLongPtrW(hwnd_, GWL_STYLE);
        savedPlacement_.length = sizeof(savedPlacement_);
        GetWindowPlacement(hwnd_, &savedPlacement_);
        if (savedPlacement_.showCmd == SW_SHOWMINIMIZED)
        {
            savedPlacement_.showCmd = SW_SHOWNORMAL;
        }

        MONITORINFO mi{};
        mi.cbSize = sizeof(mi);
        if (!GetMonitorInfoW(MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST), &mi))
        {
            return;
        }

        fullscreen_ = true;
        chromeVisible_ = true;
        SetWindowLongPtrW(hwnd_, GWL_STYLE,
                          savedStyle_ & ~(WS_CAPTION | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_SYSMENU));
        SetWindowPos(hwnd_, HWND_TOPMOST, mi.rcMonitor.left, mi.rcMonitor.top,
                     mi.rcMonitor.right - mi.rcMonitor.left, mi.rcMonitor.bottom - mi.rcMonitor.top,
                     SWP_FRAMECHANGED | SWP_NOOWNERZORDER);
        SetForegroundWindow(hwnd_);
        chromeHideAt_ = NowSeconds() + 2.5;
        SetTimer(hwnd_, TimerChrome, 450, nullptr);
        ComputeLayout();
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }

    fullscreen_ = false;
    chromeVisible_ = true;
    KillTimer(hwnd_, TimerChrome);
    SetWindowLongPtrW(hwnd_, GWL_STYLE, savedStyle_);
    savedPlacement_.length = sizeof(savedPlacement_);
    SetWindowPlacement(hwnd_, &savedPlacement_);
    ShowWindow(hwnd_, SW_SHOW);
    SetWindowPos(hwnd_, alwaysOnTop_ ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    if (cursorArrow_)
    {
        SetCursor(cursorArrow_);
    }
    toolbarHeight_ = S(46.0f);
    ComputeLayout();
    InvalidateRect(hwnd_, nullptr, FALSE);
    SetForegroundWindow(hwnd_);
}

void App::ToggleAlwaysOnTop()
{
    alwaysOnTop_ = !alwaysOnTop_;
    if (!fullscreen_)
    {
        SetWindowPos(hwnd_, alwaysOnTop_ ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
    ShowToast(alwaysOnTop_ ? L"窗口置顶：开" : L"窗口置顶：关", 1400);
}

void App::ToggleInfo()
{
    infoVisible_ = !infoVisible_;
    ShowToast(infoVisible_ ? L"信息显示：开" : L"信息显示：关", 1400);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void App::ToggleLoop()
{
    videoLoop_ = !videoLoop_;
    if (video_)
    {
        video_->SetLoop(videoLoop_);
    }
    ShowToast(videoLoop_ ? L"循环播放：开" : L"循环播放：关", 1400);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void App::TogglePlay()
{
    if (!video_)
    {
        return;
    }
    video_->TogglePlay();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void App::SeekTo(double seconds)
{
    if (!video_)
    {
        return;
    }
    video_->Seek(seconds);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

// ---------------------------------------------------------------------------
// Image operations
// ---------------------------------------------------------------------------

void App::ZoomBy(double factor)
{
    if (!HasDisplayableMedia())
    {
        return;
    }
    ViewMetrics before = ComputeViewMetrics();
    if (fitMode_)
    {
        fitMode_ = false;
        zoom_ = before.zoom;
        panX_ = 0.0;
        panY_ = 0.0;
    }
    const double next = std::clamp(zoom_ * factor, 0.05, 32.0);
    zoom_ = next;
    ComputeViewMetrics();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void App::ZoomAt(POINT clientPoint, double factor)
{
    if (!HasDisplayableMedia())
    {
        return;
    }
    const ViewMetrics before = ComputeViewMetrics();
    const double newZoom = std::clamp(before.zoom * factor, 0.05, 32.0);
    if (std::fabs(newZoom - before.zoom) < 1e-9 || before.zoom <= 1e-9)
    {
        return;
    }

    const double ux = (static_cast<double>(clientPoint.x) - before.left) / before.zoom;
    const double uy = (static_cast<double>(clientPoint.y) - before.top) / before.zoom;
    const double cx = (before.area.left + before.area.right) * 0.5;
    const double cy = (before.area.top + before.area.bottom) * 0.5;

    fitMode_ = false;
    zoom_ = newZoom;
    panX_ = (static_cast<double>(clientPoint.x) - cx) - (ux - static_cast<double>(displayW_) * 0.5) * newZoom;
    panY_ = (static_cast<double>(clientPoint.y) - cy) - (uy - static_cast<double>(displayH_) * 0.5) * newZoom;
    ComputeViewMetrics();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void App::SetFitMode()
{
    fitMode_ = true;
    zoom_ = 1.0;
    panX_ = 0.0;
    panY_ = 0.0;
    ComputeViewMetrics();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void App::SetActualSize()
{
    if (!HasDisplayableMedia())
    {
        return;
    }
    fitMode_ = false;
    zoom_ = 1.0;
    panX_ = 0.0;
    panY_ = 0.0;
    ComputeViewMetrics();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void App::Rotate(int direction)
{
    if (!IsImageMode())
    {
        return;
    }
    if (meta_.animated)
    {
        ShowToast(L"动画图像暂不支持旋转或翻转", 2000);
        return;
    }
    if (imageFrame_.width <= 0 || imageFrame_.height <= 0)
    {
        return;
    }

    const int orientation = meta_.exifOrientation;
    if (orientation != 1)
    {
        FrameBuffer baked;
        switch (orientation)
        {
        case 2: baked = FlipHorizontalFrame(imageFrame_); break;
        case 3: baked = FlipHorizontalFrame(FlipVerticalFrame(imageFrame_)); break;
        case 4: baked = FlipVerticalFrame(imageFrame_); break;
        case 5: baked = FlipHorizontalFrame(RotateCWFrame(imageFrame_)); break;
        case 6: baked = RotateCWFrame(imageFrame_); break;
        case 7: baked = FlipVerticalFrame(RotateCWFrame(imageFrame_)); break;
        case 8: baked = RotateCCWFrame(imageFrame_); break;
        default: baked = imageFrame_; break;
        }
        imageFrame_ = std::move(baked);
        meta_.exifOrientation = 1;
        displayMatrix_ = D2D1::Matrix3x2F::Identity();
    }

    if (direction >= 0)
    {
        imageFrame_ = RotateCWFrame(imageFrame_);
    }
    else
    {
        imageFrame_ = RotateCCWFrame(imageFrame_);
    }

    sourceW_ = imageFrame_.width;
    sourceH_ = imageFrame_.height;
    displayW_ = static_cast<uint32_t>(imageFrame_.width);
    displayH_ = static_cast<uint32_t>(imageFrame_.height);
    meta_.width = static_cast<uint32_t>(imageFrame_.width);
    meta_.height = static_cast<uint32_t>(imageFrame_.height);
    meta_.exifOrientation = 1;
    displayMatrix_ = D2D1::Matrix3x2F::Identity();
    panX_ = 0.0;
    panY_ = 0.0;
    bitmapDirty_ = true;
    ComputeViewMetrics();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void App::Flip(bool horizontal)
{
    if (!IsImageMode())
    {
        return;
    }
    if (meta_.animated)
    {
        ShowToast(L"动画图像暂不支持旋转或翻转", 2000);
        return;
    }
    if (imageFrame_.width <= 0 || imageFrame_.height <= 0)
    {
        return;
    }

    const int orientation = meta_.exifOrientation;
    if (orientation != 1)
    {
        FrameBuffer baked;
        switch (orientation)
        {
        case 2: baked = FlipHorizontalFrame(imageFrame_); break;
        case 3: baked = FlipHorizontalFrame(FlipVerticalFrame(imageFrame_)); break;
        case 4: baked = FlipVerticalFrame(imageFrame_); break;
        case 5: baked = FlipHorizontalFrame(RotateCWFrame(imageFrame_)); break;
        case 6: baked = RotateCWFrame(imageFrame_); break;
        case 7: baked = FlipVerticalFrame(RotateCWFrame(imageFrame_)); break;
        case 8: baked = RotateCCWFrame(imageFrame_); break;
        default: baked = imageFrame_; break;
        }
        imageFrame_ = std::move(baked);
        meta_.exifOrientation = 1;
        displayMatrix_ = D2D1::Matrix3x2F::Identity();
    }

    if (horizontal)
    {
        imageFrame_.FlipHorizontal();
    }
    else
    {
        imageFrame_.FlipVertical();
    }

    sourceW_ = imageFrame_.width;
    sourceH_ = imageFrame_.height;
    displayW_ = static_cast<uint32_t>(imageFrame_.width);
    displayH_ = static_cast<uint32_t>(imageFrame_.height);
    meta_.width = static_cast<uint32_t>(imageFrame_.width);
    meta_.height = static_cast<uint32_t>(imageFrame_.height);
    meta_.exifOrientation = 1;
    displayMatrix_ = D2D1::Matrix3x2F::Identity();
    bitmapDirty_ = true;
    ComputeViewMetrics();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void App::CopyImageToClipboard()
{
    if (IsImageMode())
    {
        if (SetClipboardImage(hwnd_, imageFrame_))
        {
            ShowToast(L"已复制图片", 1400);
        }
        else
        {
            ShowToast(L"复制图片失败", 2000);
        }
        return;
    }
    if (kind_ == MediaKind::Video && videoFrame_)
    {
        FrameBuffer frame;
        frame.width = videoFrame_->width;
        frame.height = videoFrame_->height;
        frame.pixels = videoFrame_->bgra;
        if (SetClipboardImage(hwnd_, frame))
        {
            ShowToast(L"已复制当前帧", 1400);
        }
        else
        {
            ShowToast(L"复制图片失败", 2000);
        }
        return;
    }
    ShowToast(L"没有可复制的画面", 1800);
}

void App::CopyFilePath()
{
    if (currentPath_.empty())
    {
        ShowToast(L"没有文件路径", 1600);
        return;
    }
    if (SetClipboardText(hwnd_, currentPath_))
    {
        ShowToast(L"已复制文件路径", 1400);
    }
    else
    {
        ShowToast(L"复制路径失败", 1800);
    }
}

void App::RevealInExplorer()
{
    if (currentPath_.empty() || !FileExists(currentPath_))
    {
        ShowToast(L"文件不存在或无法访问", 1800);
        return;
    }
    PIDLIST_ABSOLUTE pidl = ILCreateFromPathW(currentPath_.c_str());
    if (pidl)
    {
        HRESULT hr = SHOpenFolderAndSelectItems(pidl, 0, nullptr, 0);
        ILFree(pidl);
        if (SUCCEEDED(hr))
        {
            return;
        }
    }
    const std::wstring dir = ParentDirectory(currentPath_);
    std::wstring params = L"/select,\"";
    params += currentPath_;
    params += L"\"";
    const HINSTANCE result = ShellExecuteW(hwnd_, L"open", L"explorer.exe", params.c_str(), nullptr, SW_SHOWNORMAL);
    if (reinterpret_cast<INT_PTR>(result) <= 32)
    {
        ShowToast(L"无法打开资源管理器", 1800);
    }
}

void App::DeleteCurrent()
{
    if (currentPath_.empty() || !FileExists(currentPath_))
    {
        ShowToast(L"没有可删除的文件", 1600);
        return;
    }
    StopSlideshow();
    const size_t oldIndex = currentIndex_;
    const std::wstring target = currentPath_;

    ++loadGeneration_;
    ++prefetchSerial_;
    prefetchEntry_.reset();
    StopMedia();

    std::wstring from = target;
    from.push_back(L'\0');
    from.push_back(L'\0');
    SHFILEOPSTRUCTW op{};
    op.hwnd = hwnd_;
    op.wFunc = FO_DELETE;
    op.pFrom = from.c_str();
    op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_NOERRORUI | FOF_SILENT | FOF_WANTNUKEWARNING;
    const int result = SHFileOperationW(&op);
    const bool ok = result == 0 && !op.fAnyOperationsAborted;

    if (!ok)
    {
        ShowToast(op.fAnyOperationsAborted ? L"已取消删除" : L"删除失败", 2000);
        if (oldIndex < files_.size() && FileExists(files_[oldIndex]))
        {
            OpenFileByIndex(oldIndex);
        }
        return;
    }

    if (oldIndex < files_.size())
    {
        files_.erase(files_.begin() + static_cast<std::ptrdiff_t>(oldIndex));
    }
    if (files_.empty())
    {
        currentIndex_ = 0;
        currentPath_.clear();
        errorText_.clear();
        loading_ = false;
        ResetViewTransform();
        UpdateTitle();
        ComputeLayout();
        InvalidateRect(hwnd_, nullptr, FALSE);
        ShowToast(L"已移到回收站", 1600);
        return;
    }

    const size_t next = oldIndex % files_.size();
    OpenFileByIndex(next);
    ShowToast(L"已移到回收站", 1400);
}

// ---------------------------------------------------------------------------
// Context menu / commands / toolbar
// ---------------------------------------------------------------------------

void App::ShowContextMenu(POINT screenPoint)
{
    HideTooltip();
    HMENU menu = CreatePopupMenu();
    HMENU intervalMenu = CreatePopupMenu();
    if (!menu || !intervalMenu)
    {
        if (menu) DestroyMenu(menu);
        if (intervalMenu) DestroyMenu(intervalMenu);
        return;
    }

    const bool haveFile = !currentPath_.empty() && FileExists(currentPath_);
    const bool hasMedia = HasDisplayableMedia();
    const bool imageMode = IsImageMode();
    const bool imageOps = imageMode && !meta_.animated;
    const bool videoKind = kind_ == MediaKind::Video;
    const bool videoReady = IsVideoMode();
    const bool canCopy = imageMode || (videoKind && videoFrame_);
    const bool hasImages = HasImageFiles();
    const UINT gray = MF_GRAYED;
    const UINT checked = MF_CHECKED;

    auto add = [&](UINT id, const wchar_t* text, bool enabled, bool isChecked = false) {
        UINT flags = MF_STRING;
        if (!enabled) flags |= gray;
        if (isChecked) flags |= checked;
        AppendMenuW(menu, flags, id, text);
    };
    auto separator = [&]() { AppendMenuW(menu, MF_SEPARATOR, 0, nullptr); };

    add(CmdOpenFile, L"打开文件...\tCtrl+O", true);
    add(CmdOpenFolder, L"打开文件夹...\tCtrl+Shift+O", true);
    separator();
    add(CmdPrev, L"上一张\tLeft", files_.size() > 1);
    add(CmdNext, L"下一张\tRight", files_.size() > 1);
    add(CmdSlideshow, L"幻灯片播放\tSpace", hasImages, slideshowActive_);
    AppendMenuW(intervalMenu, MF_STRING, CmdInterval2, L"2 秒");
    AppendMenuW(intervalMenu, MF_STRING, CmdInterval3, L"3 秒");
    AppendMenuW(intervalMenu, MF_STRING, CmdInterval5, L"5 秒");
    AppendMenuW(intervalMenu, MF_STRING, CmdInterval10, L"10 秒");
    const UINT intervalId = slideshowIntervalSec_ == 2 ? CmdInterval2
                           : slideshowIntervalSec_ == 5 ? CmdInterval5
                           : slideshowIntervalSec_ == 10 ? CmdInterval10
                           : CmdInterval3;
    CheckMenuRadioItem(intervalMenu, CmdInterval2, CmdInterval10, intervalId, MF_BYCOMMAND);
    AppendMenuW(menu, MF_POPUP | MF_STRING, reinterpret_cast<UINT_PTR>(intervalMenu), L"幻灯片间隔");

    separator();
    add(CmdFit, L"适应窗口\t0", hasMedia, fitMode_);
    add(CmdActual, L"实际大小\t1", hasMedia, !fitMode_ && std::fabs(zoom_ - 1.0) < 0.005);
    add(CmdZoomIn, L"放大\t+", hasMedia);
    add(CmdZoomOut, L"缩小\t-", hasMedia);
    add(CmdRotateRight, L"向右旋转\tR", imageOps);
    add(CmdRotateLeft, L"向左旋转\tShift+R", imageOps);
    add(CmdFlipH, L"水平翻转\tH", imageOps);
    add(CmdFlipV, L"垂直翻转\tShift+H", imageOps);

    separator();
    add(CmdCopyImage, L"复制图片\tCtrl+C", canCopy);
    add(CmdCopyPath, L"复制文件路径\tCtrl+Shift+C", !currentPath_.empty());
    add(CmdReveal, L"在资源管理器中显示\tE", haveFile);
    add(CmdDelete, L"删除\tDelete", haveFile);

    separator();
    add(CmdPlayPause, videoState_.playing ? L"暂停\tSpace" : L"播放\tSpace", videoReady);
    add(CmdLoop, L"循环播放\tL", videoKind, videoLoop_);
    add(CmdInfo, L"显示信息\tI", true, infoVisible_);
    add(CmdTopmost, L"窗口置顶\tT", true, alwaysOnTop_);
    add(CmdFullscreen, L"全屏\tF11", true, fullscreen_);

    separator();
    add(CmdHelp, L"快捷键\tF1", true);
    add(CmdAbout, L"关于 LiteView", true);
    separator();
    add(CmdExit, L"退出", true);

    POINT pt = screenPoint;
    RECT work{};
    if (MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST) && SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0))
    {
        // no-op: TrackPopupMenuEx handles monitor clipping; kept for readability
    }
    SetForegroundWindow(hwnd_);
    const int command = TrackPopupMenuEx(menu, TPM_RIGHTBUTTON | TPM_RETURNCMD | TPM_NONOTIFY, pt.x, pt.y, hwnd_, nullptr);
    PostMessage(hwnd_, WM_NULL, 0, 0);
    DestroyMenu(menu);
    if (command != 0)
    {
        HandleCommand(static_cast<UINT>(command));
    }
}

void App::HandleCommand(UINT id)
{
    switch (id)
    {
    case CmdOpenFile: OpenFileDialog(false); break;
    case CmdOpenFolder: OpenFileDialog(true); break;
    case CmdPrev: GoPrev(); break;
    case CmdNext: GoNext(); break;
    case CmdSlideshow: ToggleSlideshow(); break;
    case CmdInterval2:
    case CmdInterval3:
    case CmdInterval5:
    case CmdInterval10:
        slideshowIntervalSec_ = id == CmdInterval2 ? 2 : id == CmdInterval5 ? 5 : id == CmdInterval10 ? 10 : 3;
        if (slideshowActive_)
        {
            SetTimer(hwnd_, TimerSlideshow, static_cast<UINT>(slideshowIntervalSec_) * 1000u, nullptr);
        }
        ShowToast(L"幻灯片间隔：" + std::to_wstring(slideshowIntervalSec_) + L" 秒", 1400);
        break;
    case CmdFit: SetFitMode(); break;
    case CmdActual: SetActualSize(); break;
    case CmdZoomIn: ZoomBy(1.25); break;
    case CmdZoomOut: ZoomBy(0.8); break;
    case CmdRotateRight: Rotate(1); break;
    case CmdRotateLeft: Rotate(-1); break;
    case CmdFlipH: Flip(true); break;
    case CmdFlipV: Flip(false); break;
    case CmdCopyImage: CopyImageToClipboard(); break;
    case CmdCopyPath: CopyFilePath(); break;
    case CmdReveal: RevealInExplorer(); break;
    case CmdDelete: DeleteCurrent(); break;
    case CmdPlayPause: TogglePlay(); break;
    case CmdLoop: ToggleLoop(); break;
    case CmdInfo: ToggleInfo(); break;
    case CmdTopmost: ToggleAlwaysOnTop(); break;
    case CmdFullscreen: ToggleFullscreen(); break;
    case CmdHelp:
        overlay_ = OverlayKind::Help;
        HideTooltip();
        InvalidateRect(hwnd_, nullptr, FALSE);
        break;
    case CmdAbout:
        overlay_ = OverlayKind::About;
        HideTooltip();
        InvalidateRect(hwnd_, nullptr, FALSE);
        break;
    case CmdExit:
        PostMessage(hwnd_, WM_CLOSE, 0, 0);
        break;
    default:
        break;
    }
}

void App::ExecuteButton(ButtonId id)
{
    switch (id)
    {
    case ButtonId::Prev: GoPrev(); break;
    case ButtonId::Next: GoNext(); break;
    case ButtonId::ZoomOut: ZoomBy(0.8); break;
    case ButtonId::Fit: SetFitMode(); break;
    case ButtonId::ZoomIn: ZoomBy(1.25); break;
    case ButtonId::RotateRight: Rotate(1); break;
    case ButtonId::PlaySlideshow:
        if (kind_ == MediaKind::Video) TogglePlay(); else ToggleSlideshow();
        break;
    case ButtonId::Loop: ToggleLoop(); break;
    case ButtonId::Fullscreen: ToggleFullscreen(); break;
    case ButtonId::More:
    {
        POINT screen{};
        bool found = false;
        for (const UIButton& button : buttons_)
        {
            if (button.id == ButtonId::More)
            {
                screen.x = static_cast<LONG>(std::lround((button.rect.left + button.rect.right) * 0.5f));
                screen.y = static_cast<LONG>(std::lround(button.rect.bottom + 4.0f));
                ClientToScreen(hwnd_, &screen);
                found = true;
                break;
            }
        }
        if (!found)
        {
            GetCursorPos(&screen);
        }
        ShowContextMenu(screen);
        break;
    }
    default:
        break;
    }
}

// ---------------------------------------------------------------------------
// Hover / tooltip / toast
// ---------------------------------------------------------------------------

void App::ShowToast(const std::wstring& text, int durationMs)
{
    toastText_ = text;
    const double seconds = std::max(0.4, static_cast<double>(durationMs) / 1000.0);
    toastUntil_ = NowSeconds() + seconds;
    if (hwnd_ && IsWindow(hwnd_))
    {
        KillTimer(hwnd_, TimerToast);
        SetTimer(hwnd_, TimerToast, static_cast<UINT>(std::max(100, durationMs)), nullptr);
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void App::ShowChromeTemporarily()
{
    if (!fullscreen_)
    {
        return;
    }
    const bool wasVisible = chromeVisible_;
    chromeVisible_ = true;
    chromeHideAt_ = NowSeconds() + 2.5;
    if (hwnd_ && IsWindow(hwnd_))
    {
        SetTimer(hwnd_, TimerChrome, 450, nullptr);
    }
    if (!wasVisible)
    {
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void App::HideTooltip()
{
    if (hwnd_ && IsWindow(hwnd_))
    {
        KillTimer(hwnd_, TimerTooltip);
    }
    if (tooltipButton_ != ButtonId::None)
    {
        tooltipButton_ = ButtonId::None;
        tooltipShowAt_ = 0;
        if (hwnd_ && IsWindow(hwnd_))
        {
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
    }
}

App::ButtonId App::HitTestButton(POINT clientPoint, bool& enabled) const
{
    enabled = false;
    for (const UIButton& button : buttons_)
    {
        if (PointInRect(button.rect, clientPoint))
        {
            enabled = button.enabled;
            return button.id;
        }
    }
    return ButtonId::None;
}

bool App::HitTestProgress(POINT clientPoint) const
{
    if (!IsVideoMode() || !IsChromeVisible())
    {
        return false;
    }
    if (videoState_.duration <= 0.0)
    {
        return false;
    }
    if (progressHitRect_.right <= progressHitRect_.left)
    {
        return false;
    }
    return PointInRect(progressHitRect_, clientPoint);
}

double App::ProgressTimeAtX(float x) const
{
    if (videoState_.duration <= 0.0)
    {
        return 0.0;
    }
    const float left = progressTrackRect_.left;
    const float right = progressTrackRect_.right;
    if (right <= left)
    {
        return 0.0;
    }
    const float clamped = std::clamp(x, left, right);
    const double ratio = static_cast<double>(clamped - left) / static_cast<double>(right - left);
    return std::clamp(ratio, 0.0, 1.0) * videoState_.duration;
}

void App::UpdateHover(POINT clientPoint)
{
    if (overlay_ != OverlayKind::None || !IsChromeVisible())
    {
        if (hoverButton_ != ButtonId::None || tooltipButton_ != ButtonId::None)
        {
            hoverButton_ = ButtonId::None;
            HideTooltip();
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
        return;
    }

    bool enabled = false;
    ButtonId id = HitTestButton(clientPoint, enabled);
    if (!enabled)
    {
        id = ButtonId::None;
    }

    if (id != hoverButton_)
    {
        hoverButton_ = id;
        KillTimer(hwnd_, TimerTooltip);
        tooltipButton_ = ButtonId::None;
        tooltipShowAt_ = 0;
        if (id != ButtonId::None)
        {
            tooltipButton_ = id;
            tooltipShowAt_ = GetTickCount64() + 600;
            UpdateTooltipTimer();
        }
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void App::UpdateTooltipTimer()
{
    if (!hwnd_ || !IsWindow(hwnd_))
    {
        return;
    }
    KillTimer(hwnd_, TimerTooltip);
    if (tooltipButton_ == ButtonId::None || overlay_ != OverlayKind::None || !IsChromeVisible() ||
        hoverButton_ != tooltipButton_)
    {
        return;
    }
    const ULONGLONG now = GetTickCount64();
    const UINT delay = tooltipShowAt_ > now ? static_cast<UINT>(std::min<ULONGLONG>(60000, tooltipShowAt_ - now)) : 1u;
    SetTimer(hwnd_, TimerTooltip, delay, nullptr);
}
