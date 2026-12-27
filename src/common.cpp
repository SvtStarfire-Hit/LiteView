#include "common.h"

#include <cstdio>
#include <cstdarg>

std::wstring HrText(HRESULT hr) {
    wchar_t hex[32];
    swprintf_s(hex, L"0x%08X", static_cast<unsigned>(hr));
    const wchar_t* description = nullptr;
    switch (static_cast<unsigned>(hr)) {
    case WINCODEC_ERR_COMPONENTNOTFOUND: description = L"无法识别图像格式或缺少对应的解码器"; break;
    case WINCODEC_ERR_COMPONENTINITIALIZEFAILURE: description = L"图像解码器初始化失败"; break;
    case WINCODEC_ERR_BADIMAGE: description = L"图像文件已损坏或格式无效"; break;
    case WINCODEC_ERR_IMAGESIZEOUTOFRANGE: description = L"图像尺寸超出支持范围"; break;
    case WINCODEC_ERR_FRAMEMISSING: description = L"图像缺少可用的帧"; break;
    case WINCODEC_ERR_UNSUPPORTEDPIXELFORMAT: description = L"不支持的图像像素格式"; break;
    case WINCODEC_ERR_UNSUPPORTEDOPERATION: description = L"不支持该图像操作"; break;
    case WINCODEC_ERR_TOOMUCHMETADATA: description = L"图像元数据过多"; break;
    case WINCODEC_ERR_PROPERTYNOTSUPPORTED: description = L"不支持该图像属性"; break;
    default: break;
    }
    if (description) {
        return std::wstring(description) + L" (" + hex + L")";
    }
    // WIC error codes without an explicit mapping produce misleading system text.
    if ((static_cast<unsigned>(hr) & 0xFFFF0000u) == 0x88980000u) {
        return hex;
    }
    wchar_t* msg = nullptr;
    DWORD n = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
                                 FORMAT_MESSAGE_IGNORE_INSERTS,
                             nullptr, static_cast<DWORD>(hr), 0, reinterpret_cast<LPWSTR>(&msg), 0, nullptr);
    std::wstring out = hex;
    if (n && msg) {
        std::wstring text(msg, n);
        while (!text.empty() && (text.back() == L'\r' || text.back() == L'\n' || text.back() == L' ')) text.pop_back();
        if (!text.empty()) out += L" " + text;
        LocalFree(msg);
    }
    return out;
}

std::wstring FormatFileSize(uint64_t bytes) {
    wchar_t buf[64];
    if (bytes < 1024) {
        swprintf_s(buf, L"%llu B", static_cast<unsigned long long>(bytes));
    } else if (bytes < 1024ull * 1024) {
        swprintf_s(buf, L"%.1f KB", bytes / 1024.0);
    } else if (bytes < 1024ull * 1024 * 1024) {
        swprintf_s(buf, L"%.1f MB", bytes / (1024.0 * 1024.0));
    } else {
        swprintf_s(buf, L"%.2f GB", bytes / (1024.0 * 1024.0 * 1024.0));
    }
    return buf;
}

std::wstring FormatDuration(double seconds) {
    if (!(seconds >= 0.0) || !std::isfinite(seconds)) seconds = 0.0;
    int total = static_cast<int>(seconds + 0.5);
    int m = total / 60;
    int s = total % 60;
    wchar_t buf[32];
    swprintf_s(buf, L"%d:%02d", m, s);
    return buf;
}

std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring out(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n);
    return out;
}

std::string WideToUtf8(const std::wstring& s) {
    if (s.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n, nullptr, nullptr);
    return out;
}

std::wstring ToLower(std::wstring s) {
    for (auto& c : s) c = static_cast<wchar_t>(towlower(c));
    return s;
}

std::wstring ExtensionOf(const std::wstring& path) {
    size_t slash = path.find_last_of(L"\\/");
    size_t dot = path.find_last_of(L'.');
    if (dot == std::wstring::npos) return {};
    if (slash != std::wstring::npos && dot < slash) return {};
    return ToLower(path.substr(dot));
}

std::wstring FileNameOf(const std::wstring& path) {
    size_t slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? path : path.substr(slash + 1);
}

std::wstring ParentDirectory(const std::wstring& path) {
    size_t slash = path.find_last_of(L"\\/");
    if (slash == std::wstring::npos) return {};
    if (slash == 2 && path[1] == L':') return path.substr(0, 3);
    return path.substr(0, slash);
}

bool IsVideoExtension(const std::wstring& ext) {
    return ext == L".webm" || ext == L".mp4";
}

bool IsSupportedExtension(const std::wstring& ext) {
    static const wchar_t* kImageExts[] = {
        L".jpg", L".jpeg", L".jpe", L".jfif", L".png", L".gif", L".webp",
        L".bmp", L".tif", L".tiff", L".ico",
    };
    if (IsVideoExtension(ext)) return true;
    for (auto* e : kImageExts) if (ext == e) return true;
    return false;
}

bool IsSupportedFile(const std::wstring& path) {
    return IsSupportedExtension(ExtensionOf(path));
}

std::wstring FormatLabelForFormat(const std::wstring& format) {
    if (format == L"JPEG") return L"JPG";
    if (format == L"WEBP") return L"WebP";
    if (format == L"TIFF") return L"TIFF";
    if (format == L"WEBM") return L"WebM";
    if (format == L"MP4") return L"MP4";
    return format;
}

std::wstring FormatLabelForExtension(const std::wstring& ext) {
    if (ext == L".jpg" || ext == L".jpeg" || ext == L".jpe" || ext == L".jfif") return L"JPG";
    if (ext == L".png") return L"PNG";
    if (ext == L".gif") return L"GIF";
    if (ext == L".webp") return L"WebP";
    if (ext == L".bmp") return L"BMP";
    if (ext == L".tif" || ext == L".tiff") return L"TIFF";
    if (ext == L".ico") return L"ICO";
    if (ext == L".webm") return L"WebM";
    if (ext == L".mp4") return L"MP4";
    return L"文件";
}

double NowSeconds() {
    static LARGE_INTEGER freq = [] {
        LARGE_INTEGER f{};
        QueryPerformanceFrequency(&f);
        return f;
    }();
    LARGE_INTEGER c{};
    QueryPerformanceCounter(&c);
    return static_cast<double>(c.QuadPart) / static_cast<double>(freq.QuadPart);
}

static std::mutex g_logMutex;
static FILE* g_logFile = nullptr;
static bool g_logInit = false;

static void EnsureLog() {
    if (g_logInit) return;
    g_logInit = true;
    wchar_t path[MAX_PATH]{};
    DWORD n = GetEnvironmentVariableW(L"LITEVIEW_LOG", path, MAX_PATH);
    if (n > 0 && n < MAX_PATH) {
        _wfopen_s(&g_logFile, path, L"ab");
    }
}

void LogLine(const wchar_t* fmt, ...) {
    wchar_t buf[2048];
    SYSTEMTIME st{};
    GetLocalTime(&st);
    int pre = swprintf_s(buf, L"[%02u:%02u:%02u.%03u] ", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
    va_list args;
    va_start(args, fmt);
    int n = _vsnwprintf_s(buf + pre, _countof(buf) - pre, _TRUNCATE, fmt, args);
    va_end(args);
    if (n < 0) buf[_countof(buf) - 1] = 0;
    std::wstring line(buf);
    line += L"\r\n";
    OutputDebugStringW(line.c_str());
    std::lock_guard<std::mutex> lock(g_logMutex);
    EnsureLog();
    if (g_logFile) {
        std::string utf8 = WideToUtf8(line);
        fwrite(utf8.data(), 1, utf8.size(), g_logFile);
        fflush(g_logFile);
    }
}
