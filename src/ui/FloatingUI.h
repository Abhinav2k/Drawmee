#pragma once

#include "app/AppState.h"
#include "glass/IconRenderer.h"
#include "glass/LiquidGlassRenderer.h"
#include <d2d1_1.h>
#include <dwrite_3.h>
#include <wrl/client.h>
#include <functional>
#include <string>
#include <vector>

namespace drawmee {

struct UIActionCallbacks {
    std::function<void()> onMinimize;
    std::function<void()> onMaximizeRestore;
    std::function<void()> onClose;

    std::function<void()> onNewProject;
    std::function<void(CanvasBgPreset preset)> onNewProjectWithBg;
    std::function<void()> onOpenFile;
    std::function<void()> onSaveFile;
    std::function<void()> onExportFile;
    std::function<void()> onOpenMenu;
    std::function<void()> onCloseMenu;
    std::function<void()> onUndo;
    std::function<void()> onRedo;

    std::function<void()> onToggleGrid;
    std::function<void()> onToggleRefraction;
    std::function<void()> onToggleDarkMode;
    std::function<void()> onClearCanvas;
    std::function<void()> onPaintDemoWaves;

    std::function<void()> onCropToSelection;
    std::function<void(int degCW)> onRotate;
    std::function<void(bool horizontal)> onFlip;
    std::function<void()> onInvertColors;
    std::function<void(int w, int h, bool stretch)> onResizeCanvas;
    std::function<void(float newZoom)> onSetZoom;
    std::function<void()> onResetView;

    std::function<void()> onSelectAll;
    std::function<void()> onDeleteSelection;
    std::function<void()> onDeselect;

    std::function<void()> onAddLayer;
    std::function<void(int index)> onDeleteLayer;
    std::function<void(int index)> onSelectLayer;
    std::function<void(int index, bool visible)> onToggleLayerVisible;

    std::function<void()> onTogglePaintPad;
    std::function<void()> onExitPaintPad;
    std::function<void()> onRepositionPaintPad;
    std::function<void(float scale)> onSetPadCalibration;

    std::function<void(float anchorCanvasX, float anchorCanvasY)> onInsertImageHere;
    std::function<void(float canvasX, float canvasY)> onPickColorAt;
    std::function<void(bool includeLines)> onResolveImageLinesPrompt;
    std::function<void(int choice)> onResolveExitPrompt; // 0 = Cancel, 1 = Save & Exit, 2 = Don't Save
};

class FloatingUI {
public:
    bool Init(
        ID2D1DeviceContext* dc,
        ID2D1Factory1* factory,
        IDWriteFactory5* dwrite,
        IDWriteFontCollection1* fontCollection,
        LiquidGlassRenderer* glass,
        IconRenderer* icons,
        UIActionCallbacks cb
    );
    void Shutdown();

    void Layout(float viewW, float viewH, const AppState& state);
    bool IsPointInChrome(float x, float y, const AppState& state) const;
    bool IsCaptionDragPoint(float x, float y, const AppState& state) const;

    // Returns true if pointer interaction was consumed by UI chrome
    bool OnPointerDown(float x, float y, int button, AppState& state);
    bool OnPointerMove(float x, float y, AppState& state);
    bool OnPointerUp(float x, float y, int button, AppState& state);
    bool OnWheel(float x, float y, float delta, AppState& state);

    void Render(
        ID2D1DeviceContext* dc,
        ID2D1Bitmap1* sceneBitmap,
        float viewW,
        float viewH,
        const AppState& state
    );

    void TogglePopover(PopoverKind kind, AppState& state);
    void ClosePopover(AppState& state);
    void OpenContextMenu(float anchorDipX, float anchorDipY, float anchorCanvasX, float anchorCanvasY, AppState& state);
    void CloseContextMenu(AppState& state);
    void PrepareMenuLayer(ID2D1DeviceContext* dc, float viewW, float viewH, const AppState& state);

private:
    struct HitItem {
        std::string id;
        RectF rect;
        std::function<void(int button)> onClick;
        std::wstring tooltip;
    };

    void RebuildHitsAndLayout(float viewW, float viewH, const AppState& state);
    RectF ComputePopoverRect(PopoverKind kind, float viewW, float viewH) const;
    D2D1_POINT_2F ComputePopoverAnchor(PopoverKind kind, float viewW, float viewH) const;
    RectF ComputeContextMenuRect(const AppState& state, float viewW, float viewH) const;
    void RenderContextMenu(ID2D1DeviceContext* dc, ID2D1Bitmap1* sceneBitmap, float viewW, float viewH, const AppState& state);
    RectF ComputeImageLinesPromptRect(const AppState& state, float viewW, float viewH) const;
    void RenderImageLinesPrompt(ID2D1DeviceContext* dc, ID2D1Bitmap1* sceneBitmap, float viewW, float viewH, const AppState& state);
    RectF ComputeExitPromptRect(float viewW, float viewH) const;
    void RenderExitPrompt(ID2D1DeviceContext* dc, ID2D1Bitmap1* sceneBitmap, float viewW, float viewH, const AppState& state);
    void DrawTextLine(ID2D1DeviceContext* dc, const std::wstring& txt, const RectF& r, IDWriteTextFormat* fmt, D2D1_COLOR_F col, DWRITE_TEXT_ALIGNMENT align = DWRITE_TEXT_ALIGNMENT_LEADING);
    void DrawColorWheelIcon(ID2D1DeviceContext* dc, float cx, float cy, float radius, bool darkMode);
    void RenderPopoverContents(ID2D1DeviceContext* dc, PopoverKind kind, const RectF& r, const AppState& state);
    bool HandlePopoverPointerDown(float x, float y, int button, AppState& state);
    void UpdateColorFromPickerPoint(float x, float y, AppState& state);
    void UpdateSliderFromY(float y, bool isSizeSlider, AppState& state);
    static ColorF4 HsvToRgb(float h, float s, float v);
    static void RgbToHsv(const ColorF4& c, float& h, float& s, float& v);

    ID2D1Factory1* m_factory = nullptr;
    LiquidGlassRenderer* m_glass = nullptr;
    IconRenderer* m_icons = nullptr;
    UIActionCallbacks m_cb;

    Microsoft::WRL::ComPtr<IDWriteTextFormat> m_font10Semi;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> m_font11Med;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> m_font12Reg;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> m_font12Semi;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> m_font13Semi;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> m_font15Semi;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> m_font28Bold;

    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> m_inkBrush;
    Microsoft::WRL::ComPtr<ID2D1Bitmap1> m_svSquareBmp;
    float m_cachedHueForBmp = -1.0f;

    float m_viewW = 1440.0f;
    float m_viewH = 844.0f;

    // Layout rects
    RectF m_trafficGroup{};
    RectF m_btnClose{};
    RectF m_btnMin{};
    RectF m_btnMax{};

    RectF m_pillDoc{};
    RectF m_pillMenu{};
    RectF m_pillQuick{};
    RectF m_pillMode{};
    RectF m_pillCanvas{};
    RectF m_pillLayers{};
    RectF m_pillSettings{};
    RectF m_menuResumeBtn{};

    RectF m_sliderSizePanel{};
    RectF m_sliderSizeTrack{};
    RectF m_sliderOpacityPanel{};
    RectF m_sliderOpacityTrack{};

    RectF m_dockPanel{};
    RectF m_brushesTrigger{};
    RectF m_selectionTrigger{};
    RectF m_rotateTrigger{};
    RectF m_flipTrigger{};
    RectF m_resizeTrigger{};
    RectF m_outlineTrigger{};
    RectF m_fillTrigger{};
    RectF m_thicknessTrigger{};
    RectF m_colorWheelTrigger{};

    RectF m_pickerSVRect{};
    RectF m_pickerHueRect{};

    std::vector<HitItem> m_dockHits;
    std::vector<HitItem> m_topHits;
    std::vector<HitItem> m_popoverHits;
    std::vector<HitItem> m_menuHits;
    std::vector<HitItem> m_ctxHits;
    std::vector<HitItem> m_promptHits;
    std::vector<HitItem> m_exitHits;
    RectF m_newCanvasRowRect{};
    RectF m_newCanvasDropRect{};

    // Animated Red Oil Pastel sweep resources for Menu Page
    struct PastelNode {
        float x = 0.0f;
        float y = 0.0f;
        float r = 72.0f;
        float rot = 0.0f;
    };
    void BuildPastelStampBitmap(ID2D1DeviceContext* dc);
    void EnsurePastelLayer(ID2D1DeviceContext* dc, float viewW, float viewH);
    void RebuildPastelPath(float viewW, float viewH);
    void UpdatePastelLayerToProgress(ID2D1DeviceContext* dc, float progress);
    void RenderMenuOverlay(ID2D1DeviceContext* dc, float viewW, float viewH, const AppState& state);

    Microsoft::WRL::ComPtr<ID2D1Bitmap1> m_pastelStampBmp;
    Microsoft::WRL::ComPtr<ID2D1Bitmap1> m_pastelLayerBmp;
    std::vector<PastelNode> m_pastelPath;
    int m_pastelRenderedCount = 0;
    float m_pastelPathW = 0.0f;
    float m_pastelPathH = 0.0f;

    // Drag states
    enum class DragTarget { None, SizeSlider, OpacitySlider, PickerSV, PickerHue };
    DragTarget m_dragTarget = DragTarget::None;

    float m_hoverX = -1000.0f;
    float m_hoverY = -1000.0f;
    bool m_hoverTrafficLights = false;
    std::string m_hoverId;
};

} // namespace drawmee
