#pragma once

#include "app/AppState.h"
#include <d2d1_1.h>
#include <wrl/client.h>

namespace drawmee {

enum class UIIcon {
    Document = 0,
    OpenFolder,
    Save,
    ShareExport,
    Undo,
    Redo,
    MouseCursor,
    Touchpad,
    CanvasFrame,
    Grid,
    Layers,
    Settings,
    SizeWave,
    OpacityDroplet,
    SelectionMarquee,
    Crop,
    RotateCW,
    InvertColors,
    FlipH,
    ResizeBox,
    Pencil,
    Bucket,
    TextA,
    Eraser,
    Eyedropper,
    Magnifier,
    BrushAcrylic,
    BrushCalligraphy,
    BrushOil,
    BrushAirbrush,
    BrushNaturalPencil,
    BrushWatercolor,
    ShapeOutline,
    ShapeFill,
    ShapeStrokeWeight,
    ChevronDown,
    ChevronUp,
    ChevronRight,
    Checkmark,
    CalibrationDial,
    Plus,
    Trash,
    EyeOpen,
    EyeClosed,
    CloseX,
    Minus,
    ExpandPlus,
    MenuBars,
    FileNew
};

class IconRenderer {
public:
    bool Init(ID2D1DeviceContext* dc, ID2D1Factory1* factory);
    void Shutdown();

    void DrawUIIcon(ID2D1DeviceContext* dc, UIIcon icon, float cx, float cy, float size, D2D1_COLOR_F color);
    void DrawShapeIcon(ID2D1DeviceContext* dc, ShapeKind shape, float cx, float cy, float size, D2D1_COLOR_F color);

private:
    void EnsureStrokeStyle();

    Microsoft::WRL::ComPtr<ID2D1Factory1> m_factory;
    Microsoft::WRL::ComPtr<ID2D1StrokeStyle> m_roundStroke;
    Microsoft::WRL::ComPtr<ID2D1StrokeStyle> m_dashedStroke;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> m_brush;
};

} // namespace drawmee
