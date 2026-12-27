#pragma once
#include "common.h"

#include <wrl/client.h>

// Decode limits. Larger sources are downscaled with WIC high-quality scaling.
inline constexpr uint32_t kStillMaxDim = 12000;
inline constexpr uint64_t kStillMaxPixels = 40000000ull;
inline constexpr uint32_t kAnimMaxDim = 8192;
inline constexpr uint64_t kAnimMaxPixels = 16000000ull;

struct FrameBuffer {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> pixels;  // premultiplied BGRA (PBGRA), stride = width * 4
    int delayMs = 100;

    void FlipHorizontal() {
        for (int y = 0; y < height; ++y) {
            uint8_t* row = pixels.data() + static_cast<size_t>(y) * width * 4;
            for (int x = 0; x < width / 2; ++x) {
                uint32_t* a = reinterpret_cast<uint32_t*>(row + x * 4);
                uint32_t* b = reinterpret_cast<uint32_t*>(row + (width - 1 - x) * 4);
                std::swap(*a, *b);
            }
        }
    }

    void FlipVertical() {
        for (int y = 0; y < height / 2; ++y) {
            uint8_t* a = pixels.data() + static_cast<size_t>(y) * width * 4;
            uint8_t* b = pixels.data() + static_cast<size_t>(height - 1 - y) * width * 4;
            std::swap_ranges(a, a + static_cast<size_t>(width) * 4, b);
        }
    }
};

struct ImageMeta {
    std::wstring path;
    std::wstring format;       // JPG / PNG / GIF / WebP / BMP / TIFF / ICO
    std::wstring codecName;    // friendly decoder name when available
    uint32_t srcWidth = 0;     // raw logical dimensions before EXIF orientation
    uint32_t srcHeight = 0;
    uint32_t width = 0;        // decoded (possibly downscaled) dimensions, before EXIF orientation
    uint32_t height = 0;
    double scale = 1.0;
    bool scaled = false;
    bool hasAlpha = false;
    bool animated = false;
    int frameCount = 1;
    int exifOrientation = 1;   // EXIF 1..8, always 1 for animations
    int firstDelayMs = 100;
    uint64_t fileSize = 0;
};

struct ImageLoadResult {
    ImageMeta meta;
    FrameBuffer firstFrame;
};

// Resolve EXIF orientation to display size (5..8 swap width/height).
void DisplayedSizeForOrientation(int orientation, uint32_t w, uint32_t h, uint32_t& outW, uint32_t& outH);

// Decode the first frame of an image (GIF is composited to its logical canvas).
// Thread-safe: creates its own WIC factory. Fails for video extensions (use VideoPlayer).
bool DecodeImageFirstFrame(const std::wstring& path, ImageLoadResult& out, std::wstring& error);

// Streaming decoder for animated GIF / animated WebP. The loader already showed
// frame 0, so the stream starts at frame 1 and loops forever until stopped.
class AnimationStream {
public:
    explicit AnimationStream(std::wstring path);
    ~AnimationStream();
    AnimationStream(const AnimationStream&) = delete;
    AnimationStream& operator=(const AnimationStream&) = delete;

    void Start();
    void Stop();

    // Non-blocking; returns the next decoded full-canvas frame if ready.
    bool TryPop(FrameBuffer& out);
    std::wstring ErrorText();
    bool HasError();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
