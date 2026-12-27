#include "app.h"
#include "draw_util.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace
{
constexpr UINT32 kColorBg = 0x0B0C0F;
}

bool App::CreateDeviceResources()
{
    if (renderTarget_)
    {
        return true;
    }
    if (!d2dFactory_ || !hwnd_)
    {
        return false;
    }

    RECT rc{};
    GetClientRect(hwnd_, &rc);
    const UINT w = static_cast<UINT>(std::max<LONG>(1, rc.right - rc.left));
    const UINT h = static_cast<UINT>(std::max<LONG>(1, rc.bottom - rc.top));

    const D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_DEFAULT,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96.0f, 96.0f);
    const D2D1_HWND_RENDER_TARGET_PROPERTIES hwndProps =
        D2D1::HwndRenderTargetProperties(hwnd_, D2D1::SizeU(w, h), D2D1_PRESENT_OPTIONS_NONE);

    HRESULT hr = d2dFactory_->CreateHwndRenderTarget(&props, &hwndProps, renderTarget_.GetAddressOf());
    if (FAILED(hr))
    {
        renderTarget_.Reset();
        LogLine(L"CreateHwndRenderTarget failed: 0x%08X", static_cast<unsigned>(hr));
        return false;
    }

    if (!CreateBrushes() || !CreateCheckerBrush())
    {
        DiscardDeviceResources();
        return false;
    }
    bitmapDirty_ = true;
    return true;
}

bool App::CreateBrushes()
{
    auto solid = [this](ComPtr<ID2D1SolidColorBrush>& brush, UINT32 rgb, float alpha = 1.0f) -> bool
    {
        brush.Reset();
        return SUCCEEDED(renderTarget_->CreateSolidColorBrush(UiColor(rgb, alpha), brush.GetAddressOf()));
    };

    if (!solid(bgBrush_, kColorBg) || !solid(iconBrush_, 0xE8EAED) ||
        !solid(iconDisabledBrush_, 0x5D626B) || !solid(iconActiveBrush_, 0x8DC0FF) ||
        !solid(textPrimaryBrush_, 0xF2F4F7) || !solid(textSecondaryBrush_, 0xA9AEB7) ||
        !solid(textDimBrush_, 0x70757F) || !solid(hoverBrush_, 0xFFFFFF, 0.07f) ||
        !solid(pressedBrush_, 0xFFFFFF, 0.13f) || !solid(activeBgBrush_, 0x7DB7FF, 0.16f) ||
        !solid(pillBrush_, 0x0A0C0F, 0.72f) || !solid(dividerBrush_, 0xFFFFFF, 0.09f) ||
        !solid(tooltipBrush_, 0x23262D, 0.98f) || !solid(accentBrush_, 0x7DB7FF) ||
        !solid(dangerBrush_, 0xF28B82) || !solid(toastBrush_, 0x1B1E24, 0.96f) ||
        !solid(progressTrackBrush_, 0xFFFFFF, 0.30f) ||
        !solid(progressFillBrush_, 0xFFFFFF, 0.96f) ||
        !solid(overlayBrush_, 0x000000, 0.68f) || !solid(panelBrush_, 0x171A20) ||
        !solid(panelBorderBrush_, 0xFFFFFF, 0.12f))
    {
        return false;
    }

    ComPtr<ID2D1GradientStopCollection> topStops;
    const D2D1_GRADIENT_STOP topStopsData[2] = {
        {0.0f, UiColor(0x050607, 0.88f)},
        {1.0f, UiColor(0x050607, 0.0f)},
    };
    HRESULT hr = renderTarget_->CreateGradientStopCollection(topStopsData, 2, D2D1_GAMMA_2_2,
                                                             D2D1_EXTEND_MODE_CLAMP, topStops.GetAddressOf());
    if (FAILED(hr))
    {
        return false;
    }
    topGradientBrush_.Reset();
    const D2D1_LINEAR_GRADIENT_BRUSH_PROPERTIES topProps = D2D1::LinearGradientBrushProperties(
        D2D1::Point2F(0.0f, 0.0f), D2D1::Point2F(0.0f, toolbarHeight_ + S(28.0f)));
    hr = renderTarget_->CreateLinearGradientBrush(&topProps, nullptr, topStops.Get(),
                                                  topGradientBrush_.GetAddressOf());
    if (FAILED(hr))
    {
        return false;
    }

    ComPtr<ID2D1GradientStopCollection> bottomStops;
    const D2D1_GRADIENT_STOP bottomStopsData[2] = {
        {0.0f, UiColor(0x000000, 0.0f)},
        {1.0f, UiColor(0x000000, 0.72f)},
    };
    hr = renderTarget_->CreateGradientStopCollection(bottomStopsData, 2, D2D1_GAMMA_2_2,
                                                     D2D1_EXTEND_MODE_CLAMP, bottomStops.GetAddressOf());
    if (FAILED(hr))
    {
        return false;
    }
    bottomScrimBrush_.Reset();
    const D2D1_LINEAR_GRADIENT_BRUSH_PROPERTIES bottomProps = D2D1::LinearGradientBrushProperties(
        D2D1::Point2F(0.0f, 0.0f), D2D1::Point2F(0.0f, S(140.0f)));
    hr = renderTarget_->CreateLinearGradientBrush(&bottomProps, nullptr, bottomStops.Get(),
                                                  bottomScrimBrush_.GetAddressOf());
    return SUCCEEDED(hr);
}

bool App::CreateCheckerBrush()
{
    checkerBrush_.Reset();
    constexpr int tile = 16;
    constexpr int block = 8;
    std::vector<uint32_t> pixels(static_cast<size_t>(tile) * tile);
    for (int y = 0; y < tile; ++y)
    {
        for (int x = 0; x < tile; ++x)
        {
            const bool light = ((x / block) + (y / block)) % 2 == 0;
            pixels[static_cast<size_t>(y) * tile + x] = light ? 0xFF171A1F : 0xFF20242A;
        }
    }

    D2D1_BITMAP_PROPERTIES props{};
    props.pixelFormat = D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED);
    props.dpiX = 96.0f;
    props.dpiY = 96.0f;

    ComPtr<ID2D1Bitmap> tileBitmap;
    HRESULT hr = renderTarget_->CreateBitmap(D2D1::SizeU(tile, tile), pixels.data(), tile * 4, &props,
                                             tileBitmap.GetAddressOf());
    if (FAILED(hr))
    {
        return false;
    }

    D2D1_BITMAP_BRUSH_PROPERTIES brushProps{};
    brushProps.extendModeX = D2D1_EXTEND_MODE_WRAP;
    brushProps.extendModeY = D2D1_EXTEND_MODE_WRAP;
    brushProps.interpolationMode = D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR;
    hr = renderTarget_->CreateBitmapBrush(tileBitmap.Get(), &brushProps, nullptr,
                                          checkerBrush_.GetAddressOf());
    return SUCCEEDED(hr);
}

void App::DiscardDeviceResources()
{
    imageBitmap_.Reset();
    checkerBrush_.Reset();
    topGradientBrush_.Reset();
    bottomScrimBrush_.Reset();
    bgBrush_.Reset();
    iconBrush_.Reset();
    iconDisabledBrush_.Reset();
    iconActiveBrush_.Reset();
    textPrimaryBrush_.Reset();
    textSecondaryBrush_.Reset();
    textDimBrush_.Reset();
    hoverBrush_.Reset();
    pressedBrush_.Reset();
    activeBgBrush_.Reset();
    pillBrush_.Reset();
    dividerBrush_.Reset();
    tooltipBrush_.Reset();
    accentBrush_.Reset();
    dangerBrush_.Reset();
    toastBrush_.Reset();
    progressTrackBrush_.Reset();
    progressFillBrush_.Reset();
    overlayBrush_.Reset();
    panelBrush_.Reset();
    panelBorderBrush_.Reset();
    renderTarget_.Reset();

    bitmapW_ = 0;
    bitmapH_ = 0;
    bitmapDirty_ = true;
    bitmapIsVideo_ = false;
}

void App::DestructUiResources()
{
    DiscardDeviceResources();
    titleFormat_.Reset();
    smallFormat_.Reset();
    smallCenterFormat_.Reset();
    smallRightFormat_.Reset();
    headingCenterFormat_.Reset();
    errorBodyFormat_.Reset();
    buttonFormat_.Reset();
    percentFormat_.Reset();
    iconFormat_.Reset();
    tooltipFormat_.Reset();
    helpKeyFormat_.Reset();
    helpTextFormat_.Reset();
    aboutTitleFormat_.Reset();
    aboutTextFormat_.Reset();
    ellipsisSign_.Reset();
    d2dFactory_.Reset();
    dwriteFactory_.Reset();
    wicFactory_.Reset();
}

bool App::CreateTextFormats()
{
    if (!dwriteFactory_)
    {
        return false;
    }

    auto make = [this](ComPtr<IDWriteTextFormat>& out, const wchar_t* family, float size,
                       DWRITE_FONT_WEIGHT weight, DWRITE_TEXT_ALIGNMENT align,
                       DWRITE_WORD_WRAPPING wrap) -> bool
    {
        HRESULT hr = dwriteFactory_->CreateTextFormat(family, nullptr, weight, DWRITE_FONT_STYLE_NORMAL,
                                                      DWRITE_FONT_STRETCH_NORMAL, size * scale_, L"zh-CN",
                                                      out.GetAddressOf());
        if (FAILED(hr))
        {
            return false;
        }
        out->SetTextAlignment(align);
        out->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        out->SetWordWrapping(wrap);
        return true;
    };

    ComPtr<IDWriteTextFormat> title, smallLeft, smallCenter, smallRight, headingCenter, errorBody, button;
    ComPtr<IDWriteTextFormat> percent, icon, tooltip, helpKey, helpText, aboutTitle, aboutText;

    if (!make(title, L"Microsoft YaHei UI", 14.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD,
              DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_WORD_WRAPPING_NO_WRAP) ||
        !make(smallLeft, L"Microsoft YaHei UI", 12.5f, DWRITE_FONT_WEIGHT_NORMAL,
              DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_WORD_WRAPPING_NO_WRAP) ||
        !make(smallCenter, L"Microsoft YaHei UI", 12.5f, DWRITE_FONT_WEIGHT_NORMAL,
              DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_WORD_WRAPPING_NO_WRAP) ||
        !make(smallRight, L"Microsoft YaHei UI", 12.5f, DWRITE_FONT_WEIGHT_NORMAL,
              DWRITE_TEXT_ALIGNMENT_TRAILING, DWRITE_WORD_WRAPPING_NO_WRAP) ||
        !make(headingCenter, L"Microsoft YaHei UI", 20.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD,
              DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_WORD_WRAPPING_NO_WRAP) ||
        !make(errorBody, L"Microsoft YaHei UI", 13.0f, DWRITE_FONT_WEIGHT_NORMAL,
              DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_WORD_WRAPPING_WRAP) ||
        !make(button, L"Microsoft YaHei UI", 13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD,
              DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_WORD_WRAPPING_NO_WRAP) ||
        !make(percent, L"Microsoft YaHei UI", 12.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD,
              DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_WORD_WRAPPING_NO_WRAP) ||
        !make(icon, L"Segoe MDL2 Assets", 15.0f, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_CENTER,
              DWRITE_WORD_WRAPPING_NO_WRAP) ||
        !make(tooltip, L"Microsoft YaHei UI", 12.5f, DWRITE_FONT_WEIGHT_NORMAL,
              DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_WORD_WRAPPING_NO_WRAP) ||
        !make(helpKey, L"Consolas", 13.0f, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_TRAILING,
              DWRITE_WORD_WRAPPING_NO_WRAP) ||
        !make(helpText, L"Microsoft YaHei UI", 13.0f, DWRITE_FONT_WEIGHT_NORMAL,
              DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_WORD_WRAPPING_NO_WRAP) ||
        !make(aboutTitle, L"Microsoft YaHei UI", 26.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD,
              DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_WORD_WRAPPING_NO_WRAP) ||
        !make(aboutText, L"Microsoft YaHei UI", 13.0f, DWRITE_FONT_WEIGHT_NORMAL,
              DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_WORD_WRAPPING_WRAP))
    {
        return false;
    }

    ComPtr<IDWriteInlineObject> ellipsis;
    if (SUCCEEDED(dwriteFactory_->CreateEllipsisTrimmingSign(title.Get(), ellipsis.GetAddressOf())))
    {
        const DWRITE_TRIMMING trimming{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
        title->SetTrimming(&trimming, ellipsis.Get());
    }

    titleFormat_ = title;
    smallFormat_ = smallLeft;
    smallCenterFormat_ = smallCenter;
    smallRightFormat_ = smallRight;
    headingCenterFormat_ = headingCenter;
    errorBodyFormat_ = errorBody;
    buttonFormat_ = button;
    percentFormat_ = percent;
    iconFormat_ = icon;
    tooltipFormat_ = tooltip;
    helpKeyFormat_ = helpKey;
    helpTextFormat_ = helpText;
    aboutTitleFormat_ = aboutTitle;
    aboutTextFormat_ = aboutText;
    ellipsisSign_ = ellipsis;
    return true;
}

void App::UpdateBitmap()
{
    if (!renderTarget_ || !bitmapDirty_)
    {
        return;
    }

    const uint8_t* pixels = nullptr;
    UINT w = 0;
    UINT h = 0;
    bool isVideo = false;

    if (kind_ == MediaKind::Image && !loading_ && imageFrame_.width > 0 && imageFrame_.height > 0)
    {
        w = static_cast<UINT>(imageFrame_.width);
        h = static_cast<UINT>(imageFrame_.height);
        if (imageFrame_.pixels.size() >= static_cast<size_t>(w) * h * 4)
        {
            pixels = imageFrame_.pixels.data();
        }
    }
    else if (kind_ == MediaKind::Video && !loading_ && videoFrame_ && videoFrame_->width > 0 &&
             videoFrame_->height > 0)
    {
        w = static_cast<UINT>(videoFrame_->width);
        h = static_cast<UINT>(videoFrame_->height);
        if (videoFrame_->bgra.size() >= static_cast<size_t>(w) * h * 4)
        {
            pixels = videoFrame_->bgra.data();
            isVideo = true;
        }
    }

    if (!pixels || w == 0 || h == 0)
    {
        imageBitmap_.Reset();
        bitmapW_ = 0;
        bitmapH_ = 0;
        bitmapIsVideo_ = false;
        bitmapDirty_ = false;
        return;
    }

    HRESULT hr = E_FAIL;
    bool reused = false;
    if (imageBitmap_ && bitmapW_ == w && bitmapH_ == h && bitmapIsVideo_ == isVideo)
    {
        hr = imageBitmap_->CopyFromMemory(nullptr, pixels, w * 4);
        reused = SUCCEEDED(hr);
    }

    if (!reused)
    {
        imageBitmap_.Reset();
        D2D1_BITMAP_PROPERTIES props{};
        props.pixelFormat = D2D1::PixelFormat(
            DXGI_FORMAT_B8G8R8A8_UNORM,
            isVideo ? D2D1_ALPHA_MODE_IGNORE : D2D1_ALPHA_MODE_PREMULTIPLIED);
        props.dpiX = 96.0f;
        props.dpiY = 96.0f;
        hr = renderTarget_->CreateBitmap(D2D1::SizeU(w, h), pixels, w * 4, &props,
                                         imageBitmap_.GetAddressOf());
    }

    if (FAILED(hr))
    {
        imageBitmap_.Reset();
        bitmapW_ = 0;
        bitmapH_ = 0;
        bitmapIsVideo_ = false;
        bitmapDirty_ = false;
        LogLine(L"UpdateBitmap failed: 0x%08X", static_cast<unsigned>(hr));
        return;
    }

    bitmapW_ = w;
    bitmapH_ = h;
    bitmapIsVideo_ = isVideo;
    bitmapDirty_ = false;
}

void App::ComputeLayout()
{
    toolbarHeight_ = S(46.0f);
    if (toolbarHeight_ <= 0.0f)
    {
        toolbarHeight_ = 46.0f;
    }

    const float width = static_cast<float>(clientW_);
    toolbarRect_ = D2D1::RectF(0.0f, 0.0f, width, toolbarHeight_);
    progressTrackRect_ = D2D1::RectF(0.0f, 0.0f, 0.0f, 0.0f);
    progressHitRect_ = D2D1::RectF(0.0f, 0.0f, 0.0f, 0.0f);
    infoPillRect_ = D2D1::RectF(0.0f, 0.0f, 0.0f, 0.0f);
    buttons_.clear();
    separators_.clear();

    const bool hasFiles = files_.size() > 1;
    const bool imageMode = IsImageMode();
    const bool videoKind = kind_ == MediaKind::Video;
    const bool hasMedia = HasDisplayableMedia();
    const bool imageOps = imageMode && !meta_.animated;
    const bool hasImages = HasImageFiles();

    const float buttonW = S(34.0f);
    const float buttonH = S(34.0f);
    const float gap = S(2.0f);
    const float padX = S(10.0f);
    const float buttonY = std::max(0.0f, (toolbarHeight_ - buttonH) * 0.5f);
    float x = padX;

    auto addIcon = [&](ButtonId id, bool enabled, bool active)
    {
        UIButton b;
        b.id = id;
        b.rect = D2D1::RectF(x, buttonY, x + buttonW, buttonY + buttonH);
        b.textButton = false;
        b.enabled = enabled;
        b.active = active;
        buttons_.push_back(b);
        x += buttonW + gap;
    };
    auto addText = [&](ButtonId id, float w, bool enabled, bool active)
    {
        UIButton b;
        b.id = id;
        b.rect = D2D1::RectF(x, buttonY, x + w, buttonY + buttonH);
        b.textButton = true;
        b.enabled = enabled;
        b.active = active;
        buttons_.push_back(b);
        x += w + gap;
    };
    auto sep = [&]()
    {
        separators_.push_back(x + S(3.0f));
        x += S(8.0f);
    };

    addIcon(ButtonId::Prev, hasFiles, false);
    addIcon(ButtonId::Next, hasFiles, false);
    sep();
    addIcon(ButtonId::ZoomOut, hasMedia, false);
    addText(ButtonId::Fit, S(58.0f), hasMedia, fitMode_);
    addIcon(ButtonId::ZoomIn, hasMedia, false);
    sep();
    addIcon(ButtonId::RotateRight, imageOps, false);
    sep();
    addIcon(ButtonId::PlaySlideshow, videoKind ? (video_ != nullptr) : (hasImages && !loading_),
            videoKind ? videoState_.playing : slideshowActive_);
    if (videoKind)
    {
        addIcon(ButtonId::Loop, video_ != nullptr, videoLoop_);
    }

    const float moreLeft = std::max(padX, width - padX - buttonW);
    const float fullLeft = std::max(padX, moreLeft - gap - buttonW);
    if (fullLeft > x + S(14.0f))
    {
        separators_.push_back(fullLeft - S(7.0f));
    }

    UIButton full;
    full.id = ButtonId::Fullscreen;
    full.rect = D2D1::RectF(fullLeft, buttonY, fullLeft + buttonW, buttonY + buttonH);
    full.enabled = true;
    full.active = fullscreen_;
    buttons_.push_back(full);

    UIButton more;
    more.id = ButtonId::More;
    more.rect = D2D1::RectF(moreLeft, buttonY, moreLeft + buttonW, buttonY + buttonH);
    more.enabled = true;
    more.active = false;
    buttons_.push_back(more);

    const float height = static_cast<float>(clientH_);
    if (videoKind && videoState_.duration > 0.0)
    {
        const float trackW = std::min(S(420.0f), std::max(S(120.0f), width - S(200.0f)));
        const float trackH = S(4.0f);
        const float cx = width * 0.5f;
        const float bottomMargin = fullscreen_ ? S(32.0f) : S(24.0f);
        const float y = height - bottomMargin - trackH;
        if (width > S(80.0f) && y > toolbarHeight_ + S(8.0f))
        {
            progressTrackRect_ = D2D1::RectF(cx - trackW * 0.5f, y, cx + trackW * 0.5f, y + trackH);
            progressHitRect_ = D2D1::RectF(
                progressTrackRect_.left - S(14.0f), progressTrackRect_.top - S(14.0f),
                progressTrackRect_.right + S(14.0f), progressTrackRect_.bottom + S(14.0f));
        }
    }
}

D2D1_RECT_F App::ImageArea() const
{
    const float width = static_cast<float>(clientW_);
    const float height = static_cast<float>(clientH_);
    const float top = fullscreen_ ? 0.0f : toolbarHeight_;
    D2D1_RECT_F area = D2D1::RectF(0.0f, top, width, height);
    if (area.bottom < area.top)
    {
        area.bottom = area.top;
    }
    return area;
}

App::ViewMetrics App::ComputeViewMetrics()
{
    ViewMetrics v;
    v.area = ImageArea();
    const float areaW = std::max(0.0f, v.area.right - v.area.left);
    const float areaH = std::max(0.0f, v.area.bottom - v.area.top);
    const float cx = (v.area.left + v.area.right) * 0.5f;
    const float cy = (v.area.top + v.area.bottom) * 0.5f;

    if (sourceW_ <= 0 || sourceH_ <= 0 || displayW_ == 0 || displayH_ == 0)
    {
        v.zoom = fitMode_ ? 1.0 : zoom_;
        effectiveZoom_ = v.zoom;
        v.left = cx;
        v.top = cy;
        v.imageRect = D2D1::RectF(cx, cy, cx, cy);
        return v;
    }

    if (areaW <= 0.0f || areaH <= 0.0f)
    {
        v.zoom = fitMode_ ? 1.0 : zoom_;
        effectiveZoom_ = v.zoom;
        v.left = cx;
        v.top = cy;
        v.imageRect = D2D1::RectF(cx, cy, cx, cy);
        return v;
    }

    double z = 1.0;
    if (fitMode_)
    {
        const double fit = std::min(static_cast<double>(areaW) / displayW_,
                                    static_cast<double>(areaH) / displayH_);
        z = std::clamp(fit, 0.001, 1.0);
        panX_ = 0.0;
        panY_ = 0.0;
    }
    else
    {
        z = std::clamp(zoom_, 0.05, 32.0);
        zoom_ = z;
    }

    const double scaledW = displayW_ * z;
    const double scaledH = displayH_ * z;
    double panX = panX_;
    double panY = panY_;
    if (scaledW <= areaW)
    {
        panX = 0.0;
    }
    else
    {
        const double limit = (scaledW - areaW) * 0.5;
        panX = std::clamp(panX, -limit, limit);
    }
    if (scaledH <= areaH)
    {
        panY = 0.0;
    }
    else
    {
        const double limit = (scaledH - areaH) * 0.5;
        panY = std::clamp(panY, -limit, limit);
    }
    panX_ = panX;
    panY_ = panY;

    effectiveZoom_ = z;
    v.zoom = z;
    v.left = static_cast<float>(cx + panX - scaledW * 0.5);
    v.top = static_cast<float>(cy + panY - scaledH * 0.5);
    v.imageRect = D2D1::RectF(v.left, v.top, static_cast<float>(v.left + scaledW),
                              static_cast<float>(v.top + scaledH));
    return v;
}

void App::Render()
{
    if (clientW_ <= 0 || clientH_ <= 0)
    {
        return;
    }
    if (!CreateDeviceResources())
    {
        return;
    }

    UpdateBitmap();

    ID2D1RenderTarget* rt = renderTarget_.Get();
    rt->BeginDraw();
    rt->SetTransform(D2D1::Matrix3x2F::Identity());
    rt->Clear(UiColor(kColorBg));

    ViewMetrics view = ComputeViewMetrics();
    DrawImageArea(rt, view, view.area);

    if (IsChromeVisible())
    {
        DrawTopBar(rt);
        DrawButtons(rt);
        DrawInfoPill(rt);
        DrawVideoProgress(rt);
    }

    if (overlay_ == OverlayKind::None)
    {
        DrawToast(rt);
        DrawTooltip(rt);
    }
    else
    {
        DrawOverlay(rt);
    }

    const HRESULT hr = rt->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET)
    {
        DiscardDeviceResources();
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
    else if (FAILED(hr))
    {
        LogLine(L"EndDraw failed: 0x%08X", static_cast<unsigned>(hr));
    }
    else
    {
        videoLastPaint_ = NowSeconds();
    }
}

void App::DrawImageArea(ID2D1RenderTarget* rt, const ViewMetrics& view, const D2D1_RECT_F& area)
{
    if (!rt)
    {
        return;
    }
    const bool areaValid = area.right > area.left && area.bottom > area.top;
    if (areaValid)
    {
        rt->PushAxisAlignedClip(area, D2D1_ANTIALIAS_MODE_ALIASED);
    }
    rt->SetTransform(D2D1::Matrix3x2F::Identity());

    if (loading_)
    {
        DrawLoadingState(rt, area);
    }
    else if (!errorText_.empty())
    {
        DrawErrorState(rt, area);
    }
    else if (imageBitmap_ && displayW_ > 0 && displayH_ > 0 &&
             (kind_ == MediaKind::Image || kind_ == MediaKind::Video))
    {
        if (kind_ == MediaKind::Image && meta_.hasAlpha && checkerBrush_)
        {
            rt->FillRectangle(view.imageRect, checkerBrush_.Get());
        }
        const D2D1::Matrix3x2F transform =
            displayMatrix_ * D2D1::Matrix3x2F::Scale(static_cast<float>(view.zoom), static_cast<float>(view.zoom)) *
                                 D2D1::Matrix3x2F::Translation(view.left, view.top);
        rt->SetTransform(transform);
        const D2D1_RECT_F dest =
            D2D1::RectF(0.0f, 0.0f, static_cast<float>(bitmapW_), static_cast<float>(bitmapH_));
        rt->DrawBitmap(imageBitmap_.Get(), dest, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
        rt->SetTransform(D2D1::Matrix3x2F::Identity());
    }
    else
    {
        DrawEmptyState(rt, area);
    }

    if (areaValid)
    {
        rt->PopAxisAlignedClip();
    }
    rt->SetTransform(D2D1::Matrix3x2F::Identity());
}

void App::DrawEmptyState(ID2D1RenderTarget* rt, const D2D1_RECT_F& area)
{
    if (!rt || !headingCenterFormat_ || !smallCenterFormat_)
    {
        return;
    }
    const float areaW = area.right - area.left;
    const float areaH = area.bottom - area.top;
    if (areaW < S(40.0f) || areaH < S(90.0f))
    {
        return;
    }

    const float cx = (area.left + area.right) * 0.5f;
    const float logoSize = S(64.0f);
    const float logoCy = area.top + areaH * 0.36f;
    DrawLogo(rt, cx, logoCy, logoSize);

    const float headingTop = logoCy + logoSize * 0.5f + S(18.0f);
    DrawTextInRect(rt, headingCenterFormat_.Get(), L"打开图片开始浏览",
                   D2D1::RectF(area.left + S(20.0f), headingTop, area.right - S(20.0f), headingTop + S(30.0f)),
                   textPrimaryBrush_.Get());
    DrawTextInRect(rt, smallCenterFormat_.Get(), L"拖放文件或文件夹到窗口，或按 Ctrl+O 打开",
                   D2D1::RectF(area.left + S(20.0f), headingTop + S(34.0f), area.right - S(20.0f),
                               headingTop + S(56.0f)),
                   textSecondaryBrush_.Get());
    DrawTextInRect(rt, smallCenterFormat_.Get(), L"← → 切换 · 空格 幻灯片 · F11 全屏 · F1 快捷键",
                   D2D1::RectF(area.left + S(20.0f), headingTop + S(62.0f), area.right - S(20.0f),
                               headingTop + S(84.0f)),
                   textDimBrush_.Get());
}

void App::DrawLoadingState(ID2D1RenderTarget* rt, const D2D1_RECT_F& area)
{
    if (!rt || !buttonFormat_)
    {
        return;
    }
    const float areaW = area.right - area.left;
    const float areaH = area.bottom - area.top;
    if (areaW < S(40.0f) || areaH < S(60.0f))
    {
        return;
    }

    const float cx = (area.left + area.right) * 0.5f;
    const float logoCy = area.top + areaH * 0.43f;
    DrawLogo(rt, cx, logoCy, S(44.0f));
    DrawTextInRect(rt, buttonFormat_.Get(), L"正在加载...",
                   D2D1::RectF(area.left + S(20.0f), logoCy + S(34.0f), area.right - S(20.0f),
                               logoCy + S(62.0f)),
                   textSecondaryBrush_.Get());
}

void App::DrawErrorState(ID2D1RenderTarget* rt, const D2D1_RECT_F& area)
{
    if (!rt || !headingCenterFormat_ || !errorBodyFormat_)
    {
        return;
    }
    const float areaW = area.right - area.left;
    const float areaH = area.bottom - area.top;
    if (areaW < S(60.0f) || areaH < S(120.0f))
    {
        return;
    }

    const float top = area.top + areaH * 0.27f;
    DrawTextInRect(rt, aboutTitleFormat_.Get(), L"!",
                   D2D1::RectF(area.left, top, area.right, top + S(40.0f)), dangerBrush_.Get());
    DrawTextInRect(rt, headingCenterFormat_.Get(), L"无法打开此文件",
                   D2D1::RectF(area.left + S(20.0f), top + S(48.0f), area.right - S(20.0f),
                               top + S(78.0f)),
                   textPrimaryBrush_.Get());

    const float errorW = std::min(S(480.0f), std::max(S(80.0f), areaW - S(48.0f)));
    const float ex = (area.left + area.right) * 0.5f;
    DrawTextInRect(rt, errorBodyFormat_.Get(), errorText_,
                   D2D1::RectF(ex - errorW * 0.5f, top + S(84.0f), ex + errorW * 0.5f, top + S(168.0f)),
                   textSecondaryBrush_.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
    DrawTextInRect(rt, smallCenterFormat_.Get(),
                   files_.size() > 1 ? L"← → 可切换到其他文件" : L"请尝试打开其他文件",
                   D2D1::RectF(area.left + S(20.0f), top + S(176.0f), area.right - S(20.0f),
                               top + S(198.0f)),
                   textDimBrush_.Get());
}

void App::DrawLogo(ID2D1RenderTarget* rt, float centerX, float centerY, float size)
{
    if (!rt || !accentBrush_ || !textPrimaryBrush_ || size <= 0.0f)
    {
        return;
    }
    const float x = centerX - size * 0.5f;
    const float y = centerY - size * 0.5f;
    const D2D1_ROUNDED_RECT rr =
        D2D1::RoundedRect(D2D1::RectF(x, y, x + size, y + size), size * 0.22f, size * 0.22f);
    rt->FillRoundedRectangle(rr, accentBrush_.Get());
    rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(x + size * 0.69f, y + size * 0.29f), size * 0.075f,
                                  size * 0.075f),
                    textPrimaryBrush_.Get());

    if (!d2dFactory_)
    {
        return;
    }
    ComPtr<ID2D1PathGeometry> geometry;
    ComPtr<ID2D1GeometrySink> sink;
    if (FAILED(d2dFactory_->CreatePathGeometry(geometry.GetAddressOf())) ||
        FAILED(geometry->Open(sink.GetAddressOf())))
    {
        return;
    }

    sink->BeginFigure(D2D1::Point2F(x + size * 0.16f, y + size * 0.73f), D2D1_FIGURE_BEGIN_FILLED);
    sink->AddLine(D2D1::Point2F(x + size * 0.40f, y + size * 0.42f));
    sink->AddLine(D2D1::Point2F(x + size * 0.58f, y + size * 0.73f));
    sink->EndFigure(D2D1_FIGURE_END_CLOSED);

    sink->BeginFigure(D2D1::Point2F(x + size * 0.47f, y + size * 0.73f), D2D1_FIGURE_BEGIN_FILLED);
    sink->AddLine(D2D1::Point2F(x + size * 0.67f, y + size * 0.50f));
    sink->AddLine(D2D1::Point2F(x + size * 0.85f, y + size * 0.73f));
    sink->EndFigure(D2D1_FIGURE_END_CLOSED);

    if (SUCCEEDED(sink->Close()))
    {
        rt->FillGeometry(geometry.Get(), textPrimaryBrush_.Get());
    }
}
