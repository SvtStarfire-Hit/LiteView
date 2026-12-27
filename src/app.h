#pragma once

#include "common.h"
#include "image_decoder.h"
#include "video_player.h"

#include <memory>
#include <string>
#include <vector>
#include <wrl/client.h>

using Microsoft::WRL::ComPtr;

class App
{
public:
    App(HINSTANCE hInstance, std::wstring initialPath);
    ~App();

    bool Initialize();
    int Run();

private:
    enum class MediaKind { None, Image, Video };
    enum class OverlayKind { None, Help, About };
    enum class ButtonId { None = 0, Prev, Next, ZoomOut, Fit, ZoomIn, RotateRight, PlaySlideshow, Loop, Fullscreen, More };

    enum CommandId : UINT
    {
        CmdNone = 0,
        CmdOpenFile = 1001,
        CmdOpenFolder = 1002,
        CmdPrev = 1010,
        CmdNext = 1011,
        CmdSlideshow = 1012,
        CmdInterval2 = 1020,
        CmdInterval3 = 1021,
        CmdInterval5 = 1022,
        CmdInterval10 = 1023,
        CmdFit = 1030,
        CmdActual = 1031,
        CmdZoomIn = 1032,
        CmdZoomOut = 1033,
        CmdRotateRight = 1034,
        CmdRotateLeft = 1035,
        CmdFlipH = 1036,
        CmdFlipV = 1037,
        CmdCopyImage = 1040,
        CmdCopyPath = 1041,
        CmdReveal = 1042,
        CmdDelete = 1043,
        CmdPlayPause = 1050,
        CmdLoop = 1051,
        CmdInfo = 1052,
        CmdTopmost = 1053,
        CmdFullscreen = 1054,
        CmdHelp = 1060,
        CmdAbout = 1061,
        CmdExit = 1062,
    };

    enum : UINT_PTR
    {
        TimerMedia = 1,
        TimerToast = 2,
        TimerTooltip = 3,
        TimerSlideshow = 4,
        TimerChrome = 5,
    };

    struct UIButton
    {
        ButtonId id = ButtonId::None;
        D2D1_RECT_F rect{};
        bool textButton = false;
        bool enabled = false;
        bool active = false;
    };

    struct PrefetchEntry
    {
        std::wstring path;
        ImageLoadResult result;
    };

    struct ViewMetrics
    {
        double zoom = 1.0;
        float left = 0.0f;
        float top = 0.0f;
        D2D1_RECT_F imageRect{};
        D2D1_RECT_F area{};
    };

    static LRESULT CALLBACK WindowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);

    // lifecycle / settings
    bool CreateMainWindow();
    void ApplyStartupPlacement();
    void LoadSettings();
    void SaveSettings();
    void ApplyDarkTitleBar();
    void DestructUiResources();

    // media loading
    void OpenInitialPath(const std::wstring& path);
    void OpenFileByIndex(size_t index, bool fromSlideshow = false);
    void OpenDroppedPaths(const std::vector<std::wstring>& paths);
    void OpenSinglePath(const std::wstring& fullPath);
    void OpenFolderPath(const std::wstring& directory);
    bool FillFilesFromDirectory(const std::wstring& directory);
    void OpenFileDialog(bool folderPage);
    bool TakePrefetched(const std::wstring& path, ImageLoadResult& out);
    void StartImageLoad(const std::wstring& path, uint64_t generation);
    void ApplyImageResult(ImageLoadResult&& result);
    void HandleImageLoadDone(WPARAM generation, LPARAM payload);
    void HandleImageLoadFailed(WPARAM generation, LPARAM payload);
    void HandlePrefetchDone(WPARAM serial, LPARAM payload);
    void SchedulePrefetch();
    void StopMedia();
    void UpdateMediaTimer();
    void OnMediaTimer();
    void OnSlideshowTimer();
    void UpdateTitle();

    // navigation / actions
    void GoPrev(bool fromSlideshow = false);
    void GoNext(bool fromSlideshow = false);
    void GoFirst();
    void GoLast();
    void ToggleFullscreen();
    void ToggleAlwaysOnTop();
    void ToggleSlideshow();
    void StartSlideshow();
    void StopSlideshow();
    size_t FindNextImageIndex() const;
    bool HasImageFiles() const;
    void ToggleInfo();
    void ToggleLoop();
    void TogglePlay();
    void SeekTo(double seconds);
    void ZoomBy(double factor);
    void ZoomAt(POINT clientPoint, double factor);
    void SetFitMode();
    void SetActualSize();
    void Rotate(int direction);
    void Flip(bool horizontal);
    void DeleteCurrent();
    void CopyImageToClipboard();
    void CopyFilePath();
    void RevealInExplorer();
    void ShowContextMenu(POINT screenPoint);
    void HandleCommand(UINT id);
    void ExecuteButton(ButtonId id);
    bool IsImageMode() const { return kind_ == MediaKind::Image && !loading_ && errorText_.empty(); }
    bool IsVideoMode() const { return kind_ == MediaKind::Video && !loading_ && errorText_.empty(); }
    bool HasDisplayableMedia() const { return IsImageMode() || IsVideoMode(); }
    bool IsImageFile(const std::wstring& path) const;
    bool IsSupportedCurrent() const;

    // view
    float S(float v) const { return v * scale_; }
    D2D1_RECT_F ImageArea() const;
    ViewMetrics ComputeViewMetrics();
    void ResetViewTransform();
    bool IsToolbarVisible() const { return !fullscreen_ || chromeVisible_; }
    bool IsChromeVisible() const { return !fullscreen_ || chromeVisible_; }

    // rendering / layout
    bool CreateDeviceResources();
    void DiscardDeviceResources();
    bool CreateTextFormats();
    bool CreateBrushes();
    bool CreateCheckerBrush();
    void UpdateBitmap();
    void ComputeLayout();
    void Render();
    void DrawImageArea(ID2D1RenderTarget* rt, const ViewMetrics& view, const D2D1_RECT_F& area);
    void DrawTopBar(ID2D1RenderTarget* rt);
    void DrawButtons(ID2D1RenderTarget* rt);
    void DrawInfoPill(ID2D1RenderTarget* rt);
    void DrawVideoProgress(ID2D1RenderTarget* rt);
    void DrawToast(ID2D1RenderTarget* rt);
    void DrawTooltip(ID2D1RenderTarget* rt);
    void DrawOverlay(ID2D1RenderTarget* rt);
    void DrawEmptyState(ID2D1RenderTarget* rt, const D2D1_RECT_F& area);
    void DrawErrorState(ID2D1RenderTarget* rt, const D2D1_RECT_F& area);
    void DrawLoadingState(ID2D1RenderTarget* rt, const D2D1_RECT_F& area);
    void DrawLogo(ID2D1RenderTarget* rt, float centerX, float centerY, float size);
    std::wstring ButtonTooltip(ButtonId id) const;
    std::wstring ButtonLabel(ButtonId id) const;
    std::wstring BuildInfoText() const;
    std::wstring BuildProgressTimeText() const;
    void ShowToast(const std::wstring& text, int durationMs = 2000);
    void ShowChromeTemporarily();
    void HideTooltip();
    ButtonId HitTestButton(POINT clientPoint, bool& enabled) const;
    bool HitTestProgress(POINT clientPoint) const;
    double ProgressTimeAtX(float x) const;
    void UpdateHover(POINT clientPoint);
    void UpdateTooltipTimer();

    // helpers
    static std::wstring MakeFullPath(const std::wstring& path);
    static bool SamePath(const std::wstring& a, const std::wstring& b);
    static bool FileExists(const std::wstring& path);
    static uint64_t FileSizeOf(const std::wstring& path);

    HINSTANCE hinst_ = nullptr;
    std::wstring initialPath_;
    HWND hwnd_ = nullptr;
    UINT dpi_ = 96;
    float scale_ = 1.0f;
    int clientW_ = 0;
    int clientH_ = 0;
    float toolbarHeight_ = 0.0f;

    // Direct2D / DirectWrite resources
    ComPtr<ID2D1Factory> d2dFactory_;
    ComPtr<IDWriteFactory> dwriteFactory_;
    ComPtr<IWICImagingFactory> wicFactory_;
    ComPtr<ID2D1HwndRenderTarget> renderTarget_;
    ComPtr<ID2D1Bitmap> imageBitmap_;
    ComPtr<ID2D1BitmapBrush> checkerBrush_;
    ComPtr<ID2D1LinearGradientBrush> topGradientBrush_;
    ComPtr<ID2D1LinearGradientBrush> bottomScrimBrush_;
    ComPtr<ID2D1SolidColorBrush> bgBrush_;
    ComPtr<ID2D1SolidColorBrush> iconBrush_;
    ComPtr<ID2D1SolidColorBrush> iconDisabledBrush_;
    ComPtr<ID2D1SolidColorBrush> iconActiveBrush_;
    ComPtr<ID2D1SolidColorBrush> textPrimaryBrush_;
    ComPtr<ID2D1SolidColorBrush> textSecondaryBrush_;
    ComPtr<ID2D1SolidColorBrush> textDimBrush_;
    ComPtr<ID2D1SolidColorBrush> hoverBrush_;
    ComPtr<ID2D1SolidColorBrush> pressedBrush_;
    ComPtr<ID2D1SolidColorBrush> activeBgBrush_;
    ComPtr<ID2D1SolidColorBrush> pillBrush_;
    ComPtr<ID2D1SolidColorBrush> dividerBrush_;
    ComPtr<ID2D1SolidColorBrush> tooltipBrush_;
    ComPtr<ID2D1SolidColorBrush> accentBrush_;
    ComPtr<ID2D1SolidColorBrush> dangerBrush_;
    ComPtr<ID2D1SolidColorBrush> toastBrush_;
    ComPtr<ID2D1SolidColorBrush> progressTrackBrush_;
    ComPtr<ID2D1SolidColorBrush> progressFillBrush_;
    ComPtr<ID2D1SolidColorBrush> overlayBrush_;
    ComPtr<ID2D1SolidColorBrush> panelBrush_;
    ComPtr<ID2D1SolidColorBrush> panelBorderBrush_;

    ComPtr<IDWriteTextFormat> titleFormat_;
    ComPtr<IDWriteTextFormat> smallFormat_;
    ComPtr<IDWriteTextFormat> smallCenterFormat_;
    ComPtr<IDWriteTextFormat> smallRightFormat_;
    ComPtr<IDWriteTextFormat> headingCenterFormat_;
    ComPtr<IDWriteTextFormat> errorBodyFormat_;
    ComPtr<IDWriteTextFormat> buttonFormat_;
    ComPtr<IDWriteTextFormat> percentFormat_;
    ComPtr<IDWriteTextFormat> iconFormat_;
    ComPtr<IDWriteTextFormat> tooltipFormat_;
    ComPtr<IDWriteTextFormat> helpKeyFormat_;
    ComPtr<IDWriteTextFormat> helpTextFormat_;
    ComPtr<IDWriteTextFormat> aboutTitleFormat_;
    ComPtr<IDWriteTextFormat> aboutTextFormat_;
    ComPtr<IDWriteInlineObject> ellipsisSign_;

    UINT bitmapW_ = 0;
    UINT bitmapH_ = 0;
    bool bitmapDirty_ = true;
    bool bitmapIsVideo_ = false;

    HCURSOR cursorArrow_ = nullptr;
    HCURSOR cursorHand_ = nullptr;
    HCURSOR cursorSizeAll_ = nullptr;

    // persistent-ish UI state
    WINDOWPLACEMENT startupPlacement_{};
    bool hasStartupPlacement_ = false;
    bool fullscreen_ = false;
    LONG_PTR savedStyle_ = 0;
    WINDOWPLACEMENT savedPlacement_{};
    bool alwaysOnTop_ = false;
    int slideshowIntervalSec_ = 3;
    bool infoVisible_ = true;
    bool slideshowActive_ = false;
    bool videoLoop_ = false;
    bool chromeVisible_ = true;
    double chromeHideAt_ = 0.0;
    OverlayKind overlay_ = OverlayKind::None;
    std::wstring toastText_;
    double toastUntil_ = 0.0;
    bool mouseTracking_ = false;
    bool panning_ = false;
    bool progressDragging_ = false;
    double progressDragPos_ = 0.0;
    double videoLastPaint_ = 0.0;
    double animNextDue_ = 0.0;
    bool animErrorShown_ = false;

    // media state
    MediaKind kind_ = MediaKind::None;
    bool loading_ = false;
    std::wstring errorText_;
    uint64_t loadGeneration_ = 0;
    ImageMeta meta_;
    FrameBuffer imageFrame_;
    int sourceW_ = 0;
    int sourceH_ = 0;
    uint32_t displayW_ = 0;
    uint32_t displayH_ = 0;
    D2D1::Matrix3x2F displayMatrix_ = D2D1::Matrix3x2F::Identity();
    std::unique_ptr<AnimationStream> animation_;
    std::unique_ptr<VideoPlayer> video_;
    VideoState videoState_;
    std::shared_ptr<const VideoFrame> videoFrame_;

    // view state
    bool fitMode_ = true;
    double zoom_ = 1.0;
    double panX_ = 0.0;
    double panY_ = 0.0;
    double effectiveZoom_ = 1.0;

    // files
    std::vector<std::wstring> files_;
    size_t currentIndex_ = 0;
    std::wstring currentPath_;
    uint64_t prefetchSerial_ = 0;
    std::unique_ptr<PrefetchEntry> prefetchEntry_;

    // layout + interaction
    std::vector<UIButton> buttons_;
    std::vector<float> separators_;
    D2D1_RECT_F toolbarRect_{};
    D2D1_RECT_F progressTrackRect_{};
    D2D1_RECT_F progressHitRect_{};
    D2D1_RECT_F infoPillRect_{};
    ButtonId hoverButton_ = ButtonId::None;
    ButtonId pressedButton_ = ButtonId::None;
    ButtonId tooltipButton_ = ButtonId::None;
    ULONGLONG tooltipShowAt_ = 0;
    POINT panStartMouse_{};
    double panStartX_ = 0.0;
    double panStartY_ = 0.0;
};
