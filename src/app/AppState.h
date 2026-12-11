#pragma once

#include <d2d1_1.h>
#include <dwrite_3.h>
#include <wrl/client.h>
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace drawmee {

enum class ToolKind {
    Brush = 0,
    Pencil,
    Bucket,
    Text,
    Eraser,
    Eyedropper,
    Magnifier,
    SelectRect,
    SelectFree,
    Shape
};

enum class BrushKind {
    Acrylic = 0,
    Calligraphy,
    Oil,
    Airbrush,
    NaturalPencil,
    Watercolor
};

enum class ShapeKind {
    Line = 0,
    Curve,
    Oval,
    Rectangle,
    RoundedRect,
    Polygon,
    Triangle,
    RightTriangle,
    Diamond,
    Pentagon,
    Hexagon,
    ArrowRight,
    ArrowLeft,
    ArrowUp,
    ArrowDown,
    Star4,
    Star5,
    Star6,
    CalloutRounded,
    CalloutOval,
    CalloutCloud,
    Count
};

enum class ShapeOutlineStyle {
    Solid = 0,
    None,
    Marker,
    NaturalPencil
};

enum class ShapeFillStyle {
    None = 0,
    Solid,
    Translucent
};

enum class PopoverKind {
    None = 0,
    Brushes,
    SelectionMenu,
    RotateMenu,
    FlipMenu,
    ResizeCanvas,
    ShapeOutline,
    ShapeFill,
    ShapeThickness,
    ColorPicker,
    CanvasZoom,
    Layers,
    Settings,
    PadCalibration
};

enum class DockGroup {
    Selection = 0,
    Tools,
    Brushes,
    Shapes,
    Colours
};

enum class PaintPadPhase {
    Off = 0,
    Placing,
    Locked
};

enum class CanvasBgPreset {
    White = 0,
    Dark,
    SelectedColor
};

struct ColorF4 {
    float r = 0.0f;
    float g = 0.0f;
    float b = 0.0f;
    float a = 1.0f;

    D2D1_COLOR_F ToD2D(float alphaMul = 1.0f) const {
        return D2D1::ColorF(r, g, b, a * alphaMul);
    }
    uint32_t ToBGRA8(float alphaMul = 1.0f) const {
        auto clampByte = [](float v) -> uint32_t {
            int iv = static_cast<int>(v * 255.0f + 0.5f);
            if (iv < 0) iv = 0;
            if (iv > 255) iv = 255;
            return static_cast<uint32_t>(iv);
        };
        uint32_t B = clampByte(b);
        uint32_t G = clampByte(g);
        uint32_t R = clampByte(r);
        uint32_t A = clampByte(a * alphaMul);
        return (A << 24) | (R << 16) | (G << 8) | B;
    }
    static ColorF4 FromHex(uint32_t rgb, float alpha = 1.0f) {
        return {
            ((rgb >> 16) & 0xFF) / 255.0f,
            ((rgb >> 8) & 0xFF) / 255.0f,
            (rgb & 0xFF) / 255.0f,
            alpha
        };
    }
};

// Exact 20 MS Paint palette colors matching Figma
inline constexpr std::array<uint32_t, 20> kMsPaintPaletteHex = {
    // Row 1
    0x000000, 0x7F7F7F, 0x880015, 0xED1C24, 0xFF7F27, 0xFFF200, 0x22B14C, 0x00A2E8, 0x3F48CC, 0xA349A4,
    // Row 2
    0xFFFFFF, 0xC3C3C3, 0xB97A57, 0xFFAEC9, 0xFFC90E, 0xEFE4B0, 0xB5E61D, 0x99D9EA, 0x7092BE, 0xC8BFE7
};

struct SpringState {
    float value = 0.0f;
    float velocity = 0.0f;
    float target = 0.0f;

    bool Step(float dt, float stiffness = 280.0f, float damping = 21.0f) {
        if (dt <= 0.0f) return false;
        if (dt > 0.033f) dt = 0.033f;
        // Sub-step semi-implicit Euler for unconditional stability
        const int substeps = 2;
        float h = dt / substeps;
        for (int i = 0; i < substeps; ++i) {
            float force = -stiffness * (value - target) - damping * velocity;
            velocity += force * h;
            value += velocity * h;
        }
        bool settled = (std::abs(value - target) < 0.001f && std::abs(velocity) < 0.001f);
        if (settled) {
            value = target;
            velocity = 0.0f;
        }
        return !settled;
    }
};

struct RectF {
    float x = 0.0f;
    float y = 0.0f;
    float w = 0.0f;
    float h = 0.0f;

    bool Contains(float px, float py) const {
        return px >= x && py >= y && px <= (x + w) && py <= (y + h);
    }
    D2D1_RECT_F ToD2D() const {
        return D2D1::RectF(x, y, x + w, y + h);
    }
    D2D1_ROUNDED_RECT ToRounded(float r) const {
        return D2D1::RoundedRect(ToD2D(), r, r);
    }
    float Right() const { return x + w; }
    float Bottom() const { return y + h; }
    float CenterX() const { return x + w * 0.5f; }
    float CenterY() const { return y + h * 0.5f; }
};

enum class ImagePlacePhase {
    Off = 0,
    Sizing,
    Spawning
};

struct ImagePlacementState {
    ImagePlacePhase phase = ImagePlacePhase::Off;
    Microsoft::WRL::ComPtr<ID2D1Bitmap1> bitmap;
    int imgWidth = 1;
    int imgHeight = 1;
    float anchorCanvasX = 0.0f;
    float anchorCanvasY = 0.0f;
    RectF canvasRect{};
    float spawnT = 0.0f;
};

struct SelectionRect {
    bool active = false;
    float x = 0.0f;
    float y = 0.0f;
    float w = 0.0f;
    float h = 0.0f;
    int liftedKind = 0; // 0 = generic/stroke, 1 = Image
    Microsoft::WRL::ComPtr<ID2D1Bitmap1> floatingBitmap;
};

struct ActiveShapeState {
    bool active = false;
    ShapeKind kind = ShapeKind::Rectangle;
    float x = 0.0f;
    float y = 0.0f;
    float w = 0.0f;
    float h = 0.0f;
    float u0 = 0.0f;
    float v0 = 0.0f;
    float u1 = 1.0f;
    float v1 = 1.0f;
    float angleDeg = 0.0f;
    bool flippedH = false;
    bool flippedV = false;
    bool inverted = false;
    ColorF4 color1{};
    ColorF4 color2{};
    ShapeOutlineStyle outline = ShapeOutlineStyle::Solid;
    ShapeFillStyle fill = ShapeFillStyle::None;
    float thickness = 3.0f;
    float opacity = 1.0f;
    std::vector<std::pair<float, float>> polygonNormPts;
    float curveCtrlNormX = 0.5f;
    float curveCtrlNormY = 0.25f;
    bool hasCurveCtrl = false;
};

struct TextEntry {
    bool active = false;
    float canvasX = 0.0f;
    float canvasY = 0.0f;
    std::wstring text;
    double caretBlinkTimer = 0.0;
};

struct LayerMeta {
    std::wstring name;
    bool visible = true;
    float opacity = 1.0f;
};

struct AppState {
    // Document / canvas
    std::wstring docTitle = L"Untitled.drawmee";
    std::wstring filePath;
    bool dirty = false;

    int canvasWidth = 1440;
    int canvasHeight = 844;
    bool fillViewport = true; // Canvas spans edge-to-edge under controls
    float zoom = 1.0f;
    float panX = 0.0f;
    float panY = 0.0f;
    bool showGrid = true;
    bool glassRefraction = true;

    // Active tool & parameters (matching Figma defaults: Acrylic, 14px, 88%)
    DockGroup activeDockGroup = DockGroup::Brushes;
    ToolKind lastToolsGroupTool = ToolKind::Pencil;
    ToolKind activeTool = ToolKind::Brush;
    BrushKind activeBrush = BrushKind::Acrylic;
    ShapeKind activeShape = ShapeKind::Rectangle;
    ShapeOutlineStyle shapeOutline = ShapeOutlineStyle::Solid;
    ShapeFillStyle shapeFill = ShapeFillStyle::None;
    float shapeThickness = 3.0f;

    float brushSize = 14.0f;    // 1..96 px
    float opacity = 0.88f;      // 0.05..1.00

    ColorF4 color1 = ColorF4::FromHex(0x000000);
    ColorF4 color2 = ColorF4::FromHex(0xFFFFFF);
    int activeColorSlot = 1; // 1 or 2
    int activePaletteIndex = 0; // 0..19 MS Paint swatches

    // Color picker HSV state
    float pickerH = 212.0f;
    float pickerS = 0.90f;
    float pickerV = 0.98f;

    // Popover & Spring Animation
    PopoverKind openPopover = PopoverKind::None;
    PopoverKind animatingPopover = PopoverKind::None;
    SpringState popoverSpring{};

    // Animated Oil-Pastel Menu Page state
    bool menuOpen = false;
    bool menuTargetOpen = false;
    bool menuAnimating = false;
    float menuTimeline = 0.0f;       // 0.0 (resting workspace) .. 1.0 (menu page open)
    float menuChromeProgress = 0.0f; // 0.0 (controls inside) .. 1.0 (slid outside window)
    float menuPastelProgress = 0.0f; // 0.0 (none) .. 1.0 (full curved oil pastel sweep)
    float menuItemsAlpha = 0.0f;     // 0.0 .. 1.0 (menu bar controls + Resume button)

    // Right-click Liquid Glass Context Menu + Aspect-locked Image Placement
    bool ctxMenuOpen = false;
    SpringState ctxMenuSpring{};
    float ctxMenuAnchorDipX = 0.0f;
    float ctxMenuAnchorDipY = 0.0f;
    float ctxMenuAnchorCanvasX = 0.0f;
    float ctxMenuAnchorCanvasY = 0.0f;
    ImagePlacementState imagePlace;

    // Ctrl+Click Image-with-lines prompt + slide-back animation
    bool imageLinesPromptOpen = false;
    SpringState imageLinesSpring{};
    float imageLinesPromptDipX = 0.0f;
    float imageLinesPromptDipY = 0.0f;
    uint64_t pendingImageObjId = 0;
    std::vector<uint64_t> pendingOverlapIds;

    struct SlideBackAnim {
        bool active = false;
        RectF bounds{};
        Microsoft::WRL::ComPtr<ID2D1Bitmap1> bitmap;
        float progress = 0.0f; // 0.0 -> 1.0
        std::vector<uint64_t> hiddenObjIds;
    } slideBack;

    // Layers summary synced with CanvasEngine
    std::vector<LayerMeta> layers;
    int activeLayerIndex = 0;

    // Active Selection & Text Tool
    SelectionRect selection;
    TextEntry textEntry;

    // Toast feedback (non-intrusive glass pill banner)
    std::wstring toastMessage;
    double toastRemainingSec = 0.0;

    // Custom resize inputs for canvas modal
    int pendingWidth = 1440;
    int pendingHeight = 844;

    // Paint Pad (1:1 Precision Touchpad) mode state
    bool paintPadEnabled = false;
    PaintPadPhase paintPadPhase = PaintPadPhase::Off;
    float padCalibrationScale = 1.0f; // 1.00 = true 1:1 physical mm->DIP ratio
    float padPhysicalW_mm = 115.0f;
    float padPhysicalH_mm = 72.0f;
    std::wstring padDeviceName = L"Precision Touchpad";
    std::wstring extMouseName;
    bool padHasTouchpad = false;
    bool padHasExternalMouse = false;
    RectF padCanvasRect{}; // Active placement / locked rect in canvas coordinates
    bool padTouchDown = false;
    bool padErasing = false;
    float padTouchNormX = 0.5f;
    float padTouchNormY = 0.5f;

    // Menu "New Canvas" hover dropdown & placed interactive shape
    bool newCanvasMenuHover = false;
    SpringState newCanvasMenuSpring;
    ActiveShapeState placedShape;

    // Save-on-exit modal confirmation when closing with unsaved edits
    bool exitPromptOpen = false;
    SpringState exitPromptSpring;

    // App appearance theme
    bool darkMode = false;

    void ShowToast(const std::wstring& msg, double sec = 2.4) {
        toastMessage = msg;
        toastRemainingSec = sec;
    }

    const wchar_t* ActiveBrushShortName() const {
        switch (activeBrush) {
            case BrushKind::Acrylic: return L"Acrylic";
            case BrushKind::Calligraphy: return L"Calligraphy";
            case BrushKind::Oil: return L"Oil";
            case BrushKind::Airbrush: return L"Airbrush";
            case BrushKind::NaturalPencil: return L"Natural";
            case BrushKind::Watercolor: return L"Watercolor";
        }
        return L"Acrylic";
    }
};

} // namespace drawmee
