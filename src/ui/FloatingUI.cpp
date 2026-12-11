#include "ui/FloatingUI.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace drawmee {

namespace {
constexpr D2D1_COLOR_F kInkPrimary   = { 0.059f, 0.090f, 0.165f, 1.0f }; // #0F172A
constexpr D2D1_COLOR_F kInkSecondary = { 0.278f, 0.333f, 0.412f, 1.0f }; // #475569
constexpr D2D1_COLOR_F kInkMuted     = { 0.392f, 0.455f, 0.545f, 1.0f }; // #64748B
constexpr D2D1_COLOR_F kAppleBlue    = { 0.039f, 0.518f, 1.000f, 1.0f }; // #0A84FF
constexpr D2D1_COLOR_F kPastelRed    = { 0.961f, 0.255f, 0.024f, 1.0f }; // #F54106

inline D2D1_COLOR_F InkP(bool dark, float a = 1.0f) { return dark ? D2D1::ColorF(0.945f, 0.961f, 0.976f, a) : D2D1::ColorF(0.059f, 0.090f, 0.165f, a); }
inline D2D1_COLOR_F InkS(bool dark, float a = 1.0f) { return dark ? D2D1::ColorF(0.796f, 0.835f, 0.882f, a) : D2D1::ColorF(0.278f, 0.333f, 0.412f, a); }
inline D2D1_COLOR_F InkM(bool dark, float a = 1.0f) { return dark ? D2D1::ColorF(0.760f, 0.812f, 0.878f, a) : D2D1::ColorF(0.392f, 0.455f, 0.545f, a); }
inline D2D1_COLOR_F TintSurf(bool dark, float lightA, float darkA) { return dark ? D2D1::ColorF(1.0f, 1.0f, 1.0f, darkA) : D2D1::ColorF(0.058f, 0.090f, 0.165f, lightA); }

float PastelHash2D(int x, int y) {
    uint32_t n = static_cast<uint32_t>(x) * 374761393u + static_cast<uint32_t>(y) * 668265263u;
    n = (n ^ (n >> 13)) * 1274126177u;
    return static_cast<float>((n ^ (n >> 16)) & 0xFFFFu) / 65535.0f;
}

float PastelValueNoise(float fx, float fy) {
    int ix = static_cast<int>(std::floor(fx));
    int iy = static_cast<int>(std::floor(fy));
    float ux = fx - ix;
    float uy = fy - iy;
    ux = ux * ux * (3.0f - 2.0f * ux);
    uy = uy * uy * (3.0f - 2.0f * uy);
    float a = PastelHash2D(ix, iy);
    float b = PastelHash2D(ix + 1, iy);
    float c = PastelHash2D(ix, iy + 1);
    float d = PastelHash2D(ix + 1, iy + 1);
    return (a + (b - a) * ux) + ((c + (d - c) * ux) - (a + (b - a) * ux)) * uy;
}
} // namespace

ColorF4 FloatingUI::HsvToRgb(float h, float s, float v) {
    h = std::fmod(std::max(0.0f, h), 360.0f);
    float c = v * s;
    float x = c * (1.0f - std::fabs(std::fmod(h / 60.0f, 2.0f) - 1.0f));
    float m = v - c;
    float r = 0, g = 0, b = 0;
    if (h < 60) { r = c; g = x; }
    else if (h < 120) { r = x; g = c; }
    else if (h < 180) { g = c; b = x; }
    else if (h < 240) { g = x; b = c; }
    else if (h < 300) { r = x; b = c; }
    else { r = c; b = x; }
    return { r + m, g + m, b + m, 1.0f };
}

void FloatingUI::RgbToHsv(const ColorF4& c, float& h, float& s, float& v) {
    float mx = std::max({ c.r, c.g, c.b });
    float mn = std::min({ c.r, c.g, c.b });
    float d = mx - mn;
    v = mx;
    s = (mx > 1e-5f) ? (d / mx) : 0.0f;
    if (d < 1e-5f) { h = 0.0f; return; }
    if (mx == c.r) h = 60.0f * std::fmod(((c.g - c.b) / d) + 6.0f, 6.0f);
    else if (mx == c.g) h = 60.0f * (((c.b - c.r) / d) + 2.0f);
    else h = 60.0f * (((c.r - c.g) / d) + 4.0f);
}

bool FloatingUI::Init(
    ID2D1DeviceContext* dc,
    ID2D1Factory1* factory,
    IDWriteFactory5* dwrite,
    IDWriteFontCollection1* fontCollection,
    LiquidGlassRenderer* glass,
    IconRenderer* icons,
    UIActionCallbacks cb
) {
    m_factory = factory;
    m_glass = glass;
    m_icons = icons;
    m_cb = std::move(cb);

    if (!dc || !dwrite) return false;
    dc->CreateSolidColorBrush(kInkPrimary, &m_inkBrush);

    auto makeFmt = [&](float pt, DWRITE_FONT_WEIGHT weight, IDWriteTextFormat** out) {
        HRESULT hr = dwrite->CreateTextFormat(
            L"Inter", fontCollection, weight, DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL, pt, L"en-US", out
        );
        if (FAILED(hr) || !(*out)) {
            dwrite->CreateTextFormat(L"Segoe UI", nullptr, weight, DWRITE_FONT_STYLE_NORMAL,
                                     DWRITE_FONT_STRETCH_NORMAL, pt, L"en-US", out);
        }
        if (*out) {
            (*out)->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            (*out)->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        }
    };

    makeFmt(10.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, &m_font10Semi);
    makeFmt(11.0f, DWRITE_FONT_WEIGHT_MEDIUM,    &m_font11Med);
    makeFmt(12.5f, DWRITE_FONT_WEIGHT_NORMAL,    &m_font12Reg);
    makeFmt(12.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, &m_font12Semi);
    makeFmt(13.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, &m_font13Semi);
    makeFmt(15.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, &m_font15Semi);
    makeFmt(28.0f, DWRITE_FONT_WEIGHT_BOLD,      &m_font28Bold);
    BuildPastelStampBitmap(dc);
    return true;
}

void FloatingUI::Shutdown() {
    m_pastelLayerBmp.Reset();
    m_pastelStampBmp.Reset();
    m_svSquareBmp.Reset();
    m_inkBrush.Reset();
    m_font10Semi.Reset();
    m_font11Med.Reset();
    m_font12Reg.Reset();
    m_font12Semi.Reset();
    m_font13Semi.Reset();
    m_font15Semi.Reset();
    m_font28Bold.Reset();
}

void FloatingUI::TogglePopover(PopoverKind kind, AppState& state) {
    if (state.openPopover == kind) {
        ClosePopover(state);
    } else {
        state.openPopover = kind;
        state.animatingPopover = kind;
        if (state.popoverSpring.value < 0.05f) state.popoverSpring.value = 0.0f;
        state.popoverSpring.target = 1.0f;
        if (kind == PopoverKind::ColorPicker) {
            ColorF4 active = (state.activeColorSlot == 2) ? state.color2 : state.color1;
            RgbToHsv(active, state.pickerH, state.pickerS, state.pickerV);
        }
    }
}

void FloatingUI::ClosePopover(AppState& state) {
    if (state.openPopover != PopoverKind::None) {
        state.animatingPopover = state.openPopover;
        state.openPopover = PopoverKind::None;
        state.popoverSpring.target = 0.0f;
    }
}

void FloatingUI::OpenContextMenu(float anchorDipX, float anchorDipY, float anchorCanvasX, float anchorCanvasY, AppState& state) {
    ClosePopover(state);
    state.ctxMenuOpen = true;
    state.ctxMenuAnchorDipX = anchorDipX;
    state.ctxMenuAnchorDipY = anchorDipY;
    state.ctxMenuAnchorCanvasX = anchorCanvasX;
    state.ctxMenuAnchorCanvasY = anchorCanvasY;
    if (state.ctxMenuSpring.value < 0.05f) state.ctxMenuSpring.value = 0.0f;
    state.ctxMenuSpring.target = 1.0f;
}

void FloatingUI::CloseContextMenu(AppState& state) {
    if (state.ctxMenuOpen) {
        state.ctxMenuOpen = false;
        state.ctxMenuSpring.target = 0.0f;
    }
}

RectF FloatingUI::ComputeContextMenuRect(const AppState& state, float viewW, float viewH) const {
    float w = 236.0f;
    float h = state.selection.active ? 372.0f : 274.0f;
    float x = std::clamp(state.ctxMenuAnchorDipX, 18.0f, std::max(18.0f, viewW - w - 18.0f));
    float y = std::clamp(state.ctxMenuAnchorDipY, 56.0f, std::max(56.0f, viewH - h - 94.0f));
    return { x, y, w, h };
}

void FloatingUI::Layout(float viewW, float viewH, const AppState& state) {
    RebuildHitsAndLayout(viewW, viewH, state);
}

RectF FloatingUI::ComputePopoverRect(PopoverKind kind, float viewW, float viewH) const {
    auto clampX = [&](float x, float w) {
        return std::clamp(x, 18.0f, std::max(18.0f, viewW - w - 18.0f));
    };

    switch (kind) {
        case PopoverKind::Brushes: {
            float w = 252.0f, h = 342.0f;
            float x = clampX(m_brushesTrigger.CenterX() - w * 0.5f, w);
            return { x, m_dockPanel.y - h - 10.0f, w, h };
        }
        case PopoverKind::SelectionMenu: {
            float w = 216.0f, h = 192.0f;
            return { clampX(m_selectionTrigger.x, w), m_dockPanel.y - h - 10.0f, w, h };
        }
        case PopoverKind::RotateMenu: {
            float w = 188.0f, h = 124.0f;
            return { clampX(m_rotateTrigger.CenterX() - w * 0.5f, w), m_dockPanel.y - h - 10.0f, w, h };
        }
        case PopoverKind::FlipMenu: {
            float w = 176.0f, h = 92.0f;
            return { clampX(m_flipTrigger.CenterX() - w * 0.5f, w), m_dockPanel.y - h - 10.0f, w, h };
        }
        case PopoverKind::ResizeCanvas: {
            float w = 228.0f, h = 216.0f;
            return { clampX(m_resizeTrigger.CenterX() - w * 0.5f, w), m_dockPanel.y - h - 10.0f, w, h };
        }
        case PopoverKind::ShapeOutline: {
            float w = 176.0f, h = 152.0f;
            return { clampX(m_outlineTrigger.CenterX() - w * 0.5f, w), m_dockPanel.y - h - 10.0f, w, h };
        }
        case PopoverKind::ShapeFill: {
            float w = 176.0f, h = 122.0f;
            return { clampX(m_fillTrigger.CenterX() - w * 0.5f, w), m_dockPanel.y - h - 10.0f, w, h };
        }
        case PopoverKind::ShapeThickness: {
            float w = 148.0f, h = 186.0f;
            return { clampX(m_thicknessTrigger.CenterX() - w * 0.5f, w), m_dockPanel.y - h - 10.0f, w, h };
        }
        case PopoverKind::ColorPicker: {
            float w = 248.0f, h = 258.0f;
            return { clampX(m_colorWheelTrigger.Right() - w + 10.0f, w), m_dockPanel.y - h - 10.0f, w, h };
        }
        case PopoverKind::CanvasZoom: {
            float w = 224.0f, h = 256.0f;
            return { clampX(m_pillCanvas.x, w), m_pillCanvas.Bottom() + 10.0f, w, h };
        }
        case PopoverKind::Layers: {
            float w = 256.0f, h = 254.0f;
            return { clampX(m_pillLayers.Right() - w + 24.0f, w), m_pillLayers.Bottom() + 10.0f, w, h };
        }
        case PopoverKind::Settings: {
            float w = 236.0f, h = 248.0f;
            return { clampX(m_pillSettings.Right() - w, w), m_pillSettings.Bottom() + 10.0f, w, h };
        }
        case PopoverKind::PadCalibration: {
            float w = 276.0f, h = 232.0f;
            return { clampX(m_pillMode.CenterX() - w * 0.5f, w), m_pillMode.Bottom() + 10.0f, w, h };
        }
        default:
            return {};
    }
}

D2D1_POINT_2F FloatingUI::ComputePopoverAnchor(PopoverKind kind, float viewW, float viewH) const {
    RectF popR = ComputePopoverRect(kind, viewW, viewH);
    switch (kind) {
        case PopoverKind::Brushes:        return { m_brushesTrigger.CenterX(), m_brushesTrigger.y };
        case PopoverKind::SelectionMenu:  return { m_selectionTrigger.CenterX(), m_selectionTrigger.y };
        case PopoverKind::RotateMenu:     return { m_rotateTrigger.CenterX(), m_rotateTrigger.y };
        case PopoverKind::FlipMenu:       return { m_flipTrigger.CenterX(), m_flipTrigger.y };
        case PopoverKind::ResizeCanvas:   return { m_resizeTrigger.CenterX(), m_resizeTrigger.y };
        case PopoverKind::ShapeOutline:   return { m_outlineTrigger.CenterX(), m_outlineTrigger.y };
        case PopoverKind::ShapeFill:      return { m_fillTrigger.CenterX(), m_fillTrigger.y };
        case PopoverKind::ShapeThickness: return { m_thicknessTrigger.CenterX(), m_thicknessTrigger.y };
        case PopoverKind::ColorPicker:    return { m_colorWheelTrigger.CenterX(), m_colorWheelTrigger.y };
        case PopoverKind::CanvasZoom:     return { m_pillCanvas.CenterX(), m_pillCanvas.Bottom() };
        case PopoverKind::Layers:         return { m_pillLayers.CenterX(), m_pillLayers.Bottom() };
        case PopoverKind::Settings:       return { m_pillSettings.CenterX(), m_pillSettings.Bottom() };
        case PopoverKind::PadCalibration: return { m_pillMode.CenterX(), m_pillMode.Bottom() };
        default:                          return { popR.CenterX(), popR.y };
    }
}

void FloatingUI::RebuildHitsAndLayout(float viewW, float viewH, const AppState& state) {
    m_viewW = viewW;
    m_viewH = viewH;
    m_topHits.clear();
    m_dockHits.clear();

    // 1. Minimal Top Bar (slides upward off window on menu open)
    float cp = std::clamp(state.menuChromeProgress, 0.0f, 1.0f);
    float topOffY  = -82.0f * cp;
    float leftOffX = -98.0f * cp;
    float dockOffY = 112.0f * cp;

    float topY = 14.0f + topOffY;
    float pillH = 34.0f;

    m_trafficGroup = { 16.0f, topY + 6.0f, 58.0f, 22.0f };
    m_btnClose = { 18.0f, topY + 11.0f, 12.0f, 12.0f };
    m_btnMin   = { 38.0f, topY + 11.0f, 12.0f, 12.0f };
    m_btnMax   = { 58.0f, topY + 11.0f, 12.0f, 12.0f };

    float menuW = (viewW >= 1120.0f) ? 80.0f : 36.0f;
    m_pillMenu = { 84.0f, topY, menuW, pillH };
    float rightGroupStart = viewW - 18.0f - 66.0f - 8.0f - 90.0f - 8.0f - 186.0f;
    float modeW = 194.0f;
    float quickW = 162.0f;
    float docX = m_pillMenu.Right() + 8.0f;
    float maxDocW = rightGroupStart - 12.0f - modeW - 8.0f - quickW - 8.0f - docX;
    float docW = std::clamp(maxDocW, 82.0f, 162.0f);
    m_pillDoc   = { docX, topY, docW, pillH };
    m_pillQuick = { m_pillDoc.Right() + 8.0f, topY, quickW, pillH };
    m_pillMode  = { m_pillQuick.Right() + 8.0f, topY, modeW, pillH };

    float rightX = viewW - 18.0f;
    m_pillSettings = { rightX - 66.0f, topY, 66.0f, pillH };
    m_pillLayers   = { m_pillSettings.x - 8.0f - 90.0f, topY, 90.0f, pillH };
    m_pillCanvas   = { m_pillLayers.x - 8.0f - 186.0f, topY, 186.0f, pillH };

    // Top bar hits
    m_topHits.push_back({ "close", m_btnClose, [this](int) { if (m_cb.onClose) m_cb.onClose(); }, L"Close" });
    m_topHits.push_back({ "min",   m_btnMin,   [this](int) { if (m_cb.onMinimize) m_cb.onMinimize(); }, L"Minimize" });
    m_topHits.push_back({ "max",   m_btnMax,   [this](int) { if (m_cb.onMaximizeRestore) m_cb.onMaximizeRestore(); }, L"Maximize" });
    m_topHits.push_back({ "top_menu", m_pillMenu, [this](int) { if (m_cb.onOpenMenu) m_cb.onOpenMenu(); }, L"Menu" });

    // Quick actions pill: Open, Save, Export, Undo, Redo
    const char* qIds[5] = { "q_open", "q_save", "q_export", "q_undo", "q_redo" };
    for (int i = 0; i < 5; ++i) {
        RectF r = { m_pillQuick.x + 6.0f + i * 30.0f, topY + 3.0f, 28.0f, 28.0f };
        m_topHits.push_back({ qIds[i], r, [this, i](int) {
            if (i == 0 && m_cb.onOpenFile) m_cb.onOpenFile();
            else if (i == 1 && m_cb.onSaveFile) m_cb.onSaveFile();
            else if (i == 2 && m_cb.onExportFile) m_cb.onExportFile();
            else if (i == 3 && m_cb.onUndo) m_cb.onUndo();
            else if (i == 4 && m_cb.onRedo) m_cb.onRedo();
        } });
    }

    m_topHits.push_back({ "mode_mouse", { m_pillMode.x + 3.0f, topY + 3.0f, 74.0f, 28.0f }, [&](int) {
        // Mouse already active
    } });
    m_topHits.push_back({ "mode_pad", { m_pillMode.x + 80.0f, topY + 3.0f, 111.0f, 28.0f }, [&](int) {
        // Phase 2 stub preview
    } });

    m_topHits.push_back({ "top_canvas", m_pillCanvas, [](int) {} });
    m_topHits.push_back({ "top_layers", m_pillLayers, [](int) {} });
    m_topHits.push_back({ "top_grid", { m_pillSettings.x + 5.0f, topY + 3.0f, 27.0f, 28.0f }, [this](int) {
        if (m_cb.onToggleGrid) m_cb.onToggleGrid();
    } });
    m_topHits.push_back({ "top_settings", { m_pillSettings.x + 34.0f, topY + 3.0f, 27.0f, 28.0f }, [](int) {} });

    // 2. Left Vertical Sliders (slide left off window on menu open)
    float sliderW = 44.0f;
    float sliderH = 204.0f;
    float slidersTotalH = sliderH * 2.0f + 12.0f;
    float slidersTop = std::max(72.0f, (viewH - slidersTotalH - 72.0f) * 0.5f + 22.0f);

    m_sliderSizePanel    = { 18.0f + leftOffX, slidersTop, sliderW, sliderH };
    m_sliderOpacityPanel = { 18.0f + leftOffX, slidersTop + sliderH + 12.0f, sliderW, sliderH };

    m_sliderSizeTrack    = { m_sliderSizePanel.x + 12.0f, m_sliderSizePanel.y + 42.0f, 20.0f, sliderH - 76.0f };
    m_sliderOpacityTrack = { m_sliderOpacityPanel.x + 12.0f, m_sliderOpacityPanel.y + 42.0f, 20.0f, sliderH - 76.0f };

    // 3. Bottom Floating Tool Dock (slides down off window on menu open)
    float maxDockW = std::min(1160.0f, viewW - 36.0f);
    float scale = std::clamp(maxDockW / 1142.0f, 0.82f, 1.0f);
    float dockW = 1142.0f * scale;
    float dockH = 70.0f;
    float dockX = (viewW - dockW) * 0.5f;
    float dockY = viewH - dockH - 16.0f + dockOffY;
    m_dockPanel = { dockX, dockY, dockW, dockH };

    float cx = dockX + 16.0f * scale;
    float itemY = dockY + 8.0f;
    float itemH = 38.0f;

    // Group 1: Selection
    m_selectionTrigger = { cx, itemY, 54.0f * scale, itemH };
    m_dockHits.push_back({ "dock_selection", m_selectionTrigger, [](int) {} });
    cx += 54.0f * scale + 14.0f * scale;

    // Group 2: Image (Crop, Rotate, Invert, Flip, Resize)
    float imgCapsuleW = 152.0f * scale;
    float iconStep = 28.5f * scale;
    for (int i = 0; i < 5; ++i) {
        RectF r = { cx + 5.0f * scale + i * iconStep, itemY + 4.0f, 26.0f * scale, 30.0f };
        if (i == 1) m_rotateTrigger = r;
        if (i == 3) m_flipTrigger = r;
        if (i == 4) m_resizeTrigger = r;
        char buf[32];
        std::snprintf(buf, sizeof(buf), "dock_img_%d", i);
        m_dockHits.push_back({ buf, r, [this, i](int) {
            if (i == 0 && m_cb.onCropToSelection) m_cb.onCropToSelection();
            else if (i == 2 && m_cb.onInvertColors) m_cb.onInvertColors();
        } });
    }
    cx += imgCapsuleW + 14.0f * scale;

    // Group 3: Tools (Pencil, Bucket, Text, Eraser, Eyedropper, Magnifier)
    float toolsCapsuleW = 186.0f * scale;
    for (int i = 0; i < 6; ++i) {
        RectF r = { cx + 5.0f * scale + i * 29.0f * scale, itemY + 4.0f, 27.0f * scale, 30.0f };
        char buf[32];
        std::snprintf(buf, sizeof(buf), "dock_tool_%d", i);
        m_dockHits.push_back({ buf, r, [](int) {} });
    }
    cx += toolsCapsuleW + 14.0f * scale;

    // Group 4: Brushes Hero Trigger
    m_brushesTrigger = { cx, itemY + 1.0f, 114.0f * scale, 36.0f };
    m_dockHits.push_back({ "dock_brushes", m_brushesTrigger, [](int) {} });
    cx += 114.0f * scale + 14.0f * scale;

    // Group 5: Shapes (7x3 grid = 21 shapes + Outline/Fill/Stroke buttons)
    float shapeGridW = 148.0f * scale;
    float cellW = (shapeGridW - 8.0f * scale) / 7.0f;
    float cellH = 13.0f;
    for (int s = 0; s < static_cast<int>(ShapeKind::Count); ++s) {
        int row = s / 7;
        int col = s % 7;
        RectF r = { cx + 4.0f * scale + col * cellW, itemY - 1.0f + row * cellH, cellW, cellH };
        char buf[32];
        std::snprintf(buf, sizeof(buf), "dock_shape_%d", s);
        m_dockHits.push_back({ buf, r, [](int) {} });
    }
    float optsX = cx + shapeGridW + 6.0f * scale;
    m_outlineTrigger   = { optsX,                      itemY + 3.0f, 36.0f * scale, 32.0f };
    m_fillTrigger      = { optsX + 39.0f * scale,      itemY + 3.0f, 36.0f * scale, 32.0f };
    m_thicknessTrigger = { optsX + 78.0f * scale,      itemY + 3.0f, 36.0f * scale, 32.0f };
    m_dockHits.push_back({ "dock_outline",   m_outlineTrigger,   [](int) {} });
    m_dockHits.push_back({ "dock_fill",      m_fillTrigger,      [](int) {} });
    m_dockHits.push_back({ "dock_thickness", m_thicknessTrigger, [](int) {} });
    cx = optsX + 114.0f * scale + 14.0f * scale;

    // Group 6: Colours (Dual swatches + 20 palette swatches + Rainbow Wheel)
    RectF sw1 = { cx + 2.0f, itemY + 2.0f, 22.0f, 22.0f };
    RectF sw2 = { cx + 15.0f, itemY + 15.0f, 18.0f, 18.0f };
    m_dockHits.push_back({ "color_slot_2", sw2, [](int) {} });
    m_dockHits.push_back({ "color_slot_1", sw1, [](int) {} });

    float palX = cx + 40.0f * scale;
    float palStep = 19.5f * scale;
    for (int idx = 0; idx < 20; ++idx) {
        int rIdx = idx / 10;
        int cIdx = idx % 10;
        RectF r = { palX + cIdx * palStep, itemY + 1.0f + rIdx * 19.0f, 16.0f * scale, 16.0f };
        char buf[32];
        std::snprintf(buf, sizeof(buf), "pal_%d", idx);
        m_dockHits.push_back({ buf, r, [](int) {} });
    }

    m_colorWheelTrigger = { palX + 10 * palStep + 8.0f * scale, itemY + 6.0f, 26.0f, 26.0f };
    m_dockHits.push_back({ "color_wheel", m_colorWheelTrigger, [](int) {} });

    m_menuResumeBtn = { viewW - 216.0f, viewH - 92.0f, 168.0f, 48.0f };
}

bool FloatingUI::IsPointInChrome(float x, float y, const AppState& state) const {
    if (state.exitPromptOpen) {
        return true;
    }
    if (state.menuOpen || state.menuChromeProgress > 0.02f || state.menuPastelProgress > 0.02f) {
        return true;
    }
    auto expand = [](const RectF& r, float m) -> RectF {
        return { r.x - m, r.y - m, r.w + 2 * m, r.h + 2 * m };
    };
    if (expand(m_trafficGroup, 6.0f).Contains(x, y)) return true;
    if (m_pillMenu.Contains(x, y) || m_pillDoc.Contains(x, y) || m_pillQuick.Contains(x, y) || m_pillMode.Contains(x, y) ||
        m_pillCanvas.Contains(x, y) || m_pillLayers.Contains(x, y) || m_pillSettings.Contains(x, y)) {
        return true;
    }
    if (m_sliderSizePanel.Contains(x, y) || m_sliderOpacityPanel.Contains(x, y)) return true;
    if (m_dockPanel.Contains(x, y)) return true;
    if (state.openPopover != PopoverKind::None) {
        if (ComputePopoverRect(state.openPopover, m_viewW, m_viewH).Contains(x, y)) return true;
    }
    if (state.ctxMenuOpen) {
        if (ComputeContextMenuRect(state, m_viewW, m_viewH).Contains(x, y)) return true;
    }
    if (state.imageLinesPromptOpen) {
        if (ComputeImageLinesPromptRect(state, m_viewW, m_viewH).Contains(x, y)) return true;
    }
    return false;
}

bool FloatingUI::IsCaptionDragPoint(float x, float y, const AppState& state) const {
    if (y < 0.0f || y > 54.0f) return false;
    return !IsPointInChrome(x, y, state);
}

void FloatingUI::UpdateSliderFromY(float y, bool isSizeSlider, AppState& state) {
    const RectF& tr = isSizeSlider ? m_sliderSizeTrack : m_sliderOpacityTrack;
    float norm = 1.0f - std::clamp((y - tr.y) / std::max(1.0f, tr.h), 0.0f, 1.0f);
    if (isSizeSlider) {
        state.brushSize = std::round(1.0f + norm * 95.0f);
    } else {
        state.opacity = std::clamp(0.05f + norm * 0.95f, 0.05f, 1.0f);
    }
}

void FloatingUI::UpdateColorFromPickerPoint(float x, float y, AppState& state) {
    if (m_dragTarget == DragTarget::PickerSV) {
        state.pickerS = std::clamp((x - m_pickerSVRect.x) / std::max(1.0f, m_pickerSVRect.w), 0.0f, 1.0f);
        state.pickerV = 1.0f - std::clamp((y - m_pickerSVRect.y) / std::max(1.0f, m_pickerSVRect.h), 0.0f, 1.0f);
    } else if (m_dragTarget == DragTarget::PickerHue) {
        float t = std::clamp((x - m_pickerHueRect.x) / std::max(1.0f, m_pickerHueRect.w), 0.0f, 1.0f);
        state.pickerH = t * 360.0f;
    }
    ColorF4 picked = HsvToRgb(state.pickerH, state.pickerS, state.pickerV);
    if (state.activeColorSlot == 2) state.color2 = picked;
    else state.color1 = picked;
}

bool FloatingUI::OnPointerDown(float x, float y, int button, AppState& state) {
    if (state.exitPromptOpen) {
        RectF er = ComputeExitPromptRect(m_viewW, m_viewH);
        if (er.Contains(x, y)) {
            for (const auto& h : m_exitHits) {
                if (h.rect.Contains(x, y)) {
                    if (h.onClick) h.onClick(button);
                    return true;
                }
            }
            return true;
        }
        if (m_cb.onResolveExitPrompt) m_cb.onResolveExitPrompt(0);
        return true;
    }
    if (state.menuOpen || state.menuChromeProgress > 0.02f || state.menuPastelProgress > 0.02f) {
        if (state.menuItemsAlpha > 0.25f) {
            for (const auto& h : m_menuHits) {
                if (h.rect.Contains(x, y)) {
                    if (h.onClick) h.onClick(button);
                    return true;
                }
            }
        }
        return true;
    }

    // 0B. Image-with-Lines Prompt active
    if (state.imageLinesPromptOpen) {
        RectF pr = ComputeImageLinesPromptRect(state, m_viewW, m_viewH);
        if (pr.Contains(x, y)) {
            for (const auto& h : m_promptHits) {
                if (h.rect.Contains(x, y)) {
                    if (h.onClick) h.onClick(button);
                    return true;
                }
            }
            return true;
        }
        // Clicking outside dismisses prompt without moving lines
        if (m_cb.onResolveImageLinesPrompt) m_cb.onResolveImageLinesPrompt(false);
        return true;
    }

    // 0. Right-click Context Menu active
    if (state.ctxMenuOpen) {
        RectF cmR = ComputeContextMenuRect(state, m_viewW, m_viewH);
        if (cmR.Contains(x, y)) {
            for (const auto& h : m_ctxHits) {
                if (h.rect.Contains(x, y)) {
                    if (h.onClick) h.onClick(button);
                    CloseContextMenu(state);
                    return true;
                }
            }
            return true;
        }
        CloseContextMenu(state);
        if (button == 2) return false; // Allow right-clicking elsewhere to re-open immediately
        return true;
    }

    // 1. Check active open popover first
    if (state.openPopover != PopoverKind::None) {
        RectF popR = ComputePopoverRect(state.openPopover, m_viewW, m_viewH);
        if (popR.Contains(x, y)) {
            if (HandlePopoverPointerDown(x, y, button, state)) return true;
            return true;
        }
    }

    // 2. Vertical sliders
    if (m_sliderSizePanel.Contains(x, y)) {
        m_dragTarget = DragTarget::SizeSlider;
        UpdateSliderFromY(y, true, state);
        return true;
    }
    if (m_sliderOpacityPanel.Contains(x, y)) {
        m_dragTarget = DragTarget::OpacitySlider;
        UpdateSliderFromY(y, false, state);
        return true;
    }

    // 3. Top header items
    for (const auto& h : m_topHits) {
        if (h.rect.Contains(x, y)) {
            if (h.id == "mode_pad") {
                ClosePopover(state);
                if (state.paintPadEnabled && state.paintPadPhase == PaintPadPhase::Locked) {
                    if (m_cb.onRepositionPaintPad) m_cb.onRepositionPaintPad();
                } else {
                    if (m_cb.onTogglePaintPad) m_cb.onTogglePaintPad();
                }
            } else if (h.id == "mode_mouse") {
                ClosePopover(state);
                if (m_cb.onExitPaintPad) m_cb.onExitPaintPad();
            } else if (h.id == "top_canvas") {
                TogglePopover(PopoverKind::CanvasZoom, state);
            } else if (h.id == "top_layers") {
                TogglePopover(PopoverKind::Layers, state);
            } else if (h.id == "top_settings") {
                TogglePopover(PopoverKind::Settings, state);
            } else if (h.onClick) {
                ClosePopover(state);
                h.onClick(button);
            }
            return true;
        }
    }
    if (m_pillDoc.Contains(x, y)) return true;

    // 4. Dock hits
    for (const auto& h : m_dockHits) {
        if (!h.rect.Contains(x, y)) continue;

        if (h.id == "dock_brushes") {
            state.activeDockGroup = DockGroup::Brushes;
            state.activeTool = ToolKind::Brush;
            TogglePopover(PopoverKind::Brushes, state);
            return true;
        }
        if (h.id == "dock_selection") {
            state.activeDockGroup = DockGroup::Selection;
            state.activeTool = ToolKind::SelectRect;
            TogglePopover(PopoverKind::SelectionMenu, state);
            return true;
        }
        if (h.id == "dock_img_1") { TogglePopover(PopoverKind::RotateMenu, state); return true; }
        if (h.id == "dock_img_3") { TogglePopover(PopoverKind::FlipMenu, state); return true; }
        if (h.id == "dock_img_4") {
            state.pendingWidth = state.canvasWidth;
            state.pendingHeight = state.canvasHeight;
            TogglePopover(PopoverKind::ResizeCanvas, state);
            return true;
        }
        if (h.id == "dock_outline")   { state.activeDockGroup = DockGroup::Shapes; TogglePopover(PopoverKind::ShapeOutline, state); return true; }
        if (h.id == "dock_fill")      { state.activeDockGroup = DockGroup::Shapes; TogglePopover(PopoverKind::ShapeFill, state); return true; }
        if (h.id == "dock_thickness") { state.activeDockGroup = DockGroup::Shapes; TogglePopover(PopoverKind::ShapeThickness, state); return true; }
        if (h.id == "color_wheel")    { state.activeDockGroup = DockGroup::Colours; TogglePopover(PopoverKind::ColorPicker, state); return true; }

        if (h.id == "color_slot_1") { state.activeDockGroup = DockGroup::Colours; state.activeColorSlot = 1; ClosePopover(state); return true; }
        if (h.id == "color_slot_2") { state.activeDockGroup = DockGroup::Colours; state.activeColorSlot = 2; ClosePopover(state); return true; }

        if (h.id.rfind("pal_", 0) == 0) {
            int idx = std::atoi(h.id.c_str() + 4);
            if (idx >= 0 && idx < 20) {
                state.activeDockGroup = DockGroup::Colours;
                state.activePaletteIndex = idx;
                ColorF4 chosen = ColorF4::FromHex(kMsPaintPaletteHex[idx]);
                if (button == 2 || state.activeColorSlot == 2) {
                    state.color2 = chosen;
                } else {
                    state.color1 = chosen;
                }
            }
            return true;
        }

        if (h.id.rfind("dock_tool_", 0) == 0) {
            int idx = std::atoi(h.id.c_str() + 10);
            static constexpr ToolKind kTools[6] = {
                ToolKind::Pencil, ToolKind::Bucket, ToolKind::Text,
                ToolKind::Eraser, ToolKind::Eyedropper, ToolKind::Magnifier
            };
            if (idx >= 0 && idx < 6) {
                state.activeDockGroup = DockGroup::Tools;
                state.activeTool = kTools[idx];
                state.lastToolsGroupTool = kTools[idx];
            }
            ClosePopover(state);
            return true;
        }

        if (h.id.rfind("dock_shape_", 0) == 0) {
            int idx = std::atoi(h.id.c_str() + 11);
            if (idx >= 0 && idx < static_cast<int>(ShapeKind::Count)) {
                state.activeDockGroup = DockGroup::Shapes;
                state.activeShape = static_cast<ShapeKind>(idx);
                state.activeTool = ToolKind::Shape;
            }
            ClosePopover(state);
            return true;
        }

        if (h.onClick) {
            ClosePopover(state);
            h.onClick(button);
            return true;
        }
    }

    if (m_dockPanel.Contains(x, y)) return true;

    // Clicked outside any open popover -> dismiss popover and let canvas decide if drawing
    if (state.openPopover != PopoverKind::None) {
        ClosePopover(state);
        return true;
    }
    return false;
}

bool FloatingUI::OnPointerMove(float x, float y, AppState& state) {
    m_hoverX = x;
    m_hoverY = y;
    if (state.exitPromptOpen) {
        m_hoverId.clear();
        for (const auto& h : m_exitHits) {
            if (h.rect.Contains(x, y)) { m_hoverId = h.id; break; }
        }
        return true;
    }
    if (state.menuOpen || state.menuChromeProgress > 0.02f || state.menuPastelProgress > 0.02f) {
        m_hoverId.clear();
        m_hoverTrafficLights = false;
        if (state.menuItemsAlpha > 0.25f) {
            bool overNewRow = m_newCanvasRowRect.Contains(x, y);
            bool overDrop = state.newCanvasMenuHover && m_newCanvasDropRect.Contains(x, y);
            state.newCanvasMenuHover = (overNewRow || overDrop);
            state.newCanvasMenuSpring.target = state.newCanvasMenuHover ? 1.0f : 0.0f;
            for (const auto& h : m_menuHits) {
                if (h.rect.Contains(x, y)) { m_hoverId = h.id; break; }
            }
        } else {
            state.newCanvasMenuHover = false;
            state.newCanvasMenuSpring.target = 0.0f;
        }
        return true;
    }
    m_hoverTrafficLights = m_trafficGroup.Contains(x, y);

    if (m_dragTarget == DragTarget::SizeSlider) {
        UpdateSliderFromY(y, true, state);
        return true;
    }
    if (m_dragTarget == DragTarget::OpacitySlider) {
        UpdateSliderFromY(y, false, state);
        return true;
    }
    if (m_dragTarget == DragTarget::PickerSV || m_dragTarget == DragTarget::PickerHue) {
        UpdateColorFromPickerPoint(x, y, state);
        return true;
    }

    m_hoverId.clear();
    if (state.imageLinesPromptOpen) {
        for (const auto& h : m_promptHits) {
            if (h.rect.Contains(x, y)) { m_hoverId = h.id; break; }
        }
    }
    if (m_hoverId.empty() && state.ctxMenuOpen) {
        for (const auto& h : m_ctxHits) {
            if (h.rect.Contains(x, y)) { m_hoverId = h.id; break; }
        }
    }
    if (m_hoverId.empty() && state.openPopover != PopoverKind::None) {
        for (const auto& h : m_popoverHits) {
            if (h.rect.Contains(x, y)) { m_hoverId = h.id; break; }
        }
    }
    if (m_hoverId.empty()) {
        for (const auto& h : m_dockHits) {
            if (h.rect.Contains(x, y)) { m_hoverId = h.id; break; }
        }
    }
    if (m_hoverId.empty()) {
        for (const auto& h : m_topHits) {
            if (h.rect.Contains(x, y)) { m_hoverId = h.id; break; }
        }
    }
    return IsPointInChrome(x, y, state);
}

bool FloatingUI::OnPointerUp(float /*x*/, float /*y*/, int /*button*/, AppState& /*state*/) {
    if (m_dragTarget != DragTarget::None) {
        m_dragTarget = DragTarget::None;
        return true;
    }
    return false;
}

bool FloatingUI::OnWheel(float x, float y, float delta, AppState& state) {
    if (m_sliderSizePanel.Contains(x, y)) {
        state.brushSize = std::clamp(std::round(state.brushSize + delta * 2.0f), 1.0f, 96.0f);
        return true;
    }
    if (m_sliderOpacityPanel.Contains(x, y)) {
        state.opacity = std::clamp(state.opacity + delta * 0.04f, 0.05f, 1.0f);
        return true;
    }
    return IsPointInChrome(x, y, state);
}

bool FloatingUI::HandlePopoverPointerDown(float x, float y, int button, AppState& state) {
    if (state.openPopover == PopoverKind::ColorPicker) {
        if (m_pickerSVRect.Contains(x, y)) {
            m_dragTarget = DragTarget::PickerSV;
            UpdateColorFromPickerPoint(x, y, state);
            return true;
        }
        if (m_pickerHueRect.Contains(x, y)) {
            m_dragTarget = DragTarget::PickerHue;
            UpdateColorFromPickerPoint(x, y, state);
            return true;
        }
    }

    for (const auto& h : m_popoverHits) {
        if (h.rect.Contains(x, y)) {
            if (h.onClick) h.onClick(button);
            return true;
        }
    }
    return true;
}

void FloatingUI::DrawTextLine(ID2D1DeviceContext* dc, const std::wstring& txt, const RectF& r, IDWriteTextFormat* fmt, D2D1_COLOR_F col, DWRITE_TEXT_ALIGNMENT align) {
    if (!dc || !fmt || !m_inkBrush || txt.empty()) return;
    fmt->SetTextAlignment(align);
    m_inkBrush->SetColor(col);
    m_inkBrush->SetOpacity(col.a);
    dc->DrawTextW(txt.c_str(), static_cast<UINT32>(txt.size()), fmt, r.ToD2D(), m_inkBrush.Get());
}

void FloatingUI::DrawColorWheelIcon(ID2D1DeviceContext* dc, float cx, float cy, float radius, bool darkMode) {
    if (!dc || !m_inkBrush) return;
    constexpr int segs = 24;
    for (int i = 0; i < segs; ++i) {
        float a0 = (i / static_cast<float>(segs)) * 6.2831853f;
        float a1 = ((i + 1) / static_cast<float>(segs)) * 6.2831853f;
        ColorF4 c = HsvToRgb((i / static_cast<float>(segs)) * 360.0f, 0.92f, 0.98f);
        m_inkBrush->SetColor(c.ToD2D());
        m_inkBrush->SetOpacity(1.0f);
        float rm = radius - 2.0f;
        dc->DrawLine(
            D2D1::Point2F(cx + std::cos(a0) * rm, cy + std::sin(a0) * rm),
            D2D1::Point2F(cx + std::cos(a1) * rm, cy + std::sin(a1) * rm),
            m_inkBrush.Get(), 3.6f
        );
    }
    m_inkBrush->SetColor(darkMode ? D2D1::ColorF(0.11f, 0.14f, 0.20f, 0.95f) : D2D1::ColorF(1, 1, 1, 0.92f));
    dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), radius - 4.2f, radius - 4.2f), m_inkBrush.Get());
    m_icons->DrawUIIcon(dc, UIIcon::Plus, cx, cy, 9.0f, InkP(darkMode));
}

void FloatingUI::Render(
    ID2D1DeviceContext* dc,
    ID2D1Bitmap1* sceneBitmap,
    float viewW,
    float viewH,
    const AppState& state
) {
    RebuildHitsAndLayout(viewW, viewH, state);
    if (!dc || !m_glass || !m_icons || !m_inkBrush) return;

    const float scale = std::clamp(std::min(1160.0f, viewW - 36.0f) / 1142.0f, 0.82f, 1.0f);
    const bool dark = state.darkMode;
    const D2D1_COLOR_F inkP = InkP(dark);
    const D2D1_COLOR_F inkS = InkS(dark);
    const D2D1_COLOR_F inkM = InkM(dark);

    if (state.menuChromeProgress < 0.995f) {

    GlassStyle topPillStyle;
    topPillStyle.cornerRadius = 17.0f;
    topPillStyle.blurStdDev = 0.55f;
    topPillStyle.refractionScale = 24.0f;
    topPillStyle.rimWidth = 14.0f;
    topPillStyle.darkMode = dark;

    GlassStyle sliderStyle;
    sliderStyle.cornerRadius = 22.0f;
    sliderStyle.blurStdDev = 0.55f;
    sliderStyle.refractionScale = 30.0f;
    sliderStyle.rimWidth = 15.0f;
    sliderStyle.darkMode = dark;

    GlassStyle dockStyle;
    dockStyle.cornerRadius = 28.0f;
    dockStyle.blurStdDev = 0.55f;
    dockStyle.refractionScale = 32.0f;
    dockStyle.rimWidth = 17.0f;
    dockStyle.darkMode = dark;

    // =========================================================================
    // 1. MINIMAL FLOATING TOP BAR
    // =========================================================================
    // Traffic lights
    D2D1_COLOR_F tlColors[3] = {
        D2D1::ColorF(1.00f, 0.373f, 0.341f, 1.0f), // #FF5F57
        D2D1::ColorF(0.996f, 0.737f, 0.180f, 1.0f), // #FEBC2E
        D2D1::ColorF(0.157f, 0.784f, 0.251f, 1.0f)  // #28C840
    };
    RectF tlRects[3] = { m_btnClose, m_btnMin, m_btnMax };
    UIIcon tlGlyphs[3] = { UIIcon::CloseX, UIIcon::Minus, UIIcon::ExpandPlus };
    for (int i = 0; i < 3; ++i) {
        m_inkBrush->SetColor(tlColors[i]);
        m_inkBrush->SetOpacity(1.0f);
        dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(tlRects[i].CenterX(), tlRects[i].CenterY()), 6.0f, 6.0f), m_inkBrush.Get());
        m_inkBrush->SetColor(D2D1::ColorF(0, 0, 0, 0.12f));
        dc->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(tlRects[i].CenterX(), tlRects[i].CenterY()), 6.0f, 6.0f), m_inkBrush.Get(), 0.75f);
        if (m_hoverTrafficLights) {
            m_icons->DrawUIIcon(dc, tlGlyphs[i], tlRects[i].CenterX(), tlRects[i].CenterY(), 7.5f, D2D1::ColorF(0.15f, 0.08f, 0.06f, 0.85f));
        }
    }

    // Top-left Menu pill
    GlassStyle menuPillStyle = topPillStyle;
    menuPillStyle.blueTintedAccent = (m_hoverId == "top_menu");
    m_glass->DrawGlassPanel(dc, sceneBitmap, m_pillMenu, menuPillStyle, state.glassRefraction);
    if (m_pillMenu.w >= 64.0f) {
        m_icons->DrawUIIcon(dc, UIIcon::MenuBars, m_pillMenu.x + 18.0f, m_pillMenu.CenterY(), 13.5f, inkP);
        DrawTextLine(dc, L"Menu", { m_pillMenu.x + 31.0f, m_pillMenu.y, m_pillMenu.w - 36.0f, m_pillMenu.h }, m_font12Semi.Get(), inkP);
    } else {
        m_icons->DrawUIIcon(dc, UIIcon::MenuBars, m_pillMenu.CenterX(), m_pillMenu.CenterY(), 14.0f, inkP);
    }

    // Document title pill
    m_glass->DrawGlassPanel(dc, sceneBitmap, m_pillDoc, topPillStyle, state.glassRefraction);
    m_icons->DrawUIIcon(dc, UIIcon::Document, m_pillDoc.x + 18.0f, m_pillDoc.CenterY(), 13.5f, inkP);
    std::wstring title = state.docTitle + (state.dirty ? L" \u2022" : L"");
    DrawTextLine(dc, title, { m_pillDoc.x + 31.0f, m_pillDoc.y, m_pillDoc.w - 40.0f, m_pillDoc.h }, m_font12Semi.Get(), inkP);

    // Quick Actions pill
    m_glass->DrawGlassPanel(dc, sceneBitmap, m_pillQuick, topPillStyle, state.glassRefraction);
    const UIIcon qIcons[5] = { UIIcon::OpenFolder, UIIcon::Save, UIIcon::ShareExport, UIIcon::Undo, UIIcon::Redo };
    const char* qIds[5] = { "q_open", "q_save", "q_export", "q_undo", "q_redo" };
    for (int i = 0; i < 5; ++i) {
        RectF r = { m_pillQuick.x + 6.0f + i * 30.0f, m_pillQuick.y + 3.0f, 28.0f, 28.0f };
        if (m_hoverId == qIds[i]) {
            m_inkBrush->SetColor(TintSurf(dark, 0.08f, 0.14f));
            dc->FillRoundedRectangle(r.ToRounded(9.0f), m_inkBrush.Get());
        }
        m_icons->DrawUIIcon(dc, qIcons[i], r.CenterX(), r.CenterY(), 14.0f, inkP);
    }

    // Center Mouse | Paint Pad · 1:1 Segmented Pill
    m_glass->DrawGlassPanel(dc, sceneBitmap, m_pillMode, topPillStyle, state.glassRefraction);
    RectF mouseSeg = { m_pillMode.x + 3.0f, m_pillMode.y + 3.0f, 74.0f, 28.0f };
    RectF padSeg = { m_pillMode.x + 80.0f, m_pillMode.y + 3.0f, 111.0f, 28.0f };
    if (!state.paintPadEnabled) {
        m_inkBrush->SetColor(kAppleBlue);
        m_inkBrush->SetOpacity(1.0f);
        dc->FillRoundedRectangle(mouseSeg.ToRounded(14.0f), m_inkBrush.Get());
        DrawTextLine(dc, L"Mouse", mouseSeg, m_font12Semi.Get(), D2D1::ColorF(1, 1, 1, 1), DWRITE_TEXT_ALIGNMENT_CENTER);

        if (m_hoverId == "mode_pad") {
            m_inkBrush->SetColor(D2D1::ColorF(0.039f, 0.518f, 1.0f, dark ? 0.22f : 0.12f));
            dc->FillRoundedRectangle(padSeg.ToRounded(14.0f), m_inkBrush.Get());
        }
        m_icons->DrawUIIcon(dc, UIIcon::Touchpad, padSeg.x + 15.0f, padSeg.CenterY(), 12.5f, inkS);
        DrawTextLine(dc, L"Paint Pad \u00B7 1:1", { padSeg.x + 25.0f, padSeg.y, padSeg.w - 28.0f, padSeg.h }, m_font11Med.Get(), inkS);
    } else {
        if (m_hoverId == "mode_mouse") {
            m_inkBrush->SetColor(TintSurf(dark, 0.08f, 0.14f));
            dc->FillRoundedRectangle(mouseSeg.ToRounded(14.0f), m_inkBrush.Get());
        }
        DrawTextLine(dc, L"Mouse", mouseSeg, m_font11Med.Get(), inkS, DWRITE_TEXT_ALIGNMENT_CENTER);

        m_inkBrush->SetColor(kAppleBlue);
        m_inkBrush->SetOpacity(1.0f);
        dc->FillRoundedRectangle(padSeg.ToRounded(14.0f), m_inkBrush.Get());
        m_icons->DrawUIIcon(dc, UIIcon::Touchpad, padSeg.x + 15.0f, padSeg.CenterY(), 12.5f, D2D1::ColorF(1, 1, 1, 1));
        DrawTextLine(dc, L"Paint Pad \u00B7 1:1", { padSeg.x + 25.0f, padSeg.y, padSeg.w - 28.0f, padSeg.h }, m_font11Med.Get(), D2D1::ColorF(1, 1, 1, 1));
    }

    // Top-Right Canvas / Zoom Pill
    m_glass->DrawGlassPanel(dc, sceneBitmap, m_pillCanvas, topPillStyle, state.glassRefraction);
    m_icons->DrawUIIcon(dc, UIIcon::CanvasFrame, m_pillCanvas.x + 17.0f, m_pillCanvas.CenterY(), 13.5f, inkP);
    wchar_t canvasBuf[64];
    std::swprintf(canvasBuf, 64, L"%d \u00D7 %d \u00B7 %d%%", state.canvasWidth, state.canvasHeight, static_cast<int>(std::round(state.zoom * 100.0f)));
    DrawTextLine(dc, canvasBuf, { m_pillCanvas.x + 28.0f, m_pillCanvas.y, m_pillCanvas.w - 46.0f, m_pillCanvas.h }, m_font12Semi.Get(), inkP);
    m_icons->DrawUIIcon(dc, UIIcon::ChevronDown, m_pillCanvas.Right() - 14.0f, m_pillCanvas.CenterY(), 10.0f, inkS);

    // Layers Pill
    GlassStyle layerPillStyle = topPillStyle;
    layerPillStyle.blueTintedAccent = (state.openPopover == PopoverKind::Layers);
    m_glass->DrawGlassPanel(dc, sceneBitmap, m_pillLayers, layerPillStyle, state.glassRefraction);
    m_icons->DrawUIIcon(dc, UIIcon::Layers, m_pillLayers.x + 18.0f, m_pillLayers.CenterY(), 13.5f, inkP);
    DrawTextLine(dc, L"Layers", { m_pillLayers.x + 30.0f, m_pillLayers.y, m_pillLayers.w - 38.0f, m_pillLayers.h }, m_font12Semi.Get(), inkP);

    // Grid & Settings Pill
    m_glass->DrawGlassPanel(dc, sceneBitmap, m_pillSettings, topPillStyle, state.glassRefraction);
    RectF gBtn = { m_pillSettings.x + 5.0f, m_pillSettings.y + 3.0f, 27.0f, 28.0f };
    if (state.showGrid) {
        m_inkBrush->SetColor(D2D1::ColorF(0.039f, 0.518f, 1.0f, dark ? 0.24f : 0.14f));
        dc->FillRoundedRectangle(gBtn.ToRounded(12.0f), m_inkBrush.Get());
    }
    m_icons->DrawUIIcon(dc, UIIcon::Grid, gBtn.CenterX(), gBtn.CenterY(), 13.5f, state.showGrid ? kAppleBlue : inkP);
    RectF sBtn = { m_pillSettings.x + 34.0f, m_pillSettings.y + 3.0f, 27.0f, 28.0f };
    if (state.openPopover == PopoverKind::Settings) {
        m_inkBrush->SetColor(D2D1::ColorF(0.039f, 0.518f, 1.0f, dark ? 0.24f : 0.14f));
        dc->FillRoundedRectangle(sBtn.ToRounded(12.0f), m_inkBrush.Get());
    }
    m_icons->DrawUIIcon(dc, UIIcon::Settings, sBtn.CenterX(), sBtn.CenterY(), 13.5f, inkP);

    // =========================================================================
    // 2. LEFT VERTICAL SIZE & OPACITY SLIDERS
    // =========================================================================
    auto drawVerticalSlider = [&](const RectF& panel, const RectF& track, UIIcon icon, float norm, const std::wstring& label) {
        m_glass->DrawGlassPanel(dc, sceneBitmap, panel, sliderStyle, state.glassRefraction);
        m_icons->DrawUIIcon(dc, icon, panel.CenterX(), panel.y + 22.0f, 15.0f, inkP);

        float trX = track.CenterX();
        m_inkBrush->SetColor(TintSurf(dark, 0.16f, 0.22f));
        dc->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(trX - 2.0f, track.y, trX + 2.0f, track.Bottom()), 2.0f, 2.0f), m_inkBrush.Get());

        float thumbY = track.Bottom() - std::clamp(norm, 0.0f, 1.0f) * track.h;
        m_inkBrush->SetColor(kAppleBlue);
        m_inkBrush->SetOpacity(1.0f);
        dc->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(trX - 2.0f, thumbY, trX + 2.0f, track.Bottom()), 2.0f, 2.0f), m_inkBrush.Get());

        m_inkBrush->SetColor(D2D1::ColorF(0.0f, 0.0f, 0.0f, dark ? 0.35f : 0.14f));
        dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(trX, thumbY + 1.5f), 7.0f, 7.0f), m_inkBrush.Get());
        m_inkBrush->SetColor(D2D1::ColorF(1, 1, 1, 1));
        dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(trX, thumbY), 6.5f, 6.5f), m_inkBrush.Get());
        m_inkBrush->SetColor(TintSurf(dark, 0.12f, 0.24f));
        dc->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(trX, thumbY), 6.5f, 6.5f), m_inkBrush.Get(), 0.75f);

        DrawTextLine(dc, label, { panel.x, panel.Bottom() - 28.0f, panel.w, 22.0f }, m_font10Semi.Get(), inkS, DWRITE_TEXT_ALIGNMENT_CENTER);
    };

    wchar_t sizeTxt[24], opTxt[24];
    std::swprintf(sizeTxt, 24, L"%d px", static_cast<int>(std::round(state.brushSize)));
    std::swprintf(opTxt, 24, L"%d%%", static_cast<int>(std::round(state.opacity * 100.0f)));
    drawVerticalSlider(m_sliderSizePanel, m_sliderSizeTrack, UIIcon::SizeWave, (state.brushSize - 1.0f) / 95.0f, sizeTxt);
    drawVerticalSlider(m_sliderOpacityPanel, m_sliderOpacityTrack, UIIcon::OpacityDroplet, (state.opacity - 0.05f) / 0.95f, opTxt);

    // =========================================================================
    // 3. BOTTOM FLOATING TOOL DOCK
    // =========================================================================
    m_glass->DrawGlassPanel(dc, sceneBitmap, m_dockPanel, dockStyle, state.glassRefraction);

    auto drawDivider = [&](float divX) {
        m_inkBrush->SetColor(TintSurf(dark, 0.11f, 0.16f));
        dc->DrawLine(D2D1::Point2F(divX, m_dockPanel.y + 13.0f), D2D1::Point2F(divX, m_dockPanel.Bottom() - 13.0f), m_inkBrush.Get(), 1.0f);
    };
    auto drawSubCapsule = [&](const RectF& r, bool activeBlue = false) {
        if (activeBlue) {
            m_inkBrush->SetColor(kAppleBlue);
            m_inkBrush->SetOpacity(1.0f);
            dc->FillRoundedRectangle(r.ToRounded(15.0f), m_inkBrush.Get());
        } else {
            m_inkBrush->SetColor(TintSurf(dark, 0.030f, 0.075f));
            dc->FillRoundedRectangle(r.ToRounded(15.0f), m_inkBrush.Get());
            m_inkBrush->SetColor(TintSurf(dark, 0.075f, 0.130f));
            dc->DrawRoundedRectangle(r.ToRounded(15.0f), m_inkBrush.Get(), 0.85f);
        }
    };
    float labelY = m_dockPanel.Bottom() - 21.0f;

    // 3.1 Selection
    bool selActive = (state.activeTool == ToolKind::SelectRect || state.activeTool == ToolKind::SelectFree);
    drawSubCapsule(m_selectionTrigger, selActive);
    m_icons->DrawUIIcon(dc, UIIcon::SelectionMarquee, m_selectionTrigger.x + 19.0f * scale, m_selectionTrigger.CenterY(), 15.0f, selActive ? D2D1::ColorF(1, 1, 1, 1) : inkP);
    m_icons->DrawUIIcon(dc, UIIcon::ChevronDown, m_selectionTrigger.Right() - 11.0f * scale, m_selectionTrigger.CenterY(), 9.0f, selActive ? D2D1::ColorF(1, 1, 1, 0.9f) : inkS);
    DrawTextLine(dc, L"Selection", { m_selectionTrigger.x - 4.0f, labelY, m_selectionTrigger.w + 8.0f, 16.0f }, m_font10Semi.Get(), state.activeDockGroup == DockGroup::Selection ? kAppleBlue : inkM, DWRITE_TEXT_ALIGNMENT_CENTER);
    drawDivider(m_selectionTrigger.Right() + 7.0f * scale);

    // 3.2 Image
    float imgX = m_selectionTrigger.Right() + 14.0f * scale;
    RectF imgCap = { imgX, m_dockPanel.y + 8.0f, 152.0f * scale, 38.0f };
    drawSubCapsule(imgCap, false);
    const UIIcon imgIcons[5] = { UIIcon::Crop, UIIcon::RotateCW, UIIcon::InvertColors, UIIcon::FlipH, UIIcon::ResizeBox };
    for (int i = 0; i < 5; ++i) {
        RectF r = { imgCap.x + 5.0f * scale + i * 28.5f * scale, imgCap.y + 4.0f, 26.0f * scale, 30.0f };
        char id[24];
        std::snprintf(id, sizeof(id), "dock_img_%d", i);
        if (m_hoverId == id) {
            m_inkBrush->SetColor(TintSurf(dark, 0.08f, 0.14f));
            dc->FillRoundedRectangle(r.ToRounded(8.0f), m_inkBrush.Get());
        }
        m_icons->DrawUIIcon(dc, imgIcons[i], r.CenterX(), r.CenterY(), 13.5f, inkP);
    }
    DrawTextLine(dc, L"Image", { imgCap.x, labelY, imgCap.w, 16.0f }, m_font10Semi.Get(), inkM, DWRITE_TEXT_ALIGNMENT_CENTER);
    drawDivider(imgCap.Right() + 7.0f * scale);

    // 3.3 Tools
    float toolsX = imgCap.Right() + 14.0f * scale;
    RectF toolsCap = { toolsX, m_dockPanel.y + 8.0f, 186.0f * scale, 38.0f };
    drawSubCapsule(toolsCap, false);
    const UIIcon tIcons[6] = { UIIcon::Pencil, UIIcon::Bucket, UIIcon::TextA, UIIcon::Eraser, UIIcon::Eyedropper, UIIcon::Magnifier };
    const ToolKind tKinds[6] = { ToolKind::Pencil, ToolKind::Bucket, ToolKind::Text, ToolKind::Eraser, ToolKind::Eyedropper, ToolKind::Magnifier };
    for (int i = 0; i < 6; ++i) {
        RectF r = { toolsCap.x + 5.0f * scale + i * 29.0f * scale, toolsCap.y + 4.0f, 27.0f * scale, 30.0f };
        bool active = (state.activeTool == tKinds[i]);
        char id[24];
        std::snprintf(id, sizeof(id), "dock_tool_%d", i);
        if (active) {
            m_inkBrush->SetColor(kAppleBlue);
            m_inkBrush->SetOpacity(1.0f);
            dc->FillRoundedRectangle(r.ToRounded(9.0f), m_inkBrush.Get());
        } else if (m_hoverId == id) {
            m_inkBrush->SetColor(TintSurf(dark, 0.08f, 0.14f));
            dc->FillRoundedRectangle(r.ToRounded(9.0f), m_inkBrush.Get());
        }
        m_icons->DrawUIIcon(dc, tIcons[i], r.CenterX(), r.CenterY(), 13.5f, active ? D2D1::ColorF(1, 1, 1, 1) : inkP);
    }
    DrawTextLine(dc, L"Tools", { toolsCap.x, labelY, toolsCap.w, 16.0f }, m_font10Semi.Get(), state.activeDockGroup == DockGroup::Tools ? kAppleBlue : inkM, DWRITE_TEXT_ALIGNMENT_CENTER);
    drawDivider(toolsCap.Right() + 7.0f * scale);

    // 3.4 Brushes Hero Pill
    bool brushActive = (state.activeTool == ToolKind::Brush || state.openPopover == PopoverKind::Brushes);
    drawSubCapsule(m_brushesTrigger, brushActive);
    UIIcon activeBrushIcon = static_cast<UIIcon>(static_cast<int>(UIIcon::BrushAcrylic) + static_cast<int>(state.activeBrush));
    D2D1_COLOR_F bInk = brushActive ? D2D1::ColorF(1, 1, 1, 1) : inkP;
    m_icons->DrawUIIcon(dc, activeBrushIcon, m_brushesTrigger.x + 17.0f * scale, m_brushesTrigger.CenterY(), 14.0f, bInk);
    DrawTextLine(dc, state.ActiveBrushShortName(), { m_brushesTrigger.x + 28.0f * scale, m_brushesTrigger.y, m_brushesTrigger.w - 44.0f * scale, m_brushesTrigger.h }, m_font12Semi.Get(), bInk, DWRITE_TEXT_ALIGNMENT_CENTER);
    m_icons->DrawUIIcon(dc, state.openPopover == PopoverKind::Brushes ? UIIcon::ChevronDown : UIIcon::ChevronUp, m_brushesTrigger.Right() - 12.0f * scale, m_brushesTrigger.CenterY(), 9.5f, bInk);
    DrawTextLine(dc, L"Brushes", { m_brushesTrigger.x, labelY, m_brushesTrigger.w, 16.0f }, m_font10Semi.Get(), state.activeDockGroup == DockGroup::Brushes ? kAppleBlue : inkM, DWRITE_TEXT_ALIGNMENT_CENTER);
    drawDivider(m_brushesTrigger.Right() + 7.0f * scale);

    // 3.5 Shapes (21 Shapes + Outline / Fill / Stroke)
    float shpX = m_brushesTrigger.Right() + 14.0f * scale;
    RectF shpGrid = { shpX, m_dockPanel.y + 6.0f, 148.0f * scale, 41.0f };
    drawSubCapsule(shpGrid, false);
    float cellW = (shpGrid.w - 8.0f * scale) / 7.0f;
    for (int s = 0; s < static_cast<int>(ShapeKind::Count); ++s) {
        int row = s / 7;
        int col = s % 7;
        RectF cr = { shpGrid.x + 4.0f * scale + col * cellW, shpGrid.y + 1.0f + row * 13.0f, cellW, 13.0f };
        bool sAct = (state.activeTool == ToolKind::Shape && state.activeShape == static_cast<ShapeKind>(s));
        if (sAct) {
            m_inkBrush->SetColor(kAppleBlue);
            dc->FillRoundedRectangle(cr.ToRounded(3.5f), m_inkBrush.Get());
        }
        m_icons->DrawShapeIcon(dc, static_cast<ShapeKind>(s), cr.CenterX(), cr.CenterY(), 9.5f, sAct ? D2D1::ColorF(1, 1, 1, 1) : inkP);
    }

    auto drawSmallOptPill = [&](const RectF& r, UIIcon ic, bool open) {
        drawSubCapsule(r, open);
        m_icons->DrawUIIcon(dc, ic, r.x + 12.5f * scale, r.CenterY(), 12.0f, open ? D2D1::ColorF(1, 1, 1, 1) : inkP);
        m_icons->DrawUIIcon(dc, UIIcon::ChevronDown, r.Right() - 8.5f * scale, r.CenterY(), 8.0f, open ? D2D1::ColorF(1, 1, 1, 0.9f) : inkS);
    };
    drawSmallOptPill(m_outlineTrigger,   UIIcon::ShapeOutline,      state.openPopover == PopoverKind::ShapeOutline);
    drawSmallOptPill(m_fillTrigger,      UIIcon::ShapeFill,         state.openPopover == PopoverKind::ShapeFill);
    drawSmallOptPill(m_thicknessTrigger, UIIcon::ShapeStrokeWeight, state.openPopover == PopoverKind::ShapeThickness);
    DrawTextLine(dc, L"Shapes", { shpGrid.x, labelY, (m_thicknessTrigger.Right() - shpGrid.x), 16.0f }, m_font10Semi.Get(), state.activeDockGroup == DockGroup::Shapes ? kAppleBlue : inkM, DWRITE_TEXT_ALIGNMENT_CENTER);
    drawDivider(m_thicknessTrigger.Right() + 7.0f * scale);

    // 3.6 Colours (Dual Active Swatches + 20 MS Paint Swatches + Rainbow Wheel)
    float colX = m_thicknessTrigger.Right() + 14.0f * scale;
    D2D1_POINT_2F c2Pt = D2D1::Point2F(colX + 24.0f, m_dockPanel.y + 32.0f);
    m_inkBrush->SetColor(state.color2.ToD2D());
    dc->FillEllipse(D2D1::Ellipse(c2Pt, 8.5f, 8.5f), m_inkBrush.Get());
    m_inkBrush->SetColor(state.activeColorSlot == 2 ? kAppleBlue : TintSurf(dark, 0.22f, 0.35f));
    dc->DrawEllipse(D2D1::Ellipse(c2Pt, 8.5f, 8.5f), m_inkBrush.Get(), state.activeColorSlot == 2 ? 2.0f : 1.0f);

    D2D1_POINT_2F c1Pt = D2D1::Point2F(colX + 13.0f, m_dockPanel.y + 21.0f);
    m_inkBrush->SetColor(state.color1.ToD2D());
    dc->FillEllipse(D2D1::Ellipse(c1Pt, 11.5f, 11.5f), m_inkBrush.Get());
    m_inkBrush->SetColor(state.activeColorSlot == 1 ? kAppleBlue : D2D1::ColorF(1, 1, 1, dark ? 0.72f : 0.90f));
    dc->DrawEllipse(D2D1::Ellipse(c1Pt, 12.0f, 12.0f), m_inkBrush.Get(), state.activeColorSlot == 1 ? 2.1f : 1.2f);

    float palX = colX + 40.0f * scale;
    float palStep = 19.5f * scale;
    for (int idx = 0; idx < 20; ++idx) {
        int rIdx = idx / 10;
        int cIdx = idx % 10;
        float scx = palX + cIdx * palStep + 8.0f * scale;
        float scy = m_dockPanel.y + 17.0f + rIdx * 19.0f;
        float sr = 7.6f * scale;
        m_inkBrush->SetColor(ColorF4::FromHex(kMsPaintPaletteHex[idx]).ToD2D());
        dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(scx, scy), sr, sr), m_inkBrush.Get());
        bool palFocused = (state.activeDockGroup == DockGroup::Colours && state.activePaletteIndex == idx);
        m_inkBrush->SetColor(palFocused ? kAppleBlue : TintSurf(dark, idx == 10 ? 0.28f : 0.16f, idx == 0 ? 0.36f : 0.22f));
        dc->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(scx, scy), palFocused ? sr + 1.5f : sr, palFocused ? sr + 1.5f : sr), m_inkBrush.Get(), palFocused ? 2.0f : (idx == 10 ? 1.0f : 0.75f));
    }

    DrawColorWheelIcon(dc, m_colorWheelTrigger.CenterX(), m_colorWheelTrigger.CenterY(), 12.5f, dark);
    DrawTextLine(dc, L"Colours", { colX, labelY, (m_colorWheelTrigger.Right() - colX), 16.0f }, m_font10Semi.Get(), state.activeDockGroup == DockGroup::Colours ? kAppleBlue : inkM, DWRITE_TEXT_ALIGNMENT_CENTER);

    // =========================================================================
    // 4. SPRING-ANIMATED DROP-UP / DROP-DOWN POPOVER
    // =========================================================================
    PopoverKind activePop = (state.openPopover != PopoverKind::None) ? state.openPopover : state.animatingPopover;
    if (activePop != PopoverKind::None && state.popoverSpring.value > 0.004f) {
        float t = state.popoverSpring.value;
        float tClamped = std::clamp(t, 0.0f, 1.0f);
        float tSmooth = tClamped * tClamped * (3.0f - 2.0f * tClamped);

        RectF targetR = ComputePopoverRect(activePop, viewW, viewH);
        D2D1_POINT_2F anchor = ComputePopoverAnchor(activePop, viewW, viewH);
        bool dropsUp = (targetR.Bottom() <= m_dockPanel.y + 2.0f);
        float sc = 0.32f + 0.68f * t;
        float dy = dropsUp ? (1.0f - tClamped) * 8.0f : -(1.0f - tClamped) * 8.0f;

        D2D1_MATRIX_3X2_F oldTx;
        dc->GetTransform(&oldTx);
        D2D1_MATRIX_3X2_F animTx =
            D2D1::Matrix3x2F::Scale(sc, sc, anchor) *
            D2D1::Matrix3x2F::Translation(0.0f, dy);
        dc->SetTransform(animTx * oldTx);

        GlassStyle popStyle;
        popStyle.cornerRadius = 22.0f;
        popStyle.blurStdDev = 0.65f;
        popStyle.refractionScale = 32.0f;
        popStyle.rimWidth = 16.0f;
        popStyle.tintTopAlpha = 0.40f;
        popStyle.tintBottomAlpha = 0.22f;
        popStyle.panelOpacity = std::clamp(tClamped * 2.2f, 0.0f, 1.0f);
        popStyle.shadowOpacity = tSmooth;
        popStyle.shadowElevation = std::clamp(t, 0.0f, 1.25f);
        popStyle.elevatedPopover = true;
        popStyle.darkMode = dark;

        m_glass->DrawGlassPanel(dc, sceneBitmap, targetR, popStyle, state.glassRefraction);
        float contentFade = std::clamp((tClamped - 0.12f) / 0.45f, 0.0f, 1.0f);
        if (contentFade > 0.01f) {
            D2D1_LAYER_PARAMETERS1 contentLayer = D2D1::LayerParameters1(
                targetR.ToD2D(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
                D2D1::Matrix3x2F::Identity(), contentFade, nullptr, D2D1_LAYER_OPTIONS1_NONE
            );
            dc->PushLayer(&contentLayer, nullptr);
            RenderPopoverContents(dc, activePop, targetR, state);
            dc->PopLayer();
        }

        dc->SetTransform(oldTx);
    }

    // =========================================================================
    // 4B. SPRING-ANIMATED RIGHT-CLICK CONTEXT MENU
    // =========================================================================
    if (state.ctxMenuSpring.value > 0.004f) {
        RenderContextMenu(dc, sceneBitmap, viewW, viewH, state);
    }

    // =========================================================================
    // 4C. CTRL+CLICK IMAGE-WITH-LINES CONFIRMATION POPUP
    // =========================================================================
    if (state.imageLinesSpring.value > 0.004f) {
        RenderImageLinesPrompt(dc, sceneBitmap, viewW, viewH, state);
    }

    // =========================================================================
    // 5. SUBTLE GLASS TOAST FEEDBACK
    // =========================================================================
    if (state.toastRemainingSec > 0.0 && !state.toastMessage.empty()) {
        float tw = std::min(460.0f, static_cast<float>(state.toastMessage.size()) * 7.2f + 44.0f);
        RectF toastR = { (viewW - tw) * 0.5f, 58.0f, tw, 32.0f };
        GlassStyle ts = topPillStyle;
        ts.tintTopAlpha = 0.55f;
        ts.tintBottomAlpha = 0.38f;
        ts.darkMode = dark;
        m_glass->DrawGlassPanel(dc, sceneBitmap, toastR, ts, state.glassRefraction);
        DrawTextLine(dc, state.toastMessage, toastR, m_font12Semi.Get(), inkP, DWRITE_TEXT_ALIGNMENT_CENTER);
    }
    } // end if (state.menuChromeProgress < 0.995f)

    // =========================================================================
    // 6. RED OIL-PASTEL CURVED SWEEP MENU PAGE + BOTTOM-RIGHT "RESUME"
    // =========================================================================
    if (state.menuPastelProgress > 0.002f || state.menuItemsAlpha > 0.002f) {
        RenderMenuOverlay(dc, viewW, viewH, state);
    }

    // =========================================================================
    // 7. SAVE-ON-EXIT MODAL DIALOG
    // =========================================================================
    if (state.exitPromptSpring.value > 0.004f) {
        RenderExitPrompt(dc, sceneBitmap, viewW, viewH, state);
    }
}

void FloatingUI::BuildPastelStampBitmap(ID2D1DeviceContext* dc) {
    if (!dc) return;
    constexpr int kSz = 192;
    std::vector<uint8_t> bgra(static_cast<size_t>(kSz) * kSz * 4);
    const float half = (kSz - 1) * 0.5f;
    const float rad = kSz * 0.46f;

    for (int y = 0; y < kSz; ++y) {
        for (int x = 0; x < kSz; ++x) {
            float dx = (x - half) / rad;
            float dy = (y - half) / rad;
            float dist = std::hypot(dx, dy);

            float tooth = PastelValueNoise(x * 0.22f, y * 0.22f) * 0.65f +
                          PastelValueNoise(x * 0.65f + 19.0f, y * 0.65f + 31.0f) * 0.35f;
            float ridge = std::sin(dy * 10.0f + tooth * 2.2f) * 0.5f + 0.5f;

            float a = 1.0f;
            if (dist > 0.76f) {
                float edgeT = (dist - 0.76f) / 0.26f;
                float edgeNoise = tooth * 0.44f + (ridge - 0.5f) * 0.10f;
                a = 1.0f - std::clamp((edgeT - edgeNoise * 0.52f) * 1.48f, 0.0f, 1.0f);
            } else {
                a = 0.97f + 0.03f * tooth;
            }
            if (dist >= 1.02f) a = 0.0f;

            // Rich thick oil-pastel vermilion-red with subtle creamy pigment texture
            float shade = (ridge - 0.5f) * 0.032f + (tooth - 0.5f) * 0.048f;
            float r = std::clamp(0.962f + shade * 0.45f, 0.0f, 1.0f);
            float g = std::clamp(0.256f + shade * 0.75f, 0.0f, 1.0f);
            float b = std::clamp(0.022f + std::max(0.0f, shade) * 0.20f, 0.0f, 1.0f);

            size_t idx = (static_cast<size_t>(y) * kSz + x) * 4;
            bgra[idx + 0] = static_cast<uint8_t>(std::round(b * a * 255.0f));
            bgra[idx + 1] = static_cast<uint8_t>(std::round(g * a * 255.0f));
            bgra[idx + 2] = static_cast<uint8_t>(std::round(r * a * 255.0f));
            bgra[idx + 3] = static_cast<uint8_t>(std::round(a * 255.0f));
        }
    }

    D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
        D2D1_BITMAP_OPTIONS_NONE,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED)
    );
    dc->CreateBitmap(D2D1::SizeU(kSz, kSz), bgra.data(), kSz * 4, &props, &m_pastelStampBmp);
}

void FloatingUI::EnsurePastelLayer(ID2D1DeviceContext* dc, float viewW, float viewH) {
    if (!dc) return;
    float dpiX = 96.0f, dpiY = 96.0f;
    dc->GetDpi(&dpiX, &dpiY);
    UINT32 reqW = std::max<UINT32>(1, static_cast<UINT32>(std::round(viewW * (dpiX / 96.0f))));
    UINT32 reqH = std::max<UINT32>(1, static_cast<UINT32>(std::round(viewH * (dpiY / 96.0f))));

    if (m_pastelLayerBmp) {
        D2D1_SIZE_U cur = m_pastelLayerBmp->GetPixelSize();
        float curDpiX = 96.0f, curDpiY = 96.0f;
        m_pastelLayerBmp->GetDpi(&curDpiX, &curDpiY);
        if (cur.width == reqW && cur.height == reqH && std::fabs(curDpiX - dpiX) < 0.5f) {
            return;
        }
    }

    D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
        D2D1_BITMAP_OPTIONS_TARGET,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
        dpiX, dpiY
    );
    m_pastelLayerBmp.Reset();
    dc->CreateBitmap(D2D1::SizeU(reqW, reqH), nullptr, 0, &props, &m_pastelLayerBmp);
    m_pastelRenderedCount = 0;
}

void FloatingUI::RebuildPastelPath(float viewW, float viewH) {
    if (std::fabs(m_pastelPathW - viewW) < 1.0f && std::fabs(m_pastelPathH - viewH) < 1.0f && !m_pastelPath.empty()) {
        return;
    }
    m_pastelPathW = viewW;
    m_pastelPathH = viewH;
    m_pastelPath.clear();
    m_pastelRenderedCount = 0;

    // High-thickness oil pastel nib radius (~102 px at 1440x811)
    float baseR = std::clamp(std::hypot(viewW, viewH) * 0.062f, 64.0f, 128.0f);

    // Outer curved frontier covering ~88% of screen, leaving a curved bottom-right space for "Resume"
    auto boundPt = [&](float tau) -> D2D1_POINT_2F {
        float tc = std::clamp(tau, 0.0f, 1.0f);
        float sArch = std::max(0.0f, std::sin(tc * 3.14159265f));
        float arch = std::pow(sArch, 0.75f);
        float sWave = std::sin(tc * 6.283185f - 0.35f);
        float u = -0.02f + 1.06f * tau + 0.215f * arch + 0.032f * sWave;
        float v =  1.04f - 1.06f * tau + 0.215f * arch - 0.025f * sWave;
        return D2D1::Point2F(u * viewW, v * viewH);
    };

    const float originX = -0.06f * viewW;
    const float originY = -0.06f * viewH;

    auto pushInterpolated = [&](D2D1_POINT_2F pt, float r) {
        if (!std::isfinite(pt.x) || !std::isfinite(pt.y) || !std::isfinite(r)) return;
        if (m_pastelPath.empty()) {
            m_pastelPath.push_back({ pt.x, pt.y, r, 0.0f });
            return;
        }
        PastelNode prev = m_pastelPath.back();
        float dist = std::hypot(pt.x - prev.x, pt.y - prev.y);
        float angleDeg = std::atan2(pt.y - prev.y, pt.x - prev.x) * (180.0f / 3.14159265f);
        float step = std::max(5.0f, r * 0.11f);
        int sub = std::max(1, static_cast<int>(std::ceil(dist / step)));
        for (int s = 1; s <= sub; ++s) {
            float t = static_cast<float>(s) / sub;
            m_pastelPath.push_back({
                prev.x + (pt.x - prev.x) * t,
                prev.y + (pt.y - prev.y) * t,
                prev.r + (r - prev.r) * t,
                angleDeg
            });
        }
    };

    // Start from top-left corner and sweep in wide diagonal back-and-forth curved arcs outward
    constexpr int kBands = 16;
    constexpr int kSamplesPerBand = 24;
    for (int k = 0; k < kBands; ++k) {
        float d0 = static_cast<float>(k) / kBands;
        float d1 = static_cast<float>(k + 1) / kBands;
        bool forward = (k % 2 == 0);
        for (int j = 0; j <= kSamplesPerBand; ++j) {
            float frac = static_cast<float>(j) / kSamplesPerBand;
            float tau = forward ? (-0.08f + 1.16f * frac) : (1.08f - 1.16f * frac);
            float d = d0 + (d1 - d0) * frac;
            d = std::clamp(0.04f + 0.96f * d, 0.04f, 1.0f);

            D2D1_POINT_2F bp = boundPt(tau);
            float px = originX + (bp.x - originX) * d;
            float py = originY + (bp.y - originY) * d;

            // Curved bowing perpendicular to diagonal sweep
            float bow = std::sin(frac * 3.14159f) * baseR * 0.68f * (forward ? 1.0f : -1.0f);
            px -= bow * 0.707f;
            py += bow * 0.707f;

            float radJitter = baseR * (0.94f + 0.10f * std::sin(k * 2.1f + frac * 5.0f));
            pushInterpolated(D2D1::Point2F(px, py), radJitter);
        }
    }

    // Crisp final finishing stroke along the curved diagonal frontier
    for (int j = 0; j <= 30; ++j) {
        float tau = 1.06f - 1.12f * (static_cast<float>(j) / 30.0f);
        D2D1_POINT_2F bp = boundPt(tau);
        pushInterpolated(bp, baseR * 0.96f);
    }
}

void FloatingUI::PrepareMenuLayer(ID2D1DeviceContext* dc, float viewW, float viewH, const AppState& state) {
    if (!dc) return;
    if (state.menuPastelProgress <= 0.002f) {
        m_pastelRenderedCount = 0;
        return;
    }
    if (!m_pastelStampBmp) BuildPastelStampBitmap(dc);
    EnsurePastelLayer(dc, viewW, viewH);
    RebuildPastelPath(viewW, viewH);
    UpdatePastelLayerToProgress(dc, state.menuPastelProgress);
}

void FloatingUI::UpdatePastelLayerToProgress(ID2D1DeviceContext* dc, float progress) {
    if (!dc || !m_pastelLayerBmp || !m_pastelStampBmp || m_pastelPath.empty()) return;
    float p = std::clamp(progress, 0.0f, 1.0f);
    int targetCount = static_cast<int>(std::round(p * static_cast<float>(m_pastelPath.size())));
    if (targetCount == m_pastelRenderedCount) return;

    Microsoft::WRL::ComPtr<ID2D1Image> prevTarget;
    dc->GetTarget(&prevTarget);
    dc->SetTarget(m_pastelLayerBmp.Get());
    dc->BeginDraw();
    dc->SetTransform(D2D1::Matrix3x2F::Identity());

    int startIdx = m_pastelRenderedCount;
    if (targetCount < m_pastelRenderedCount) {
        // Reversing: clear and replay exact stroke up to targetCount
        dc->Clear(D2D1::ColorF(0, 0, 0, 0));
        startIdx = 0;
    }

    for (int i = startIdx; i < targetCount; ++i) {
        const auto& n = m_pastelPath[i];
        dc->SetTransform(D2D1::Matrix3x2F::Rotation(n.rot, D2D1::Point2F(n.x, n.y)));
        D2D1_RECT_F dst = D2D1::RectF(n.x - n.r, n.y - n.r, n.x + n.r, n.y + n.r);
        dc->DrawBitmap(m_pastelStampBmp.Get(), dst, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
    }

    dc->SetTransform(D2D1::Matrix3x2F::Identity());
    dc->EndDraw();
    dc->SetTarget(prevTarget.Get());
    m_pastelRenderedCount = targetCount;
}

void FloatingUI::RenderMenuOverlay(ID2D1DeviceContext* dc, float viewW, float viewH, const AppState& state) {
    m_menuHits.clear();

    if (m_pastelLayerBmp && state.menuPastelProgress > 0.002f) {
        dc->DrawBitmap(m_pastelLayerBmp.Get(), D2D1::RectF(0, 0, viewW, viewH));
    }

    float a = std::clamp(state.menuItemsAlpha, 0.0f, 1.0f);
    if (a <= 0.01f) return;

    // 1. Clean "Resume" control inside untouched bottom-right space
    RectF resR = { m_menuResumeBtn.x, m_menuResumeBtn.y + (1.0f - a) * 14.0f, m_menuResumeBtn.w, m_menuResumeBtn.h };
    bool resHover = (m_hoverId == "menu_resume");
    m_inkBrush->SetColor(resHover ? D2D1::ColorF(0.961f, 0.255f, 0.024f, 0.12f * a) : D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.94f * a));
    dc->FillRoundedRectangle(resR.ToRounded(12.0f), m_inkBrush.Get());
    m_inkBrush->SetColor(resHover ? D2D1::ColorF(0.961f, 0.255f, 0.024f, a) : D2D1::ColorF(0.059f, 0.090f, 0.165f, a));
    dc->DrawRoundedRectangle(resR.ToRounded(12.0f), m_inkBrush.Get(), 2.2f);
    D2D1_COLOR_F resInk = resHover ? D2D1::ColorF(0.90f, 0.20f, 0.02f, a) : D2D1::ColorF(0.059f, 0.090f, 0.165f, a);
    m_icons->DrawUIIcon(dc, UIIcon::Undo, resR.CenterX() - 34.0f, resR.CenterY(), 15.0f, resInk);
    DrawTextLine(dc, L"Resume", { resR.CenterX() - 18.0f, resR.y, 76.0f, resR.h }, m_font15Semi.Get(), resInk, DWRITE_TEXT_ALIGNMENT_LEADING);
    m_menuHits.push_back({ "menu_resume", resR, [this](int) { if (m_cb.onCloseMenu) m_cb.onCloseMenu(); }, L"Resume Canvas" });

    // 2. Menu Page Bar & Project Controls anchored over the warm red oil-pastel field
    float slideUp = (1.0f - a) * 12.0f;
    float cardX = std::clamp(viewW * 0.036f, 36.0f, 54.0f);
    float cardY = std::clamp(viewH * 0.045f, 28.0f, 44.0f) + slideUp;
    float cardW = std::clamp(viewW * 0.34f, 340.0f, 430.0f);

    DrawTextLine(dc, L"DRAWMEE STUDIO", { cardX + 2.0f, cardY, cardW, 16.0f }, m_font10Semi.Get(), D2D1::ColorF(1, 1, 1, 0.85f * a));
    DrawTextLine(dc, L"Menu", { cardX, cardY + 14.0f, cardW, 38.0f }, m_font28Bold.Get(), D2D1::ColorF(1, 1, 1, a));

    wchar_t docInfo[96];
    std::swprintf(docInfo, 96, L"%s%s \u00B7 %d \u00D7 %d \u00B7 %d%%",
                  state.docTitle.c_str(), state.dirty ? L" \u2022 Unsaved" : L"",
                  state.canvasWidth, state.canvasHeight, static_cast<int>(std::round(state.zoom * 100.0f)));
    DrawTextLine(dc, docInfo, { cardX + 2.0f, cardY + 54.0f, cardW, 20.0f }, m_font12Reg.Get(), D2D1::ColorF(1, 1, 1, 0.92f * a));

    // Smoked warm-obsidian translucent card ensures >9:1 white text contrast over bright red pastel
    float listTop = cardY + 84.0f;
    float rowH = std::clamp((viewH - 275.0f) / 11.8f, 28.0f, 34.0f);
    float cardH = 26.0f + 4.0f * (rowH + 4.0f) + 28.0f + 5.0f * (rowH + 5.0f) + 12.0f;
    RectF cardR = { cardX, listTop, cardW, cardH };

    m_inkBrush->SetColor(D2D1::ColorF(0.08f, 0.04f, 0.03f, 0.56f * a));
    dc->FillRoundedRectangle(cardR.ToRounded(20.0f), m_inkBrush.Get());
    m_inkBrush->SetColor(D2D1::ColorF(1, 1, 1, 0.26f * a));
    dc->DrawRoundedRectangle(cardR.ToRounded(20.0f), m_inkBrush.Get(), 1.1f);

    float px = cardR.x + 14.0f;
    float pw = cardR.w - 28.0f;
    float py = cardR.y + 14.0f;

    auto drawWideMenuRow = [&](const std::string& id, const RectF& rr, UIIcon icon, const std::wstring& label, const std::wstring& shortcut, std::function<void()> fn) {
        bool hov = (m_hoverId == id);
        if (hov) {
            m_inkBrush->SetColor(D2D1::ColorF(1, 1, 1, 0.18f * a));
            dc->FillRoundedRectangle(rr.ToRounded(10.0f), m_inkBrush.Get());
        } else {
            m_inkBrush->SetColor(D2D1::ColorF(1, 1, 1, 0.06f * a));
            dc->FillRoundedRectangle(rr.ToRounded(10.0f), m_inkBrush.Get());
        }
        D2D1_COLOR_F fg = D2D1::ColorF(1, 1, 1, a);
        m_icons->DrawUIIcon(dc, icon, rr.x + 16.0f, rr.CenterY(), 14.0f, fg);
        DrawTextLine(dc, label, { rr.x + 36.0f, rr.y, rr.w - 96.0f, rr.h }, m_font12Semi.Get(), fg);
        if (!shortcut.empty()) {
            DrawTextLine(dc, shortcut, { rr.Right() - 68.0f, rr.y, 58.0f, rr.h }, m_font10Semi.Get(), D2D1::ColorF(1, 1, 1, 0.65f * a), DWRITE_TEXT_ALIGNMENT_TRAILING);
        }
        m_menuHits.push_back({ id, rr, [f = std::move(fn)](int) { if (f) f(); }, L"" });
    };

    DrawTextLine(dc, L"PROJECT", { px + 4.0f, py, pw, 16.0f }, m_font10Semi.Get(), D2D1::ColorF(1, 1, 1, 0.68f * a));
    py += 20.0f;
    m_newCanvasRowRect = { px, py, pw, rowH };
    drawWideMenuRow("m_new",    m_newCanvasRowRect, UIIcon::FileNew,     L"New Canvas",           L"Ctrl+N", [this]() {
        if (m_cb.onNewProjectWithBg) m_cb.onNewProjectWithBg(CanvasBgPreset::White);
        else if (m_cb.onNewProject) m_cb.onNewProject();
    });
    py += rowH + 4.0f;
    drawWideMenuRow("m_open",   { px, py, pw, rowH }, UIIcon::OpenFolder,  L"Open Image / Project\u2026", L"Ctrl+O", [this]() { if (m_cb.onOpenFile) m_cb.onOpenFile(); });
    py += rowH + 4.0f;
    drawWideMenuRow("m_save",   { px, py, pw, rowH }, UIIcon::Save,        L"Save This Project",    L"Ctrl+S", [this]() { if (m_cb.onSaveFile) m_cb.onSaveFile(); });
    py += rowH + 4.0f;
    drawWideMenuRow("m_export", { px, py, pw, rowH }, UIIcon::ShareExport, L"Export PNG Image\u2026", L"",       [this]() { if (m_cb.onExportFile) m_cb.onExportFile(); });
    py += rowH + 12.0f;

    DrawTextLine(dc, L"ALL CONTROLS", { px + 4.0f, py, pw, 16.0f }, m_font10Semi.Get(), D2D1::ColorF(1, 1, 1, 0.68f * a));
    py += 20.0f;

    float halfW = (pw - 8.0f) * 0.5f;
    auto drawHalfTile = [&](const std::string& id, const RectF& tr, UIIcon icon, const std::wstring& label, bool activeFlag, bool danger, std::function<void()> fn) {
        bool hov = (m_hoverId == id);
        if (activeFlag) {
            m_inkBrush->SetColor(D2D1::ColorF(1, 1, 1, (hov ? 1.0f : 0.92f) * a));
        } else if (danger && hov) {
            m_inkBrush->SetColor(D2D1::ColorF(0.95f, 0.22f, 0.18f, 0.55f * a));
        } else {
            m_inkBrush->SetColor(D2D1::ColorF(1, 1, 1, (hov ? 0.22f : 0.09f) * a));
        }
        dc->FillRoundedRectangle(tr.ToRounded(10.0f), m_inkBrush.Get());
        D2D1_COLOR_F fg = activeFlag ? D2D1::ColorF(0.059f, 0.090f, 0.165f, a) : D2D1::ColorF(1, 1, 1, a);
        m_icons->DrawUIIcon(dc, icon, tr.x + 15.0f, tr.CenterY(), 13.0f, fg);
        DrawTextLine(dc, label, { tr.x + 31.0f, tr.y, tr.w - 37.0f, tr.h }, activeFlag ? m_font12Semi.Get() : m_font11Med.Get(), fg);
        m_menuHits.push_back({ id, tr, [f = std::move(fn)](int) { if (f) f(); }, L"" });
    };

    drawHalfTile("m_undo",  { px,             py, halfW, rowH }, UIIcon::Undo,         L"Undo (Ctrl+Z)",      false,               false, [this]() { if (m_cb.onUndo) m_cb.onUndo(); });
    drawHalfTile("m_redo",  { px + halfW + 8, py, halfW, rowH }, UIIcon::Redo,         L"Redo (Ctrl+Y)",      false,               false, [this]() { if (m_cb.onRedo) m_cb.onRedo(); });
    py += rowH + 5.0f;
    drawHalfTile("m_pad",   { px,             py, halfW, rowH }, UIIcon::Touchpad,     L"Paint Pad \u00B7 1:1", state.paintPadEnabled, false, [this]() { if (m_cb.onCloseMenu) m_cb.onCloseMenu(); if (m_cb.onTogglePaintPad) m_cb.onTogglePaintPad(); });
    drawHalfTile("m_grid",  { px + halfW + 8, py, halfW, rowH }, UIIcon::Grid,         state.showGrid ? L"Grid: On" : L"Grid: Off", state.showGrid, false, [this]() { if (m_cb.onToggleGrid) m_cb.onToggleGrid(); });
    py += rowH + 5.0f;
    drawHalfTile("m_glass", { px,             py, halfW, rowH }, UIIcon::Settings,     state.glassRefraction ? L"Glass Lens: On" : L"Glass Lens: Off", state.glassRefraction, false, [this]() { if (m_cb.onToggleRefraction) m_cb.onToggleRefraction(); });
    drawHalfTile("m_dark",  { px + halfW + 8, py, halfW, rowH }, UIIcon::InvertColors, state.darkMode ? L"Dark Mode: On" : L"Dark Mode: Off", state.darkMode, false, [this]() { if (m_cb.onToggleDarkMode) m_cb.onToggleDarkMode(); });
    py += rowH + 5.0f;
    drawHalfTile("m_wave",  { px,             py, halfW, rowH }, UIIcon::BrushAcrylic, L"Sample Waves",       false,               false, [this]() { if (m_cb.onPaintDemoWaves) m_cb.onPaintDemoWaves(); if (m_cb.onCloseMenu) m_cb.onCloseMenu(); });
    drawHalfTile("m_reset", { px + halfW + 8, py, halfW, rowH }, UIIcon::CanvasFrame,  L"Reset View",         false,               false, [this]() { if (m_cb.onResetView) m_cb.onResetView(); if (m_cb.onCloseMenu) m_cb.onCloseMenu(); });
    py += rowH + 5.0f;
    drawHalfTile("m_clr",   { px,             py, halfW, rowH }, UIIcon::Trash,        L"Clear Canvas",       false,               true,  [this]() { if (m_cb.onClearCanvas) m_cb.onClearCanvas(); if (m_cb.onCloseMenu) m_cb.onCloseMenu(); });
    drawHalfTile("m_quit",  { px + halfW + 8, py, halfW, rowH }, UIIcon::CloseX,       L"Exit Drawmee",       false,               true,  [this]() { if (m_cb.onClose) m_cb.onClose(); });

    // 3. Hover Dropdown beside "New Canvas" (White / Dark / Selected Color)
    float dropT = std::clamp(state.newCanvasMenuSpring.value, 0.0f, 1.0f);
    if (dropT > 0.02f) {
        float dropW = 204.0f;
        float dropH = 122.0f;
        float dx = m_newCanvasRowRect.Right() + 8.0f;
        float dy = m_newCanvasRowRect.y - 4.0f;
        m_newCanvasDropRect = { dx, dy, dropW, dropH };

        D2D1_MATRIX_3X2_F oldTx;
        dc->GetTransform(&oldTx);
        float dsc = 0.45f + 0.55f * state.newCanvasMenuSpring.value;
        dc->SetTransform(D2D1::Matrix3x2F::Scale(dsc, dsc, D2D1::Point2F(dx, dy + 16.0f)) * oldTx);

        float da = a * std::clamp(dropT * 1.4f, 0.0f, 1.0f);
        m_inkBrush->SetColor(D2D1::ColorF(0.08f, 0.05f, 0.04f, 0.78f * da));
        dc->FillRoundedRectangle(m_newCanvasDropRect.ToRounded(16.0f), m_inkBrush.Get());
        m_inkBrush->SetColor(D2D1::ColorF(1, 1, 1, 0.28f * da));
        dc->DrawRoundedRectangle(m_newCanvasDropRect.ToRounded(16.0f), m_inkBrush.Get(), 1.1f);

        DrawTextLine(dc, L"CANVAS BACKGROUND", { dx + 14.0f, dy + 8.0f, dropW - 28.0f, 14.0f }, m_font10Semi.Get(), D2D1::ColorF(1, 1, 1, 0.62f * da));

        struct BgOpt { const char* id; const wchar_t* label; D2D1_COLOR_F swatch; CanvasBgPreset preset; };
        const BgOpt opts[3] = {
            { "m_new_white", L"White Canvas",   D2D1::ColorF(1.0f, 1.0f, 1.0f, da), CanvasBgPreset::White },
            { "m_new_dark",  L"Dark Canvas",    D2D1::ColorF(0.09f, 0.11f, 0.14f, da), CanvasBgPreset::Dark },
            { "m_new_col",   L"Selected Color", state.color1.ToD2D(da), CanvasBgPreset::SelectedColor }
        };
        for (int i = 0; i < 3; ++i) {
            RectF optR = { dx + 8.0f, dy + 26.0f + i * 30.0f, dropW - 16.0f, 28.0f };
            bool hov = (m_hoverId == opts[i].id);
            if (hov) {
                m_inkBrush->SetColor(D2D1::ColorF(1, 1, 1, 0.18f * da));
                dc->FillRoundedRectangle(optR.ToRounded(9.0f), m_inkBrush.Get());
            }
            RectF swR = { optR.x + 8.0f, optR.CenterY() - 7.0f, 14.0f, 14.0f };
            m_inkBrush->SetColor(opts[i].swatch);
            dc->FillRoundedRectangle(swR.ToRounded(4.0f), m_inkBrush.Get());
            m_inkBrush->SetColor(D2D1::ColorF(1, 1, 1, 0.55f * da));
            dc->DrawRoundedRectangle(swR.ToRounded(4.0f), m_inkBrush.Get(), 1.0f);
            DrawTextLine(dc, opts[i].label, { optR.x + 30.0f, optR.y, optR.w - 36.0f, optR.h }, m_font12Semi.Get(), D2D1::ColorF(1, 1, 1, da));
            m_menuHits.push_back({ opts[i].id, optR, [this, p = opts[i].preset](int) {
                if (m_cb.onNewProjectWithBg) m_cb.onNewProjectWithBg(p);
            }, L"" });
        }
        dc->SetTransform(oldTx);
    } else {
        m_newCanvasDropRect = {};
    }
}

RectF FloatingUI::ComputeImageLinesPromptRect(const AppState& state, float viewW, float viewH) const {
    float w = 276.0f;
    float h = 114.0f;
    float x = std::clamp(state.imageLinesPromptDipX - w * 0.5f, 18.0f, std::max(18.0f, viewW - w - 18.0f));
    float y = std::clamp(state.imageLinesPromptDipY - h - 14.0f, 54.0f, std::max(54.0f, viewH - h - 116.0f));
    return { x, y, w, h };
}

void FloatingUI::RenderImageLinesPrompt(ID2D1DeviceContext* dc, ID2D1Bitmap1* sceneBitmap, float viewW, float viewH, const AppState& state) {
    m_promptHits.clear();
    float t = state.imageLinesSpring.value;
    float tClamped = std::clamp(t, 0.0f, 1.0f);
    float tSmooth = tClamped * tClamped * (3.0f - 2.0f * tClamped);

    RectF targetR = ComputeImageLinesPromptRect(state, viewW, viewH);
    float sc = 0.42f + 0.58f * t;

    D2D1_MATRIX_3X2_F oldTx;
    dc->GetTransform(&oldTx);
    dc->SetTransform(D2D1::Matrix3x2F::Scale(sc, sc, D2D1::Point2F(targetR.CenterX(), targetR.Bottom())) * oldTx);

    GlassStyle ps;
    ps.cornerRadius = 18.0f;
    ps.blurStdDev = 0.65f;
    ps.refractionScale = 30.0f;
    ps.rimWidth = 14.0f;
    ps.tintTopAlpha = 0.52f;
    ps.tintBottomAlpha = 0.34f;
    ps.panelOpacity = std::clamp(tClamped * 2.2f, 0.0f, 1.0f);
    ps.shadowOpacity = tSmooth;
    ps.shadowElevation = std::clamp(t, 0.0f, 1.2f);
    ps.elevatedPopover = true;
    ps.darkMode = state.darkMode;

    m_glass->DrawGlassPanel(dc, sceneBitmap, targetR, ps, state.glassRefraction);

    float ca = std::clamp((tClamped - 0.1f) / 0.45f, 0.0f, 1.0f);
    if (ca > 0.01f) {
        bool dark = state.darkMode;
        DrawTextLine(dc, L"DRAWING DETECTED ON IMAGE", { targetR.x + 14.0f, targetR.y + 12.0f, targetR.w - 28.0f, 15.0f }, m_font10Semi.Get(), InkM(dark, ca));
        DrawTextLine(dc, L"Include lines with this image?", { targetR.x + 14.0f, targetR.y + 30.0f, targetR.w - 28.0f, 22.0f }, m_font13Semi.Get(), InkP(dark, ca));

        float bw = (targetR.w - 36.0f) * 0.5f;
        RectF btnYes = { targetR.x + 14.0f, targetR.y + 62.0f, bw, 36.0f };
        RectF btnNo  = { btnYes.Right() + 8.0f, targetR.y + 62.0f, bw, 36.0f };

        bool hovYes = (m_hoverId == "il_yes");
        bool hovNo  = (m_hoverId == "il_no");

        m_inkBrush->SetColor(D2D1::ColorF(0.039f, 0.518f, 1.000f, (hovYes ? 1.0f : 0.90f) * ca));
        dc->FillRoundedRectangle(btnYes.ToRounded(10.0f), m_inkBrush.Get());
        DrawTextLine(dc, L"Include Lines", btnYes, m_font12Semi.Get(), D2D1::ColorF(1, 1, 1, ca), DWRITE_TEXT_ALIGNMENT_CENTER);

        m_inkBrush->SetColor(TintSurf(dark, (hovNo ? 0.14f : 0.07f) * ca, (hovNo ? 0.18f : 0.10f) * ca));
        dc->FillRoundedRectangle(btnNo.ToRounded(10.0f), m_inkBrush.Get());
        DrawTextLine(dc, L"Image Only", btnNo, m_font12Semi.Get(), InkP(dark, ca), DWRITE_TEXT_ALIGNMENT_CENTER);

        m_promptHits.push_back({ "il_yes", btnYes, [this](int) { if (m_cb.onResolveImageLinesPrompt) m_cb.onResolveImageLinesPrompt(true); }, L"" });
        m_promptHits.push_back({ "il_no",  btnNo,  [this](int) { if (m_cb.onResolveImageLinesPrompt) m_cb.onResolveImageLinesPrompt(false); }, L"" });
    }
    dc->SetTransform(oldTx);
}

RectF FloatingUI::ComputeExitPromptRect(float viewW, float viewH) const {
    float w = 368.0f;
    float h = 154.0f;
    return { (viewW - w) * 0.5f, (viewH - h) * 0.5f, w, h };
}

void FloatingUI::RenderExitPrompt(ID2D1DeviceContext* dc, ID2D1Bitmap1* sceneBitmap, float viewW, float viewH, const AppState& state) {
    m_exitHits.clear();
    float t = state.exitPromptSpring.value;
    float tClamped = std::clamp(t, 0.0f, 1.0f);
    float tSmooth = tClamped * tClamped * (3.0f - 2.0f * tClamped);

    m_inkBrush->SetColor(D2D1::ColorF(0.059f, 0.090f, 0.165f, 0.22f * tSmooth));
    dc->FillRectangle(D2D1::RectF(0, 0, viewW, viewH), m_inkBrush.Get());

    RectF targetR = ComputeExitPromptRect(viewW, viewH);
    float sc = 0.86f + 0.14f * t;

    D2D1_MATRIX_3X2_F oldTx;
    dc->GetTransform(&oldTx);
    dc->SetTransform(D2D1::Matrix3x2F::Scale(sc, sc, D2D1::Point2F(targetR.CenterX(), targetR.CenterY())) * oldTx);

    GlassStyle es;
    es.cornerRadius = 22.0f;
    es.blurStdDev = 0.7f;
    es.refractionScale = 32.0f;
    es.rimWidth = 16.0f;
    es.tintTopAlpha = 0.68f;
    es.tintBottomAlpha = 0.50f;
    es.panelOpacity = std::clamp(tClamped * 2.2f, 0.0f, 1.0f);
    es.shadowOpacity = tSmooth;
    es.shadowElevation = std::clamp(t, 0.0f, 1.25f);
    es.elevatedPopover = true;
    es.darkMode = state.darkMode;

    m_glass->DrawGlassPanel(dc, sceneBitmap, targetR, es, state.glassRefraction);

    float ca = std::clamp((tClamped - 0.1f) / 0.45f, 0.0f, 1.0f);
    if (ca > 0.01f) {
        bool dark = state.darkMode;
        std::wstring title = L"Save changes to " + state.docTitle + L"?";
        DrawTextLine(dc, title, { targetR.x + 20.0f, targetR.y + 18.0f, targetR.w - 40.0f, 24.0f }, m_font15Semi.Get(), InkP(dark, ca));
        DrawTextLine(dc, L"Your recent edits will be lost if you close without saving.", { targetR.x + 20.0f, targetR.y + 44.0f, targetR.w - 40.0f, 20.0f }, m_font12Reg.Get(), InkS(dark, ca));

        float gap = 8.0f;
        float bw = (targetR.w - 40.0f - 2.0f * gap) / 3.0f;
        float by = targetR.Bottom() - 52.0f;
        RectF btnCancel   = { targetR.x + 20.0f,                   by, bw, 34.0f };
        RectF btnDontSave = { btnCancel.Right() + gap,             by, bw, 34.0f };
        RectF btnSave     = { btnDontSave.Right() + gap,           by, bw, 34.0f };

        bool hovCancel = (m_hoverId == "ex_cancel");
        bool hovDont   = (m_hoverId == "ex_dont");
        bool hovSave   = (m_hoverId == "ex_save");

        m_inkBrush->SetColor(TintSurf(dark, (hovCancel ? 0.14f : 0.07f) * ca, (hovCancel ? 0.18f : 0.10f) * ca));
        dc->FillRoundedRectangle(btnCancel.ToRounded(10.0f), m_inkBrush.Get());
        DrawTextLine(dc, L"Cancel", btnCancel, m_font12Semi.Get(), InkP(dark, ca), DWRITE_TEXT_ALIGNMENT_CENTER);

        m_inkBrush->SetColor(D2D1::ColorF(0.92f, 0.22f, 0.18f, (hovDont ? 0.24f : (dark ? 0.16f : 0.08f)) * ca));
        dc->FillRoundedRectangle(btnDontSave.ToRounded(10.0f), m_inkBrush.Get());
        DrawTextLine(dc, L"Don't Save", btnDontSave, m_font12Semi.Get(), dark ? D2D1::ColorF(1.0f, 0.45f, 0.42f, ca) : D2D1::ColorF(0.84f, 0.16f, 0.14f, ca), DWRITE_TEXT_ALIGNMENT_CENTER);

        m_inkBrush->SetColor(D2D1::ColorF(0.039f, 0.518f, 1.000f, (hovSave ? 1.0f : 0.92f) * ca));
        dc->FillRoundedRectangle(btnSave.ToRounded(10.0f), m_inkBrush.Get());
        DrawTextLine(dc, L"Save", btnSave, m_font12Semi.Get(), D2D1::ColorF(1, 1, 1, ca), DWRITE_TEXT_ALIGNMENT_CENTER);

        m_exitHits.push_back({ "ex_cancel", btnCancel,   [this](int) { if (m_cb.onResolveExitPrompt) m_cb.onResolveExitPrompt(0); }, L"" });
        m_exitHits.push_back({ "ex_dont",   btnDontSave, [this](int) { if (m_cb.onResolveExitPrompt) m_cb.onResolveExitPrompt(2); }, L"" });
        m_exitHits.push_back({ "ex_save",   btnSave,     [this](int) { if (m_cb.onResolveExitPrompt) m_cb.onResolveExitPrompt(1); }, L"" });
    }
    dc->SetTransform(oldTx);
}

void FloatingUI::RenderContextMenu(ID2D1DeviceContext* dc, ID2D1Bitmap1* sceneBitmap, float viewW, float viewH, const AppState& state) {
    m_ctxHits.clear();
    float t = state.ctxMenuSpring.value;
    float tClamped = std::clamp(t, 0.0f, 1.0f);
    float tSmooth = tClamped * tClamped * (3.0f - 2.0f * tClamped);

    RectF targetR = ComputeContextMenuRect(state, viewW, viewH);
    float sc = 0.88f + 0.12f * t;

    D2D1_MATRIX_3X2_F oldTx;
    dc->GetTransform(&oldTx);
    D2D1_MATRIX_3X2_F animTx = D2D1::Matrix3x2F::Scale(sc, sc, D2D1::Point2F(targetR.x + 12.0f, targetR.y + 12.0f));
    dc->SetTransform(animTx * oldTx);

    GlassStyle cmStyle;
    cmStyle.cornerRadius = 20.0f;
    cmStyle.blurStdDev = 0.65f;
    cmStyle.refractionScale = 30.0f;
    cmStyle.rimWidth = 15.0f;
    cmStyle.tintTopAlpha = 0.44f;
    cmStyle.tintBottomAlpha = 0.24f;
    cmStyle.panelOpacity = std::clamp(tClamped * 2.2f, 0.0f, 1.0f);
    cmStyle.shadowOpacity = tSmooth;
    cmStyle.shadowElevation = std::clamp(t, 0.0f, 1.25f);
    cmStyle.elevatedPopover = true;
    cmStyle.darkMode = state.darkMode;

    m_glass->DrawGlassPanel(dc, sceneBitmap, targetR, cmStyle, state.glassRefraction);

    const bool dark = state.darkMode;
    float contentFade = std::clamp((tClamped - 0.10f) / 0.45f, 0.0f, 1.0f);
    if (contentFade > 0.01f) {
        D2D1_LAYER_PARAMETERS1 clp = D2D1::LayerParameters1(
            targetR.ToD2D(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
            D2D1::Matrix3x2F::Identity(), contentFade, nullptr, D2D1_LAYER_OPTIONS1_NONE
        );
        dc->PushLayer(&clp, nullptr);

        float px = targetR.x + 10.0f;
        float pw = targetR.w - 20.0f;
        float py = targetR.y + 10.0f;
        float halfW = (pw - 6.0f) * 0.5f;

        auto drawRow = [&](const std::string& id, const RectF& rr, UIIcon icon, const std::wstring& label, const std::wstring& hint, bool accent, std::function<void()> fn) {
            bool hov = (m_hoverId == id);
            if (accent) {
                m_inkBrush->SetColor(D2D1::ColorF(0.039f, 0.518f, 1.0f, hov ? 0.24f : (dark ? 0.18f : 0.11f)));
                dc->FillRoundedRectangle(rr.ToRounded(9.0f), m_inkBrush.Get());
            } else if (hov) {
                m_inkBrush->SetColor(TintSurf(dark, 0.07f, 0.12f));
                dc->FillRoundedRectangle(rr.ToRounded(9.0f), m_inkBrush.Get());
            }
            D2D1_COLOR_F ink = accent ? kAppleBlue : InkP(dark);
            m_icons->DrawUIIcon(dc, icon, rr.x + 15.0f, rr.CenterY(), 13.5f, ink);
            DrawTextLine(dc, label, { rr.x + 32.0f, rr.y, rr.w - 72.0f, rr.h }, m_font12Semi.Get(), ink);
            if (!hint.empty()) {
                DrawTextLine(dc, hint, { rr.Right() - 48.0f, rr.y, 40.0f, rr.h }, m_font10Semi.Get(), InkM(dark), DWRITE_TEXT_ALIGNMENT_TRAILING);
            }
            m_ctxHits.push_back({ id, rr, [f = std::move(fn)](int) { if (f) f(); }, L"" });
        };

        auto drawHalf = [&](const std::string& id, const RectF& rr, UIIcon icon, const std::wstring& label, bool active, std::function<void()> fn) {
            bool hov = (m_hoverId == id);
            if (active) {
                m_inkBrush->SetColor(D2D1::ColorF(0.039f, 0.518f, 1.0f, hov ? 0.24f : (dark ? 0.18f : 0.13f)));
                dc->FillRoundedRectangle(rr.ToRounded(8.0f), m_inkBrush.Get());
            } else if (hov) {
                m_inkBrush->SetColor(TintSurf(dark, 0.07f, 0.12f));
                dc->FillRoundedRectangle(rr.ToRounded(8.0f), m_inkBrush.Get());
            } else {
                m_inkBrush->SetColor(TintSurf(dark, 0.035f, 0.065f));
                dc->FillRoundedRectangle(rr.ToRounded(8.0f), m_inkBrush.Get());
            }
            D2D1_COLOR_F ink = active ? kAppleBlue : InkP(dark);
            m_icons->DrawUIIcon(dc, icon, rr.x + 13.0f, rr.CenterY(), 12.5f, ink);
            DrawTextLine(dc, label, { rr.x + 26.0f, rr.y, rr.w - 30.0f, rr.h }, m_font11Med.Get(), ink);
            m_ctxHits.push_back({ id, rr, [f = std::move(fn)](int) { if (f) f(); }, L"" });
        };

        // Top Primary Actions
        drawRow("ctx_ins",  { px, py, pw, 30.0f }, UIIcon::CanvasFrame, L"Insert Image Here\u2026", L"", true, [this, ax = state.ctxMenuAnchorCanvasX, ay = state.ctxMenuAnchorCanvasY]() {
            if (m_cb.onInsertImageHere) m_cb.onInsertImageHere(ax, ay);
        });
        py += 32.0f;
        drawRow("ctx_pick", { px, py, pw, 28.0f }, UIIcon::Eyedropper, L"Pick Color Here", L"", false, [this, ax = state.ctxMenuAnchorCanvasX, ay = state.ctxMenuAnchorCanvasY]() {
            if (m_cb.onPickColorAt) m_cb.onPickColorAt(ax, ay);
        });
        py += 30.0f;
        drawRow("ctx_swap", { px, py, pw, 28.0f }, UIIcon::FlipH, L"Swap Color 1 \u2194 2", L"", false, [&]() {
            AppState& st = const_cast<AppState&>(state);
            std::swap(st.color1, st.color2);
        });
        py += 32.0f;

        if (state.selection.active) {
            m_inkBrush->SetColor(D2D1::ColorF(0.058f, 0.090f, 0.165f, 0.10f));
            dc->DrawLine(D2D1::Point2F(px + 4, py), D2D1::Point2F(px + pw - 4, py), m_inkBrush.Get(), 1.0f);
            py += 6.0f;
            drawRow("ctx_crop", { px, py, pw, 28.0f }, UIIcon::Crop, L"Crop to Selection", L"", false, [this]() { if (m_cb.onCropToSelection) m_cb.onCropToSelection(); });
            py += 30.0f;
            drawRow("ctx_del",  { px, py, pw, 28.0f }, UIIcon::Trash, L"Delete Selection", L"Del", false, [this]() { if (m_cb.onDeleteSelection) m_cb.onDeleteSelection(); });
            py += 30.0f;
            drawRow("ctx_des",  { px, py, pw, 28.0f }, UIIcon::SelectionMarquee, L"Deselect", L"Esc", false, [this]() { if (m_cb.onDeselect) m_cb.onDeselect(); });
            py += 32.0f;
        }

        m_inkBrush->SetColor(D2D1::ColorF(0.058f, 0.090f, 0.165f, 0.10f));
        dc->DrawLine(D2D1::Point2F(px + 4, py), D2D1::Point2F(px + pw - 4, py), m_inkBrush.Get(), 1.0f);
        py += 6.0f;

        drawHalf("ctx_undo", { px, py, halfW, 28.0f }, UIIcon::Undo, L"Undo", false, [this]() { if (m_cb.onUndo) m_cb.onUndo(); });
        drawHalf("ctx_redo", { px + halfW + 6.0f, py, halfW, 28.0f }, UIIcon::Redo, L"Redo", false, [this]() { if (m_cb.onRedo) m_cb.onRedo(); });
        py += 31.0f;

        bool isEraser = (state.activeTool == ToolKind::Eraser);
        drawRow("ctx_er", { px, py, pw, 28.0f }, isEraser ? UIIcon::BrushAcrylic : UIIcon::Eraser,
                isEraser ? L"Switch to Brush" : L"Switch to Eraser", L"", false, [&]() {
            AppState& st = const_cast<AppState&>(state);
            if (st.activeTool == ToolKind::Eraser) {
                st.activeDockGroup = DockGroup::Brushes;
                st.activeTool = ToolKind::Brush;
            } else {
                st.activeDockGroup = DockGroup::Tools;
                st.activeTool = ToolKind::Eraser;
                st.lastToolsGroupTool = ToolKind::Eraser;
            }
        });
        py += 31.0f;

        drawHalf("ctx_flip", { px, py, halfW, 28.0f }, UIIcon::FlipH, L"Flip H", false, [this]() { if (m_cb.onFlip) m_cb.onFlip(true); });
        drawHalf("ctx_rot",  { px + halfW + 6.0f, py, halfW, 28.0f }, UIIcon::RotateCW, L"Rotate 90\u00B0", false, [this]() { if (m_cb.onRotate) m_cb.onRotate(90); });
        py += 31.0f;

        drawHalf("ctx_grid", { px, py, halfW, 28.0f }, UIIcon::Grid, state.showGrid ? L"Grid: On" : L"Grid: Off", state.showGrid, [this]() { if (m_cb.onToggleGrid) m_cb.onToggleGrid(); });
        drawHalf("ctx_rst",  { px + halfW + 6.0f, py, halfW, 28.0f }, UIIcon::CanvasFrame, L"Reset 100%", false, [this]() { if (m_cb.onResetView) m_cb.onResetView(); });
        py += 31.0f;

        drawHalf("ctx_lyr",  { px, py, halfW, 28.0f }, UIIcon::Layers, L"Add Layer", false, [this]() { if (m_cb.onAddLayer) m_cb.onAddLayer(); });
        drawHalf("ctx_clr",  { px + halfW + 6.0f, py, halfW, 28.0f }, UIIcon::Trash, L"Clear", false, [this]() { if (m_cb.onClearCanvas) m_cb.onClearCanvas(); });

        dc->PopLayer();
    }

    dc->SetTransform(oldTx);
}

void FloatingUI::RenderPopoverContents(ID2D1DeviceContext* dc, PopoverKind kind, const RectF& r, const AppState& state) {
    m_popoverHits.clear();
    const bool dark = state.darkMode;
    const D2D1_COLOR_F inkP = InkP(dark);
    const D2D1_COLOR_F inkS = InkS(dark);
    const D2D1_COLOR_F inkM = InkM(dark);

    auto drawMenuRow = [&](const std::string& id, const RectF& rowR, UIIcon icon, const std::wstring& label, const std::wstring& rightHint, bool selected, std::function<void(int)> action) {
        if (selected) {
            m_inkBrush->SetColor(kAppleBlue);
            m_inkBrush->SetOpacity(1.0f);
            dc->FillRoundedRectangle(rowR.ToRounded(10.0f), m_inkBrush.Get());
        } else if (m_hoverId == id) {
            m_inkBrush->SetColor(TintSurf(dark, 0.07f, 0.12f));
            dc->FillRoundedRectangle(rowR.ToRounded(10.0f), m_inkBrush.Get());
        }
        D2D1_COLOR_F ink = selected ? D2D1::ColorF(1, 1, 1, 1) : inkP;
        if (selected) {
            m_icons->DrawUIIcon(dc, UIIcon::Checkmark, rowR.x + 14.0f, rowR.CenterY(), 11.0f, ink);
        }
        m_icons->DrawUIIcon(dc, icon, rowR.x + (selected ? 34.0f : 18.0f), rowR.CenterY(), 13.5f, ink);
        DrawTextLine(dc, label, { rowR.x + (selected ? 48.0f : 36.0f), rowR.y, rowR.w - 86.0f, rowR.h }, m_font12Semi.Get(), ink);
        if (!rightHint.empty()) {
            DrawTextLine(dc, rightHint, { rowR.Right() - 56.0f, rowR.y, 44.0f, rowR.h }, m_font11Med.Get(), selected ? D2D1::ColorF(1, 1, 1, 0.85f) : inkM, DWRITE_TEXT_ALIGNMENT_TRAILING);
        }
        m_popoverHits.push_back({ id, rowR, std::move(action) });
    };

    switch (kind) {
        case PopoverKind::Brushes: {
            float px = r.x + 12.0f;
            float pw = r.w - 24.0f;
            float py = r.y + 12.0f;

            DrawTextLine(dc, L"TOUCHPAD INPUT", { px + 4.0f, py, pw, 16.0f }, m_font10Semi.Get(), inkM);
            py += 20.0f;

            // Paint Pad (1:1) live switch row
            RectF padRow = { px, py, pw, 34.0f };
            m_inkBrush->SetColor(state.paintPadEnabled ? D2D1::ColorF(0.039f, 0.518f, 1.0f, dark ? 0.22f : 0.10f) : TintSurf(dark, 0.04f, 0.08f));
            dc->FillRoundedRectangle(padRow.ToRounded(10.0f), m_inkBrush.Get());
            m_icons->DrawUIIcon(dc, UIIcon::Touchpad, padRow.x + 16.0f, padRow.CenterY(), 14.0f, state.paintPadEnabled ? kAppleBlue : inkP);
            DrawTextLine(dc, L"Paint Pad (1:1)", { padRow.x + 34.0f, padRow.y, pw - 86.0f, 34.0f }, m_font12Semi.Get(), inkP);

            // Interactive pill toggle switch
            RectF swR = { padRow.Right() - 42.0f, padRow.CenterY() - 9.0f, 34.0f, 18.0f };
            m_inkBrush->SetColor(state.paintPadEnabled ? kAppleBlue : TintSurf(dark, 0.18f, 0.24f));
            dc->FillRoundedRectangle(swR.ToRounded(9.0f), m_inkBrush.Get());
            m_inkBrush->SetColor(D2D1::ColorF(1, 1, 1, 0.98f));
            float knobX = state.paintPadEnabled ? (swR.Right() - 9.0f) : (swR.x + 9.0f);
            dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(knobX, swR.CenterY()), 7.0f, 7.0f), m_inkBrush.Get());
            m_popoverHits.push_back({ "pop_pad_toggle", padRow, [&](int) {
                ClosePopover(const_cast<AppState&>(state));
                if (m_cb.onTogglePaintPad) m_cb.onTogglePaintPad();
            } });
            py += 38.0f;

            RectF calRow = { px, py, pw, 30.0f };
            if (m_hoverId == "pop_cal_open") {
                m_inkBrush->SetColor(TintSurf(dark, 0.07f, 0.12f));
                dc->FillRoundedRectangle(calRow.ToRounded(10.0f), m_inkBrush.Get());
            }
            m_icons->DrawUIIcon(dc, UIIcon::CalibrationDial, calRow.x + 16.0f, calRow.CenterY(), 13.5f, inkS);
            DrawTextLine(dc, L"Scroll Ratio Calibration", { calRow.x + 34.0f, calRow.y, pw - 56.0f, 30.0f }, m_font12Reg.Get(), inkS);
            m_icons->DrawUIIcon(dc, UIIcon::ChevronRight, calRow.Right() - 12.0f, calRow.CenterY(), 9.0f, inkM);
            m_popoverHits.push_back({ "pop_cal_open", calRow, [&](int) {
                TogglePopover(PopoverKind::PadCalibration, const_cast<AppState&>(state));
            } });
            py += 34.0f;

            // Thin divider
            m_inkBrush->SetColor(TintSurf(dark, 0.10f, 0.14f));
            dc->DrawLine(D2D1::Point2F(px + 2.0f, py + 4.0f), D2D1::Point2F(r.Right() - 14.0f, py + 4.0f), m_inkBrush.Get(), 1.0f);
            py += 10.0f;

            DrawTextLine(dc, L"BRUSHES & NIBS", { px + 4.0f, py, pw, 16.0f }, m_font10Semi.Get(), inkM);
            py += 20.0f;

            struct BrushEntry { BrushKind kind; UIIcon icon; const wchar_t* name; const wchar_t* key; };
            const BrushEntry entries[6] = {
                { BrushKind::Watercolor,    UIIcon::BrushWatercolor,    L"Watercolor Wash", L"Ctrl+6" },
                { BrushKind::NaturalPencil, UIIcon::BrushNaturalPencil, L"Natural Pencil",  L"Ctrl+5" },
                { BrushKind::Airbrush,      UIIcon::BrushAirbrush,      L"Airbrush Spray",  L"Ctrl+4" },
                { BrushKind::Oil,           UIIcon::BrushOil,           L"Oil Brush",       L"Ctrl+3" },
                { BrushKind::Calligraphy,   UIIcon::BrushCalligraphy,   L"Calligraphy Pen", L"Ctrl+2" },
                { BrushKind::Acrylic,       UIIcon::BrushAcrylic,       L"Acrylic Brush",   L"Ctrl+1" }
            };
            for (int i = 0; i < 6; ++i) {
                RectF rowR = { px, py + i * 32.0f, pw, 30.0f };
                char bid[24];
                std::snprintf(bid, sizeof(bid), "pop_br_%d", i);
                drawMenuRow(bid, rowR, entries[i].icon, entries[i].name, entries[i].key,
                    state.activeBrush == entries[i].kind,
                    [&, bk = entries[i].kind](int) {
                        auto& st = const_cast<AppState&>(state);
                        st.activeBrush = bk;
                        st.activeTool = ToolKind::Brush;
                        ClosePopover(st);
                    });
            }
            break;
        }

        case PopoverKind::SelectionMenu: {
            float px = r.x + 12.0f, pw = r.w - 24.0f, py = r.y + 12.0f;
            DrawTextLine(dc, L"SELECTION", { px + 4.0f, py, pw, 16.0f }, m_font10Semi.Get(), inkM);
            py += 20.0f;
            drawMenuRow("sel_rect", { px, py, pw, 30.0f }, UIIcon::SelectionMarquee, L"Rectangular Select", L"", state.activeTool == ToolKind::SelectRect, [&](int) {
                auto& st = const_cast<AppState&>(state);
                st.activeTool = ToolKind::SelectRect;
                ClosePopover(st);
            });
            drawMenuRow("sel_all", { px, py + 32.0f, pw, 30.0f }, UIIcon::CanvasFrame, L"Select All", L"Ctrl+A", false, [&](int) {
                ClosePopover(const_cast<AppState&>(state));
                if (m_cb.onSelectAll) m_cb.onSelectAll();
            });
            drawMenuRow("sel_crop", { px, py + 64.0f, pw, 30.0f }, UIIcon::Crop, L"Crop to Selection", L"", false, [&](int) {
                ClosePopover(const_cast<AppState&>(state));
                if (m_cb.onCropToSelection) m_cb.onCropToSelection();
            });
            drawMenuRow("sel_del", { px, py + 96.0f, pw, 30.0f }, UIIcon::Trash, L"Delete Selection", L"Del", false, [&](int) {
                ClosePopover(const_cast<AppState&>(state));
                if (m_cb.onDeleteSelection) m_cb.onDeleteSelection();
            });
            drawMenuRow("sel_none", { px, py + 128.0f, pw, 30.0f }, UIIcon::CloseX, L"Clear Selection", L"Esc", false, [&](int) {
                ClosePopover(const_cast<AppState&>(state));
                if (m_cb.onDeselect) m_cb.onDeselect();
            });
            break;
        }

        case PopoverKind::RotateMenu: {
            float px = r.x + 12.0f, pw = r.w - 24.0f, py = r.y + 12.0f;
            DrawTextLine(dc, L"ROTATE CANVAS", { px + 4.0f, py, pw, 16.0f }, m_font10Semi.Get(), inkM);
            py += 20.0f;
            drawMenuRow("rot_90", { px, py, pw, 28.0f }, UIIcon::RotateCW, L"Rotate Right 90\u00B0", L"", false, [&](int) {
                ClosePopover(const_cast<AppState&>(state));
                if (m_cb.onRotate) m_cb.onRotate(90);
            });
            drawMenuRow("rot_270", { px, py + 30.0f, pw, 28.0f }, UIIcon::RotateCW, L"Rotate Left 90\u00B0", L"", false, [&](int) {
                ClosePopover(const_cast<AppState&>(state));
                if (m_cb.onRotate) m_cb.onRotate(270);
            });
            drawMenuRow("rot_180", { px, py + 60.0f, pw, 28.0f }, UIIcon::RotateCW, L"Rotate 180\u00B0", L"", false, [&](int) {
                ClosePopover(const_cast<AppState&>(state));
                if (m_cb.onRotate) m_cb.onRotate(180);
            });
            break;
        }

        case PopoverKind::FlipMenu: {
            float px = r.x + 12.0f, pw = r.w - 24.0f, py = r.y + 12.0f;
            DrawTextLine(dc, L"FLIP CANVAS", { px + 4.0f, py, pw, 16.0f }, m_font10Semi.Get(), inkM);
            py += 20.0f;
            drawMenuRow("flip_h", { px, py, pw, 28.0f }, UIIcon::FlipH, L"Flip Horizontal", L"", false, [&](int) {
                ClosePopover(const_cast<AppState&>(state));
                if (m_cb.onFlip) m_cb.onFlip(true);
            });
            drawMenuRow("flip_v", { px, py + 30.0f, pw, 28.0f }, UIIcon::FlipH, L"Flip Vertical", L"", false, [&](int) {
                ClosePopover(const_cast<AppState&>(state));
                if (m_cb.onFlip) m_cb.onFlip(false);
            });
            break;
        }

        case PopoverKind::ResizeCanvas: {
            float px = r.x + 12.0f, pw = r.w - 24.0f, py = r.y + 12.0f;
            DrawTextLine(dc, L"RESIZE CANVAS", { px + 4.0f, py, pw, 16.0f }, m_font10Semi.Get(), inkM);
            py += 20.0f;
            const std::pair<int, int> presets[4] = { {1152, 648}, {1280, 720}, {1440, 844}, {1920, 1080} };
            for (int i = 0; i < 4; ++i) {
                wchar_t lbl[48];
                std::swprintf(lbl, 48, L"%d \u00D7 %d px", presets[i].first, presets[i].second);
                bool sel = (state.canvasWidth == presets[i].first && state.canvasHeight == presets[i].second);
                char id[24];
                std::snprintf(id, sizeof(id), "rz_%d", i);
                drawMenuRow(id, { px, py + i * 32.0f, pw, 29.0f }, UIIcon::ResizeBox, lbl, L"", sel, [&, sz = presets[i]](int) {
                    ClosePopover(const_cast<AppState&>(state));
                    if (m_cb.onResizeCanvas) m_cb.onResizeCanvas(sz.first, sz.second, false);
                });
            }
            drawMenuRow("rz_fit", { px, py + 132.0f, pw, 30.0f }, UIIcon::CanvasFrame, L"Fit Full Window", L"", state.fillViewport, [&](int) {
                ClosePopover(const_cast<AppState&>(state));
                if (m_cb.onResetView) m_cb.onResetView();
            });
            break;
        }

        case PopoverKind::ShapeOutline: {
            float px = r.x + 12.0f, pw = r.w - 24.0f, py = r.y + 12.0f;
            DrawTextLine(dc, L"SHAPE OUTLINE", { px + 4.0f, py, pw, 16.0f }, m_font10Semi.Get(), inkM);
            py += 20.0f;
            const std::pair<ShapeOutlineStyle, const wchar_t*> opts[4] = {
                { ShapeOutlineStyle::Solid, L"Solid Colour" },
                { ShapeOutlineStyle::None, L"No Outline" },
                { ShapeOutlineStyle::Marker, L"Marker" },
                { ShapeOutlineStyle::NaturalPencil, L"Dashed / Pencil" }
            };
            for (int i = 0; i < 4; ++i) {
                char id[24]; std::snprintf(id, sizeof(id), "out_%d", i);
                drawMenuRow(id, { px, py + i * 29.0f, pw, 27.0f }, UIIcon::ShapeOutline, opts[i].second, L"", state.shapeOutline == opts[i].first, [&, os = opts[i].first](int) {
                    auto& st = const_cast<AppState&>(state);
                    st.shapeOutline = os;
                    ClosePopover(st);
                });
            }
            break;
        }

        case PopoverKind::ShapeFill: {
            float px = r.x + 12.0f, pw = r.w - 24.0f, py = r.y + 12.0f;
            DrawTextLine(dc, L"SHAPE FILL (COLOR 2)", { px + 4.0f, py, pw, 16.0f }, m_font10Semi.Get(), inkM);
            py += 20.0f;
            const std::pair<ShapeFillStyle, const wchar_t*> opts[3] = {
                { ShapeFillStyle::None, L"No Fill" },
                { ShapeFillStyle::Solid, L"Solid Fill" },
                { ShapeFillStyle::Translucent, L"Translucent Fill" }
            };
            for (int i = 0; i < 3; ++i) {
                char id[24]; std::snprintf(id, sizeof(id), "fil_%d", i);
                drawMenuRow(id, { px, py + i * 29.0f, pw, 27.0f }, UIIcon::ShapeFill, opts[i].second, L"", state.shapeFill == opts[i].first, [&, fs = opts[i].first](int) {
                    auto& st = const_cast<AppState&>(state);
                    st.shapeFill = fs;
                    ClosePopover(st);
                });
            }
            break;
        }

        case PopoverKind::ShapeThickness: {
            float px = r.x + 12.0f, pw = r.w - 24.0f, py = r.y + 12.0f;
            DrawTextLine(dc, L"STROKE WIDTH", { px + 4.0f, py, pw, 16.0f }, m_font10Semi.Get(), inkM);
            py += 20.0f;
            const float sizes[5] = { 1.0f, 3.0f, 5.0f, 8.0f, 12.0f };
            for (int i = 0; i < 5; ++i) {
                wchar_t lbl[24]; std::swprintf(lbl, 24, L"%d px", static_cast<int>(sizes[i]));
                char id[24]; std::snprintf(id, sizeof(id), "thk_%d", i);
                drawMenuRow(id, { px, py + i * 29.0f, pw, 27.0f }, UIIcon::ShapeStrokeWeight, lbl, L"", std::fabs(state.shapeThickness - sizes[i]) < 0.2f, [&, th = sizes[i]](int) {
                    auto& st = const_cast<AppState&>(state);
                    st.shapeThickness = th;
                    ClosePopover(st);
                });
            }
            break;
        }

        case PopoverKind::ColorPicker: {
            float px = r.x + 14.0f, pw = r.w - 28.0f, py = r.y + 12.0f;
            DrawTextLine(dc, state.activeColorSlot == 2 ? L"COLOR 2 PICKER" : L"COLOR 1 PICKER", { px, py, pw, 16.0f }, m_font10Semi.Get(), inkM);
            py += 22.0f;

            // SV Square bitmap generated per Hue
            const int svSize = 148;
            m_pickerSVRect = { px, py, pw, static_cast<float>(svSize) };
            if (!m_svSquareBmp || std::fabs(m_cachedHueForBmp - state.pickerH) > 0.5f) {
                constexpr int res = 128;
                std::vector<uint32_t> buf(res * res);
                for (int yy = 0; yy < res; ++yy) {
                    float v = 1.0f - (yy / static_cast<float>(res - 1));
                    for (int xx = 0; xx < res; ++xx) {
                        float s = xx / static_cast<float>(res - 1);
                        buf[yy * res + xx] = HsvToRgb(state.pickerH, s, v).ToBGRA8(1.0f);
                    }
                }
                D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
                    D2D1_BITMAP_OPTIONS_NONE,
                    D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96.0f, 96.0f);
                m_svSquareBmp.Reset();
                dc->CreateBitmap(D2D1::SizeU(res, res), buf.data(), res * 4, &props, &m_svSquareBmp);
                m_cachedHueForBmp = state.pickerH;
            }
            if (m_svSquareBmp) {
                Microsoft::WRL::ComPtr<ID2D1RoundedRectangleGeometry> svGeo;
                m_factory->CreateRoundedRectangleGeometry(m_pickerSVRect.ToRounded(8.0f), &svGeo);
                D2D1_LAYER_PARAMETERS1 lp = D2D1::LayerParameters1(m_pickerSVRect.ToD2D(), svGeo.Get());
                dc->PushLayer(&lp, nullptr);
                dc->DrawBitmap(m_svSquareBmp.Get(), m_pickerSVRect.ToD2D());
                dc->PopLayer();
            }
            m_inkBrush->SetColor(D2D1::ColorF(0.058f, 0.090f, 0.165f, 0.16f));
            dc->DrawRoundedRectangle(m_pickerSVRect.ToRounded(8.0f), m_inkBrush.Get(), 1.0f);

            // SV indicator circle
            float svX = m_pickerSVRect.x + state.pickerS * m_pickerSVRect.w;
            float svY = m_pickerSVRect.y + (1.0f - state.pickerV) * m_pickerSVRect.h;
            m_inkBrush->SetColor(D2D1::ColorF(1, 1, 1, 1));
            dc->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(svX, svY), 6.0f, 6.0f), m_inkBrush.Get(), 2.0f);
            m_inkBrush->SetColor(D2D1::ColorF(0, 0, 0, 0.55f));
            dc->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(svX, svY), 7.0f, 7.0f), m_inkBrush.Get(), 1.0f);

            // Rainbow Hue Bar with pill clipping
            m_pickerHueRect = { px, m_pickerSVRect.Bottom() + 12.0f, pw, 14.0f };
            {
                Microsoft::WRL::ComPtr<ID2D1RoundedRectangleGeometry> hueGeo;
                m_factory->CreateRoundedRectangleGeometry(m_pickerHueRect.ToRounded(7.0f), &hueGeo);
                D2D1_LAYER_PARAMETERS1 hlp = D2D1::LayerParameters1(m_pickerHueRect.ToD2D(), hueGeo.Get());
                dc->PushLayer(&hlp, nullptr);
                constexpr int hueSegs = 60;
                float segW = pw / hueSegs;
                for (int i = 0; i < hueSegs; ++i) {
                    ColorF4 hc = HsvToRgb((i / static_cast<float>(hueSegs)) * 360.0f, 1.0f, 1.0f);
                    m_inkBrush->SetColor(hc.ToD2D());
                    dc->FillRectangle(D2D1::RectF(px + i * segW, m_pickerHueRect.y, px + (i + 1) * segW + 0.5f, m_pickerHueRect.Bottom()), m_inkBrush.Get());
                }
                dc->PopLayer();
            }
            float hueX = px + (state.pickerH / 360.0f) * pw;
            m_inkBrush->SetColor(D2D1::ColorF(1, 1, 1, 1));
            dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(hueX, m_pickerHueRect.CenterY()), 7.0f, 7.0f), m_inkBrush.Get());
            m_inkBrush->SetColor(D2D1::ColorF(0.058f, 0.090f, 0.165f, 0.35f));
            dc->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(hueX, m_pickerHueRect.CenterY()), 7.0f, 7.0f), m_inkBrush.Get(), 1.0f);

            // Bottom active preview + Hex label + Eyedropper trigger
            ColorF4 cur = (state.activeColorSlot == 2) ? state.color2 : state.color1;
            RectF swPrev = { px, m_pickerHueRect.Bottom() + 14.0f, 24.0f, 24.0f };
            m_inkBrush->SetColor(cur.ToD2D());
            dc->FillRoundedRectangle(swPrev.ToRounded(7.0f), m_inkBrush.Get());
            m_inkBrush->SetColor(D2D1::ColorF(0.058f, 0.090f, 0.165f, 0.18f));
            dc->DrawRoundedRectangle(swPrev.ToRounded(7.0f), m_inkBrush.Get(), 0.9f);
            wchar_t hexBuf[32];
            uint32_t bgra = cur.ToBGRA8();
            std::swprintf(hexBuf, 32, L"#%02X%02X%02X", (bgra >> 16) & 0xFF, (bgra >> 8) & 0xFF, bgra & 0xFF);
            DrawTextLine(dc, hexBuf, { swPrev.Right() + 10.0f, swPrev.y, 110.0f, 24.0f }, m_font12Semi.Get(), inkP);

            RectF eyeBtn = { px + pw - 28.0f, swPrev.y - 2.0f, 28.0f, 28.0f };
            bool eyeActive = (state.activeTool == ToolKind::Eyedropper);
            bool eyeHover = (m_hoverId == "cp_eyedropper");
            if (eyeActive) {
                m_inkBrush->SetColor(kAppleBlue);
                dc->FillRoundedRectangle(eyeBtn.ToRounded(8.0f), m_inkBrush.Get());
            } else {
                m_inkBrush->SetColor(TintSurf(dark, eyeHover ? 0.12f : 0.05f, eyeHover ? 0.18f : 0.08f));
                dc->FillRoundedRectangle(eyeBtn.ToRounded(8.0f), m_inkBrush.Get());
            }
            m_icons->DrawUIIcon(dc, UIIcon::Eyedropper, eyeBtn.CenterX(), eyeBtn.CenterY(), 14.0f,
                                eyeActive ? D2D1::ColorF(1, 1, 1, 1) : inkP);
            m_popoverHits.push_back({ "cp_eyedropper", eyeBtn, [&](int) {
                AppState& st = const_cast<AppState&>(state);
                st.activeDockGroup = DockGroup::Tools;
                st.activeTool = ToolKind::Eyedropper;
                st.lastToolsGroupTool = ToolKind::Eyedropper;
                ClosePopover(st);
                st.ShowToast(st.activeColorSlot == 2 ? L"Eyedropper \u00B7 Click canvas for Color 2" : L"Eyedropper \u00B7 Click canvas for Color 1", 2.0);
            } });
            break;
        }

        case PopoverKind::CanvasZoom: {
            float px = r.x + 12.0f, pw = r.w - 24.0f, py = r.y + 12.0f;
            DrawTextLine(dc, L"ZOOM & CANVAS VIEW", { px + 4.0f, py, pw, 16.0f }, m_font10Semi.Get(), inkM);
            py += 20.0f;
            const float zooms[4] = { 0.50f, 1.00f, 1.50f, 2.00f };
            const wchar_t* zLabels[4] = { L"Zoom 50%", L"Zoom 100% (Actual)", L"Zoom 150%", L"Zoom 200%" };
            for (int i = 0; i < 4; ++i) {
                char id[24]; std::snprintf(id, sizeof(id), "zm_%d", i);
                drawMenuRow(id, { px, py + i * 30.0f, pw, 28.0f }, UIIcon::Magnifier, zLabels[i], L"", std::fabs(state.zoom - zooms[i]) < 0.03f, [&, zv = zooms[i]](int) {
                    ClosePopover(const_cast<AppState&>(state));
                    if (m_cb.onSetZoom) m_cb.onSetZoom(zv);
                });
            }
            py += 126.0f;
            drawMenuRow("zm_grid", { px, py, pw, 28.0f }, UIIcon::Grid, L"80px Grid Overlay", L"", state.showGrid, [&](int) {
                if (m_cb.onToggleGrid) m_cb.onToggleGrid();
            });
            drawMenuRow("zm_fit", { px, py + 30.0f, pw, 28.0f }, UIIcon::CanvasFrame, L"Reset Pan & Zoom", L"Ctrl+0", false, [&](int) {
                ClosePopover(const_cast<AppState&>(state));
                if (m_cb.onResetView) m_cb.onResetView();
            });
            drawMenuRow("zm_clear", { px, py + 60.0f, pw, 28.0f }, UIIcon::Trash, L"Clear Canvas", L"", false, [&](int) {
                ClosePopover(const_cast<AppState&>(state));
                if (m_cb.onClearCanvas) m_cb.onClearCanvas();
            });
            break;
        }

        case PopoverKind::Layers: {
            float px = r.x + 12.0f, pw = r.w - 24.0f, py = r.y + 12.0f;
            DrawTextLine(dc, L"LAYERS STACK", { px + 4.0f, py, pw - 40.0f, 20.0f }, m_font10Semi.Get(), inkM);
            RectF addBtn = { r.Right() - 40.0f, py - 2.0f, 26.0f, 22.0f };
            m_inkBrush->SetColor(kAppleBlue);
            dc->FillRoundedRectangle(addBtn.ToRounded(7.0f), m_inkBrush.Get());
            m_icons->DrawUIIcon(dc, UIIcon::Plus, addBtn.CenterX(), addBtn.CenterY(), 11.0f, D2D1::ColorF(1, 1, 1, 1));
            m_popoverHits.push_back({ "lyr_add", addBtn, [&](int) { if (m_cb.onAddLayer) m_cb.onAddLayer(); } });
            py += 26.0f;

            int shown = 0;
            for (int i = static_cast<int>(state.layers.size()) - 1; i >= 0 && shown < 5; --i, ++shown) {
                const auto& l = state.layers[i];
                RectF rowR = { px, py + shown * 38.0f, pw, 34.0f };
                bool act = (i == state.activeLayerIndex);
                if (act) {
                    m_inkBrush->SetColor(D2D1::ColorF(0.039f, 0.518f, 1.0f, dark ? 0.22f : 0.14f));
                    dc->FillRoundedRectangle(rowR.ToRounded(10.0f), m_inkBrush.Get());
                } else {
                    m_inkBrush->SetColor(TintSurf(dark, 0.04f, 0.07f));
                    dc->FillRoundedRectangle(rowR.ToRounded(10.0f), m_inkBrush.Get());
                }
                RectF eyeR = { rowR.x + 4.0f, rowR.y + 3.0f, 28.0f, 28.0f };
                m_icons->DrawUIIcon(dc, l.visible ? UIIcon::EyeOpen : UIIcon::EyeClosed, eyeR.CenterX(), eyeR.CenterY(), 13.0f, l.visible ? inkP : inkM);
                m_popoverHits.push_back({ "lyr_eye", eyeR, [&, idx = i, vis = !l.visible](int) {
                    if (m_cb.onToggleLayerVisible) m_cb.onToggleLayerVisible(idx, vis);
                } });

                DrawTextLine(dc, l.name, { eyeR.Right() + 4.0f, rowR.y, rowR.w - 64.0f, 34.0f }, act ? m_font12Semi.Get() : m_font12Reg.Get(), act ? kAppleBlue : inkP);

                if (state.layers.size() > 1) {
                    RectF delR = { rowR.Right() - 28.0f, rowR.y + 3.0f, 24.0f, 28.0f };
                    m_icons->DrawUIIcon(dc, UIIcon::Trash, delR.CenterX(), delR.CenterY(), 11.5f, inkM);
                    m_popoverHits.push_back({ "lyr_del", delR, [&, idx = i](int) {
                        if (m_cb.onDeleteLayer) m_cb.onDeleteLayer(idx);
                    } });
                }
                m_popoverHits.push_back({ "lyr_sel", { eyeR.Right(), rowR.y, rowR.w - 58.0f, 34.0f }, [&, idx = i](int) {
                    if (m_cb.onSelectLayer) m_cb.onSelectLayer(idx);
                } });
            }
            break;
        }

        case PopoverKind::Settings: {
            float px = r.x + 12.0f, pw = r.w - 24.0f, py = r.y + 12.0f;
            DrawTextLine(dc, L"APPEARANCE & WORKSPACE", { px + 4.0f, py, pw, 16.0f }, m_font10Semi.Get(), inkM);
            py += 20.0f;
            drawMenuRow("st_dark", { px, py, pw, 30.0f }, UIIcon::InvertColors, L"Dark Mode", L"", state.darkMode, [&](int) {
                if (m_cb.onToggleDarkMode) m_cb.onToggleDarkMode();
            });
            drawMenuRow("st_ref", { px, py + 32.0f, pw, 30.0f }, UIIcon::Settings, L"Refractive Glass Lens", L"", state.glassRefraction, [&](int) {
                if (m_cb.onToggleRefraction) m_cb.onToggleRefraction();
            });
            drawMenuRow("st_grd", { px, py + 64.0f, pw, 30.0f }, UIIcon::Grid, L"80px Canvas Grid", L"", state.showGrid, [&](int) {
                if (m_cb.onToggleGrid) m_cb.onToggleGrid();
            });
            drawMenuRow("st_wave", { px, py + 96.0f, pw, 30.0f }, UIIcon::BrushAcrylic, L"Paint Sample Waves", L"", false, [&](int) {
                ClosePopover(const_cast<AppState&>(state));
                if (m_cb.onPaintDemoWaves) m_cb.onPaintDemoWaves();
            });
            drawMenuRow("st_clr", { px, py + 128.0f, pw, 30.0f }, UIIcon::Trash, L"Clear Canvas", L"", false, [&](int) {
                ClosePopover(const_cast<AppState&>(state));
                if (m_cb.onClearCanvas) m_cb.onClearCanvas();
            });
            DrawTextLine(dc, L"Ctrl+Z Undo \u00B7 Scroll Zoom \u00B7 Mid/Space Pan", { px + 4.0f, py + 170.0f, pw - 8.0f, 20.0f }, m_font10Semi.Get(), inkM);
            break;
        }

        case PopoverKind::PadCalibration: {
            float px = r.x + 14.0f, pw = r.w - 28.0f, py = r.y + 12.0f;
            DrawTextLine(dc, L"PAINT PAD · 1:1 CALIBRATION", { px + 2.0f, py, pw, 16.0f }, m_font10Semi.Get(), kAppleBlue);
            py += 22.0f;

            wchar_t hwBuf[128];
            std::swprintf(hwBuf, 128, L"Touchpad: %.0f \u00D7 %.0f mm", state.padPhysicalW_mm, state.padPhysicalH_mm);
            DrawTextLine(dc, state.padHasTouchpad ? hwBuf : L"Touchpad: Not Detected", { px + 2.0f, py, pw, 18.0f }, m_font12Semi.Get(), inkP);
            py += 20.0f;
            DrawTextLine(dc, state.padHasExternalMouse ? (L"External Mouse: " + (state.extMouseName.empty() ? L"Connected" : state.extMouseName)) : L"External Mouse: Required to lock/move pad",
                         { px + 2.0f, py, pw, 18.0f }, m_font11Med.Get(), state.padHasExternalMouse ? D2D1::ColorF(0.086f, 0.639f, 0.290f, 1.0f) : D2D1::ColorF(0.85f, 0.45f, 0.05f, 1.0f));
            py += 26.0f;

            const float scales[4] = { 0.75f, 1.00f, 1.25f, 1.50f };
            const wchar_t* sLabels[4] = { L"0.75\u00D7 Compact", L"1.00\u00D7 True 1:1", L"1.25\u00D7 Comfort", L"1.50\u00D7 Wide" };
            for (int i = 0; i < 4; ++i) {
                char id[24]; std::snprintf(id, sizeof(id), "pad_sc_%d", i);
                bool sel = std::fabs(state.padCalibrationScale - scales[i]) < 0.03f;
                drawMenuRow(id, { px, py + i * 29.0f, pw, 27.0f }, UIIcon::CalibrationDial, sLabels[i], L"", sel, [&, sc = scales[i]](int) {
                    if (m_cb.onSetPadCalibration) m_cb.onSetPadCalibration(sc);
                });
            }
            py += 120.0f;
            drawMenuRow("pad_move", { px, py, pw, 28.0f }, UIIcon::Touchpad, L"Reposition Pad Outline", L"R", false, [&](int) {
                ClosePopover(const_cast<AppState&>(state));
                if (m_cb.onRepositionPaintPad) m_cb.onRepositionPaintPad();
            });
            break;
        }

        default:
            break;
    }
}

} // namespace drawmee
