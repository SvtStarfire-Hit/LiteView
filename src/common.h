#pragma once
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define STRICT

#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <wincodec.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <propvarutil.h>
#include <dwmapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <shellapi.h>
#include <commctrl.h>
#include <d2d1helper.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#ifndef WM_APP
#define WM_APP 0x8000
#endif

// Private window messages
enum : UINT {
    WM_APP_LOAD_DONE = WM_APP + 10,
    WM_APP_LOAD_FAILED = WM_APP + 11,
    WM_APP_ANIM_FRAME = WM_APP + 12,
    WM_APP_PREFETCH_DONE = WM_APP + 13,
    WM_APP_VIDEO_INFO = WM_APP + 14,
    WM_APP_VIDEO_FRAME = WM_APP + 15,
    WM_APP_VIDEO_ERROR = WM_APP + 16,
};

std::wstring HrText(HRESULT hr);
std::wstring FormatFileSize(uint64_t bytes);
std::wstring FormatDuration(double seconds);
std::wstring Utf8ToWide(const std::string& s);
std::string WideToUtf8(const std::wstring& s);
std::wstring ToLower(std::wstring s);
std::wstring ExtensionOf(const std::wstring& path);
std::wstring FileNameOf(const std::wstring& path);
std::wstring ParentDirectory(const std::wstring& path);
bool IsSupportedFile(const std::wstring& path);
bool IsSupportedExtension(const std::wstring& extLower);
bool IsVideoExtension(const std::wstring& extLower);
std::wstring FormatLabelForExtension(const std::wstring& extLower);
std::wstring FormatLabelForFormat(const std::wstring& format);
double NowSeconds();

void LogLine(const wchar_t* fmt, ...);

template <typename T>
void SafeRelease(T*& p) {
    if (p) { p->Release(); p = nullptr; }
}

struct ComInit {
    HRESULT hr;
    ComInit(DWORD model = COINIT_MULTITHREADED) { hr = CoInitializeEx(nullptr, model); }
    ~ComInit() { if (SUCCEEDED(hr)) CoUninitialize(); }
};

// Callback invoked from worker threads; never blocks the UI.
inline LRESULT PostPayload(HWND hwnd, UINT msg, WPARAM wp, void* payload) {
    if (!hwnd || !IsWindow(hwnd)) { return 0; }
    return PostMessageW(hwnd, msg, wp, reinterpret_cast<LPARAM>(payload));
}
