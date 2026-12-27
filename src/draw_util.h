#pragma once

#include "common.h"

#include <string>

inline D2D1_COLOR_F UiColor(UINT32 rgb, float alpha = 1.0f)
{
    return D2D1::ColorF(((rgb >> 16) & 0xFFu) / 255.0f, ((rgb >> 8) & 0xFFu) / 255.0f,
                        (rgb & 0xFFu) / 255.0f, alpha);
}

inline void DrawTextInRect(ID2D1RenderTarget* rt, IDWriteTextFormat* format, const std::wstring& text,
                           const D2D1_RECT_F& rect, ID2D1Brush* brush,
                           D2D1_DRAW_TEXT_OPTIONS options = D2D1_DRAW_TEXT_OPTIONS_CLIP)
{
    if (!rt || !format || !brush)
    {
        return;
    }
    rt->DrawTextW(text.c_str(), static_cast<UINT32>(text.size()), format, rect, brush, options,
                  DWRITE_MEASURING_MODE_NATURAL);
}
