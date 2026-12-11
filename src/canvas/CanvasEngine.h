#pragma once

#include "app/AppState.h"
#include <d2d1_1.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <cstdint>
#include <string>
#include <vector>

namespace drawmee {

struct CanvasPoint {
    float x = 0.0f;
    float y = 0.0f;
};

struct LayerBuffer {
    std::wstring name;
    bool visible = true;
    float opacity = 1.0f;
    Microsoft::WRL::ComPtr<ID2D1Bitmap1> bitmap;
    Microsoft::WRL::ComPtr<ID2D1Bitmap1> baseBitmap;
};

enum class CanvasObjectKind {
    Stroke = 0,
    Shape,
    Text,
    Image
};

struct CanvasObject {
    uint64_t id = 0;
    CanvasObjectKind kind = CanvasObjectKind::Stroke;
    int layerIndex = 0;
    RectF bounds{};
    float opacity = 1.0f;
    Microsoft::WRL::ComPtr<ID2D1Bitmap1> bitmap;
};

struct UndoObjectSnap {
    uint64_t id = 0;
    CanvasObjectKind kind = CanvasObjectKind::Stroke;
    int layerIndex = 0;
    RectF bounds{};
    float opacity = 1.0f;
    int bmpW = 0;
    int bmpH = 0;
    std::vector<uint8_t> bgra;
};

struct UndoSnapshot {
    int width = 0;
    int height = 0;
    int activeLayer = 0;
    struct LayerPixels {
        std::wstring name;
        bool visible = true;
        float opacity = 1.0f;
        std::vector<uint8_t> bgra;
        std::vector<uint8_t> baseBgra;
    };
    std::vector<LayerPixels> layers;
    std::vector<UndoObjectSnap> objects;
};

class CanvasEngine {
public:
    bool Init(ID2D1DeviceContext* dc, ID2D1Factory1* factory, IWICImagingFactory* wic, int width, int height);
    void Shutdown();

    bool ResizeDocument(int newW, int newH, bool stretchContent);
    void ClearAll(bool pushUndo = true);
    void PaintDemoWaves();

    int Width() const { return m_width; }
    int Height() const { return m_height; }

    // Layers management synced to AppState::layers
    void SyncLayerMeta(std::vector<LayerMeta>& outMeta) const;
    int AddLayer(const std::wstring& name);
    bool DeleteLayer(int index);
    void SetLayerVisible(int index, bool visible);
    void SetLayerOpacity(int index, float opacity);
    int ActiveLayerIndex() const { return m_activeLayer; }
    void SetActiveLayerIndex(int index);

    // Undo / Redo
    void PushUndoSnapshot();
    bool CanUndo() const { return !m_undoStack.empty(); }
    bool CanRedo() const { return !m_redoStack.empty(); }
    bool Undo();
    bool Redo();

    // Stroke lifecycle (uses temporary stroke bitmap so partial opacity never self-darkens)
    void BeginStroke(float x, float y, const AppState& state);
    void ContinueStroke(float x, float y, const AppState& state);
    void TickContinuousStroke(float dt, const AppState& state);
    void EndStroke(const AppState& state);

    // Shape drawing & live preview
    void RenderShapeOnDC(
        ID2D1DeviceContext* dc,
        ShapeKind kind,
        float x0, float y0, float x1, float y1,
        const ColorF4& strokeCol,
        const ColorF4& fillCol,
        ShapeOutlineStyle outline,
        ShapeFillStyle fill,
        float thickness,
        float opacity,
        const std::vector<CanvasPoint>* polygonPts = nullptr,
        const CanvasPoint* curveCtrl = nullptr
    );
    void CommitShape(
        ShapeKind kind,
        float x0, float y0, float x1, float y1,
        const AppState& state,
        const std::vector<CanvasPoint>* polygonPts = nullptr,
        const CanvasPoint* curveCtrl = nullptr
    );

    // Paint tools
    bool FloodFill(int startX, int startY, const ColorF4& fillColor, int tolerance = 22);
    ColorF4 PickCompositeColor(int x, int y);
    void StampText(float x, float y, const std::wstring& text, IDWriteTextFormat* fmt, const ColorF4& color);

    // Selection & Image transforms
    void CommitFloatingSelection(SelectionRect& sel);
    void LiftSelection(SelectionRect& sel);
    void DeleteSelectionArea(const SelectionRect& sel);
    bool CropToSelection(SelectionRect& sel);

    // Ctrl+Click Object Selection & Image/Lines Separation
    bool HitTestObject(float canvasX, float canvasY, uint64_t& outId, CanvasObjectKind& outKind);
    std::vector<uint64_t> FindOverlappingTopObjects(uint64_t imageObjId) const;
    bool LiftObjectsToSelection(const std::vector<uint64_t>& ids, SelectionRect& sel, const std::vector<uint64_t>& skipDrawIds = {});
    Microsoft::WRL::ComPtr<ID2D1Bitmap1> CompositeObjectsToBitmap(const std::vector<uint64_t>& ids, RectF& outBounds);
    void SetObjectsHidden(const std::vector<uint64_t>& ids, bool hidden);
    void RotateDocument(int degreesCW); // 90, 180, 270
    void FlipDocument(bool horizontal);
    void InvertActiveLayerColors();

    // File I/O via WIC
    bool LoadFromFile(const std::wstring& path, int& outW, int& outH);
    bool SaveToFile(const std::wstring& path);
    bool DecodeImageBitmap(const std::wstring& path, Microsoft::WRL::ComPtr<ID2D1Bitmap1>& outBitmap, int& outW, int& outH);
    Microsoft::WRL::ComPtr<ID2D1Bitmap1> CreateTargetBitmap(int w, int h, bool clearWhite = false);
    void StampBitmap(ID2D1Bitmap1* bmp, const RectF& destCanvasRect, float opacity = 1.0f);

    // Composite document into active ID2D1DeviceContext target
    void CompositeToDC(
        ID2D1DeviceContext* dc,
        bool showGrid,
        const AppState& state,
        bool drawActiveStrokePreview = true
    );

private:
    Microsoft::WRL::ComPtr<ID2D1Bitmap1> CreateStagingBitmap(int w, int h);
    bool ReadBitmapBytes(ID2D1Bitmap1* src, std::vector<uint8_t>& outBgra);
    bool WriteBitmapBytes(ID2D1Bitmap1* dst, const std::vector<uint8_t>& bgra);
    UndoSnapshot CaptureSnapshot();
    void RestoreSnapshot(const UndoSnapshot& snap);
    void RebuildLayerBitmap(int layerIdx);
    void SyncLayerBaseFromBitmap(int layerIdx);
    void ExpandStrokeBounds(float x, float y, float radius);

    void StampBrushDab(float x, float y, float dx, float dy, const AppState& state, bool eraseDirect);
    void DrawPathPolygon(ID2D1DeviceContext* dc, const std::vector<D2D1_POINT_2F>& pts, bool closed, ID2D1Brush* strokeB, ID2D1Brush* fillB, float thickness, ID2D1StrokeStyle* ss);

    ID2D1DeviceContext* m_dc = nullptr; // Non-owning
    ID2D1Factory1* m_factory = nullptr;
    IWICImagingFactory* m_wic = nullptr;

    int m_width = 1440;
    int m_height = 844;
    int m_activeLayer = 0;

    std::vector<LayerBuffer> m_layers;
    std::vector<CanvasObject> m_objects;
    std::vector<uint64_t> m_hiddenObjectIds;
    uint64_t m_nextObjectId = 1;
    Microsoft::WRL::ComPtr<ID2D1Bitmap1> m_strokeScratch;
    Microsoft::WRL::ComPtr<ID2D1Bitmap1> m_staging;
    Microsoft::WRL::ComPtr<ID2D1Bitmap1> m_pixelProbe;

    std::vector<UndoSnapshot> m_undoStack;
    std::vector<UndoSnapshot> m_redoStack;
    static constexpr size_t kMaxUndoSteps = 24;

    // Active stroke interpolation state
    bool m_isStroking = false;
    float m_lastX = 0.0f;
    float m_lastY = 0.0f;
    float m_lastDx = 1.0f;
    float m_lastDy = 0.0f;
    float m_strokeAccumOpacity = 1.0f;
    bool m_strokeErasing = false;
    float m_strokeMinX = 0.0f;
    float m_strokeMinY = 0.0f;
    float m_strokeMaxX = 0.0f;
    float m_strokeMaxY = 0.0f;
    uint32_t m_rngState = 0x9E3779B9u;

    float NextRand01();
};

} // namespace drawmee
