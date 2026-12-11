#pragma once

#include "app/AppState.h"
#include "canvas/CanvasEngine.h"
#include "glass/IconRenderer.h"
#include "glass/LiquidGlassRenderer.h"
#include "input/TouchpadManager.h"
#include "platform/Win32Window.h"
#include "ui/FloatingUI.h"

#include <d3d11.h>
#include <dxgi1_2.h>
#include <d2d1_1.h>
#include <dwrite_3.h>
#include <wincodec.h>
#include <wrl/client.h>

namespace drawmee {

class DrawmeeApp {
public:
    bool Init(HINSTANCE hInstance, bool demoMode = false, bool startWithBrushesOpen = false);
    void Shutdown();
    bool Tick(float dt);
    void Render();
    bool CaptureVerificationSuite(const std::wstring& outDir);
    std::wstring DiagnosticHidReport() const { return m_touchpad.DiagnosticSummary(); }
    bool NeedsContinuousFrames() const;
    HWND WindowHandle() const { return m_window.Handle(); }

private:
    bool InitDeviceResources();
    bool InitFonts();
    bool CreateSizeDependentTargets(int widthPx, int heightPx, float dpiScale);
    void DiscardSizeDependentTargets();
    bool RenderToTarget(ID2D1Bitmap1* finalTarget, bool presentSwapChain);
    bool SaveBitmapAsPng(ID2D1Bitmap1* bmp, const std::wstring& outPath);

    // Window callbacks
    void OnResize(int widthPx, int heightPx, float dpiScale);
    void OnPointerDown(float xDip, float yDip, int button, uint32_t mods);
    void OnPointerMove(float xDip, float yDip, uint32_t mods);
    void OnPointerUp(float xDip, float yDip, int button, uint32_t mods);
    void OnWheel(float xDip, float yDip, float wheelDelta, bool horizontal, uint32_t mods);
    void OnKey(uint32_t vkey, bool isDown, uint32_t mods);
    void OnChar(wchar_t ch);
    void OnRawInput(LPARAM lParam);
    void OnInputDeviceChange();
    void OnActivateChanged(bool active);
    void OnMouseLeave();

    CanvasPoint DipToCanvas(float xDip, float yDip) const;
    void SyncTouchpadDeviceInfo();
    void EnterPaintPadPlacing();
    void ExitPaintPadMode();
    void UpdatePaintPadPlacement(float centerDipX, float centerDipY);
    void DrawPaintPadOverlay(ID2D1DeviceContext* dc);
    void StartInsertImageAt(float anchorCanvasX, float anchorCanvasY);
    void UpdateImagePlacementSize(float curCanvasX, float curCanvasY);
    void DrawImagePlacementOverlay(ID2D1DeviceContext* dc);
    void EndActiveTouchpadAction();
    void HandleTouchpadContactFrame(const TouchpadContactEvent& frame);
    void SwitchToolInGroup(int dir);
    void SwitchDockGroup(int dir);
    void CommitActiveText();
    void CommitActiveShape();
    int HitTestActiveShapeHandle(float canvasX, float canvasY) const;
    void RenderActiveShapeOverlay(ID2D1DeviceContext* dc);
    void OpenMenu();
    void CloseMenu();
    void CreateNewProject(CanvasBgPreset preset = CanvasBgPreset::White);
    void ApplyMenuTimeline(float u);
    void SyncScrollTargetsFromState();
    void UpdateCursor(float xDip, float yDip);
    void ConstrainShapeEndpoint(float x0, float y0, float& x1, float& y1, ShapeKind kind, bool shiftHeld) const;

    Win32Window m_window;
    AppState m_state;

    // COM / Graphics
    Microsoft::WRL::ComPtr<ID3D11Device> m_d3dDevice;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> m_d3dContext;
    Microsoft::WRL::ComPtr<IDXGISwapChain1> m_swapChain;
    Microsoft::WRL::ComPtr<ID2D1Factory1> m_d2dFactory;
    Microsoft::WRL::ComPtr<ID2D1Device> m_d2dDevice;
    Microsoft::WRL::ComPtr<ID2D1DeviceContext> m_dc;
    Microsoft::WRL::ComPtr<ID2D1Bitmap1> m_backBufferBitmap;
    Microsoft::WRL::ComPtr<ID2D1Bitmap1> m_sceneBitmap;

    Microsoft::WRL::ComPtr<IDWriteFactory5> m_dwrite;
    Microsoft::WRL::ComPtr<IDWriteInMemoryFontFileLoader> m_inMemFontLoader;
    Microsoft::WRL::ComPtr<IDWriteFontCollection1> m_fontCollection;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> m_canvasTextFmt;
    Microsoft::WRL::ComPtr<IWICImagingFactory> m_wic;

    // Subsystems
    LiquidGlassRenderer m_glass;
    IconRenderer m_icons;
    CanvasEngine m_canvas;
    TouchpadManager m_touchpad;
    FloatingUI m_ui;
    Microsoft::WRL::ComPtr<ID2D1StrokeStyle> m_padDashStroke;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> m_padBadgeFmt;
    bool m_padDrawingShape = false;

    // Multi-finger trackpad gesture tracker
    enum class TwoFingerMode { Undecided = 0, Erase, PinchThickness };
    int m_prevFingerCount = 0;
    uint64_t m_lastMultiFingerMs = 0;
    TwoFingerMode m_twoFingerMode = TwoFingerMode::Undecided;
    float m_2fInitMidMmX = 0.0f;
    float m_2fInitMidMmY = 0.0f;
    float m_2fInitSpanMm = 0.0f;
    float m_2fLockSpanMm = 0.0f;
    float m_2fInitBrushSize = 14.0f;
    float m_swipeOriginX_mm = 0.0f;

    // Interactive canvas drag state
    enum class CanvasDrag { None, Stroke, Shape, ShapeMove, ShapeResize, ShapeRotate, SelectNew, SelectMove, Pan };
    CanvasDrag m_canvasDrag = CanvasDrag::None;
    int m_activeShapeHandle = -1;
    float m_shapeOrigX = 0.0f;
    float m_shapeOrigY = 0.0f;
    float m_shapeOrigW = 0.0f;
    float m_shapeOrigH = 0.0f;
    float m_shapeOrigAngle = 0.0f;
    float m_dragStartCanvasX = 0.0f;
    float m_dragStartCanvasY = 0.0f;
    float m_dragCurCanvasX = 0.0f;
    float m_dragCurCanvasY = 0.0f;
    float m_panStartDipX = 0.0f;
    float m_panStartDipY = 0.0f;
    float m_panOrigX = 0.0f;
    float m_panOrigY = 0.0f;
    float m_selOrigX = 0.0f;
    float m_selOrigY = 0.0f;
    bool m_spaceDown = false;
    bool m_shiftDown = false;
    bool m_forceExit = false;
    bool m_needsRedraw = true;
    double m_elapsedTime = 0.0;
    float m_lastMouseDipX = 720.0f;
    float m_lastMouseDipY = 422.0f;

    // Smooth scrolling & zooming targets
    float m_targetZoom = 1.0f;
    float m_targetPanX = 0.0f;
    float m_targetPanY = 0.0f;
    float m_zoomAnchorDipX = 720.0f;
    float m_zoomAnchorDipY = 422.0f;
    bool m_smoothZoomActive = false;
    bool m_smoothPanActive = false;
};

} // namespace drawmee
