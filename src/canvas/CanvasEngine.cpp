#include "canvas/CanvasEngine.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <stack>

namespace drawmee {

namespace {
inline void BuildRegPoly(std::vector<D2D1_POINT_2F>& pts, float cx, float cy, float rx, float ry, int sides, float startRad) {
    pts.clear();
    for (int i = 0; i < sides; ++i) {
        float a = startRad + (2.0f * 3.14159265f * i) / sides;
        pts.push_back(D2D1::Point2F(cx + std::cos(a) * rx, cy + std::sin(a) * ry));
    }
}

inline void BuildStar(std::vector<D2D1_POINT_2F>& pts, float cx, float cy, float rx, float ry, int tips, float innerRatio) {
    pts.clear();
    float start = -3.14159265f * 0.5f;
    for (int i = 0; i < tips * 2; ++i) {
        float a = start + (3.14159265f * i) / tips;
        float k = (i % 2 == 0) ? 1.0f : innerRatio;
        pts.push_back(D2D1::Point2F(cx + std::cos(a) * rx * k, cy + std::sin(a) * ry * k));
    }
}
} // namespace

float CanvasEngine::NextRand01() {
    m_rngState ^= m_rngState << 13;
    m_rngState ^= m_rngState >> 17;
    m_rngState ^= m_rngState << 5;
    return (m_rngState & 0x00FFFFFFu) / static_cast<float>(0x01000000u);
}

bool CanvasEngine::Init(ID2D1DeviceContext* dc, ID2D1Factory1* factory, IWICImagingFactory* wic, int width, int height) {
    m_dc = dc;
    m_factory = factory;
    m_wic = wic;
    m_width = std::max(64, width);
    m_height = std::max(64, height);

    m_layers.clear();
    m_objects.clear();
    m_hiddenObjectIds.clear();
    m_nextObjectId = 1;
    LayerBuffer base;
    base.name = L"Background";
    base.visible = true;
    base.opacity = 1.0f;
    base.bitmap = CreateTargetBitmap(m_width, m_height, false);
    base.baseBitmap = CreateTargetBitmap(m_width, m_height, false);
    if (!base.bitmap || !base.baseBitmap) return false;
    m_layers.push_back(std::move(base));
    m_activeLayer = 0;

    m_strokeScratch = CreateTargetBitmap(m_width, m_height, false);
    m_staging = CreateStagingBitmap(m_width, m_height);
    m_pixelProbe = CreateStagingBitmap(1, 1);
    m_undoStack.clear();
    m_redoStack.clear();
    return m_strokeScratch != nullptr && m_staging != nullptr && m_pixelProbe != nullptr;
}

void CanvasEngine::Shutdown() {
    m_undoStack.clear();
    m_redoStack.clear();
    m_objects.clear();
    m_hiddenObjectIds.clear();
    m_layers.clear();
    m_strokeScratch.Reset();
    m_staging.Reset();
    m_pixelProbe.Reset();
    m_dc = nullptr;
    m_factory = nullptr;
    m_wic = nullptr;
}

Microsoft::WRL::ComPtr<ID2D1Bitmap1> CanvasEngine::CreateTargetBitmap(int w, int h, bool clearWhite) {
    if (!m_dc) return nullptr;
    D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
        D2D1_BITMAP_OPTIONS_TARGET,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
        96.0f, 96.0f
    );
    Microsoft::WRL::ComPtr<ID2D1Bitmap1> bmp;
    if (FAILED(m_dc->CreateBitmap(D2D1::SizeU(w, h), nullptr, 0, &props, &bmp))) return nullptr;

    Microsoft::WRL::ComPtr<ID2D1Image> prevTarget;
    m_dc->GetTarget(&prevTarget);
    D2D1_MATRIX_3X2_F prevTx;
    m_dc->GetTransform(&prevTx);
    float prevDpiX, prevDpiY;
    m_dc->GetDpi(&prevDpiX, &prevDpiY);

    m_dc->SetTarget(bmp.Get());
    m_dc->SetDpi(96.0f, 96.0f);
    m_dc->SetTransform(D2D1::Matrix3x2F::Identity());
    m_dc->BeginDraw();
    m_dc->Clear(clearWhite ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f) : D2D1::ColorF(0, 0, 0, 0));
    m_dc->EndDraw();

    m_dc->SetDpi(prevDpiX, prevDpiY);
    m_dc->SetTransform(prevTx);
    m_dc->SetTarget(prevTarget.Get());
    return bmp;
}

Microsoft::WRL::ComPtr<ID2D1Bitmap1> CanvasEngine::CreateStagingBitmap(int w, int h) {
    if (!m_dc) return nullptr;
    D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
        D2D1_BITMAP_OPTIONS_CPU_READ | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
        96.0f, 96.0f
    );
    Microsoft::WRL::ComPtr<ID2D1Bitmap1> bmp;
    m_dc->CreateBitmap(D2D1::SizeU(w, h), nullptr, 0, &props, &bmp);
    return bmp;
}

bool CanvasEngine::ReadBitmapBytes(ID2D1Bitmap1* src, std::vector<uint8_t>& outBgra) {
    if (!src || !m_staging) return false;
    D2D1_SIZE_U sz = src->GetPixelSize();
    if (m_staging->GetPixelSize().width != sz.width || m_staging->GetPixelSize().height != sz.height) {
        m_staging = CreateStagingBitmap(static_cast<int>(sz.width), static_cast<int>(sz.height));
        if (!m_staging) return false;
    }

    D2D1_POINT_2U origin{0, 0};
    D2D1_RECT_U rect{0, 0, sz.width, sz.height};
    if (FAILED(m_staging->CopyFromBitmap(&origin, src, &rect))) return false;

    D2D1_MAPPED_RECT mapped{};
    if (FAILED(m_staging->Map(D2D1_MAP_OPTIONS_READ, &mapped))) return false;

    outBgra.resize(static_cast<size_t>(sz.width) * sz.height * 4);
    for (UINT32 y = 0; y < sz.height; ++y) {
        std::memcpy(
            outBgra.data() + static_cast<size_t>(y) * sz.width * 4,
            mapped.bits + static_cast<size_t>(y) * mapped.pitch,
            sz.width * 4
        );
    }
    m_staging->Unmap();
    return true;
}

bool CanvasEngine::WriteBitmapBytes(ID2D1Bitmap1* dst, const std::vector<uint8_t>& bgra) {
    if (!dst) return false;
    D2D1_SIZE_U sz = dst->GetPixelSize();
    if (bgra.size() < static_cast<size_t>(sz.width) * sz.height * 4) return false;
    D2D1_RECT_U rect{0, 0, sz.width, sz.height};
    return SUCCEEDED(dst->CopyFromMemory(&rect, bgra.data(), sz.width * 4));
}

UndoSnapshot CanvasEngine::CaptureSnapshot() {
    UndoSnapshot snap;
    snap.width = m_width;
    snap.height = m_height;
    snap.activeLayer = m_activeLayer;
    for (const auto& l : m_layers) {
        UndoSnapshot::LayerPixels lp;
        lp.name = l.name;
        lp.visible = l.visible;
        lp.opacity = l.opacity;
        ReadBitmapBytes(l.bitmap.Get(), lp.bgra);
        if (l.baseBitmap) ReadBitmapBytes(l.baseBitmap.Get(), lp.baseBgra);
        snap.layers.push_back(std::move(lp));
    }
    for (const auto& obj : m_objects) {
        if (!obj.bitmap) continue;
        UndoObjectSnap uo;
        uo.id = obj.id;
        uo.layerIndex = obj.layerIndex;
        uo.kind = obj.kind;
        uo.bounds = obj.bounds;
        uo.opacity = obj.opacity;
        if (ReadBitmapBytes(obj.bitmap.Get(), uo.bgra)) {
            snap.objects.push_back(std::move(uo));
        }
    }
    return snap;
}

void CanvasEngine::RestoreSnapshot(const UndoSnapshot& snap) {
    if (snap.width <= 0 || snap.height <= 0 || snap.layers.empty()) return;
    if (snap.width != m_width || snap.height != m_height) {
        m_width = snap.width;
        m_height = snap.height;
        m_strokeScratch = CreateTargetBitmap(m_width, m_height, false);
        m_staging = CreateStagingBitmap(m_width, m_height);
    }
    m_layers.clear();
    for (const auto& lp : snap.layers) {
        LayerBuffer lb;
        lb.name = lp.name;
        lb.visible = lp.visible;
        lb.opacity = lp.opacity;
        lb.bitmap = CreateTargetBitmap(m_width, m_height, false);
        lb.baseBitmap = CreateTargetBitmap(m_width, m_height, false);
        if (lb.bitmap) WriteBitmapBytes(lb.bitmap.Get(), lp.bgra);
        if (lb.baseBitmap) WriteBitmapBytes(lb.baseBitmap.Get(), lp.baseBgra.empty() ? lp.bgra : lp.baseBgra);
        m_layers.push_back(std::move(lb));
    }
    m_objects.clear();
    m_hiddenObjectIds.clear();
    uint64_t maxId = 0;
    for (const auto& uo : snap.objects) {
        int ow = std::max(1, static_cast<int>(std::round(uo.bounds.w)));
        int oh = std::max(1, static_cast<int>(std::round(uo.bounds.h)));
        auto bmp = CreateTargetBitmap(ow, oh, false);
        if (bmp && WriteBitmapBytes(bmp.Get(), uo.bgra)) {
            CanvasObject obj;
            obj.id = uo.id;
            obj.layerIndex = uo.layerIndex;
            obj.kind = uo.kind;
            obj.bounds = uo.bounds;
            obj.opacity = uo.opacity;
            obj.bitmap = bmp;
            m_objects.push_back(std::move(obj));
            maxId = std::max(maxId, uo.id);
        }
    }
    m_nextObjectId = std::max(m_nextObjectId, maxId + 1);
    m_activeLayer = std::clamp(snap.activeLayer, 0, static_cast<int>(m_layers.size()) - 1);
}

void CanvasEngine::PushUndoSnapshot() {
    m_undoStack.push_back(CaptureSnapshot());
    if (m_undoStack.size() > kMaxUndoSteps) {
        m_undoStack.erase(m_undoStack.begin());
    }
    m_redoStack.clear();
}

bool CanvasEngine::Undo() {
    if (m_undoStack.empty()) return false;
    m_redoStack.push_back(CaptureSnapshot());
    UndoSnapshot snap = std::move(m_undoStack.back());
    m_undoStack.pop_back();
    RestoreSnapshot(snap);
    return true;
}

bool CanvasEngine::Redo() {
    if (m_redoStack.empty()) return false;
    m_undoStack.push_back(CaptureSnapshot());
    UndoSnapshot snap = std::move(m_redoStack.back());
    m_redoStack.pop_back();
    RestoreSnapshot(snap);
    return true;
}

bool CanvasEngine::ResizeDocument(int newW, int newH, bool stretchContent) {
    newW = std::clamp(newW, 64, 4096);
    newH = std::clamp(newH, 64, 4096);
    if (newW == m_width && newH == m_height) return true;

    PushUndoSnapshot();

    Microsoft::WRL::ComPtr<ID2D1Image> prevTarget;
    m_dc->GetTarget(&prevTarget);
    float dpiX, dpiY;
    m_dc->GetDpi(&dpiX, &dpiY);

    for (auto& l : m_layers) {
        auto nextBmp = CreateTargetBitmap(newW, newH, false);
        if (!nextBmp) continue;

        m_dc->SetTarget(nextBmp.Get());
        m_dc->SetDpi(96.0f, 96.0f);
        m_dc->SetTransform(D2D1::Matrix3x2F::Identity());
        m_dc->BeginDraw();
        m_dc->Clear(D2D1::ColorF(0, 0, 0, 0));
        if (stretchContent) {
            m_dc->DrawBitmap(l.bitmap.Get(), D2D1::RectF(0, 0, static_cast<float>(newW), static_cast<float>(newH)));
        } else {
            m_dc->DrawBitmap(l.bitmap.Get(), D2D1::RectF(0, 0, static_cast<float>(m_width), static_cast<float>(m_height)));
        }
        m_dc->EndDraw();
        l.bitmap = nextBmp;
    }

    m_dc->SetDpi(dpiX, dpiY);
    m_dc->SetTarget(prevTarget.Get());

    m_width = newW;
    m_height = newH;
    m_strokeScratch = CreateTargetBitmap(m_width, m_height, false);
    m_staging = CreateStagingBitmap(m_width, m_height);
    m_objects.clear();
    m_hiddenObjectIds.clear();
    for (int i = 0; i < static_cast<int>(m_layers.size()); ++i) {
        SyncLayerBaseFromBitmap(i);
    }
    return true;
}

void CanvasEngine::ClearAll(bool pushUndo) {
    if (m_layers.empty()) return;
    if (pushUndo) PushUndoSnapshot();

    m_objects.clear();
    m_hiddenObjectIds.clear();
    Microsoft::WRL::ComPtr<ID2D1Image> prevTarget;
    m_dc->GetTarget(&prevTarget);
    for (auto& l : m_layers) {
        if (l.bitmap) {
            m_dc->SetTarget(l.bitmap.Get());
            m_dc->SetTransform(D2D1::Matrix3x2F::Identity());
            m_dc->BeginDraw();
            m_dc->Clear(D2D1::ColorF(0, 0, 0, 0));
            m_dc->EndDraw();
        }
        if (l.baseBitmap) {
            m_dc->SetTarget(l.baseBitmap.Get());
            m_dc->SetTransform(D2D1::Matrix3x2F::Identity());
            m_dc->BeginDraw();
            m_dc->Clear(D2D1::ColorF(0, 0, 0, 0));
            m_dc->EndDraw();
        }
    }
    m_dc->SetTarget(prevTarget.Get());
}

void CanvasEngine::PaintDemoWaves() {
    if (m_layers.empty() || !m_dc || !m_factory) return;
    PushUndoSnapshot();

    Microsoft::WRL::ComPtr<ID2D1Image> prevTarget;
    m_dc->GetTarget(&prevTarget);
    float dpiX, dpiY;
    m_dc->GetDpi(&dpiX, &dpiY);

    auto target = m_layers[m_activeLayer].bitmap.Get();
    m_dc->SetTarget(target);
    m_dc->SetDpi(96.0f, 96.0f);
    m_dc->SetTransform(D2D1::Matrix3x2F::Identity());
    m_dc->BeginDraw();

    float w = static_cast<float>(m_width);
    float h = static_cast<float>(m_height);

    Microsoft::WRL::ComPtr<ID2D1StrokeStyle> roundSS;
    D2D1_STROKE_STYLE_PROPERTIES sp = D2D1::StrokeStyleProperties(
        D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND
    );
    m_factory->CreateStrokeStyle(&sp, nullptr, 0, &roundSS);

    // Wide sweeping sky-blue to violet wave matching macOS Figma hero artwork
    Microsoft::WRL::ComPtr<ID2D1GradientStopCollection> waveStops;
    D2D1_GRADIENT_STOP stops[3] = {
        { 0.0f, D2D1::ColorF(0.45f, 0.78f, 0.99f, 0.92f) },
        { 0.55f, D2D1::ColorF(0.32f, 0.76f, 0.96f, 0.90f) },
        { 1.0f, D2D1::ColorF(0.65f, 0.55f, 0.96f, 0.90f) }
    };
    if (SUCCEEDED(m_dc->CreateGradientStopCollection(stops, 3, &waveStops))) {
        Microsoft::WRL::ComPtr<ID2D1LinearGradientBrush> waveBrush;
        m_dc->CreateLinearGradientBrush(
            D2D1::LinearGradientBrushProperties(D2D1::Point2F(0, 0), D2D1::Point2F(w, h)),
            waveStops.Get(), &waveBrush);

        Microsoft::WRL::ComPtr<ID2D1PathGeometry> geo;
        Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
        if (waveBrush && SUCCEEDED(m_factory->CreatePathGeometry(&geo)) && SUCCEEDED(geo->Open(&sink))) {
            sink->BeginFigure(D2D1::Point2F(w * 0.25f, h * 0.01f), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddBezier(D2D1::BezierSegment(
                D2D1::Point2F(w * 0.02f, h * 0.25f),
                D2D1::Point2F(w * 0.01f, h * 0.65f),
                D2D1::Point2F(w * 0.22f, h * 0.85f)));
            sink->AddBezier(D2D1::BezierSegment(
                D2D1::Point2F(w * 0.35f, h * 0.95f),
                D2D1::Point2F(w * 0.38f, h * 0.55f),
                D2D1::Point2F(w * 0.54f, h * 0.64f)));
            sink->AddBezier(D2D1::BezierSegment(
                D2D1::Point2F(w * 0.70f, h * 0.75f),
                D2D1::Point2F(w * 0.82f, h * 0.79f),
                D2D1::Point2F(w * 0.91f, h * 0.68f)));
            sink->EndFigure(D2D1_FIGURE_END_OPEN);
            sink->Close();
            m_dc->DrawGeometry(geo.Get(), waveBrush.Get(), 30.0f, roundSS.Get());
        }
    }

    // Accent pink ribbon stroke crossing bottom dock & Brushes drop-up zone
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> pinkBrush;
    m_dc->CreateSolidColorBrush(D2D1::ColorF(0.95f, 0.45f, 0.66f, 0.86f), &pinkBrush);
    Microsoft::WRL::ComPtr<ID2D1PathGeometry> pGeo;
    Microsoft::WRL::ComPtr<ID2D1GeometrySink> pSink;
    if (pinkBrush && SUCCEEDED(m_factory->CreatePathGeometry(&pGeo)) && SUCCEEDED(pGeo->Open(&pSink))) {
        pSink->BeginFigure(D2D1::Point2F(w * 0.36f, h * 0.79f), D2D1_FIGURE_BEGIN_HOLLOW);
        pSink->AddBezier(D2D1::BezierSegment(
            D2D1::Point2F(w * 0.46f, h * 0.60f),
            D2D1::Point2F(w * 0.57f, h * 0.81f),
            D2D1::Point2F(w * 0.84f, h * 0.85f)));
        pSink->EndFigure(D2D1_FIGURE_END_OPEN);
        pSink->Close();
        m_dc->DrawGeometry(pGeo.Get(), pinkBrush.Get(), 11.0f, roundSS.Get());
    }

    // Upper-right teal accent curve
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> tealBrush;
    m_dc->CreateSolidColorBrush(D2D1::ColorF(0.24f, 0.78f, 0.82f, 0.82f), &tealBrush);
    Microsoft::WRL::ComPtr<ID2D1PathGeometry> tGeo;
    Microsoft::WRL::ComPtr<ID2D1GeometrySink> tSink;
    if (tealBrush && SUCCEEDED(m_factory->CreatePathGeometry(&tGeo)) && SUCCEEDED(tGeo->Open(&tSink))) {
        tSink->BeginFigure(D2D1::Point2F(w * 0.62f, h * 0.14f), D2D1_FIGURE_BEGIN_HOLLOW);
        tSink->AddBezier(D2D1::BezierSegment(
            D2D1::Point2F(w * 0.75f, h * 0.04f),
            D2D1::Point2F(w * 0.88f, h * 0.06f),
            D2D1::Point2F(w * 0.96f, h * 0.10f)));
        tSink->EndFigure(D2D1_FIGURE_END_OPEN);
        tSink->Close();
        m_dc->DrawGeometry(tGeo.Get(), tealBrush.Get(), 14.0f, roundSS.Get());
    }

    m_dc->EndDraw();
    m_dc->SetDpi(dpiX, dpiY);
    m_dc->SetTarget(prevTarget.Get());
}

void CanvasEngine::SyncLayerMeta(std::vector<LayerMeta>& outMeta) const {
    outMeta.clear();
    for (const auto& l : m_layers) {
        outMeta.push_back({ l.name, l.visible, l.opacity });
    }
}

int CanvasEngine::AddLayer(const std::wstring& name) {
    if (m_layers.size() >= 12) return m_activeLayer;
    PushUndoSnapshot();
    LayerBuffer lb;
    lb.name = name;
    lb.visible = true;
    lb.opacity = 1.0f;
    lb.bitmap = CreateTargetBitmap(m_width, m_height, false);
    lb.baseBitmap = CreateTargetBitmap(m_width, m_height, false);
    if (!lb.bitmap || !lb.baseBitmap) return m_activeLayer;
    m_layers.push_back(std::move(lb));
    m_activeLayer = static_cast<int>(m_layers.size()) - 1;
    return m_activeLayer;
}

bool CanvasEngine::DeleteLayer(int index) {
    if (m_layers.size() <= 1 || index < 0 || index >= static_cast<int>(m_layers.size())) return false;
    PushUndoSnapshot();
    m_layers.erase(m_layers.begin() + index);
    m_objects.erase(
        std::remove_if(m_objects.begin(), m_objects.end(), [index](const CanvasObject& o) { return o.layerIndex == index; }),
        m_objects.end()
    );
    for (auto& o : m_objects) {
        if (o.layerIndex > index) --o.layerIndex;
    }
    m_activeLayer = std::clamp(m_activeLayer, 0, static_cast<int>(m_layers.size()) - 1);
    return true;
}

void CanvasEngine::SetLayerVisible(int index, bool visible) {
    if (index >= 0 && index < static_cast<int>(m_layers.size())) {
        m_layers[index].visible = visible;
    }
}

void CanvasEngine::SetLayerOpacity(int index, float opacity) {
    if (index >= 0 && index < static_cast<int>(m_layers.size())) {
        m_layers[index].opacity = std::clamp(opacity, 0.05f, 1.0f);
    }
}

void CanvasEngine::SetActiveLayerIndex(int index) {
    if (index >= 0 && index < static_cast<int>(m_layers.size())) {
        m_activeLayer = index;
    }
}

void CanvasEngine::BeginStroke(float x, float y, const AppState& state) {
    if (m_layers.empty() || !m_strokeScratch) return;
    PushUndoSnapshot();

    m_isStroking = true;
    m_lastX = x;
    m_lastY = y;
    m_lastDx = 1.0f;
    m_lastDy = 0.0f;
    m_strokeAccumOpacity = (state.activeTool == ToolKind::Eraser || state.padErasing) ? 1.0f : state.opacity;
    m_strokeErasing = (state.activeTool == ToolKind::Eraser) || state.padErasing;
    float pad = state.brushSize * 1.15f + 10.0f;
    m_strokeMinX = x - pad;
    m_strokeMinY = y - pad;
    m_strokeMaxX = x + pad;
    m_strokeMaxY = y + pad;

    Microsoft::WRL::ComPtr<ID2D1Image> prevTarget;
    m_dc->GetTarget(&prevTarget);
    float dpiX, dpiY;
    m_dc->GetDpi(&dpiX, &dpiY);

    if (!m_strokeErasing) {
        m_dc->SetTarget(m_strokeScratch.Get());
        m_dc->SetDpi(96.0f, 96.0f);
        m_dc->SetTransform(D2D1::Matrix3x2F::Identity());
        m_dc->BeginDraw();
        m_dc->Clear(D2D1::ColorF(0, 0, 0, 0));
        StampBrushDab(x, y, 1.0f, 0.0f, state, false);
        m_dc->EndDraw();
    } else {
        m_dc->SetTarget(m_layers[m_activeLayer].bitmap.Get());
        m_dc->SetDpi(96.0f, 96.0f);
        m_dc->SetTransform(D2D1::Matrix3x2F::Identity());
        m_dc->BeginDraw();
        StampBrushDab(x, y, 1.0f, 0.0f, state, true);
        m_dc->EndDraw();
    }

    m_dc->SetDpi(dpiX, dpiY);
    m_dc->SetTarget(prevTarget.Get());
}

void CanvasEngine::ContinueStroke(float x, float y, const AppState& state) {
    if (!m_isStroking || m_layers.empty() || !m_strokeScratch) return;

    float dx = x - m_lastX;
    float dy = y - m_lastY;
    float dist = std::sqrt(dx * dx + dy * dy);
    if (dist < 0.25f) return;

    float ux = dx / dist;
    float uy = dy / dist;
    m_lastDx = ux;
    m_lastDy = uy;

    float spacing = std::max(1.0f, state.brushSize * 0.14f);
    if (state.activeTool == ToolKind::Brush && state.activeBrush == BrushKind::Airbrush) {
        spacing = std::max(2.5f, state.brushSize * 0.22f);
    }
    int steps = std::max(1, static_cast<int>(std::ceil(dist / spacing)));

    Microsoft::WRL::ComPtr<ID2D1Image> prevTarget;
    m_dc->GetTarget(&prevTarget);
    float dpiX, dpiY;
    m_dc->GetDpi(&dpiX, &dpiY);

    ID2D1Bitmap1* dest = m_strokeErasing ? m_layers[m_activeLayer].bitmap.Get() : m_strokeScratch.Get();
    m_dc->SetTarget(dest);
    m_dc->SetDpi(96.0f, 96.0f);
    m_dc->SetTransform(D2D1::Matrix3x2F::Identity());
    m_dc->BeginDraw();

    for (int i = 1; i <= steps; ++i) {
        float t = static_cast<float>(i) / steps;
        StampBrushDab(m_lastX + dx * t, m_lastY + dy * t, ux, uy, state, m_strokeErasing);
    }
    ExpandStrokeBounds(x, y, state.brushSize * 1.15f + 10.0f);

    m_dc->EndDraw();
    m_dc->SetDpi(dpiX, dpiY);
    m_dc->SetTarget(prevTarget.Get());

    m_lastX = x;
    m_lastY = y;
}

void CanvasEngine::TickContinuousStroke(float /*dt*/, const AppState& state) {
    if (!m_isStroking || m_strokeErasing) return;
    if (state.activeTool != ToolKind::Brush || state.activeBrush != BrushKind::Airbrush) return;

    Microsoft::WRL::ComPtr<ID2D1Image> prevTarget;
    m_dc->GetTarget(&prevTarget);
    float dpiX, dpiY;
    m_dc->GetDpi(&dpiX, &dpiY);

    m_dc->SetTarget(m_strokeScratch.Get());
    m_dc->SetDpi(96.0f, 96.0f);
    m_dc->SetTransform(D2D1::Matrix3x2F::Identity());
    m_dc->BeginDraw();
    StampBrushDab(m_lastX, m_lastY, m_lastDx, m_lastDy, state, false);
    m_dc->EndDraw();
    ExpandStrokeBounds(m_lastX, m_lastY, state.brushSize * 1.25f + 10.0f);

    m_dc->SetDpi(dpiX, dpiY);
    m_dc->SetTarget(prevTarget.Get());
}

void CanvasEngine::EndStroke(const AppState& /*state*/) {
    if (!m_isStroking) return;
    m_isStroking = false;

    if (m_strokeErasing) {
        SyncLayerBaseFromBitmap(m_activeLayer);
        return;
    }

    if (!m_layers.empty() && m_strokeScratch) {
        int ix = std::clamp(static_cast<int>(std::floor(m_strokeMinX)), 0, m_width - 1);
        int iy = std::clamp(static_cast<int>(std::floor(m_strokeMinY)), 0, m_height - 1);
        int rx = std::clamp(static_cast<int>(std::ceil(m_strokeMaxX)), ix + 1, m_width);
        int ry = std::clamp(static_cast<int>(std::ceil(m_strokeMaxY)), iy + 1, m_height);
        int iw = rx - ix;
        int ih = ry - iy;
        if (iw >= 1 && ih >= 1) {
            auto objBmp = CreateTargetBitmap(iw, ih, false);
            if (objBmp) {
                D2D1_POINT_2U pt0{0, 0};
                D2D1_RECT_U srcR{static_cast<UINT32>(ix), static_cast<UINT32>(iy), static_cast<UINT32>(rx), static_cast<UINT32>(ry)};
                if (SUCCEEDED(objBmp->CopyFromBitmap(&pt0, m_strokeScratch.Get(), &srcR))) {
                    CanvasObject obj;
                    obj.id = m_nextObjectId++;
                    obj.layerIndex = m_activeLayer;
                    obj.kind = CanvasObjectKind::Stroke;
                    obj.bounds = RectF{static_cast<float>(ix), static_cast<float>(iy), static_cast<float>(iw), static_cast<float>(ih)};
                    obj.opacity = m_strokeAccumOpacity;
                    obj.bitmap = objBmp;
                    m_objects.push_back(std::move(obj));
                }
            }
        }

        Microsoft::WRL::ComPtr<ID2D1Image> prevTarget;
        m_dc->GetTarget(&prevTarget);
        float dpiX, dpiY;
        m_dc->GetDpi(&dpiX, &dpiY);

        m_dc->SetTarget(m_layers[m_activeLayer].bitmap.Get());
        m_dc->SetDpi(96.0f, 96.0f);
        m_dc->SetTransform(D2D1::Matrix3x2F::Identity());
        m_dc->BeginDraw();
        m_dc->DrawBitmap(
            m_strokeScratch.Get(),
            D2D1::RectF(0, 0, static_cast<float>(m_width), static_cast<float>(m_height)),
            m_strokeAccumOpacity,
            D2D1_BITMAP_INTERPOLATION_MODE_LINEAR
        );
        m_dc->EndDraw();

        m_dc->SetTarget(m_strokeScratch.Get());
        m_dc->BeginDraw();
        m_dc->Clear(D2D1::ColorF(0, 0, 0, 0));
        m_dc->EndDraw();

        m_dc->SetDpi(dpiX, dpiY);
        m_dc->SetTarget(prevTarget.Get());
    }
}

void CanvasEngine::StampBrushDab(float x, float y, float dx, float dy, const AppState& state, bool eraseDirect) {
    float r = std::max(0.6f, state.brushSize * 0.5f);
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brush;

    if (eraseDirect) {
        D2D1_PRIMITIVE_BLEND oldBlend = m_dc->GetPrimitiveBlend();
        m_dc->SetPrimitiveBlend(D2D1_PRIMITIVE_BLEND_COPY);
        m_dc->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0, 0), &brush);
        if (brush) {
            m_dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(x, y), r, r), brush.Get());
        }
        m_dc->SetPrimitiveBlend(oldBlend);
        return;
    }

    ColorF4 col = state.color1;
    if (state.activeTool == ToolKind::Pencil) {
        float pr = std::clamp(r * 0.45f, 0.7f, 6.0f);
        m_dc->CreateSolidColorBrush(col.ToD2D(1.0f), &brush);
        if (brush) m_dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(x, y), pr, pr), brush.Get());
        return;
    }

    switch (state.activeBrush) {
        case BrushKind::Acrylic: {
            m_dc->CreateSolidColorBrush(col.ToD2D(0.95f), &brush);
            if (brush) m_dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(x, y), r, r), brush.Get());
            break;
        }
        case BrushKind::Calligraphy: {
            m_dc->CreateSolidColorBrush(col.ToD2D(1.0f), &brush);
            if (brush) {
                D2D1_MATRIX_3X2_F oldTx;
                m_dc->GetTransform(&oldTx);
                m_dc->SetTransform(D2D1::Matrix3x2F::Rotation(-38.0f, D2D1::Point2F(x, y)) * oldTx);
                m_dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(x, y), r * 1.15f, std::max(0.8f, r * 0.28f)), brush.Get());
                m_dc->SetTransform(oldTx);
            }
            break;
        }
        case BrushKind::Oil: {
            float nx = -dy;
            float ny = dx;
            const int bristles = 7;
            m_dc->CreateSolidColorBrush(col.ToD2D(0.68f), &brush);
            if (brush) {
                for (int i = 0; i < bristles; ++i) {
                    float f = (i / static_cast<float>(bristles - 1)) * 2.0f - 1.0f;
                    float jx = (NextRand01() - 0.5f) * r * 0.14f;
                    float jy = (NextRand01() - 0.5f) * r * 0.14f;
                    float br = std::max(0.8f, r * (0.34f - std::fabs(f) * 0.12f));
                    m_dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(x + nx * f * r * 0.72f + jx, y + ny * f * r * 0.72f + jy), br, br), brush.Get());
                }
            }
            break;
        }
        case BrushKind::Airbrush: {
            int count = std::max(10, static_cast<int>(state.brushSize * 1.1f));
            m_dc->CreateSolidColorBrush(col.ToD2D(0.45f), &brush);
            if (brush) {
                float sprayR = r * 1.35f;
                for (int i = 0; i < count; ++i) {
                    float a = NextRand01() * 6.2831853f;
                    float rad = sprayR * std::pow(NextRand01(), 0.7f);
                    float dotR = std::max(0.55f, 0.7f + NextRand01() * 1.1f);
                    m_dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(x + std::cos(a) * rad, y + std::sin(a) * rad), dotR, dotR), brush.Get());
                }
            }
            break;
        }
        case BrushKind::NaturalPencil: {
            int grains = std::max(4, static_cast<int>(r * 0.9f));
            m_dc->CreateSolidColorBrush(col.ToD2D(0.55f), &brush);
            if (brush) {
                for (int i = 0; i < grains; ++i) {
                    float ox = (NextRand01() - 0.5f) * r * 1.1f;
                    float oy = (NextRand01() - 0.5f) * r * 1.1f;
                    float gr = std::max(0.55f, r * 0.25f);
                    m_dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(x + ox, y + oy), gr, gr), brush.Get());
                }
            }
            break;
        }
        case BrushKind::Watercolor: {
            Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> wash;
            m_dc->CreateSolidColorBrush(col.ToD2D(0.20f), &wash);
            if (wash) {
                m_dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(x, y), r * 1.15f, r * 1.15f), wash.Get());
                wash->SetOpacity(0.14f);
                m_dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(x + (NextRand01() - 0.5f) * r * 0.25f, y + (NextRand01() - 0.5f) * r * 0.25f), r * 0.85f, r * 0.85f), wash.Get());
                wash->SetOpacity(0.28f);
                m_dc->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(x, y), r * 1.1f, r * 1.1f), wash.Get(), std::max(0.8f, r * 0.1f));
            }
            break;
        }
    }
}

void CanvasEngine::DrawPathPolygon(
    ID2D1DeviceContext* dc, const std::vector<D2D1_POINT_2F>& pts, bool closed,
    ID2D1Brush* strokeB, ID2D1Brush* fillB, float thickness, ID2D1StrokeStyle* ss) {
    if (pts.size() < 2) return;
    Microsoft::WRL::ComPtr<ID2D1PathGeometry> geo;
    Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
    if (FAILED(m_factory->CreatePathGeometry(&geo)) || FAILED(geo->Open(&sink))) return;
    sink->BeginFigure(pts[0], fillB ? D2D1_FIGURE_BEGIN_FILLED : D2D1_FIGURE_BEGIN_HOLLOW);
    sink->AddLines(pts.data() + 1, static_cast<UINT32>(pts.size() - 1));
    sink->EndFigure(closed ? D2D1_FIGURE_END_CLOSED : D2D1_FIGURE_END_OPEN);
    sink->Close();
    if (fillB && closed) dc->FillGeometry(geo.Get(), fillB);
    if (strokeB && thickness > 0.0f) dc->DrawGeometry(geo.Get(), strokeB, thickness, ss);
}

void CanvasEngine::RenderShapeOnDC(
    ID2D1DeviceContext* dc,
    ShapeKind kind,
    float x0, float y0, float x1, float y1,
    const ColorF4& strokeCol,
    const ColorF4& fillCol,
    ShapeOutlineStyle outline,
    ShapeFillStyle fill,
    float thickness,
    float opacity,
    const std::vector<CanvasPoint>* polygonPts,
    const CanvasPoint* curveCtrl
) {
    if (!dc || !m_factory) return;

    float minX = std::min(x0, x1);
    float minY = std::min(y0, y1);
    float maxX = std::max(x0, x1);
    float maxY = std::max(y0, y1);
    float w = std::max(1.0f, maxX - minX);
    float h = std::max(1.0f, maxY - minY);
    float cx = (minX + maxX) * 0.5f;
    float cy = (minY + maxY) * 0.5f;
    float rx = w * 0.5f;
    float ry = h * 0.5f;

    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> strokeBrush;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> fillBrush;

    if (outline != ShapeOutlineStyle::None) {
        float sa = (outline == ShapeOutlineStyle::Marker) ? 0.65f : ((outline == ShapeOutlineStyle::NaturalPencil) ? 0.78f : 1.0f);
        dc->CreateSolidColorBrush(strokeCol.ToD2D(sa * opacity), &strokeBrush);
    }
    if (fill != ShapeFillStyle::None) {
        float fa = (fill == ShapeFillStyle::Translucent) ? 0.48f : 1.0f;
        dc->CreateSolidColorBrush(fillCol.ToD2D(fa * opacity), &fillBrush);
    }

    Microsoft::WRL::ComPtr<ID2D1StrokeStyle> ss;
    D2D1_STROKE_STYLE_PROPERTIES sp = D2D1::StrokeStyleProperties(
        D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
        D2D1_LINE_JOIN_ROUND, 4.0f,
        (outline == ShapeOutlineStyle::NaturalPencil) ? D2D1_DASH_STYLE_DOT : D2D1_DASH_STYLE_SOLID,
        0.0f
    );
    m_factory->CreateStrokeStyle(&sp, nullptr, 0, &ss);

    float sw = std::max(1.0f, thickness);
    std::vector<D2D1_POINT_2F> pts;

    switch (kind) {
        case ShapeKind::Line:
            if (strokeBrush) dc->DrawLine(D2D1::Point2F(x0, y0), D2D1::Point2F(x1, y1), strokeBrush.Get(), sw, ss.Get());
            break;
        case ShapeKind::Curve: {
            Microsoft::WRL::ComPtr<ID2D1PathGeometry> geo;
            Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
            if (SUCCEEDED(m_factory->CreatePathGeometry(&geo)) && SUCCEEDED(geo->Open(&sink))) {
                D2D1_POINT_2F p1 = curveCtrl ? D2D1::Point2F(curveCtrl->x, curveCtrl->y) : D2D1::Point2F(cx - (y1 - y0) * 0.25f, cy + (x1 - x0) * 0.25f);
                sink->BeginFigure(D2D1::Point2F(x0, y0), D2D1_FIGURE_BEGIN_HOLLOW);
                sink->AddQuadraticBezier(D2D1::QuadraticBezierSegment(p1, D2D1::Point2F(x1, y1)));
                sink->EndFigure(D2D1_FIGURE_END_OPEN);
                sink->Close();
                if (strokeBrush) dc->DrawGeometry(geo.Get(), strokeBrush.Get(), sw, ss.Get());
            }
            break;
        }
        case ShapeKind::Oval: {
            D2D1_ELLIPSE el = D2D1::Ellipse(D2D1::Point2F(cx, cy), rx, ry);
            if (fillBrush) dc->FillEllipse(el, fillBrush.Get());
            if (strokeBrush) dc->DrawEllipse(el, strokeBrush.Get(), sw, ss.Get());
            break;
        }
        case ShapeKind::Rectangle: {
            D2D1_RECT_F r = D2D1::RectF(minX, minY, maxX, maxY);
            if (fillBrush) dc->FillRectangle(r, fillBrush.Get());
            if (strokeBrush) dc->DrawRectangle(r, strokeBrush.Get(), sw, ss.Get());
            break;
        }
        case ShapeKind::RoundedRect: {
            float cr = std::min(16.0f, std::min(w, h) * 0.22f);
            D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(D2D1::RectF(minX, minY, maxX, maxY), cr, cr);
            if (fillBrush) dc->FillRoundedRectangle(rr, fillBrush.Get());
            if (strokeBrush) dc->DrawRoundedRectangle(rr, strokeBrush.Get(), sw, ss.Get());
            break;
        }
        case ShapeKind::Polygon: {
            if (polygonPts && polygonPts->size() >= 2) {
                for (const auto& cp : *polygonPts) pts.push_back(D2D1::Point2F(cp.x, cp.y));
                DrawPathPolygon(dc, pts, pts.size() >= 3, strokeBrush.Get(), fillBrush.Get(), sw, ss.Get());
            } else {
                pts = {
                    {minX + w * 0.15f, minY}, {maxX, minY},
                    {maxX - w * 0.22f, cy}, {maxX, maxY}, {minX, maxY}
                };
                DrawPathPolygon(dc, pts, true, strokeBrush.Get(), fillBrush.Get(), sw, ss.Get());
            }
            break;
        }
        case ShapeKind::Triangle:
            pts = { {cx, minY}, {maxX, maxY}, {minX, maxY} };
            DrawPathPolygon(dc, pts, true, strokeBrush.Get(), fillBrush.Get(), sw, ss.Get());
            break;
        case ShapeKind::RightTriangle:
            pts = { {minX, minY}, {maxX, maxY}, {minX, maxY} };
            DrawPathPolygon(dc, pts, true, strokeBrush.Get(), fillBrush.Get(), sw, ss.Get());
            break;
        case ShapeKind::Diamond:
            pts = { {cx, minY}, {maxX, cy}, {cx, maxY}, {minX, cy} };
            DrawPathPolygon(dc, pts, true, strokeBrush.Get(), fillBrush.Get(), sw, ss.Get());
            break;
        case ShapeKind::Pentagon:
            BuildRegPoly(pts, cx, cy, rx, ry, 5, -3.14159265f * 0.5f);
            DrawPathPolygon(dc, pts, true, strokeBrush.Get(), fillBrush.Get(), sw, ss.Get());
            break;
        case ShapeKind::Hexagon:
            BuildRegPoly(pts, cx, cy, rx, ry, 6, -3.14159265f * 0.5f);
            DrawPathPolygon(dc, pts, true, strokeBrush.Get(), fillBrush.Get(), sw, ss.Get());
            break;
        case ShapeKind::ArrowRight:
            pts = { {minX, minY + h * 0.25f}, {minX + w * 0.55f, minY + h * 0.25f}, {minX + w * 0.55f, minY}, {maxX, cy}, {minX + w * 0.55f, maxY}, {minX + w * 0.55f, minY + h * 0.75f}, {minX, minY + h * 0.75f} };
            DrawPathPolygon(dc, pts, true, strokeBrush.Get(), fillBrush.Get(), sw, ss.Get());
            break;
        case ShapeKind::ArrowLeft:
            pts = { {maxX, minY + h * 0.25f}, {minX + w * 0.45f, minY + h * 0.25f}, {minX + w * 0.45f, minY}, {minX, cy}, {minX + w * 0.45f, maxY}, {minX + w * 0.45f, minY + h * 0.75f}, {maxX, minY + h * 0.75f} };
            DrawPathPolygon(dc, pts, true, strokeBrush.Get(), fillBrush.Get(), sw, ss.Get());
            break;
        case ShapeKind::ArrowUp:
            pts = { {minX + w * 0.25f, maxY}, {minX + w * 0.25f, minY + h * 0.45f}, {minX, minY + h * 0.45f}, {cx, minY}, {maxX, minY + h * 0.45f}, {minX + w * 0.75f, minY + h * 0.45f}, {minX + w * 0.75f, maxY} };
            DrawPathPolygon(dc, pts, true, strokeBrush.Get(), fillBrush.Get(), sw, ss.Get());
            break;
        case ShapeKind::ArrowDown:
            pts = { {minX + w * 0.25f, minY}, {minX + w * 0.25f, minY + h * 0.55f}, {minX, minY + h * 0.55f}, {cx, maxY}, {maxX, minY + h * 0.55f}, {minX + w * 0.75f, minY + h * 0.55f}, {minX + w * 0.75f, minY} };
            DrawPathPolygon(dc, pts, true, strokeBrush.Get(), fillBrush.Get(), sw, ss.Get());
            break;
        case ShapeKind::Star4:
            BuildStar(pts, cx, cy, rx, ry, 4, 0.36f);
            DrawPathPolygon(dc, pts, true, strokeBrush.Get(), fillBrush.Get(), sw, ss.Get());
            break;
        case ShapeKind::Star5:
            BuildStar(pts, cx, cy, rx, ry, 5, 0.40f);
            DrawPathPolygon(dc, pts, true, strokeBrush.Get(), fillBrush.Get(), sw, ss.Get());
            break;
        case ShapeKind::Star6:
            BuildStar(pts, cx, cy, rx, ry, 6, 0.50f);
            DrawPathPolygon(dc, pts, true, strokeBrush.Get(), fillBrush.Get(), sw, ss.Get());
            break;
        case ShapeKind::CalloutRounded:
            pts = {
                {minX, minY}, {maxX, minY},
                {maxX, minY + h * 0.72f}, {minX + w * 0.45f, minY + h * 0.72f},
                {minX + w * 0.22f, maxY}, {minX + w * 0.26f, minY + h * 0.72f},
                {minX, minY + h * 0.72f}
            };
            DrawPathPolygon(dc, pts, true, strokeBrush.Get(), fillBrush.Get(), sw, ss.Get());
            break;
        case ShapeKind::CalloutOval: {
            D2D1_ELLIPSE el = D2D1::Ellipse(D2D1::Point2F(cx, minY + h * 0.4f), rx, h * 0.38f);
            if (fillBrush) dc->FillEllipse(el, fillBrush.Get());
            if (strokeBrush) dc->DrawEllipse(el, strokeBrush.Get(), sw, ss.Get());
            pts = { {minX + w * 0.32f, minY + h * 0.74f}, {minX + w * 0.20f, maxY}, {minX + w * 0.46f, minY + h * 0.78f} };
            DrawPathPolygon(dc, pts, true, strokeBrush.Get(), fillBrush.Get(), sw, ss.Get());
            break;
        }
        case ShapeKind::CalloutCloud: {
            D2D1_ELLIPSE c1 = D2D1::Ellipse(D2D1::Point2F(minX + w * 0.30f, minY + h * 0.45f), w * 0.28f, h * 0.28f);
            D2D1_ELLIPSE c2 = D2D1::Ellipse(D2D1::Point2F(minX + w * 0.68f, minY + h * 0.45f), w * 0.28f, h * 0.28f);
            D2D1_ELLIPSE c3 = D2D1::Ellipse(D2D1::Point2F(cx, minY + h * 0.30f), w * 0.30f, h * 0.28f);
            D2D1_ELLIPSE c4 = D2D1::Ellipse(D2D1::Point2F(cx, minY + h * 0.56f), w * 0.32f, h * 0.24f);
            D2D1_ELLIPSE t1 = D2D1::Ellipse(D2D1::Point2F(minX + w * 0.24f, maxY - h * 0.14f), w * 0.08f, h * 0.08f);
            D2D1_ELLIPSE t2 = D2D1::Ellipse(D2D1::Point2F(minX + w * 0.14f, maxY - h * 0.04f), w * 0.05f, h * 0.05f);
            if (strokeBrush) {
                dc->DrawEllipse(c1, strokeBrush.Get(), sw);
                dc->DrawEllipse(c2, strokeBrush.Get(), sw);
                dc->DrawEllipse(c3, strokeBrush.Get(), sw);
                dc->DrawEllipse(c4, strokeBrush.Get(), sw);
                dc->DrawEllipse(t1, strokeBrush.Get(), sw);
                dc->DrawEllipse(t2, strokeBrush.Get(), sw);
            }
            if (fillBrush) {
                dc->FillEllipse(c1, fillBrush.Get());
                dc->FillEllipse(c2, fillBrush.Get());
                dc->FillEllipse(c3, fillBrush.Get());
                dc->FillEllipse(c4, fillBrush.Get());
                dc->FillEllipse(t1, fillBrush.Get());
                dc->FillEllipse(t2, fillBrush.Get());
            }
            break;
        }
        default:
            break;
    }
}

void CanvasEngine::CommitShape(
    ShapeKind kind, float x0, float y0, float x1, float y1,
    const AppState& state, const std::vector<CanvasPoint>* polygonPts, const CanvasPoint* curveCtrl) {
    if (m_layers.empty() || !m_strokeScratch) return;
    PushUndoSnapshot();

    float minX = std::min(x0, x1);
    float minY = std::min(y0, y1);
    float maxX = std::max(x0, x1);
    float maxY = std::max(y0, y1);
    if (polygonPts) {
        for (const auto& p : *polygonPts) {
            minX = std::min(minX, p.x);
            minY = std::min(minY, p.y);
            maxX = std::max(maxX, p.x);
            maxY = std::max(maxY, p.y);
        }
    }
    if (curveCtrl) {
        minX = std::min(minX, curveCtrl->x);
        minY = std::min(minY, curveCtrl->y);
        maxX = std::max(maxX, curveCtrl->x);
        maxY = std::max(maxY, curveCtrl->y);
    }
    float pad = state.shapeThickness + 12.0f;
    int ix = std::clamp(static_cast<int>(std::floor(minX - pad)), 0, m_width - 1);
    int iy = std::clamp(static_cast<int>(std::floor(minY - pad)), 0, m_height - 1);
    int rx = std::clamp(static_cast<int>(std::ceil(maxX + pad)), ix + 1, m_width);
    int ry = std::clamp(static_cast<int>(std::ceil(maxY + pad)), iy + 1, m_height);
    int iw = rx - ix;
    int ih = ry - iy;

    Microsoft::WRL::ComPtr<ID2D1Image> prevTarget;
    m_dc->GetTarget(&prevTarget);
    float dpiX, dpiY;
    m_dc->GetDpi(&dpiX, &dpiY);

    m_dc->SetTarget(m_strokeScratch.Get());
    m_dc->SetDpi(96.0f, 96.0f);
    m_dc->SetTransform(D2D1::Matrix3x2F::Identity());
    m_dc->BeginDraw();
    m_dc->Clear(D2D1::ColorF(0, 0, 0, 0));
    RenderShapeOnDC(
        m_dc, kind, x0, y0, x1, y1,
        state.color1, state.color2,
        state.shapeOutline, state.shapeFill, state.shapeThickness, state.opacity,
        polygonPts, curveCtrl
    );
    m_dc->EndDraw();

    if (iw >= 1 && ih >= 1) {
        auto objBmp = CreateTargetBitmap(iw, ih, false);
        if (objBmp) {
            D2D1_POINT_2U pt0{0, 0};
            D2D1_RECT_U srcR{static_cast<UINT32>(ix), static_cast<UINT32>(iy), static_cast<UINT32>(rx), static_cast<UINT32>(ry)};
            if (SUCCEEDED(objBmp->CopyFromBitmap(&pt0, m_strokeScratch.Get(), &srcR))) {
                CanvasObject obj;
                obj.id = m_nextObjectId++;
                obj.layerIndex = m_activeLayer;
                obj.kind = CanvasObjectKind::Shape;
                obj.bounds = RectF{static_cast<float>(ix), static_cast<float>(iy), static_cast<float>(iw), static_cast<float>(ih)};
                obj.opacity = 1.0f;
                obj.bitmap = objBmp;
                m_objects.push_back(std::move(obj));
            }
        }
    }

    m_dc->SetTarget(m_layers[m_activeLayer].bitmap.Get());
    m_dc->BeginDraw();
    m_dc->DrawBitmap(m_strokeScratch.Get(), D2D1::RectF(0, 0, static_cast<float>(m_width), static_cast<float>(m_height)));
    m_dc->EndDraw();

    m_dc->SetTarget(m_strokeScratch.Get());
    m_dc->BeginDraw();
    m_dc->Clear(D2D1::ColorF(0, 0, 0, 0));
    m_dc->EndDraw();

    m_dc->SetDpi(dpiX, dpiY);
    m_dc->SetTarget(prevTarget.Get());
}

bool CanvasEngine::FloodFill(int startX, int startY, const ColorF4& fillColor, int tolerance) {
    if (m_layers.empty() || startX < 0 || startY < 0 || startX >= m_width || startY >= m_height) return false;
    std::vector<uint8_t> pixels;
    if (!ReadBitmapBytes(m_layers[m_activeLayer].bitmap.Get(), pixels)) return false;

    auto idxAt = [&](int x, int y) { return (static_cast<size_t>(y) * m_width + x) * 4; };
    size_t seedIdx = idxAt(startX, startY);
    uint8_t targetB = pixels[seedIdx + 0];
    uint8_t targetG = pixels[seedIdx + 1];
    uint8_t targetR = pixels[seedIdx + 2];
    uint8_t targetA = pixels[seedIdx + 3];

    uint32_t newBGRA = fillColor.ToBGRA8(1.0f);
    uint8_t nb = static_cast<uint8_t>(newBGRA & 0xFF);
    uint8_t ng = static_cast<uint8_t>((newBGRA >> 8) & 0xFF);
    uint8_t nr = static_cast<uint8_t>((newBGRA >> 16) & 0xFF);
    uint8_t na = static_cast<uint8_t>((newBGRA >> 24) & 0xFF);

    // Premultiply replacement color
    nb = static_cast<uint8_t>((nb * na) / 255);
    ng = static_cast<uint8_t>((ng * na) / 255);
    nr = static_cast<uint8_t>((nr * na) / 255);

    if (std::abs(nb - targetB) <= 2 && std::abs(ng - targetG) <= 2 &&
        std::abs(nr - targetR) <= 2 && std::abs(na - targetA) <= 2) {
        return false;
    }

    auto matches = [&](size_t idx) -> bool {
        return std::abs(static_cast<int>(pixels[idx + 0]) - targetB) <= tolerance &&
               std::abs(static_cast<int>(pixels[idx + 1]) - targetG) <= tolerance &&
               std::abs(static_cast<int>(pixels[idx + 2]) - targetR) <= tolerance &&
               std::abs(static_cast<int>(pixels[idx + 3]) - targetA) <= tolerance;
    };

    PushUndoSnapshot();

    std::vector<uint8_t> visited(static_cast<size_t>(m_width) * m_height, 0);
    std::stack<std::pair<int, int>> st;
    st.push({ startX, startY });

    while (!st.empty()) {
        auto [x, y] = st.top();
        st.pop();
        if (x < 0 || x >= m_width || y < 0 || y >= m_height) continue;

        int lx = x;
        while (lx >= 0 && !visited[static_cast<size_t>(y) * m_width + lx] && matches(idxAt(lx, y))) {
            --lx;
        }
        ++lx;

        int rx = x;
        while (rx < m_width && !visited[static_cast<size_t>(y) * m_width + rx] && matches(idxAt(rx, y))) {
            ++rx;
        }
        --rx;

        bool aboveAdded = false;
        bool belowAdded = false;
        for (int cx = lx; cx <= rx; ++cx) {
            size_t vi = static_cast<size_t>(y) * m_width + cx;
            visited[vi] = 1;
            size_t pi = vi * 4;
            pixels[pi + 0] = nb;
            pixels[pi + 1] = ng;
            pixels[pi + 2] = nr;
            pixels[pi + 3] = na;

            if (y > 0) {
                size_t avi = static_cast<size_t>(y - 1) * m_width + cx;
                bool ok = !visited[avi] && matches(avi * 4);
                if (!aboveAdded && ok) { st.push({ cx, y - 1 }); aboveAdded = true; }
                else if (aboveAdded && !ok) aboveAdded = false;
            }
            if (y + 1 < m_height) {
                size_t bvi = static_cast<size_t>(y + 1) * m_width + cx;
                bool ok = !visited[bvi] && matches(bvi * 4);
                if (!belowAdded && ok) { st.push({ cx, y + 1 }); belowAdded = true; }
                else if (belowAdded && !ok) belowAdded = false;
            }
        }
    }

    return WriteBitmapBytes(m_layers[m_activeLayer].bitmap.Get(), pixels);
}

ColorF4 CanvasEngine::PickCompositeColor(int x, int y) {
    if (x < 0 || y < 0 || x >= m_width || y >= m_height) return ColorF4::FromHex(0xFFFFFF);
    float r = 1.0f, g = 1.0f, b = 1.0f;
    std::vector<uint8_t> buf;
    for (const auto& l : m_layers) {
        if (!l.visible || !l.bitmap) continue;
        if (!ReadBitmapBytes(l.bitmap.Get(), buf)) continue;
        size_t idx = (static_cast<size_t>(y) * m_width + x) * 4;
        float srcA = (buf[idx + 3] / 255.0f) * l.opacity;
        float srcB = buf[idx + 0] / 255.0f;
        float srcG = buf[idx + 1] / 255.0f;
        float srcR = buf[idx + 2] / 255.0f;
        // Premultiplied Over composition over white paper
        r = srcR * l.opacity + r * (1.0f - srcA);
        g = srcG * l.opacity + g * (1.0f - srcA);
        b = srcB * l.opacity + b * (1.0f - srcA);
    }
    return { std::clamp(r, 0.0f, 1.0f), std::clamp(g, 0.0f, 1.0f), std::clamp(b, 0.0f, 1.0f), 1.0f };
}

void CanvasEngine::StampText(float x, float y, const std::wstring& text, IDWriteTextFormat* fmt, const ColorF4& color) {
    if (text.empty() || !fmt || m_layers.empty() || !m_strokeScratch) return;
    PushUndoSnapshot();

    Microsoft::WRL::ComPtr<ID2D1Image> prevTarget;
    m_dc->GetTarget(&prevTarget);
    float dpiX, dpiY;
    m_dc->GetDpi(&dpiX, &dpiY);

    m_dc->SetTarget(m_strokeScratch.Get());
    m_dc->SetDpi(96.0f, 96.0f);
    m_dc->SetTransform(D2D1::Matrix3x2F::Identity());
    m_dc->BeginDraw();
    m_dc->Clear(D2D1::ColorF(0, 0, 0, 0));
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brush;
    m_dc->CreateSolidColorBrush(color.ToD2D(1.0f), &brush);
    if (brush) {
        m_dc->DrawTextW(text.c_str(), static_cast<UINT32>(text.size()), fmt, D2D1::RectF(x, y, static_cast<float>(m_width), static_cast<float>(m_height)), brush.Get());
    }
    m_dc->EndDraw();

    int ix = std::clamp(static_cast<int>(std::floor(x)) - 4, 0, m_width - 1);
    int iy = std::clamp(static_cast<int>(std::floor(y)) - 4, 0, m_height - 1);
    float estW = std::max(240.0f, static_cast<float>(text.size()) * 28.0f + 48.0f);
    float estH = 140.0f;
    int rx = std::clamp(static_cast<int>(std::ceil(x + estW)), ix + 1, m_width);
    int ry = std::clamp(static_cast<int>(std::ceil(y + estH)), iy + 1, m_height);
    int iw = rx - ix;
    int ih = ry - iy;
    if (iw >= 1 && ih >= 1) {
        auto objBmp = CreateTargetBitmap(iw, ih, false);
        if (objBmp) {
            D2D1_POINT_2U pt0{0, 0};
            D2D1_RECT_U srcR{static_cast<UINT32>(ix), static_cast<UINT32>(iy), static_cast<UINT32>(rx), static_cast<UINT32>(ry)};
            if (SUCCEEDED(objBmp->CopyFromBitmap(&pt0, m_strokeScratch.Get(), &srcR))) {
                CanvasObject obj;
                obj.id = m_nextObjectId++;
                obj.layerIndex = m_activeLayer;
                obj.kind = CanvasObjectKind::Text;
                obj.bounds = RectF{static_cast<float>(ix), static_cast<float>(iy), static_cast<float>(iw), static_cast<float>(ih)};
                obj.opacity = 1.0f;
                obj.bitmap = objBmp;
                m_objects.push_back(std::move(obj));
            }
        }
    }

    m_dc->SetTarget(m_layers[m_activeLayer].bitmap.Get());
    m_dc->BeginDraw();
    m_dc->DrawBitmap(m_strokeScratch.Get(), D2D1::RectF(0, 0, static_cast<float>(m_width), static_cast<float>(m_height)));
    m_dc->EndDraw();

    m_dc->SetTarget(m_strokeScratch.Get());
    m_dc->BeginDraw();
    m_dc->Clear(D2D1::ColorF(0, 0, 0, 0));
    m_dc->EndDraw();

    m_dc->SetDpi(dpiX, dpiY);
    m_dc->SetTarget(prevTarget.Get());
}

void CanvasEngine::CommitFloatingSelection(SelectionRect& sel) {
    if (!sel.floatingBitmap || m_layers.empty()) {
        sel.floatingBitmap.Reset();
        sel.liftedKind = 0;
        return;
    }
    PushUndoSnapshot();

    int ix = std::clamp(static_cast<int>(std::round(sel.x)), 0, m_width - 1);
    int iy = std::clamp(static_cast<int>(std::round(sel.y)), 0, m_height - 1);
    int iw = std::clamp(static_cast<int>(std::round(sel.w)), 1, m_width - ix);
    int ih = std::clamp(static_cast<int>(std::round(sel.h)), 1, m_height - iy);

    Microsoft::WRL::ComPtr<ID2D1Image> prevTarget;
    m_dc->GetTarget(&prevTarget);
    float dpiX, dpiY;
    m_dc->GetDpi(&dpiX, &dpiY);

    auto objBmp = CreateTargetBitmap(iw, ih, false);
    if (objBmp) {
        m_dc->SetTarget(objBmp.Get());
        m_dc->SetDpi(96.0f, 96.0f);
        m_dc->SetTransform(D2D1::Matrix3x2F::Identity());
        m_dc->BeginDraw();
        m_dc->DrawBitmap(sel.floatingBitmap.Get(), D2D1::RectF(0, 0, static_cast<float>(iw), static_cast<float>(ih)));
        m_dc->EndDraw();

        CanvasObject obj;
        obj.id = m_nextObjectId++;
        obj.layerIndex = m_activeLayer;
        obj.kind = (sel.liftedKind == 1) ? CanvasObjectKind::Image : CanvasObjectKind::Stroke;
        obj.bounds = RectF{static_cast<float>(ix), static_cast<float>(iy), static_cast<float>(iw), static_cast<float>(ih)};
        obj.opacity = 1.0f;
        obj.bitmap = objBmp;
        m_objects.push_back(std::move(obj));
    }

    m_dc->SetTarget(m_layers[m_activeLayer].bitmap.Get());
    m_dc->SetDpi(96.0f, 96.0f);
    m_dc->SetTransform(D2D1::Matrix3x2F::Identity());
    m_dc->BeginDraw();
    m_dc->DrawBitmap(sel.floatingBitmap.Get(), D2D1::RectF(sel.x, sel.y, sel.x + sel.w, sel.y + sel.h));
    m_dc->EndDraw();

    m_dc->SetDpi(dpiX, dpiY);
    m_dc->SetTarget(prevTarget.Get());
    sel.floatingBitmap.Reset();
    sel.liftedKind = 0;
}

void CanvasEngine::LiftSelection(SelectionRect& sel) {
    if (!sel.active || sel.w < 2.0f || sel.h < 2.0f || m_layers.empty() || sel.floatingBitmap) return;
    int sx = std::clamp(static_cast<int>(std::round(sel.x)), 0, m_width - 1);
    int sy = std::clamp(static_cast<int>(std::round(sel.y)), 0, m_height - 1);
    int sw = std::clamp(static_cast<int>(std::round(sel.w)), 1, m_width - sx);
    int sh = std::clamp(static_cast<int>(std::round(sel.h)), 1, m_height - sy);

    auto cutBmp = CreateTargetBitmap(sw, sh, false);
    if (!cutBmp) return;

    D2D1_POINT_2U dstPt{0, 0};
    D2D1_RECT_U srcRect{static_cast<UINT32>(sx), static_cast<UINT32>(sy), static_cast<UINT32>(sx + sw), static_cast<UINT32>(sy + sh)};
    cutBmp->CopyFromBitmap(&dstPt, m_layers[m_activeLayer].bitmap.Get(), &srcRect);
    DeleteSelectionArea(sel);
    sel.floatingBitmap = cutBmp;
}

void CanvasEngine::DeleteSelectionArea(const SelectionRect& sel) {
    if (!sel.active || m_layers.empty()) return;
    PushUndoSnapshot();

    Microsoft::WRL::ComPtr<ID2D1Image> prevTarget;
    m_dc->GetTarget(&prevTarget);
    float dpiX, dpiY;
    m_dc->GetDpi(&dpiX, &dpiY);

    m_dc->SetTarget(m_layers[m_activeLayer].bitmap.Get());
    m_dc->SetDpi(96.0f, 96.0f);
    m_dc->SetTransform(D2D1::Matrix3x2F::Identity());
    m_dc->BeginDraw();
    m_dc->PushAxisAlignedClip(D2D1::RectF(sel.x, sel.y, sel.x + sel.w, sel.y + sel.h), D2D1_ANTIALIAS_MODE_ALIASED);
    m_dc->Clear(D2D1::ColorF(0, 0, 0, 0));
    m_dc->PopAxisAlignedClip();
    m_dc->EndDraw();

    m_dc->SetDpi(dpiX, dpiY);
    m_dc->SetTarget(prevTarget.Get());
    SyncLayerBaseFromBitmap(m_activeLayer);
}

bool CanvasEngine::CropToSelection(SelectionRect& sel) {
    if (!sel.active || sel.w < 16.0f || sel.h < 16.0f) return false;
    CommitFloatingSelection(sel);
    PushUndoSnapshot();

    int cx = std::clamp(static_cast<int>(std::round(sel.x)), 0, m_width - 16);
    int cy = std::clamp(static_cast<int>(std::round(sel.y)), 0, m_height - 16);
    int cw = std::clamp(static_cast<int>(std::round(sel.w)), 16, m_width - cx);
    int ch = std::clamp(static_cast<int>(std::round(sel.h)), 16, m_height - cy);

    for (auto& l : m_layers) {
        auto next = CreateTargetBitmap(cw, ch, false);
        D2D1_POINT_2U origin{0, 0};
        D2D1_RECT_U r{static_cast<UINT32>(cx), static_cast<UINT32>(cy), static_cast<UINT32>(cx + cw), static_cast<UINT32>(cy + ch)};
        next->CopyFromBitmap(&origin, l.bitmap.Get(), &r);
        l.bitmap = next;
    }
    m_width = cw;
    m_height = ch;
    m_strokeScratch = CreateTargetBitmap(cw, ch, false);
    m_staging = CreateStagingBitmap(cw, ch);
    m_objects.clear();
    m_hiddenObjectIds.clear();
    for (int i = 0; i < static_cast<int>(m_layers.size()); ++i) {
        SyncLayerBaseFromBitmap(i);
    }
    sel.active = false;
    return true;
}

void CanvasEngine::RotateDocument(int degreesCW) {
    if (m_layers.empty()) return;
    PushUndoSnapshot();
    int nw = (degreesCW == 90 || degreesCW == 270) ? m_height : m_width;
    int nh = (degreesCW == 90 || degreesCW == 270) ? m_width : m_height;

    Microsoft::WRL::ComPtr<ID2D1Image> prevTarget;
    m_dc->GetTarget(&prevTarget);
    float dpiX, dpiY;
    m_dc->GetDpi(&dpiX, &dpiY);

    for (auto& l : m_layers) {
        auto next = CreateTargetBitmap(nw, nh, false);
        m_dc->SetTarget(next.Get());
        m_dc->SetDpi(96.0f, 96.0f);
        m_dc->BeginDraw();
        m_dc->Clear(D2D1::ColorF(0, 0, 0, 0));
        D2D1_MATRIX_3X2_F tx = D2D1::Matrix3x2F::Identity();
        if (degreesCW == 90) {
            tx = D2D1::Matrix3x2F::Translation(-m_width * 0.5f, -m_height * 0.5f) *
                 D2D1::Matrix3x2F::Rotation(90.0f) *
                 D2D1::Matrix3x2F::Translation(nw * 0.5f, nh * 0.5f);
        } else if (degreesCW == 180) {
            tx = D2D1::Matrix3x2F::Rotation(180.0f, D2D1::Point2F(nw * 0.5f, nh * 0.5f));
        } else if (degreesCW == 270) {
            tx = D2D1::Matrix3x2F::Translation(-m_width * 0.5f, -m_height * 0.5f) *
                 D2D1::Matrix3x2F::Rotation(270.0f) *
                 D2D1::Matrix3x2F::Translation(nw * 0.5f, nh * 0.5f);
        }
        m_dc->SetTransform(tx);
        m_dc->DrawBitmap(l.bitmap.Get(), D2D1::RectF(0, 0, static_cast<float>(m_width), static_cast<float>(m_height)));
        m_dc->EndDraw();
        l.bitmap = next;
    }
    m_dc->SetTransform(D2D1::Matrix3x2F::Identity());
    m_dc->SetDpi(dpiX, dpiY);
    m_dc->SetTarget(prevTarget.Get());

    m_width = nw;
    m_height = nh;
    m_strokeScratch = CreateTargetBitmap(nw, nh, false);
    m_staging = CreateStagingBitmap(nw, nh);
    m_objects.clear();
    m_hiddenObjectIds.clear();
    for (int i = 0; i < static_cast<int>(m_layers.size()); ++i) {
        SyncLayerBaseFromBitmap(i);
    }
}

void CanvasEngine::FlipDocument(bool horizontal) {
    if (m_layers.empty()) return;
    PushUndoSnapshot();

    Microsoft::WRL::ComPtr<ID2D1Image> prevTarget;
    m_dc->GetTarget(&prevTarget);
    float dpiX, dpiY;
    m_dc->GetDpi(&dpiX, &dpiY);

    for (auto& l : m_layers) {
        auto next = CreateTargetBitmap(m_width, m_height, false);
        m_dc->SetTarget(next.Get());
        m_dc->SetDpi(96.0f, 96.0f);
        m_dc->BeginDraw();
        m_dc->Clear(D2D1::ColorF(0, 0, 0, 0));
        D2D1_MATRIX_3X2_F tx = horizontal
            ? D2D1::Matrix3x2F::Scale(-1.0f, 1.0f, D2D1::Point2F(m_width * 0.5f, m_height * 0.5f))
            : D2D1::Matrix3x2F::Scale(1.0f, -1.0f, D2D1::Point2F(m_width * 0.5f, m_height * 0.5f));
        m_dc->SetTransform(tx);
        m_dc->DrawBitmap(l.bitmap.Get(), D2D1::RectF(0, 0, static_cast<float>(m_width), static_cast<float>(m_height)));
        m_dc->EndDraw();
        l.bitmap = next;
    }

    m_dc->SetTransform(D2D1::Matrix3x2F::Identity());
    m_dc->SetDpi(dpiX, dpiY);
    m_dc->SetTarget(prevTarget.Get());
    m_objects.clear();
    m_hiddenObjectIds.clear();
    for (int i = 0; i < static_cast<int>(m_layers.size()); ++i) {
        SyncLayerBaseFromBitmap(i);
    }
}

void CanvasEngine::InvertActiveLayerColors() {
    if (m_layers.empty()) return;
    std::vector<uint8_t> pixels;
    if (!ReadBitmapBytes(m_layers[m_activeLayer].bitmap.Get(), pixels)) return;

    PushUndoSnapshot();
    for (size_t i = 0; i + 3 < pixels.size(); i += 4) {
        uint8_t a = pixels[i + 3];
        if (a > 0) {
            // Un-premultiply, invert RGB, re-premultiply
            int b = std::clamp((pixels[i + 0] * 255) / a, 0, 255);
            int g = std::clamp((pixels[i + 1] * 255) / a, 0, 255);
            int r = std::clamp((pixels[i + 2] * 255) / a, 0, 255);
            pixels[i + 0] = static_cast<uint8_t>(((255 - b) * a) / 255);
            pixels[i + 1] = static_cast<uint8_t>(((255 - g) * a) / 255);
            pixels[i + 2] = static_cast<uint8_t>(((255 - r) * a) / 255);
        } else {
            // Transparent area represents white paper -> invert makes dark canvas where painted? Leave transparent so white paper invert works cleanly via fill
            pixels[i + 0] = 0;
            pixels[i + 1] = 0;
            pixels[i + 2] = 0;
            pixels[i + 3] = 255;
        }
    }
    WriteBitmapBytes(m_layers[m_activeLayer].bitmap.Get(), pixels);
    SyncLayerBaseFromBitmap(m_activeLayer);
}

bool CanvasEngine::LoadFromFile(const std::wstring& path, int& outW, int& outH) {
    if (!m_wic || !m_dc) return false;
    Microsoft::WRL::ComPtr<IWICBitmapDecoder> decoder;
    if (FAILED(m_wic->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnLoad, &decoder))) return false;
    Microsoft::WRL::ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(decoder->GetFrame(0, &frame))) return false;

    Microsoft::WRL::ComPtr<IWICFormatConverter> converter;
    if (FAILED(m_wic->CreateFormatConverter(&converter))) return false;
    if (FAILED(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) return false;

    UINT w = 0, h = 0;
    converter->GetSize(&w, &h);
    if (w == 0 || h == 0) return false;

    std::vector<uint8_t> bgra(static_cast<size_t>(w) * h * 4);
    if (FAILED(converter->CopyPixels(nullptr, w * 4, static_cast<UINT>(bgra.size()), bgra.data()))) return false;

    outW = static_cast<int>(w);
    outH = static_cast<int>(h);
    Init(m_dc, m_factory, m_wic, outW, outH);
    return WriteBitmapBytes(m_layers[0].bitmap.Get(), bgra);
}

bool CanvasEngine::DecodeImageBitmap(const std::wstring& path, Microsoft::WRL::ComPtr<ID2D1Bitmap1>& outBitmap, int& outW, int& outH) {
    outBitmap.Reset();
    if (!m_wic || !m_dc) return false;
    Microsoft::WRL::ComPtr<IWICBitmapDecoder> decoder;
    if (FAILED(m_wic->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnLoad, &decoder))) return false;
    Microsoft::WRL::ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(decoder->GetFrame(0, &frame))) return false;

    Microsoft::WRL::ComPtr<IWICFormatConverter> converter;
    if (FAILED(m_wic->CreateFormatConverter(&converter))) return false;
    if (FAILED(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) return false;

    UINT w = 0, h = 0;
    converter->GetSize(&w, &h);
    if (w == 0 || h == 0) return false;

    std::vector<uint8_t> bgra(static_cast<size_t>(w) * h * 4);
    if (FAILED(converter->CopyPixels(nullptr, w * 4, static_cast<UINT>(bgra.size()), bgra.data()))) return false;

    D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
        D2D1_BITMAP_OPTIONS_NONE,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
        96.0f, 96.0f
    );
    if (FAILED(m_dc->CreateBitmap(D2D1::SizeU(w, h), bgra.data(), w * 4, &props, &outBitmap))) return false;
    outW = static_cast<int>(w);
    outH = static_cast<int>(h);
    return true;
}

void CanvasEngine::StampBitmap(ID2D1Bitmap1* bmp, const RectF& destCanvasRect, float opacity) {
    if (!bmp || !m_dc || m_layers.empty() || destCanvasRect.w < 1.0f || destCanvasRect.h < 1.0f) return;
    PushUndoSnapshot();

    int ix = std::clamp(static_cast<int>(std::round(destCanvasRect.x)), 0, m_width - 1);
    int iy = std::clamp(static_cast<int>(std::round(destCanvasRect.y)), 0, m_height - 1);
    int iw = std::clamp(static_cast<int>(std::round(destCanvasRect.w)), 1, m_width - ix);
    int ih = std::clamp(static_cast<int>(std::round(destCanvasRect.h)), 1, m_height - iy);
    float op = std::clamp(opacity, 0.0f, 1.0f);

    Microsoft::WRL::ComPtr<ID2D1Image> prevTarget;
    m_dc->GetTarget(&prevTarget);
    float dpiX = 96.0f, dpiY = 96.0f;
    m_dc->GetDpi(&dpiX, &dpiY);

    auto objBmp = CreateTargetBitmap(iw, ih, false);
    if (objBmp) {
        m_dc->SetTarget(objBmp.Get());
        m_dc->SetDpi(96.0f, 96.0f);
        m_dc->SetTransform(D2D1::Matrix3x2F::Identity());
        m_dc->BeginDraw();
        m_dc->DrawBitmap(bmp, D2D1::RectF(0, 0, static_cast<float>(iw), static_cast<float>(ih)), 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
        m_dc->EndDraw();

        CanvasObject obj;
        obj.id = m_nextObjectId++;
        obj.layerIndex = m_activeLayer;
        obj.kind = CanvasObjectKind::Image;
        obj.bounds = RectF{static_cast<float>(ix), static_cast<float>(iy), static_cast<float>(iw), static_cast<float>(ih)};
        obj.opacity = op;
        obj.bitmap = objBmp;
        m_objects.push_back(std::move(obj));
    }

    auto target = m_layers[m_activeLayer].bitmap.Get();
    m_dc->SetTarget(target);
    m_dc->SetDpi(96.0f, 96.0f);
    m_dc->SetTransform(D2D1::Matrix3x2F::Identity());
    m_dc->BeginDraw();
    m_dc->DrawBitmap(bmp, destCanvasRect.ToD2D(), op, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
    m_dc->EndDraw();

    m_dc->SetDpi(dpiX, dpiY);
    m_dc->SetTarget(prevTarget.Get());
}

bool CanvasEngine::SaveToFile(const std::wstring& path) {
    if (!m_wic || !m_dc || m_layers.empty()) return false;

    // Render composite over white paper into offscreen bitmap
    auto flat = CreateTargetBitmap(m_width, m_height, true);
    if (!flat) return false;

    Microsoft::WRL::ComPtr<ID2D1Image> prevTarget;
    m_dc->GetTarget(&prevTarget);
    float dpiX, dpiY;
    m_dc->GetDpi(&dpiX, &dpiY);

    m_dc->SetTarget(flat.Get());
    m_dc->SetDpi(96.0f, 96.0f);
    m_dc->SetTransform(D2D1::Matrix3x2F::Identity());
    m_dc->BeginDraw();
    for (const auto& l : m_layers) {
        if (!l.visible || !l.bitmap) continue;
        m_dc->DrawBitmap(l.bitmap.Get(), D2D1::RectF(0, 0, static_cast<float>(m_width), static_cast<float>(m_height)), l.opacity);
    }
    m_dc->EndDraw();

    m_dc->SetDpi(dpiX, dpiY);
    m_dc->SetTarget(prevTarget.Get());

    std::vector<uint8_t> pixels;
    if (!ReadBitmapBytes(flat.Get(), pixels)) return false;

    GUID fmt = GUID_ContainerFormatPng;
    if (path.size() >= 4) {
        std::wstring ext = path.substr(path.size() - 4);
        for (auto& ch : ext) ch = static_cast<wchar_t>(towlower(ch));
        if (ext == L".jpg" || ext == L"jpeg") fmt = GUID_ContainerFormatJpeg;
        else if (ext == L".bmp") fmt = GUID_ContainerFormatBmp;
    }

    Microsoft::WRL::ComPtr<IWICStream> stream;
    if (FAILED(m_wic->CreateStream(&stream))) return false;
    if (FAILED(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE))) return false;

    Microsoft::WRL::ComPtr<IWICBitmapEncoder> encoder;
    if (FAILED(m_wic->CreateEncoder(fmt, nullptr, &encoder))) return false;
    if (FAILED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache))) return false;

    Microsoft::WRL::ComPtr<IWICBitmapFrameEncode> frame;
    if (FAILED(encoder->CreateNewFrame(&frame, nullptr))) return false;
    if (FAILED(frame->Initialize(nullptr))) return false;
    frame->SetSize(static_cast<UINT>(m_width), static_cast<UINT>(m_height));
    WICPixelFormatGUID pixFmt = GUID_WICPixelFormat32bppBGRA;
    frame->SetPixelFormat(&pixFmt);

    // Un-premultiply white-opaque buffer directly as BGRA
    frame->WritePixels(static_cast<UINT>(m_height), static_cast<UINT>(m_width * 4), static_cast<UINT>(pixels.size()), pixels.data());
    frame->Commit();
    encoder->Commit();
    return true;
}

void CanvasEngine::CompositeToDC(
    ID2D1DeviceContext* dc,
    bool showGrid,
    const AppState& state,
    bool drawActiveStrokePreview
) {
    if (!dc) return;

    // Clean full-bleed canvas workspace fill behind paper sheet
    dc->Clear(state.darkMode ? D2D1::ColorF(0.055f, 0.068f, 0.095f, 1.0f)
                             : D2D1::ColorF(0.955f, 0.968f, 0.985f, 1.0f));

    D2D1_MATRIX_3X2_F tx = D2D1::Matrix3x2F::Scale(state.zoom, state.zoom) *
                           D2D1::Matrix3x2F::Translation(state.panX, state.panY);
    dc->SetTransform(tx);

    // Crisp white paper sheet
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> paperBrush;
    dc->CreateSolidColorBrush(D2D1::ColorF(0.992f, 0.996f, 1.0f, 1.0f), &paperBrush);
    if (paperBrush) {
        dc->FillRectangle(D2D1::RectF(0, 0, static_cast<float>(m_width), static_cast<float>(m_height)), paperBrush.Get());
    }

    // Subtle 80px architectural grid lines matching Figma
    if (showGrid) {
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> gridBrush;
        dc->CreateSolidColorBrush(D2D1::ColorF(0.058f, 0.090f, 0.165f, 0.042f), &gridBrush);
        if (gridBrush) {
            constexpr float step = 80.0f;
            float strokeW = 1.0f / std::max(0.25f, state.zoom);
            for (float gx = step; gx < m_width; gx += step) {
                dc->DrawLine(D2D1::Point2F(gx, 0.0f), D2D1::Point2F(gx, static_cast<float>(m_height)), gridBrush.Get(), strokeW);
            }
            for (float gy = step; gy < m_height; gy += step) {
                dc->DrawLine(D2D1::Point2F(0.0f, gy), D2D1::Point2F(static_cast<float>(m_width), gy), gridBrush.Get(), strokeW);
            }
        }
    }

    // Composite visible layers + live active stroke bitmap
    for (int i = 0; i < static_cast<int>(m_layers.size()); ++i) {
        const auto& l = m_layers[i];
        if (!l.visible || !l.bitmap) continue;
        dc->DrawBitmap(
            l.bitmap.Get(),
            D2D1::RectF(0, 0, static_cast<float>(m_width), static_cast<float>(m_height)),
            l.opacity,
            state.zoom >= 2.0f ? D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR : D2D1_BITMAP_INTERPOLATION_MODE_LINEAR
        );
        if (drawActiveStrokePreview && i == m_activeLayer && m_isStroking && !m_strokeErasing && m_strokeScratch) {
            dc->DrawBitmap(
                m_strokeScratch.Get(),
                D2D1::RectF(0, 0, static_cast<float>(m_width), static_cast<float>(m_height)),
                m_strokeAccumOpacity * l.opacity,
                D2D1_BITMAP_INTERPOLATION_MODE_LINEAR
            );
        }
    }

    // Floating moved selection bitmap if lifted
    if (state.selection.active && state.selection.floatingBitmap) {
        dc->DrawBitmap(
            state.selection.floatingBitmap.Get(),
            D2D1::RectF(state.selection.x, state.selection.y, state.selection.x + state.selection.w, state.selection.y + state.selection.h)
        );
    }

    // Subtle paper edge outline when zoomed out or panned away from edge
    if (!state.fillViewport || state.zoom != 1.0f || state.panX != 0.0f || state.panY != 0.0f) {
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> border;
        dc->CreateSolidColorBrush(
            state.darkMode ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.16f) : D2D1::ColorF(0.058f, 0.090f, 0.165f, 0.12f),
            &border);
        if (border) {
            dc->DrawRectangle(D2D1::RectF(0, 0, static_cast<float>(m_width), static_cast<float>(m_height)), border.Get(), 1.0f / std::max(0.25f, state.zoom));
        }
    }

    dc->SetTransform(D2D1::Matrix3x2F::Identity());
}

void CanvasEngine::ExpandStrokeBounds(float x, float y, float pad) {
    m_strokeMinX = std::min(m_strokeMinX, x - pad);
    m_strokeMinY = std::min(m_strokeMinY, y - pad);
    m_strokeMaxX = std::max(m_strokeMaxX, x + pad);
    m_strokeMaxY = std::max(m_strokeMaxY, y + pad);
}

void CanvasEngine::SyncLayerBaseFromBitmap(int layerIdx) {
    if (layerIdx < 0 || layerIdx >= static_cast<int>(m_layers.size()) || !m_dc) return;
    auto& l = m_layers[layerIdx];
    if (!l.baseBitmap) l.baseBitmap = CreateTargetBitmap(m_width, m_height, false);
    if (l.baseBitmap && l.bitmap) {
        D2D1_POINT_2U pt0{0, 0};
        D2D1_RECT_U r{0, 0, static_cast<UINT32>(m_width), static_cast<UINT32>(m_height)};
        l.baseBitmap->CopyFromBitmap(&pt0, l.bitmap.Get(), &r);
    }
    m_objects.erase(
        std::remove_if(m_objects.begin(), m_objects.end(), [layerIdx](const CanvasObject& o) { return o.layerIndex == layerIdx; }),
        m_objects.end()
    );
}

void CanvasEngine::RebuildLayerBitmap(int layerIdx) {
    if (layerIdx < 0 || layerIdx >= static_cast<int>(m_layers.size()) || !m_dc) return;
    auto& l = m_layers[layerIdx];
    if (!l.bitmap) return;

    Microsoft::WRL::ComPtr<ID2D1Image> prevTarget;
    m_dc->GetTarget(&prevTarget);
    float dpiX = 96.0f, dpiY = 96.0f;
    m_dc->GetDpi(&dpiX, &dpiY);

    m_dc->SetTarget(l.bitmap.Get());
    m_dc->SetDpi(96.0f, 96.0f);
    m_dc->SetTransform(D2D1::Matrix3x2F::Identity());
    m_dc->BeginDraw();
    m_dc->Clear(D2D1::ColorF(0, 0, 0, 0));
    if (l.baseBitmap) {
        m_dc->DrawBitmap(l.baseBitmap.Get(), D2D1::RectF(0, 0, static_cast<float>(m_width), static_cast<float>(m_height)));
    }
    for (const auto& obj : m_objects) {
        if (obj.layerIndex != layerIdx || !obj.bitmap) continue;
        if (std::find(m_hiddenObjectIds.begin(), m_hiddenObjectIds.end(), obj.id) != m_hiddenObjectIds.end()) continue;
        m_dc->DrawBitmap(obj.bitmap.Get(), obj.bounds.ToD2D(), obj.opacity, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
    }
    m_dc->EndDraw();

    m_dc->SetDpi(dpiX, dpiY);
    m_dc->SetTarget(prevTarget.Get());
}

bool CanvasEngine::HitTestObject(float x, float y, uint64_t& outObjId, CanvasObjectKind& outKind) {
    if (!m_pixelProbe) m_pixelProbe = CreateStagingBitmap(1, 1);
    if (!m_pixelProbe) return false;

    for (auto it = m_objects.rbegin(); it != m_objects.rend(); ++it) {
        const auto& obj = *it;
        if (obj.layerIndex != m_activeLayer || !obj.bitmap) continue;
        if (std::find(m_hiddenObjectIds.begin(), m_hiddenObjectIds.end(), obj.id) != m_hiddenObjectIds.end()) continue;
        if (!obj.bounds.Contains(x, y)) continue;

        D2D1_SIZE_U sz = obj.bitmap->GetPixelSize();
        if (sz.width == 0 || sz.height == 0) continue;
        int lx = std::clamp(static_cast<int>(std::floor(x - obj.bounds.x)), 0, static_cast<int>(sz.width) - 1);
        int ly = std::clamp(static_cast<int>(std::floor(y - obj.bounds.y)), 0, static_cast<int>(sz.height) - 1);

        D2D1_POINT_2U dst0{0, 0};
        D2D1_RECT_U src1{static_cast<UINT32>(lx), static_cast<UINT32>(ly), static_cast<UINT32>(lx + 1), static_cast<UINT32>(ly + 1)};
        if (FAILED(m_pixelProbe->CopyFromBitmap(&dst0, obj.bitmap.Get(), &src1))) continue;

        D2D1_MAPPED_RECT mapped{};
        if (FAILED(m_pixelProbe->Map(D2D1_MAP_OPTIONS_READ, &mapped))) continue;
        uint8_t alpha = mapped.bits ? mapped.bits[3] : 0;
        m_pixelProbe->Unmap();

        if (alpha > 10) {
            outObjId = obj.id;
            outKind = obj.kind;
            return true;
        }
    }
    return false;
}

std::vector<uint64_t> CanvasEngine::FindOverlappingTopObjects(uint64_t baseObjId) const {
    std::vector<uint64_t> result;
    size_t baseIdx = m_objects.size();
    for (size_t i = 0; i < m_objects.size(); ++i) {
        if (m_objects[i].id == baseObjId) {
            baseIdx = i;
            break;
        }
    }
    if (baseIdx >= m_objects.size()) return result;

    const auto& base = m_objects[baseIdx];
    for (size_t i = baseIdx + 1; i < m_objects.size(); ++i) {
        const auto& top = m_objects[i];
        if (top.layerIndex != base.layerIndex) continue;
        if (std::find(m_hiddenObjectIds.begin(), m_hiddenObjectIds.end(), top.id) != m_hiddenObjectIds.end()) continue;
        bool disjoint = (top.bounds.Right() <= base.bounds.x ||
                         base.bounds.Right() <= top.bounds.x ||
                         top.bounds.Bottom() <= base.bounds.y ||
                         base.bounds.Bottom() <= top.bounds.y);
        if (!disjoint) {
            result.push_back(top.id);
        }
    }
    return result;
}

Microsoft::WRL::ComPtr<ID2D1Bitmap1> CanvasEngine::CompositeObjectsToBitmap(const std::vector<uint64_t>& objIds, RectF& outBounds) {
    if (!m_dc || objIds.empty()) return nullptr;
    float minX = 1e9f, minY = 1e9f, maxX = -1e9f, maxY = -1e9f;
    bool found = false;
    for (const auto& obj : m_objects) {
        if (std::find(objIds.begin(), objIds.end(), obj.id) == objIds.end()) continue;
        minX = std::min(minX, obj.bounds.x);
        minY = std::min(minY, obj.bounds.y);
        maxX = std::max(maxX, obj.bounds.Right());
        maxY = std::max(maxY, obj.bounds.Bottom());
        found = true;
    }
    if (!found) return nullptr;

    int ix = std::clamp(static_cast<int>(std::floor(minX)), 0, m_width - 1);
    int iy = std::clamp(static_cast<int>(std::floor(minY)), 0, m_height - 1);
    int rx = std::clamp(static_cast<int>(std::ceil(maxX)), ix + 1, m_width);
    int ry = std::clamp(static_cast<int>(std::ceil(maxY)), iy + 1, m_height);
    int iw = rx - ix;
    int ih = ry - iy;
    auto bmp = CreateTargetBitmap(iw, ih, false);
    if (!bmp) return nullptr;

    Microsoft::WRL::ComPtr<ID2D1Image> prevTarget;
    m_dc->GetTarget(&prevTarget);
    float dpiX = 96.0f, dpiY = 96.0f;
    m_dc->GetDpi(&dpiX, &dpiY);

    m_dc->SetTarget(bmp.Get());
    m_dc->SetDpi(96.0f, 96.0f);
    m_dc->SetTransform(D2D1::Matrix3x2F::Identity());
    m_dc->BeginDraw();
    m_dc->Clear(D2D1::ColorF(0, 0, 0, 0));
    for (const auto& obj : m_objects) {
        if (!obj.bitmap) continue;
        if (std::find(objIds.begin(), objIds.end(), obj.id) == objIds.end()) continue;
        D2D1_RECT_F dr = D2D1::RectF(
            obj.bounds.x - ix,
            obj.bounds.y - iy,
            obj.bounds.Right() - ix,
            obj.bounds.Bottom() - iy
        );
        m_dc->DrawBitmap(obj.bitmap.Get(), dr, obj.opacity, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
    }
    m_dc->EndDraw();

    m_dc->SetDpi(dpiX, dpiY);
    m_dc->SetTarget(prevTarget.Get());
    outBounds = RectF{static_cast<float>(ix), static_cast<float>(iy), static_cast<float>(iw), static_cast<float>(ih)};
    return bmp;
}

bool CanvasEngine::LiftObjectsToSelection(const std::vector<uint64_t>& objIds, SelectionRect& sel, const std::vector<uint64_t>& skipDrawIds) {
    RectF bounds{};
    auto bmp = CompositeObjectsToBitmap(objIds, bounds);
    if (!bmp) return false;

    bool anyImage = false;
    for (const auto& obj : m_objects) {
        if (std::find(objIds.begin(), objIds.end(), obj.id) != objIds.end() && obj.kind == CanvasObjectKind::Image) {
            anyImage = true;
            break;
        }
    }

    PushUndoSnapshot();
    m_objects.erase(
        std::remove_if(m_objects.begin(), m_objects.end(), [&](const CanvasObject& o) {
            return std::find(objIds.begin(), objIds.end(), o.id) != objIds.end();
        }),
        m_objects.end()
    );
    if (!skipDrawIds.empty()) {
        for (uint64_t hid : skipDrawIds) {
            if (std::find(m_hiddenObjectIds.begin(), m_hiddenObjectIds.end(), hid) == m_hiddenObjectIds.end()) {
                m_hiddenObjectIds.push_back(hid);
            }
        }
    }
    RebuildLayerBitmap(m_activeLayer);

    sel.active = true;
    sel.x = bounds.x;
    sel.y = bounds.y;
    sel.w = bounds.w;
    sel.h = bounds.h;
    sel.liftedKind = anyImage ? 1 : 0;
    sel.floatingBitmap = bmp;
    return true;
}

void CanvasEngine::SetObjectsHidden(const std::vector<uint64_t>& ids, bool hidden) {
    if (hidden) {
        for (uint64_t id : ids) {
            if (std::find(m_hiddenObjectIds.begin(), m_hiddenObjectIds.end(), id) == m_hiddenObjectIds.end()) {
                m_hiddenObjectIds.push_back(id);
            }
        }
    } else if (ids.empty()) {
        m_hiddenObjectIds.clear();
    } else {
        m_hiddenObjectIds.erase(
            std::remove_if(m_hiddenObjectIds.begin(), m_hiddenObjectIds.end(), [&](uint64_t id) {
                return std::find(ids.begin(), ids.end(), id) != ids.end();
            }),
            m_hiddenObjectIds.end()
        );
    }
    RebuildLayerBitmap(m_activeLayer);
}

} // namespace drawmee
