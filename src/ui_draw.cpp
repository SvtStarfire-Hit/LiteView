#include "app.h"
#include "draw_util.h"

#include <algorithm>
#include <cmath>
#include <string>

std::wstring App::ButtonTooltip(ButtonId id) const
{
    switch (id)
    {
    case ButtonId::Prev:
        return L"上一张 (←)";
    case ButtonId::Next:
        return L"下一张 (→)";
    case ButtonId::ZoomOut:
        return L"缩小 (-)";
    case ButtonId::Fit:
        return L"适应窗口 (0)";
    case ButtonId::ZoomIn:
        return L"放大 (+)";
    case ButtonId::RotateRight:
        return L"向右旋转 (R)";
    case ButtonId::PlaySlideshow:
        return kind_ == MediaKind::Video ? L"播放 / 暂停 (空格)" : L"幻灯片播放 / 停止 (空格)";
    case ButtonId::Loop:
        return L"循环播放 (L)";
    case ButtonId::Fullscreen:
        return L"全屏 / 退出全屏 (F11)";
    case ButtonId::More:
        return L"更多操作";
    default:
        return {};
    }
}

std::wstring App::ButtonLabel(ButtonId id) const
{
    switch (id)
    {
    case ButtonId::Fit:
        if (HasDisplayableMedia())
        {
            long pct = std::lround(effectiveZoom_ * 100.0);
            pct = std::clamp(pct, 1L, 3200L);
            return std::to_wstring(pct) + L"%";
        }
        return L"适应";
    case ButtonId::Prev:
        return L"\uE76B";
    case ButtonId::Next:
        return L"\uE76C";
    case ButtonId::ZoomOut:
        return L"\uE71F";
    case ButtonId::ZoomIn:
        return L"\uE8A3";
    case ButtonId::RotateRight:
        return L"\uE7AD";
    case ButtonId::PlaySlideshow:
        if (kind_ == MediaKind::Video)
        {
            return videoState_.playing ? L"\uE769" : L"\uE768";
        }
        return slideshowActive_ ? L"\uE769" : L"\uE768";
    case ButtonId::Loop:
        return L"\uE8EE";
    case ButtonId::Fullscreen:
        return fullscreen_ ? L"\uE73F" : L"\uE740";
    case ButtonId::More:
        return L"\uE712";
    default:
        return {};
    }
}

std::wstring App::BuildInfoText() const
{
    std::wstring text;
    if (kind_ == MediaKind::Video)
    {
        const uint32_t w = videoState_.width > 0 ? static_cast<uint32_t>(videoState_.width) : displayW_;
        const uint32_t h = videoState_.height > 0 ? static_cast<uint32_t>(videoState_.height) : displayH_;
        const std::wstring label = FormatLabelForExtension(ExtensionOf(currentPath_));
        text = label == L"文件" ? L"视频" : label;
        if (w > 0 && h > 0)
        {
            text += L" · " + std::to_wstring(w) + L" × " + std::to_wstring(h);
        }
        if (videoState_.duration > 0.0)
        {
            text += L" · " + FormatDuration(videoState_.duration);
        }
        if (videoState_.hasAudioStream && !videoState_.hasAudio)
        {
            text += L" · 无音频输出";
        }
    }
    else if (kind_ == MediaKind::Image)
    {
        text = meta_.format.empty() ? L"图像" : meta_.format;
        if (displayW_ > 0 && displayH_ > 0)
        {
            text += L" · " + std::to_wstring(displayW_) + L" × " + std::to_wstring(displayH_);
        }
        if (meta_.animated)
        {
            text += L" · " + std::to_wstring(std::max(1, meta_.frameCount)) + L" 帧";
        }
        if (meta_.scaled)
        {
            text += L" · 已降采样";
        }
        if (meta_.fileSize > 0)
        {
            text += L" · " + FormatFileSize(meta_.fileSize);
        }
    }
    else
    {
        return {};
    }

    if (files_.size() > 1 && currentIndex_ < files_.size())
    {
        text += L" · " + std::to_wstring(currentIndex_ + 1) + L"/" + std::to_wstring(files_.size());
    }
    return text;
}

std::wstring App::BuildProgressTimeText() const
{
    if (kind_ != MediaKind::Video || videoState_.duration <= 0.0)
    {
        return {};
    }
    const double position = progressDragging_ ? progressDragPos_ : videoState_.position;
    const double clamped = std::clamp(position, 0.0, videoState_.duration);
    return FormatDuration(clamped) + L" / " + FormatDuration(videoState_.duration);
}

void App::DrawTopBar(ID2D1RenderTarget* rt)
{
    if (!rt)
    {
        return;
    }

    if (fullscreen_ && topGradientBrush_)
    {
        const D2D1_RECT_F topRect =
            D2D1::RectF(0.0f, 0.0f, static_cast<float>(clientW_), toolbarHeight_ + S(28.0f));
        rt->FillRectangle(topRect, topGradientBrush_.Get());
    }
    else if (panelBrush_)
    {
        rt->FillRectangle(toolbarRect_, panelBrush_.Get());
        if (dividerBrush_)
        {
            rt->FillRectangle(D2D1::RectF(0.0f, toolbarHeight_ - S(0.5f), static_cast<float>(clientW_),
                                          toolbarHeight_),
                              dividerBrush_.Get());
        }
    }

    if (dividerBrush_)
    {
        const float y1 = toolbarHeight_ * 0.27f;
        const float y2 = toolbarHeight_ * 0.73f;
        for (const float x : separators_)
        {
            rt->FillRectangle(D2D1::RectF(x, y1, x + S(1.0f), y2), dividerBrush_.Get());
        }
    }

    if (!titleFormat_ || !textPrimaryBrush_)
    {
        return;
    }

    float leftEnd = S(10.0f);
    float rightStart = static_cast<float>(clientW_);
    for (const UIButton& b : buttons_)
    {
        if (b.id == ButtonId::Fullscreen || b.id == ButtonId::More)
        {
            rightStart = std::min(rightStart, b.rect.left);
        }
        else
        {
            leftEnd = std::max(leftEnd, b.rect.right);
        }
    }

    const float titleLeft = leftEnd + S(12.0f);
    const float titleRight = rightStart - S(12.0f);
    if (titleRight <= titleLeft + S(16.0f))
    {
        return;
    }

    const std::wstring title = currentPath_.empty() ? L"LiteView" : FileNameOf(currentPath_);
    DrawTextInRect(rt, titleFormat_.Get(), title,
                   D2D1::RectF(titleLeft, 0.0f, titleRight, toolbarHeight_), textPrimaryBrush_.Get());
}

void App::DrawButtons(ID2D1RenderTarget* rt)
{
    if (!rt)
    {
        return;
    }

    for (const UIButton& b : buttons_)
    {
        if (b.id == ButtonId::None)
        {
            continue;
        }
        bool active = false;
        switch (b.id)
        {
        case ButtonId::Fit:
            active = fitMode_;
            break;
        case ButtonId::PlaySlideshow:
            active = kind_ == MediaKind::Video ? videoState_.playing : slideshowActive_;
            break;
        case ButtonId::Loop:
            active = videoLoop_;
            break;
        case ButtonId::Fullscreen:
            active = fullscreen_;
            break;
        default:
            break;
        }

        ID2D1Brush* background = nullptr;
        if (b.enabled && pressedButton_ == b.id)
        {
            background = pressedBrush_.Get();
        }
        else if (b.enabled && hoverButton_ == b.id)
        {
            background = hoverBrush_.Get();
        }
        else if (active && b.id != ButtonId::Fit)
        {
            background = activeBgBrush_.Get();
        }

        if (background)
        {
            rt->FillRoundedRectangle(
                D2D1::RoundedRect(b.rect, S(7.0f), S(7.0f)), background);
        }

        const std::wstring label = ButtonLabel(b.id);
        if (label.empty())
        {
            continue;
        }

        ID2D1Brush* foreground = nullptr;
        if (!b.enabled)
        {
            foreground = iconDisabledBrush_.Get();
        }
        else if (b.textButton)
        {
            foreground = (b.id == ButtonId::Fit && active) ? accentBrush_.Get() : textPrimaryBrush_.Get();
        }
        else if (active)
        {
            foreground = iconActiveBrush_.Get();
        }
        else
        {
            foreground = iconBrush_.Get();
        }
        if (!foreground)
        {
            continue;
        }

        if (b.textButton)
        {
            DrawTextInRect(rt, percentFormat_.Get(), label, b.rect, foreground);
        }
        else
        {
            DrawTextInRect(rt, iconFormat_.Get(), label, b.rect, foreground);
        }
    }
}

void App::DrawInfoPill(ID2D1RenderTarget* rt)
{
    if (!rt || !infoVisible_ || !smallFormat_ || !dwriteFactory_ || !textPrimaryBrush_ ||
        !pillBrush_ || !IsChromeVisible() || (!IsImageMode() && !IsVideoMode()))
    {
        return;
    }

    const std::wstring text = BuildInfoText();
    if (text.empty())
    {
        return;
    }

    const D2D1_RECT_F area = ImageArea();
    const float areaW = area.right - area.left;
    if (areaW < S(80.0f))
    {
        return;
    }

    const float padX = S(11.0f);
    const float pillH = S(24.0f);
    const float maxPillW = std::max(S(80.0f), areaW - S(28.0f));
    const float maxTextW = std::max(S(40.0f), maxPillW - padX * 2.0f);

    ComPtr<IDWriteTextLayout> layout;
    const HRESULT hr = dwriteFactory_->CreateTextLayout(
        text.c_str(), static_cast<UINT32>(text.size()), smallFormat_.Get(), maxTextW, pillH,
        layout.GetAddressOf());
    if (FAILED(hr))
    {
        return;
    }

    DWRITE_TEXT_METRICS tm{};
    layout->GetMetrics(&tm);
    const float textW = std::min(tm.widthIncludingTrailingWhitespace, maxTextW);
    const float pillW = std::min(maxPillW, textW + padX * 2.0f);
    const float x = area.left + S(14.0f);
    const float y = area.top + (fullscreen_ ? toolbarHeight_ : 0.0f) + S(12.0f);
    if (y + pillH > area.bottom - S(4.0f))
    {
        return;
    }

    const D2D1_RECT_F pill = D2D1::RectF(x, y, x + pillW, y + pillH);
    const D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(pill, pillH * 0.5f, pillH * 0.5f);
    rt->FillRoundedRectangle(rr, pillBrush_.Get());
    if (panelBorderBrush_)
    {
        rt->DrawRoundedRectangle(rr, panelBorderBrush_.Get(), S(1.0f));
    }
    rt->DrawTextLayout(D2D1::Point2F(x + padX, y), layout.Get(), textPrimaryBrush_.Get(),
                       D2D1_DRAW_TEXT_OPTIONS_CLIP);
    infoPillRect_ = pill;
}

void App::DrawVideoProgress(ID2D1RenderTarget* rt)
{
    if (!rt || !IsVideoMode() || !IsChromeVisible() || videoState_.duration <= 0.0 ||
        progressTrackRect_.right <= progressTrackRect_.left)
    {
        return;
    }
    if (!smallCenterFormat_ || !textPrimaryBrush_ || !progressTrackBrush_ || !progressFillBrush_)
    {
        return;
    }

    const float clientW = static_cast<float>(clientW_);
    const float clientH = static_cast<float>(clientH_);
    if (bottomScrimBrush_)
    {
        rt->FillRectangle(
            D2D1::RectF(0.0f, std::max(0.0f, clientH - S(140.0f)), clientW, clientH),
            bottomScrimBrush_.Get());
    }

    const std::wstring time = BuildProgressTimeText();
    if (!time.empty())
    {
        DrawTextInRect(rt, smallCenterFormat_.Get(), time,
                       D2D1::RectF(progressTrackRect_.left, progressTrackRect_.top - S(28.0f),
                                   progressTrackRect_.right, progressTrackRect_.top - S(6.0f)),
                       textPrimaryBrush_.Get());
    }

    const double position = progressDragging_ ? progressDragPos_ : videoState_.position;
    const float fraction =
        static_cast<float>(std::clamp(position / videoState_.duration, 0.0, 1.0));
    const D2D1_RECT_F track = progressTrackRect_;
    const float radius = (track.bottom - track.top) * 0.5f;
    rt->FillRoundedRectangle(D2D1::RoundedRect(track, radius, radius), progressTrackBrush_.Get());

    const float fillW = (track.right - track.left) * fraction;
    if (fillW > 0.01f)
    {
        const float fillRadius = std::min(radius, fillW * 0.5f);
        rt->FillRoundedRectangle(
            D2D1::RoundedRect(D2D1::RectF(track.left, track.top, track.left + fillW, track.bottom),
                              fillRadius, fillRadius),
            progressFillBrush_.Get());
    }

    const float knobX = track.left + fillW;
    const float knobY = (track.top + track.bottom) * 0.5f;
    const float knobR = progressDragging_ ? S(6.0f) : S(4.5f);
    rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(knobX, knobY), knobR, knobR),
                    progressFillBrush_.Get());
}

void App::DrawToast(ID2D1RenderTarget* rt)
{
    if (!rt || !smallFormat_ || !dwriteFactory_ || !textPrimaryBrush_ || !toastBrush_ ||
        overlay_ != OverlayKind::None)
    {
        return;
    }
    if (toastText_.empty() || NowSeconds() >= toastUntil_)
    {
        return;
    }

    const float clientW = static_cast<float>(clientW_);
    const float clientH = static_cast<float>(clientH_);
    const float maxPillW = std::clamp(clientW - S(48.0f), S(180.0f), S(560.0f));
    const float padX = S(14.0f);
    const float pillH = S(34.0f);
    const float maxTextW = std::max(S(80.0f), maxPillW - padX * 2.0f);

    ComPtr<IDWriteTextLayout> layout;
    const HRESULT hr = dwriteFactory_->CreateTextLayout(
        toastText_.c_str(), static_cast<UINT32>(toastText_.size()), smallFormat_.Get(), maxTextW, pillH,
        layout.GetAddressOf());
    if (FAILED(hr))
    {
        return;
    }

    DWRITE_TEXT_METRICS tm{};
    layout->GetMetrics(&tm);
    const float textW = std::min(tm.widthIncludingTrailingWhitespace, maxTextW);
    const float pillW = std::min(maxPillW, textW + padX * 2.0f);

    float bottom = clientH - S(24.0f);
    if (kind_ == MediaKind::Video && IsChromeVisible() &&
        progressTrackRect_.right > progressTrackRect_.left)
    {
        bottom = progressHitRect_.top - S(8.0f);
    }
    const float y = std::max(S(4.0f), bottom - pillH);
    const float x = (clientW - pillW) * 0.5f;

    const D2D1_RECT_F pill = D2D1::RectF(x, y, x + pillW, y + pillH);
    const D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(pill, pillH * 0.5f, pillH * 0.5f);
    rt->FillRoundedRectangle(rr, toastBrush_.Get());
    if (panelBorderBrush_)
    {
        rt->DrawRoundedRectangle(rr, panelBorderBrush_.Get(), S(1.0f));
    }
    rt->DrawTextLayout(D2D1::Point2F(x + padX, y), layout.Get(), textPrimaryBrush_.Get(),
                       D2D1_DRAW_TEXT_OPTIONS_CLIP);
}

void App::DrawTooltip(ID2D1RenderTarget* rt)
{
    if (!rt || !tooltipFormat_ || !tooltipBrush_ || !textPrimaryBrush_ || !dwriteFactory_ ||
        overlay_ != OverlayKind::None)
    {
        return;
    }
    if (tooltipButton_ == ButtonId::None || hoverButton_ != tooltipButton_ ||
        GetTickCount64() < tooltipShowAt_ || !IsChromeVisible())
    {
        return;
    }

    const D2D1_RECT_F* target = nullptr;
    for (const UIButton& b : buttons_)
    {
        if (b.id == tooltipButton_)
        {
            target = &b.rect;
            break;
        }
    }
    if (!target)
    {
        return;
    }

    const std::wstring text = ButtonTooltip(tooltipButton_);
    if (text.empty())
    {
        return;
    }

    const float padX = S(10.0f);
    const float pillH = S(28.0f);
    const float maxTextW = S(420.0f);
    ComPtr<IDWriteTextLayout> layout;
    const HRESULT hr = dwriteFactory_->CreateTextLayout(
        text.c_str(), static_cast<UINT32>(text.size()), tooltipFormat_.Get(), maxTextW, pillH,
        layout.GetAddressOf());
    if (FAILED(hr))
    {
        return;
    }

    DWRITE_TEXT_METRICS tm{};
    layout->GetMetrics(&tm);
    const float textW = std::min(tm.widthIncludingTrailingWhitespace, maxTextW);
    const float pillW = textW + padX * 2.0f;
    const float cx = (target->left + target->right) * 0.5f;
    float x = cx - pillW * 0.5f;
    x = std::clamp(x, S(8.0f), std::max(S(8.0f), static_cast<float>(clientW_) - pillW - S(8.0f)));
    const float y = target->bottom + S(8.0f);
    if (y + pillH > static_cast<float>(clientH_) - S(4.0f))
    {
        return;
    }

    const D2D1_RECT_F pill = D2D1::RectF(x, y, x + pillW, y + pillH);
    const D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(pill, S(6.0f), S(6.0f));
    rt->FillRoundedRectangle(rr, tooltipBrush_.Get());
    if (panelBorderBrush_)
    {
        rt->DrawRoundedRectangle(rr, panelBorderBrush_.Get(), S(1.0f));
    }
    rt->DrawTextLayout(D2D1::Point2F(x + padX, y), layout.Get(), textPrimaryBrush_.Get(),
                       D2D1_DRAW_TEXT_OPTIONS_CLIP);
}

void App::DrawOverlay(ID2D1RenderTarget* rt)
{
    if (!rt || overlay_ == OverlayKind::None)
    {
        return;
    }

    const float width = static_cast<float>(clientW_);
    const float height = static_cast<float>(clientH_);
    if (overlayBrush_)
    {
        rt->FillRectangle(D2D1::RectF(0.0f, 0.0f, width, height), overlayBrush_.Get());
    }
    if (width < S(20.0f) || height < S(20.0f))
    {
        return;
    }

    const float maxW = std::max(S(300.0f), width - S(40.0f));
    const float maxH = std::max(S(260.0f), height - S(40.0f));

    if (overlay_ == OverlayKind::Help)
    {
        const float panelW = std::min(S(660.0f), maxW);
        const float panelH = std::min(S(600.0f), maxH);
        const float left = (width - panelW) * 0.5f;
        const float top = (height - panelH) * 0.5f;
        const D2D1_RECT_F panelRect = D2D1::RectF(left, top, left + panelW, top + panelH);
        const D2D1_ROUNDED_RECT panelRR = D2D1::RoundedRect(panelRect, S(14.0f), S(14.0f));
        if (panelBrush_)
        {
            rt->FillRoundedRectangle(panelRR, panelBrush_.Get());
        }
        if (panelBorderBrush_)
        {
            rt->DrawRoundedRectangle(panelRR, panelBorderBrush_.Get(), S(1.0f));
        }

        if (aboutTitleFormat_ && textPrimaryBrush_)
        {
            DrawTextInRect(rt, aboutTitleFormat_.Get(), L"快捷键",
                           D2D1::RectF(panelRect.left, panelRect.top + S(14.0f), panelRect.right,
                                       panelRect.top + S(58.0f)),
                           textPrimaryBrush_.Get());
        }

        static const wchar_t* const kHelpRows[][2] = {
            {L"← / →", L"上一张 / 下一张"},
            {L"Home / End", L"第一张 / 最后一张"},
            {L"鼠标滚轮", L"上一张 / 下一张"},
            {L"Ctrl + 滚轮", L"放大 / 缩小"},
            {L"鼠标拖动", L"放大后平移画面"},
            {L"双击画面", L"全屏 / 退出全屏"},
            {L"空格 / S", L"幻灯片开始 / 停止（视频中空格为播放 / 暂停）"},
            {L"F / F11", L"全屏 / 退出全屏"},
            {L"+ / -", L"放大 / 缩小"},
            {L"0 / 1", L"适应窗口 / 实际大小"},
            {L"R / Shift+R", L"向右 / 向左旋转"},
            {L"H / Shift+H", L"水平 / 垂直翻转"},
            {L"I / L / T", L"信息 / 循环播放 / 窗口置顶"},
            {L"Ctrl+C", L"复制图片（Ctrl+Shift+C 复制路径）"},
            {L"Ctrl+O", L"打开文件（Ctrl+Shift+O 打开文件夹）"},
            {L"E / Delete", L"在资源管理器中显示 / 删除到回收站"},
            {L"F1 / ?", L"快捷键帮助"},
            {L"Esc", L"关闭帮助 / 退出全屏 / 停止幻灯片 / 适应窗口"},
            {L"拖放", L"打开图片、视频或文件夹"},
        };

        const float padX = S(26.0f);
        const float contentTop = panelRect.top + S(18.0f) + S(48.0f);
        const float contentBottom = panelRect.bottom - S(18.0f) - S(26.0f);
        const size_t rowCount = sizeof(kHelpRows) / sizeof(kHelpRows[0]);
        if (contentBottom > contentTop && helpKeyFormat_ && helpTextFormat_ && textPrimaryBrush_ &&
            textSecondaryBrush_)
        {
            const float rowH = (contentBottom - contentTop) / static_cast<float>(rowCount);
            const float keyW =
                std::min(S(230.0f), std::max(S(100.0f), panelW * 0.34f));
            const float keyLeft = panelRect.left + padX;
            const float keyRight = keyLeft + keyW;
            const float descLeft = keyRight + S(14.0f);
            const float descRight = panelRect.right - padX;
            if (descRight > descLeft + S(12.0f))
            {
                for (size_t i = 0; i < rowCount; ++i)
                {
                    const float y = contentTop + rowH * static_cast<float>(i);
                    DrawTextInRect(rt, helpKeyFormat_.Get(), kHelpRows[i][0],
                                   D2D1::RectF(keyLeft, y, keyRight, y + rowH),
                                   textSecondaryBrush_.Get());
                    DrawTextInRect(rt, helpTextFormat_.Get(), kHelpRows[i][1],
                                   D2D1::RectF(descLeft, y, descRight, y + rowH),
                                   textPrimaryBrush_.Get());
                }
            }
        }

        if (smallCenterFormat_ && textDimBrush_)
        {
            DrawTextInRect(rt, smallCenterFormat_.Get(), L"按任意键或点击任意位置返回",
                           D2D1::RectF(panelRect.left + padX, panelRect.bottom - S(38.0f),
                                       panelRect.right - padX, panelRect.bottom - S(14.0f)),
                           textDimBrush_.Get());
        }
        return;
    }

    if (overlay_ == OverlayKind::About)
    {
        const float panelW = std::min(S(500.0f), maxW);
        const float panelH = std::min(S(380.0f), maxH);
        const float left = (width - panelW) * 0.5f;
        const float top = (height - panelH) * 0.5f;
        const D2D1_RECT_F panelRect = D2D1::RectF(left, top, left + panelW, top + panelH);
        const D2D1_ROUNDED_RECT panelRR = D2D1::RoundedRect(panelRect, S(14.0f), S(14.0f));
        if (panelBrush_)
        {
            rt->FillRoundedRectangle(panelRR, panelBrush_.Get());
        }
        if (panelBorderBrush_)
        {
            rt->DrawRoundedRectangle(panelRR, panelBorderBrush_.Get(), S(1.0f));
        }

        DrawLogo(rt, width * 0.5f, top + S(72.0f), S(56.0f));
        if (aboutTitleFormat_ && textPrimaryBrush_)
        {
            DrawTextInRect(rt, aboutTitleFormat_.Get(), L"LiteView",
                           D2D1::RectF(left, top + S(106.0f), left + panelW, top + S(146.0f)),
                           textPrimaryBrush_.Get());
        }
        if (smallCenterFormat_ && textDimBrush_)
        {
            DrawTextInRect(rt, smallCenterFormat_.Get(), L"版本 1.1",
                           D2D1::RectF(left, top + S(148.0f), left + panelW, top + S(170.0f)),
                           textDimBrush_.Get());
        }
        if (aboutTextFormat_ && textSecondaryBrush_)
        {
            const D2D1_RECT_F body = D2D1::RectF(left + S(24.0f), top + S(182.0f),
                                                 left + panelW - S(24.0f),
                                                 top + panelH - S(18.0f));
            DrawTextInRect(rt, aboutTextFormat_.Get(),
                           L"轻量、快速的 Windows 图片查看器\n"
                           L"支持 JPG · PNG · GIF · WebP · WebM · MP4\n"
                           L"Direct2D · DirectWrite · WIC · Media Foundation\n"
                           L"\n按任意键或点击任意位置返回",
                           body, textSecondaryBrush_.Get());
        }
    }
}
