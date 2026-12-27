#include "image_decoder.h"

#include <stdexcept>

using Microsoft::WRL::ComPtr;

namespace {

constexpr uint32_t kAnimQueueDepth = 2;

struct GifFrameDesc {
    int left = 0;
    int top = 0;
    int width = 0;
    int height = 0;
    int delayCs = 0;
    int disposal = 0;
};

// ---------- metadata helpers ----------

bool VariantToUInt(const PROPVARIANT& pv, uint32_t& value) {
    switch (pv.vt) {
        case VT_UI1: value = pv.bVal; return true;
        case VT_UI2: value = pv.uiVal; return true;
        case VT_UI4: value = pv.ulVal; return true;
        case VT_UINT: value = pv.uintVal; return true;
        case VT_I1: value = static_cast<uint32_t>(pv.cVal); return true;
        case VT_I2: value = static_cast<uint32_t>(pv.iVal); return true;
        case VT_I4: value = static_cast<uint32_t>(pv.lVal); return true;
        case VT_INT: value = static_cast<uint32_t>(pv.intVal); return true;
        case VT_BOOL: value = pv.boolVal ? 1u : 0u; return true;
        case (VT_UI1 | VT_VECTOR):
            if (pv.caub.cElems > 0 && pv.caub.pElems) { value = pv.caub.pElems[0]; return true; }
            return false;
        case (VT_UI2 | VT_VECTOR):
            if (pv.caui.cElems > 0 && pv.caui.pElems) { value = pv.caui.pElems[0]; return true; }
            return false;
        default:
            return false;
    }
}

bool MetadataUInt(IWICMetadataQueryReader* reader, const wchar_t* name, uint32_t& value) {
    if (!reader) return false;
    PROPVARIANT pv;
    PropVariantInit(&pv);
    bool ok = false;
    if (SUCCEEDED(reader->GetMetadataByName(name, &pv))) {
        ok = VariantToUInt(pv, value);
    }
    PropVariantClear(&pv);
    return ok;
}

int ClampGifDelay(int delayCs) {
    if (delayCs <= 1) return 100;  // browsers treat 0/1cs as 100ms
    return std::clamp(delayCs * 10, 20, 60000);
}

int ClampWebpDelay(int ms) {
    if (ms <= 0) return 100;
    return std::clamp(ms, 10, 60000);
}

// ---------- file header parsers ----------

bool ReadGifLogicalSize(const std::wstring& path, uint32_t& w, uint32_t& h) {
    FILE* f = nullptr;
    if (_wfopen_s(&f, path.c_str(), L"rb") != 0 || !f) return false;
    unsigned char buf[10]{};
    size_t n = fread(buf, 1, 10, f);
    fclose(f);
    if (n < 10) return false;
    if (memcmp(buf, "GIF8", 4) != 0) return false;
    w = static_cast<uint32_t>(buf[6]) | (static_cast<uint32_t>(buf[7]) << 8);
    h = static_cast<uint32_t>(buf[8]) | (static_cast<uint32_t>(buf[9]) << 8);
    return w > 0 && h > 0;
}

struct RiffReader {
    FILE* f = nullptr;
    explicit RiffReader(FILE* file) : f(file) {}
    bool ReadAt(uint64_t pos, void* dst, size_t n) {
        if (_fseeki64(f, static_cast<__int64>(pos), SEEK_SET) != 0) return false;
        return fread(dst, 1, n, f) == n;
    }
};

// Parse RIFF ANMF chunk headers for frame durations. Returns durations in ms.
bool ReadWebpFrameDelays(const std::wstring& path, std::vector<int>& delays) {
    FILE* f = nullptr;
    if (_wfopen_s(&f, path.c_str(), L"rb") != 0 || !f) return false;
    _fseeki64(f, 0, SEEK_END);
    __int64 fileSizeSigned = _ftelli64(f);
    if (fileSizeSigned < 12) { fclose(f); return false; }
    uint64_t fileSize = static_cast<uint64_t>(fileSizeSigned);
    RiffReader rr(f);
    unsigned char header[12]{};
    bool ok = false;
    if (rr.ReadAt(0, header, 12) && memcmp(header, "RIFF", 4) == 0 && memcmp(header + 8, "WEBP", 4) == 0) {
        uint64_t pos = 12;
        while (pos + 8 <= fileSize) {
            unsigned char ch[8]{};
            if (!rr.ReadAt(pos, ch, 8)) break;
            uint32_t size = static_cast<uint32_t>(ch[4]) | (static_cast<uint32_t>(ch[5]) << 8) |
                            (static_cast<uint32_t>(ch[6]) << 16) | (static_cast<uint32_t>(ch[7]) << 24);
            uint64_t payload = pos + 8;
            if (payload + size > fileSize) break;
            if (memcmp(ch, "ANMF", 4) == 0 && size >= 16) {
                unsigned char frame[16]{};
                if (rr.ReadAt(payload, frame, 16)) {
                    int duration = static_cast<int>(frame[12]) | (static_cast<int>(frame[13]) << 8) |
                                   (static_cast<int>(frame[14]) << 16);
                    delays.push_back(ClampWebpDelay(duration));
                }
            }
            pos = payload + size + (size & 1u);
        }
        ok = !delays.empty();
    }
    fclose(f);
    return ok;
}

// ---------- WIC helpers ----------

std::wstring ContainerLabel(REFGUID cf) {
    if (IsEqualGUID(cf, GUID_ContainerFormatJpeg)) return L"JPG";
    if (IsEqualGUID(cf, GUID_ContainerFormatPng)) return L"PNG";
    if (IsEqualGUID(cf, GUID_ContainerFormatGif)) return L"GIF";
    if (IsEqualGUID(cf, GUID_ContainerFormatWebp)) return L"WebP";
    if (IsEqualGUID(cf, GUID_ContainerFormatBmp)) return L"BMP";
    if (IsEqualGUID(cf, GUID_ContainerFormatTiff)) return L"TIFF";
    if (IsEqualGUID(cf, GUID_ContainerFormatIco)) return L"ICO";
    return L"图像";
}

bool IsGif(REFGUID cf) { return IsEqualGUID(cf, GUID_ContainerFormatGif); }
bool IsWebp(REFGUID cf) { return IsEqualGUID(cf, GUID_ContainerFormatWebp); }

void ComputeScaledSize(uint32_t w, uint32_t h, uint32_t maxDim, uint64_t maxPixels, uint32_t& outW,
                       uint32_t& outH) {
    if (w == 0) w = 1;
    if (h == 0) h = 1;
    double s = 1.0;
    if (w > maxDim || h > maxDim) {
        s = std::min(s, static_cast<double>(maxDim) / static_cast<double>(std::max(w, h)));
    }
    double pixels = static_cast<double>(w) * static_cast<double>(h);
    if (pixels * s * s > static_cast<double>(maxPixels)) {
        s = std::min(s, std::sqrt(static_cast<double>(maxPixels) / pixels));
    }
    outW = std::max(1u, static_cast<uint32_t>(std::llround(w * s)));
    outH = std::max(1u, static_cast<uint32_t>(std::llround(h * s)));
}

bool ConvertToPBGRA(IWICImagingFactory* factory, IWICBitmapSource* source, UINT targetW, UINT targetH,
                    std::vector<uint8_t>& out, std::wstring& error) {
    UINT sw = 0, sh = 0;
    HRESULT hr = source->GetSize(&sw, &sh);
    if (FAILED(hr)) {
        error = L"读取图像尺寸失败：" + HrText(hr);
        return false;
    }
    if (sw == 0 || sh == 0) {
        error = L"图像尺寸为 0，文件可能已损坏";
        return false;
    }
    ComPtr<IWICBitmapScaler> scaler;
    IWICBitmapSource* input = source;
    if (sw != targetW || sh != targetH) {
        hr = factory->CreateBitmapScaler(&scaler);
        if (FAILED(hr)) { error = L"创建缩放器失败：" + HrText(hr); return false; }
        hr = scaler->Initialize(source, targetW, targetH, WICBitmapInterpolationModeFant);
        if (FAILED(hr)) { error = L"缩放图像失败：" + HrText(hr); return false; }
        input = scaler.Get();
    }
    ComPtr<IWICFormatConverter> converter;
    hr = factory->CreateFormatConverter(&converter);
    if (FAILED(hr)) { error = L"创建像素格式转换器失败：" + HrText(hr); return false; }
    hr = converter->Initialize(input, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0.0,
                               WICBitmapPaletteTypeCustom);
    if (FAILED(hr)) { error = L"转换像素格式失败：" + HrText(hr); return false; }
    const size_t byteCount = static_cast<size_t>(targetW) * static_cast<size_t>(targetH) * 4;
    if (byteCount > 0xFFFFFFFFull) {
        error = L"图像过大，无法解码";
        return false;
    }
    out.resize(byteCount);
    hr = converter->CopyPixels(nullptr, targetW * 4, static_cast<UINT>(byteCount), out.data());
    if (FAILED(hr)) {
        error = L"解码像素失败：" + HrText(hr);
        out.clear();
        return false;
    }
    return true;
}

void ScaledGifRect(const GifFrameDesc& desc, double scale, uint32_t canvasW, uint32_t canvasH, int& x, int& y,
                   int& w, int& h) {
    x = static_cast<int>(std::llround(desc.left * scale));
    y = static_cast<int>(std::llround(desc.top * scale));
    w = std::max(1, static_cast<int>(std::llround(desc.width * scale)));
    h = std::max(1, static_cast<int>(std::llround(desc.height * scale)));
    x = std::clamp(x, 0, static_cast<int>(canvasW) - 1);
    y = std::clamp(y, 0, static_cast<int>(canvasH) - 1);
    w = std::min(w, static_cast<int>(canvasW) - x);
    h = std::min(h, static_cast<int>(canvasH) - y);
    if (w < 1) w = 1;
    if (h < 1) h = 1;
}

void CompositeOntoCanvas(std::vector<uint8_t>& canvas, uint32_t canvasW, uint32_t canvasH,
                         const std::vector<uint8_t>& src, int sw, int sh, int dx, int dy) {
    int x0 = std::max(0, dx);
    int y0 = std::max(0, dy);
    int x1 = std::min(static_cast<int>(canvasW), dx + sw);
    int y1 = std::min(static_cast<int>(canvasH), dy + sh);
    if (x0 >= x1 || y0 >= y1) return;
    for (int y = y0; y < y1; ++y) {
        uint8_t* drow = canvas.data() + (static_cast<size_t>(y) * canvasW + x0) * 4;
        const uint8_t* srow = src.data() + (static_cast<size_t>(y - dy) * sw + (x0 - dx)) * 4;
        const int count = x1 - x0;
        for (int i = 0; i < count; ++i) {
            const uint8_t sa = srow[i * 4 + 3];
            if (sa == 0) continue;
            if (sa == 255) {
                memcpy(drow + i * 4, srow + i * 4, 4);
                continue;
            }
            const int inv = 255 - sa;
            for (int c = 0; c < 3; ++c) {
                int v = srow[i * 4 + c] + (drow[i * 4 + c] * inv + 127) / 255;
                drow[i * 4 + c] = static_cast<uint8_t>(std::min(255, v));
            }
            int a = sa + (drow[i * 4 + 3] * inv + 127) / 255;
            drow[i * 4 + 3] = static_cast<uint8_t>(std::min(255, a));
        }
    }
}

void ClearCanvasRect(std::vector<uint8_t>& canvas, uint32_t canvasW, uint32_t canvasH, int x, int y, int w, int h) {
    int x0 = std::clamp(x, 0, static_cast<int>(canvasW));
    int y0 = std::clamp(y, 0, static_cast<int>(canvasH));
    int x1 = std::clamp(x + w, 0, static_cast<int>(canvasW));
    int y1 = std::clamp(y + h, 0, static_cast<int>(canvasH));
    if (x0 >= x1 || y0 >= y1) return;
    for (int row = y0; row < y1; ++row) {
        memset(canvas.data() + (static_cast<size_t>(row) * canvasW + x0) * 4, 0,
               static_cast<size_t>(x1 - x0) * 4);
    }
}

bool ReadGifFrameDesc(IWICImagingFactory* factory, IWICBitmapFrameDecode* frame, GifFrameDesc& desc) {
    UINT fw = 0, fh = 0;
    if (FAILED(frame->GetSize(&fw, &fh))) return false;
    desc.width = static_cast<int>(fw);
    desc.height = static_cast<int>(fh);
    ComPtr<IWICMetadataQueryReader> reader;
    if (SUCCEEDED(frame->GetMetadataQueryReader(&reader))) {
        uint32_t v = 0;
        if (MetadataUInt(reader.Get(), L"/imgdesc/Left", v)) desc.left = static_cast<int>(v);
        if (MetadataUInt(reader.Get(), L"/imgdesc/Top", v)) desc.top = static_cast<int>(v);
        if (MetadataUInt(reader.Get(), L"/imgdesc/Width", v) && v > 0) desc.width = static_cast<int>(v);
        if (MetadataUInt(reader.Get(), L"/imgdesc/Height", v) && v > 0) desc.height = static_cast<int>(v);
        if (MetadataUInt(reader.Get(), L"/grctlext/Delay", v)) desc.delayCs = static_cast<int>(v);
        if (MetadataUInt(reader.Get(), L"/grctlext/Disposal", v)) desc.disposal = static_cast<int>(v);
    }
    (void)factory;
    return desc.width > 0 && desc.height > 0;
}

int ReadExifOrientation(IWICBitmapFrameDecode* frame) {
    ComPtr<IWICMetadataQueryReader> reader;
    if (FAILED(frame->GetMetadataQueryReader(&reader))) return 1;
    static const wchar_t* kQueries[] = {
        L"/app1/ifd/{ushort=274}",       L"/app1/ifd/exif/{ushort=274}",
        L"/ifd/{ushort=274}",            L"/exif/{ushort=274}",
        L"/EXIF/{ushort=274}",           L"/exif/ifd/{ushort=274}",
        L"/TIFF/IFD/{ushort=274}",       L"/tiff/{ushort=274}",
    };
    for (const wchar_t* q : kQueries) {
        uint32_t v = 0;
        if (MetadataUInt(reader.Get(), q, v)) {
            if (v >= 1 && v <= 8) return static_cast<int>(v);
            return 1;
        }
    }
    return 1;
}

std::wstring DecoderFriendlyName(IWICBitmapDecoder* decoder) {
    ComPtr<IWICBitmapDecoderInfo> info;
    if (FAILED(decoder->GetDecoderInfo(&info)) || !info) return {};
    wchar_t name[256]{};
    UINT length = 0;
    if (SUCCEEDED(info->GetFriendlyName(256, name, &length)) && name[0]) return name;
    return {};
}

uint64_t FileSizeOf(const std::wstring& path) {
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data)) return 0;
    return (static_cast<uint64_t>(data.nFileSizeHigh) << 32) | data.nFileSizeLow;
}

bool HasAlphaFormat(REFGUID cf) {
    return !IsEqualGUID(cf, GUID_ContainerFormatJpeg) && !IsEqualGUID(cf, GUID_ContainerFormatBmp);
}

// Decode one GIF frame into a sub-rect (already scaled), returning its placement on the scaled canvas.
bool DecodeGifSubframe(IWICImagingFactory* factory, IWICBitmapFrameDecode* frame, const GifFrameDesc& desc,
                       double scale, uint32_t canvasW, uint32_t canvasH, std::vector<uint8_t>& pixels, int& dx,
                       int& dy, int& dw, int& dh, std::wstring& error) {
    ScaledGifRect(desc, scale, canvasW, canvasH, dx, dy, dw, dh);
    return ConvertToPBGRA(factory, frame, static_cast<UINT>(dw), static_cast<UINT>(dh), pixels, error);
}

ComPtr<IWICImagingFactory> CreateFactory() {
    ComPtr<IWICImagingFactory> factory;
    HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                  IID_PPV_ARGS(&factory));
    if (FAILED(hr)) return nullptr;
    return factory;
}

}  // namespace

void DisplayedSizeForOrientation(int orientation, uint32_t w, uint32_t h, uint32_t& outW, uint32_t& outH) {
    if (orientation >= 5 && orientation <= 8) {
        outW = h;
        outH = w;
    } else {
        outW = w;
        outH = h;
    }
}

bool DecodeImageFirstFrame(const std::wstring& path, ImageLoadResult& out, std::wstring& error) {
    error.clear();
    ComInit com(COINIT_MULTITHREADED);
    const std::wstring ext = ExtensionOf(path);
    if (!IsSupportedExtension(ext)) {
        error = L"不支持的文件格式";
        return false;
    }
    if (IsVideoExtension(ext)) {
        error = L"视频由播放器路径处理";
        return false;
    }
    auto factory = CreateFactory();
    if (!factory) {
        error = L"无法创建 WIC 图像解码器";
        return false;
    }

    ComPtr<IWICBitmapDecoder> decoder;
    HRESULT hr = factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ,
                                                    WICDecodeMetadataCacheOnDemand, &decoder);
    if (FAILED(hr)) {
        error = L"无法打开图像：" + HrText(hr);
        if (ext == L".webp") {
            error += L"\n系统可能缺少 WebP 解码器（Windows 10 1809 及以上版本内置）。";
        }
        return false;
    }

    GUID container{};
    hr = decoder->GetContainerFormat(&container);
    if (FAILED(hr)) {
        error = L"读取图像格式失败：" + HrText(hr);
        return false;
    }
    const std::wstring format = ContainerLabel(container);
    const std::wstring codecName = DecoderFriendlyName(decoder.Get());

    UINT frameCount = 0;
    hr = decoder->GetFrameCount(&frameCount);
    if (FAILED(hr) || frameCount == 0) {
        error = L"无法读取图像帧：" + (FAILED(hr) ? HrText(hr) : L"没有可用的帧");
        return false;
    }

    ComPtr<IWICBitmapFrameDecode> frame0;
    hr = decoder->GetFrame(0, &frame0);
    if (FAILED(hr)) {
        error = L"无法读取首帧：" + HrText(hr);
        return false;
    }

    const bool gif = IsGif(container);
    const bool webp = IsWebp(container);
    const bool animated = (gif || webp) && frameCount > 1;

    UINT rawW = 0, rawH = 0;
    if (gif) {
        uint32_t gw = 0, gh = 0;
        if (ReadGifLogicalSize(path, gw, gh)) {
            rawW = gw;
            rawH = gh;
        }
    }
    if (rawW == 0 || rawH == 0) {
        frame0->GetSize(&rawW, &rawH);
    }
    if (rawW == 0 || rawH == 0) {
        error = L"图像尺寸为 0，文件可能已损坏";
        return false;
    }

    const uint32_t maxDim = animated ? kAnimMaxDim : kStillMaxDim;
    const uint64_t maxPixels = animated ? kAnimMaxPixels : kStillMaxPixels;
    uint32_t decodedW = 0, decodedH = 0;
    ComputeScaledSize(rawW, rawH, maxDim, maxPixels, decodedW, decodedH);
    const double scaleX = static_cast<double>(decodedW) / static_cast<double>(rawW);
    const double scaleY = static_cast<double>(decodedH) / static_cast<double>(rawH);
    const double scale = std::min(scaleX, scaleY);

    ImageMeta meta;
    meta.path = path;
    meta.format = format;
    meta.codecName = codecName;
    meta.srcWidth = rawW;
    meta.srcHeight = rawH;
    meta.width = decodedW;
    meta.height = decodedH;
    meta.scale = scale;
    meta.scaled = (decodedW != rawW || decodedH != rawH);
    meta.hasAlpha = HasAlphaFormat(container);
    meta.animated = animated;
    meta.frameCount = static_cast<int>(frameCount);
    meta.fileSize = FileSizeOf(path);

    std::vector<int> webpDelays;

    std::vector<uint8_t> pixels;
    if (gif) {
        // GIF frame 0 is a sub-rect; composite onto a transparent logical canvas.
        std::vector<uint8_t> canvas(static_cast<size_t>(decodedW) * decodedH * 4, 0);
        GifFrameDesc desc;
        if (!ReadGifFrameDesc(factory.Get(), frame0.Get(), desc)) {
            error = L"无法读取 GIF 帧信息";
            return false;
        }
        std::vector<uint8_t> sub;
        int dx = 0, dy = 0, dw = 0, dh = 0;
        if (!DecodeGifSubframe(factory.Get(), frame0.Get(), desc, scale, decodedW, decodedH, sub, dx, dy, dw, dh,
                               error)) {
            return false;
        }
        CompositeOntoCanvas(canvas, decodedW, decodedH, sub, dw, dh, dx, dy);
        pixels.swap(canvas);
        meta.firstDelayMs = animated ? ClampGifDelay(desc.delayCs) : 100;
    } else {
        if (!ConvertToPBGRA(factory.Get(), frame0.Get(), decodedW, decodedH, pixels, error)) {
            return false;
        }
        if (animated && webp) {
            if (!ReadWebpFrameDelays(path, webpDelays) ||
                static_cast<int>(webpDelays.size()) != static_cast<int>(frameCount)) {
                webpDelays.assign(frameCount, 100);
            }
            meta.firstDelayMs = webpDelays[0];
        } else {
            meta.firstDelayMs = 100;
        }
    }

    if (!animated) {
        meta.exifOrientation = ReadExifOrientation(frame0.Get());
    } else {
        meta.exifOrientation = 1;
    }

    FrameBuffer first;
    first.width = static_cast<int>(decodedW);
    first.height = static_cast<int>(decodedH);
    first.pixels = std::move(pixels);
    first.delayMs = meta.firstDelayMs;

    out.meta = std::move(meta);
    out.firstFrame = std::move(first);
    return true;
}

// ============================================================================
// AnimationStream
// ============================================================================

struct AnimationStream::Impl {
    std::wstring path;
    std::thread worker;
    std::mutex mutex;
    std::condition_variable canPush;
    std::deque<FrameBuffer> queue;
    std::atomic<bool> stop{false};
    bool started = false;

    std::mutex errorMutex;
    std::wstring error;

    void SetError(std::wstring text) {
        std::lock_guard<std::mutex> lock(errorMutex);
        if (error.empty()) error = std::move(text);
    }

    bool HasError() {
        std::lock_guard<std::mutex> lock(errorMutex);
        return !error.empty();
    }

    std::wstring ErrorText() {
        std::lock_guard<std::mutex> lock(errorMutex);
        return error;
    }

    bool Push(FrameBuffer&& frame) {
        std::unique_lock<std::mutex> lock(mutex);
        canPush.wait(lock, [this] { return stop.load() || queue.size() < kAnimQueueDepth; });
        if (stop.load()) return false;
        queue.push_back(std::move(frame));
        return true;
    }

    bool TryPop(FrameBuffer& out) {
        {
            std::lock_guard<std::mutex> lock(mutex);
            if (queue.empty()) return false;
            out = std::move(queue.front());
            queue.pop_front();
        }
        canPush.notify_one();
        return true;
    }

    static void ThrowHr(const wchar_t* what, HRESULT hr) {
        throw std::runtime_error(WideToUtf8(std::wstring(what) + L"：" + HrText(hr)));
    }

    static void ThrowText(const std::wstring& what) {
        throw std::runtime_error(WideToUtf8(what));
    }

    void Run() {
        try {
            ComInit com(COINIT_MULTITHREADED);
            auto factory = CreateFactory();
            if (!factory) ThrowText(L"无法创建 WIC 图像解码器");
            ComPtr<IWICBitmapDecoder> decoder;
            HRESULT hr = factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ,
                                                            WICDecodeMetadataCacheOnDemand, &decoder);
            if (FAILED(hr)) ThrowHr(L"无法打开动画文件", hr);
            GUID container{};
            hr = decoder->GetContainerFormat(&container);
            if (FAILED(hr)) ThrowHr(L"无法识别动画格式", hr);
            UINT frameCount = 0;
            hr = decoder->GetFrameCount(&frameCount);
            if (FAILED(hr) || frameCount < 2) ThrowText(L"动画帧数量不足");

            if (IsGif(container)) {
                ComPtr<IWICBitmapFrameDecode> frame0;
                hr = decoder->GetFrame(0, &frame0);
                if (FAILED(hr)) ThrowHr(L"无法读取 GIF 首帧", hr);
                UINT rawW = 0, rawH = 0;
                uint32_t gw = 0, gh = 0;
                if (ReadGifLogicalSize(path, gw, gh)) {
                    rawW = gw;
                    rawH = gh;
                } else {
                    frame0->GetSize(&rawW, &rawH);
                }
                uint32_t canvasW = 0, canvasH = 0;
                ComputeScaledSize(rawW, rawH, kAnimMaxDim, kAnimMaxPixels, canvasW, canvasH);
                const double scale = std::min(static_cast<double>(canvasW) / rawW,
                                              static_cast<double>(canvasH) / rawH);
                std::vector<uint8_t> canvas(static_cast<size_t>(canvasW) * canvasH * 4, 0);
                frame0.Reset();
                bool firstPass = true;
                while (!stop.load()) {
                    if (firstPass) canvas.assign(static_cast<size_t>(canvasW) * canvasH * 4, 0);
                    for (UINT i = 0; i < frameCount && !stop.load(); ++i) {
                        ComPtr<IWICBitmapFrameDecode> frame;
                        hr = decoder->GetFrame(i, &frame);
                        if (FAILED(hr)) ThrowHr(L"读取 GIF 帧失败", hr);
                        GifFrameDesc desc;
                        if (!ReadGifFrameDesc(factory.Get(), frame.Get(), desc)) ThrowText(L"无法读取 GIF 帧信息");
                        std::vector<uint8_t> saved;
                        if (desc.disposal == 3) saved = canvas;
                        std::vector<uint8_t> sub;
                        int dx = 0, dy = 0, dw = 0, dh = 0;
                        std::wstring convError;
                        if (!DecodeGifSubframe(factory.Get(), frame.Get(), desc, scale, canvasW, canvasH, sub, dx, dy,
                                               dw, dh, convError)) {
                            ThrowText(convError);
                        }
                        CompositeOntoCanvas(canvas, canvasW, canvasH, sub, dw, dh, dx, dy);
                        const bool skip = firstPass && i == 0;
                        if (!skip) {
                            FrameBuffer fb;
                            fb.width = static_cast<int>(canvasW);
                            fb.height = static_cast<int>(canvasH);
                            fb.pixels = canvas;
                            fb.delayMs = ClampGifDelay(desc.delayCs);
                            if (!Push(std::move(fb))) return;
                        }
                        if (desc.disposal == 2) {
                            ClearCanvasRect(canvas, canvasW, canvasH, dx, dy, dw, dh);
                        } else if (desc.disposal == 3) {
                            canvas.swap(saved);
                        }
                    }
                    firstPass = false;
                }
                return;
            }

            if (IsWebp(container)) {
                ComPtr<IWICBitmapFrameDecode> frame0;
                hr = decoder->GetFrame(0, &frame0);
                if (FAILED(hr)) ThrowHr(L"无法读取 WebP 首帧", hr);
                UINT rawW = 0, rawH = 0;
                frame0->GetSize(&rawW, &rawH);
                uint32_t canvasW = 0, canvasH = 0;
                ComputeScaledSize(rawW, rawH, kAnimMaxDim, kAnimMaxPixels, canvasW, canvasH);
                std::vector<int> delays;
                if (!ReadWebpFrameDelays(path, delays) || static_cast<int>(delays.size()) != static_cast<int>(frameCount)) {
                    delays.assign(frameCount, 100);
                }
                frame0.Reset();
                bool firstPass = true;
                while (!stop.load()) {
                    for (UINT i = 0; i < frameCount && !stop.load(); ++i) {
                        const bool skip = firstPass && i == 0;
                        if (skip) continue;
                        ComPtr<IWICBitmapFrameDecode> frame;
                        hr = decoder->GetFrame(i, &frame);
                        if (FAILED(hr)) ThrowHr(L"读取 WebP 帧失败", hr);
                        FrameBuffer fb;
                        fb.width = static_cast<int>(canvasW);
                        fb.height = static_cast<int>(canvasH);
                        std::wstring convError;
                        if (!ConvertToPBGRA(factory.Get(), frame.Get(), canvasW, canvasH, fb.pixels, convError)) {
                            ThrowText(convError);
                        }
                        fb.delayMs = delays[i];
                        if (!Push(std::move(fb))) return;
                    }
                    firstPass = false;
                }
                return;
            }

            ThrowText(L"该格式不支持动画播放");
        } catch (const std::exception& e) {
            if (!stop.load()) SetError(Utf8ToWide(e.what()));
        } catch (...) {
            if (!stop.load()) SetError(L"动画解码发生未知错误");
        }
    }
};

AnimationStream::AnimationStream(std::wstring path) : impl_(std::make_unique<Impl>()) {
    impl_->path = std::move(path);
}

AnimationStream::~AnimationStream() {
    Stop();
}

void AnimationStream::Start() {
    Impl* impl = impl_.get();
    std::lock_guard<std::mutex> lock(impl->mutex);
    if (impl->started) return;
    impl->started = true;
    impl->worker = std::thread([impl] { impl->Run(); });
}

void AnimationStream::Stop() {
    Impl* impl = impl_.get();
    impl->stop.store(true);
    impl->canPush.notify_all();
    if (impl->worker.joinable()) impl->worker.join();
}

bool AnimationStream::TryPop(FrameBuffer& out) {
    return impl_->TryPop(out);
}

std::wstring AnimationStream::ErrorText() {
    return impl_->ErrorText();
}

bool AnimationStream::HasError() {
    return impl_->HasError();
}
