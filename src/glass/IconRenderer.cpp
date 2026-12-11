#include "glass/IconRenderer.h"
#include <cmath>
#include <vector>

namespace drawmee {

namespace {
void BuildPolygonPoints(std::vector<D2D1_POINT_2F>& pts, float cx, float cy, float rx, float ry, int sides, float startAngleRad) {
    pts.clear();
    for (int i = 0; i < sides; ++i) {
        float a = startAngleRad + (2.0f * 3.14159265f * i) / sides;
        pts.push_back(D2D1::Point2F(cx + std::cos(a) * rx, cy + std::sin(a) * ry));
    }
}

void BuildStarPoints(std::vector<D2D1_POINT_2F>& pts, float cx, float cy, float rx, float ry, int points, float innerRatio) {
    pts.clear();
    float start = -3.14159265f * 0.5f;
    int total = points * 2;
    for (int i = 0; i < total; ++i) {
        float a = start + (3.14159265f * i) / points;
        float k = (i % 2 == 0) ? 1.0f : innerRatio;
        pts.push_back(D2D1::Point2F(cx + std::cos(a) * rx * k, cy + std::sin(a) * ry * k));
    }
}

void DrawClosedPoly(ID2D1DeviceContext* dc, ID2D1Factory1* factory, const std::vector<D2D1_POINT_2F>& pts, ID2D1Brush* strokeBrush, float sw, ID2D1StrokeStyle* ss) {
    if (pts.size() < 2) return;
    Microsoft::WRL::ComPtr<ID2D1PathGeometry> geo;
    Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
    if (FAILED(factory->CreatePathGeometry(&geo)) || FAILED(geo->Open(&sink))) return;
    sink->BeginFigure(pts[0], D2D1_FIGURE_BEGIN_FILLED);
    sink->AddLines(pts.data() + 1, static_cast<UINT32>(pts.size() - 1));
    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
    sink->Close();
    dc->DrawGeometry(geo.Get(), strokeBrush, sw, ss);
}
} // namespace

bool IconRenderer::Init(ID2D1DeviceContext* dc, ID2D1Factory1* factory) {
    m_factory = factory;
    if (!dc || !factory) return false;
    EnsureStrokeStyle();
    dc->CreateSolidColorBrush(D2D1::ColorF(0.058f, 0.090f, 0.165f, 1.0f), &m_brush);
    return true;
}

void IconRenderer::Shutdown() {
    m_brush.Reset();
    m_dashedStroke.Reset();
    m_roundStroke.Reset();
    m_factory.Reset();
}

void IconRenderer::EnsureStrokeStyle() {
    if (!m_factory) return;
    if (!m_roundStroke) {
        D2D1_STROKE_STYLE_PROPERTIES props = D2D1::StrokeStyleProperties(
            D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
            D2D1_LINE_JOIN_ROUND, 4.0f, D2D1_DASH_STYLE_SOLID, 0.0f
        );
        m_factory->CreateStrokeStyle(&props, nullptr, 0, &m_roundStroke);
    }
    if (!m_dashedStroke) {
        float dashes[] = { 1.8f, 2.2f };
        D2D1_STROKE_STYLE_PROPERTIES props = D2D1::StrokeStyleProperties(
            D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
            D2D1_LINE_JOIN_ROUND, 4.0f, D2D1_DASH_STYLE_CUSTOM, 0.0f
        );
        m_factory->CreateStrokeStyle(&props, dashes, 2, &m_dashedStroke);
    }
}

void IconRenderer::DrawUIIcon(ID2D1DeviceContext* dc, UIIcon icon, float cx, float cy, float size, D2D1_COLOR_F color) {
    if (!dc || !m_brush || !m_factory) return;
    m_brush->SetColor(color);
    m_brush->SetOpacity(color.a);

    float s = size / 16.0f;
    float sw = std::max(1.25f, 1.45f * s);
    auto pt = [&](float dx, float dy) { return D2D1::Point2F(cx + (dx - 8.0f) * s, cy + (dy - 8.0f) * s); };
    auto ln = [&](float x1, float y1, float x2, float y2, float w = -1.0f) {
        dc->DrawLine(pt(x1, y1), pt(x2, y2), m_brush.Get(), w > 0 ? w * s : sw, m_roundStroke.Get());
    };
    auto ss = m_roundStroke.Get();

    switch (icon) {
        case UIIcon::CloseX: {
            ln(5.0f, 5.0f, 11.0f, 11.0f, 1.7f);
            ln(11.0f, 5.0f, 5.0f, 11.0f, 1.7f);
            break;
        }
        case UIIcon::Minus: {
            ln(4.2f, 8.0f, 11.8f, 8.0f, 1.7f);
            break;
        }
        case UIIcon::ExpandPlus: {
            ln(4.2f, 8.0f, 11.8f, 8.0f, 1.7f);
            ln(8.0f, 4.2f, 8.0f, 11.8f, 1.7f);
            break;
        }
        case UIIcon::Document: {
            std::vector<D2D1_POINT_2F> p = { pt(4, 2.2f), pt(10.0f, 2.2f), pt(12.8f, 5.0f), pt(12.8f, 13.8f), pt(4, 13.8f) };
            DrawClosedPoly(dc, m_factory.Get(), p, m_brush.Get(), sw, ss);
            ln(10.0f, 2.2f, 10.0f, 5.0f);
            ln(10.0f, 5.0f, 12.8f, 5.0f);
            break;
        }
        case UIIcon::OpenFolder: {
            std::vector<D2D1_POINT_2F> p = { pt(2.2f, 4.0f), pt(6.5f, 4.0f), pt(7.8f, 5.6f), pt(13.8f, 5.6f), pt(13.8f, 12.5f), pt(2.2f, 12.5f) };
            DrawClosedPoly(dc, m_factory.Get(), p, m_brush.Get(), sw, ss);
            break;
        }
        case UIIcon::Save: {
            dc->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx - 5.6f * s, cy - 5.6f * s, cx + 5.6f * s, cy + 5.6f * s), 1.6f * s, 1.6f * s), m_brush.Get(), sw, ss);
            dc->DrawRectangle(D2D1::RectF(cx - 3.0f * s, cy - 5.6f * s, cx + 2.4f * s, cy - 2.0f * s), m_brush.Get(), sw * 0.85f, ss);
            dc->DrawRectangle(D2D1::RectF(cx - 3.2f * s, cy + 1.0f * s, cx + 3.2f * s, cy + 5.6f * s), m_brush.Get(), sw * 0.85f, ss);
            break;
        }
        case UIIcon::ShareExport: {
            ln(8.0f, 10.0f, 8.0f, 2.6f);
            ln(5.2f, 5.2f, 8.0f, 2.6f);
            ln(10.8f, 5.2f, 8.0f, 2.6f);
            std::vector<D2D1_POINT_2F> tray = { pt(3.2f, 9.2f), pt(3.2f, 13.4f), pt(12.8f, 13.4f), pt(12.8f, 9.2f) };
            for (size_t i = 0; i + 1 < tray.size(); ++i) dc->DrawLine(tray[i], tray[i + 1], m_brush.Get(), sw, ss);
            break;
        }
        case UIIcon::Undo: {
            ln(3.0f, 6.2f, 6.0f, 3.4f);
            ln(3.0f, 6.2f, 6.0f, 9.0f);
            Microsoft::WRL::ComPtr<ID2D1PathGeometry> geo;
            Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
            if (SUCCEEDED(m_factory->CreatePathGeometry(&geo)) && SUCCEEDED(geo->Open(&sink))) {
                sink->BeginFigure(pt(3.4f, 6.2f), D2D1_FIGURE_BEGIN_HOLLOW);
                sink->AddBezier(D2D1::BezierSegment(pt(11.5f, 6.2f), pt(13.2f, 7.6f), pt(13.2f, 10.0f)));
                sink->AddBezier(D2D1::BezierSegment(pt(13.2f, 12.2f), pt(11.0f, 12.8f), pt(8.5f, 12.8f)));
                sink->EndFigure(D2D1_FIGURE_END_OPEN);
                sink->Close();
                dc->DrawGeometry(geo.Get(), m_brush.Get(), sw, ss);
            }
            break;
        }
        case UIIcon::Redo: {
            ln(13.0f, 6.2f, 10.0f, 3.4f);
            ln(13.0f, 6.2f, 10.0f, 9.0f);
            Microsoft::WRL::ComPtr<ID2D1PathGeometry> geo;
            Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
            if (SUCCEEDED(m_factory->CreatePathGeometry(&geo)) && SUCCEEDED(geo->Open(&sink))) {
                sink->BeginFigure(pt(12.6f, 6.2f), D2D1_FIGURE_BEGIN_HOLLOW);
                sink->AddBezier(D2D1::BezierSegment(pt(4.5f, 6.2f), pt(2.8f, 7.6f), pt(2.8f, 10.0f)));
                sink->AddBezier(D2D1::BezierSegment(pt(2.8f, 12.2f), pt(5.0f, 12.8f), pt(7.5f, 12.8f)));
                sink->EndFigure(D2D1_FIGURE_END_OPEN);
                sink->Close();
                dc->DrawGeometry(geo.Get(), m_brush.Get(), sw, ss);
            }
            break;
        }
        case UIIcon::MouseCursor: {
            std::vector<D2D1_POINT_2F> p = { pt(4.5f, 2.5f), pt(4.5f, 13.0f), pt(7.2f, 10.4f), pt(9.8f, 14.0f), pt(11.2f, 13.2f), pt(8.8f, 9.6f), pt(12.2f, 9.6f) };
            DrawClosedPoly(dc, m_factory.Get(), p, m_brush.Get(), sw, ss);
            break;
        }
        case UIIcon::Touchpad: {
            dc->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx - 5.8f * s, cy - 4.6f * s, cx + 5.8f * s, cy + 4.6f * s), 1.8f * s, 1.8f * s), m_brush.Get(), sw, ss);
            ln(2.6f, 9.6f, 13.4f, 9.6f, 1.0f);
            ln(8.0f, 9.6f, 8.0f, 12.4f, 1.0f);
            break;
        }
        case UIIcon::CanvasFrame: {
            dc->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx - 5.6f * s, cy - 4.4f * s, cx + 5.6f * s, cy + 4.4f * s), 1.4f * s, 1.4f * s), m_brush.Get(), sw, ss);
            ln(2.4f, 6.0f, 13.6f, 6.0f, 1.0f);
            break;
        }
        case UIIcon::Grid: {
            dc->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx - 5.4f * s, cy - 5.4f * s, cx + 5.4f * s, cy + 5.4f * s), 1.4f * s, 1.4f * s), m_brush.Get(), sw, ss);
            ln(6.2f, 2.6f, 6.2f, 13.4f, 1.0f);
            ln(9.8f, 2.6f, 9.8f, 13.4f, 1.0f);
            ln(2.6f, 6.2f, 13.4f, 6.2f, 1.0f);
            ln(2.6f, 9.8f, 13.4f, 9.8f, 1.0f);
            break;
        }
        case UIIcon::Layers: {
            std::vector<D2D1_POINT_2F> top = { pt(8, 2.4f), pt(13.6f, 5.4f), pt(8, 8.4f), pt(2.4f, 5.4f) };
            DrawClosedPoly(dc, m_factory.Get(), top, m_brush.Get(), sw, ss);
            ln(2.4f, 8.2f, 8.0f, 11.2f);
            ln(8.0f, 11.2f, 13.6f, 8.2f);
            ln(2.4f, 10.8f, 8.0f, 13.8f);
            ln(8.0f, 13.8f, 13.6f, 10.8f);
            break;
        }
        case UIIcon::Settings:
        case UIIcon::CalibrationDial: {
            dc->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 2.5f * s, 2.5f * s), m_brush.Get(), sw);
            for (int i = 0; i < 8; ++i) {
                float a = i * (3.14159265f * 0.25f);
                dc->DrawLine(
                    D2D1::Point2F(cx + std::cos(a) * 4.0f * s, cy + std::sin(a) * 4.0f * s),
                    D2D1::Point2F(cx + std::cos(a) * 5.6f * s, cy + std::sin(a) * 5.6f * s),
                    m_brush.Get(), sw, ss
                );
            }
            break;
        }
        case UIIcon::SizeWave: {
            Microsoft::WRL::ComPtr<ID2D1PathGeometry> geo;
            Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
            if (SUCCEEDED(m_factory->CreatePathGeometry(&geo)) && SUCCEEDED(geo->Open(&sink))) {
                sink->BeginFigure(pt(2.4f, 9.5f), D2D1_FIGURE_BEGIN_HOLLOW);
                sink->AddBezier(D2D1::BezierSegment(pt(4.8f, 4.0f), pt(6.8f, 4.0f), pt(8.0f, 8.0f)));
                sink->AddBezier(D2D1::BezierSegment(pt(9.2f, 12.0f), pt(11.2f, 12.0f), pt(13.6f, 6.5f)));
                sink->EndFigure(D2D1_FIGURE_END_OPEN);
                sink->Close();
                dc->DrawGeometry(geo.Get(), m_brush.Get(), sw * 1.15f, ss);
            }
            break;
        }
        case UIIcon::OpacityDroplet: {
            Microsoft::WRL::ComPtr<ID2D1PathGeometry> geo;
            Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
            if (SUCCEEDED(m_factory->CreatePathGeometry(&geo)) && SUCCEEDED(geo->Open(&sink))) {
                sink->BeginFigure(pt(8.0f, 2.2f), D2D1_FIGURE_BEGIN_FILLED);
                sink->AddBezier(D2D1::BezierSegment(pt(12.2f, 7.2f), pt(12.6f, 9.8f), pt(11.4f, 12.0f)));
                sink->AddBezier(D2D1::BezierSegment(pt(9.8f, 14.2f), pt(6.2f, 14.2f), pt(4.6f, 12.0f)));
                sink->AddBezier(D2D1::BezierSegment(pt(3.4f, 9.8f), pt(3.8f, 7.2f), pt(8.0f, 2.2f)));
                sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                sink->Close();
                dc->DrawGeometry(geo.Get(), m_brush.Get(), sw, ss);
            }
            ln(4.8f, 10.2f, 11.2f, 10.2f, 1.0f);
            break;
        }
        case UIIcon::SelectionMarquee: {
            dc->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx - 5.2f * s, cy - 5.2f * s, cx + 5.2f * s, cy + 5.2f * s), 1.4f * s, 1.4f * s), m_brush.Get(), sw, m_dashedStroke.Get());
            break;
        }
        case UIIcon::Crop: {
            ln(4.8f, 2.2f, 4.8f, 11.2f);
            ln(4.8f, 11.2f, 13.8f, 11.2f);
            ln(2.2f, 4.8f, 11.2f, 4.8f);
            ln(11.2f, 4.8f, 11.2f, 13.8f);
            break;
        }
        case UIIcon::RotateCW: {
            ln(12.4f, 3.0f, 12.4f, 6.2f);
            ln(9.4f, 6.2f, 12.4f, 6.2f);
            Microsoft::WRL::ComPtr<ID2D1PathGeometry> geo;
            Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
            if (SUCCEEDED(m_factory->CreatePathGeometry(&geo)) && SUCCEEDED(geo->Open(&sink))) {
                sink->BeginFigure(pt(12.2f, 6.2f), D2D1_FIGURE_BEGIN_HOLLOW);
                sink->AddArc(D2D1::ArcSegment(pt(11.8f, 11.8f), D2D1::SizeF(4.8f * s, 4.8f * s), 0.0f, D2D1_SWEEP_DIRECTION_COUNTER_CLOCKWISE, D2D1_ARC_SIZE_LARGE));
                sink->EndFigure(D2D1_FIGURE_END_OPEN);
                sink->Close();
                dc->DrawGeometry(geo.Get(), m_brush.Get(), sw, ss);
            }
            break;
        }
        case UIIcon::InvertColors: {
            dc->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 5.4f * s, 5.4f * s), m_brush.Get(), sw);
            Microsoft::WRL::ComPtr<ID2D1PathGeometry> geo;
            Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
            if (SUCCEEDED(m_factory->CreatePathGeometry(&geo)) && SUCCEEDED(geo->Open(&sink))) {
                sink->BeginFigure(pt(8.0f, 2.6f), D2D1_FIGURE_BEGIN_FILLED);
                sink->AddArc(D2D1::ArcSegment(pt(8.0f, 13.4f), D2D1::SizeF(5.4f * s, 5.4f * s), 0.0f, D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
                sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                sink->Close();
                dc->FillGeometry(geo.Get(), m_brush.Get());
            }
            break;
        }
        case UIIcon::FlipH: {
            ln(8.0f, 2.4f, 8.0f, 13.6f, 1.0f);
            std::vector<D2D1_POINT_2F> l = { pt(6.0f, 3.8f), pt(2.2f, 12.2f), pt(6.0f, 12.2f) };
            std::vector<D2D1_POINT_2F> r = { pt(10.0f, 3.8f), pt(13.8f, 12.2f), pt(10.0f, 12.2f) };
            DrawClosedPoly(dc, m_factory.Get(), l, m_brush.Get(), sw, ss);
            DrawClosedPoly(dc, m_factory.Get(), r, m_brush.Get(), sw, ss);
            break;
        }
        case UIIcon::ResizeBox: {
            dc->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx - 5.6f * s, cy - 5.2f * s, cx + 5.6f * s, cy + 5.2f * s), 1.4f * s, 1.4f * s), m_brush.Get(), sw, ss);
            dc->DrawRectangle(D2D1::RectF(cx - 5.6f * s, cy + 0.6f * s, cx + 0.2f * s, cy + 5.2f * s), m_brush.Get(), sw * 0.9f, ss);
            ln(9.2f, 5.2f, 11.4f, 5.2f);
            ln(11.4f, 5.2f, 11.4f, 7.4f);
            ln(8.0f, 8.2f, 11.4f, 5.2f);
            break;
        }
        case UIIcon::Pencil:
        case UIIcon::BrushNaturalPencil: {
            std::vector<D2D1_POINT_2F> body = { pt(11.6f, 2.4f), pt(13.6f, 4.4f), pt(5.4f, 12.6f), pt(2.6f, 13.4f), pt(3.4f, 10.6f) };
            DrawClosedPoly(dc, m_factory.Get(), body, m_brush.Get(), sw, ss);
            ln(9.8f, 4.2f, 11.8f, 6.2f, 1.0f);
            break;
        }
        case UIIcon::Bucket:
        case UIIcon::BrushWatercolor: {
            std::vector<D2D1_POINT_2F> cup = { pt(7.2f, 3.0f), pt(11.4f, 7.2f), pt(6.6f, 12.0f), pt(2.4f, 7.8f) };
            DrawClosedPoly(dc, m_factory.Get(), cup, m_brush.Get(), sw, ss);
            ln(5.0f, 5.2f, 9.2f, 3.0f, 1.0f);
            dc->DrawEllipse(D2D1::Ellipse(pt(12.6f, 11.8f), 1.2f * s, 1.6f * s), m_brush.Get(), sw * 0.9f);
            break;
        }
        case UIIcon::TextA: {
            ln(4.2f, 13.0f, 8.0f, 3.0f, 1.6f);
            ln(8.0f, 3.0f, 11.8f, 13.0f, 1.6f);
            ln(5.5f, 9.8f, 10.5f, 9.8f, 1.4f);
            break;
        }
        case UIIcon::Eraser: {
            std::vector<D2D1_POINT_2F> er = { pt(8.6f, 3.0f), pt(13.0f, 7.4f), pt(7.4f, 13.0f), pt(3.8f, 13.0f), pt(2.6f, 11.8f), pt(2.6f, 9.0f) };
            DrawClosedPoly(dc, m_factory.Get(), er, m_brush.Get(), sw, ss);
            ln(5.8f, 6.2f, 10.2f, 10.6f, 1.0f);
            break;
        }
        case UIIcon::Eyedropper: {
            ln(3.0f, 13.0f, 10.6f, 5.4f);
            ln(9.2f, 4.0f, 12.0f, 6.8f);
            ln(10.6f, 5.4f, 12.8f, 3.2f, 2.2f);
            break;
        }
        case UIIcon::Magnifier: {
            dc->DrawEllipse(D2D1::Ellipse(pt(7.0f, 7.0f), 4.2f * s, 4.2f * s), m_brush.Get(), sw);
            ln(10.2f, 10.2f, 13.4f, 13.4f, 1.6f);
            break;
        }
        case UIIcon::BrushAcrylic: {
            std::vector<D2D1_POINT_2F> tip = { pt(11.8f, 2.4f), pt(13.6f, 4.2f), pt(7.0f, 10.8f), pt(5.2f, 9.0f) };
            DrawClosedPoly(dc, m_factory.Get(), tip, m_brush.Get(), sw, ss);
            std::vector<D2D1_POINT_2F> bristles = { pt(5.2f, 9.0f), pt(7.0f, 10.8f), pt(4.2f, 13.2f), pt(2.6f, 12.6f) };
            DrawClosedPoly(dc, m_factory.Get(), bristles, m_brush.Get(), sw, ss);
            break;
        }
        case UIIcon::BrushCalligraphy: {
            std::vector<D2D1_POINT_2F> nib = { pt(11.0f, 2.4f), pt(13.6f, 5.0f), pt(8.6f, 10.4f), pt(3.2f, 12.8f), pt(5.6f, 7.4f) };
            DrawClosedPoly(dc, m_factory.Get(), nib, m_brush.Get(), sw, ss);
            ln(3.2f, 12.8f, 7.6f, 8.4f, 1.0f);
            break;
        }
        case UIIcon::BrushOil: {
            dc->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx - 2.4f * s, cy - 5.4f * s, cx + 2.4f * s, cy + 0.6f * s), 0.9f * s, 0.9f * s), m_brush.Get(), sw, ss);
            dc->DrawRectangle(D2D1::RectF(cx - 1.8f * s, cy + 0.6f * s, cx + 1.8f * s, cy + 3.0f * s), m_brush.Get(), sw, ss);
            ln(8.0f, 11.0f, 8.0f, 13.8f, 1.6f);
            break;
        }
        case UIIcon::BrushAirbrush: {
            ln(3.2f, 12.8f, 9.8f, 6.2f);
            dc->FillEllipse(D2D1::Ellipse(pt(11.6f, 4.4f), 0.9f * s, 0.9f * s), m_brush.Get());
            dc->FillEllipse(D2D1::Ellipse(pt(8.4f, 3.0f), 0.7f * s, 0.7f * s), m_brush.Get());
            dc->FillEllipse(D2D1::Ellipse(pt(13.0f, 7.6f), 0.7f * s, 0.7f * s), m_brush.Get());
            dc->FillEllipse(D2D1::Ellipse(pt(13.0f, 2.8f), 0.7f * s, 0.7f * s), m_brush.Get());
            break;
        }
        case UIIcon::ShapeOutline: {
            std::vector<D2D1_POINT_2F> pent;
            BuildPolygonPoints(pent, cx, cy + 0.4f * s, 5.2f * s, 5.2f * s, 5, -3.14159265f * 0.5f);
            DrawClosedPoly(dc, m_factory.Get(), pent, m_brush.Get(), sw, ss);
            break;
        }
        case UIIcon::ShapeFill: {
            dc->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx - 4.4f * s, cy - 4.4f * s, cx + 4.4f * s, cy + 4.4f * s), 1.4f * s, 1.4f * s), m_brush.Get());
            break;
        }
        case UIIcon::ShapeStrokeWeight: {
            ln(2.6f, 4.5f, 13.4f, 4.5f, 1.0f);
            ln(2.6f, 8.0f, 13.4f, 8.0f, 1.7f);
            ln(2.6f, 11.8f, 13.4f, 11.8f, 2.5f);
            break;
        }
        case UIIcon::ChevronDown: {
            ln(4.2f, 6.0f, 8.0f, 10.0f);
            ln(8.0f, 10.0f, 11.8f, 6.0f);
            break;
        }
        case UIIcon::ChevronUp: {
            ln(4.2f, 10.0f, 8.0f, 6.0f);
            ln(8.0f, 6.0f, 11.8f, 10.0f);
            break;
        }
        case UIIcon::ChevronRight: {
            ln(6.0f, 4.2f, 10.0f, 8.0f);
            ln(10.0f, 8.0f, 6.0f, 11.8f);
            break;
        }
        case UIIcon::Checkmark: {
            ln(3.5f, 8.4f, 6.6f, 11.6f, 1.8f);
            ln(6.6f, 11.6f, 12.6f, 4.6f, 1.8f);
            break;
        }
        case UIIcon::Plus: {
            ln(3.6f, 8.0f, 12.4f, 8.0f);
            ln(8.0f, 3.6f, 8.0f, 12.4f);
            break;
        }
        case UIIcon::Trash: {
            ln(3.5f, 4.2f, 12.5f, 4.2f);
            ln(6.2f, 2.6f, 9.8f, 2.6f);
            std::vector<D2D1_POINT_2F> bin = { pt(4.6f, 4.2f), pt(11.4f, 4.2f), pt(10.6f, 13.4f), pt(5.4f, 13.4f) };
            DrawClosedPoly(dc, m_factory.Get(), bin, m_brush.Get(), sw, ss);
            break;
        }
        case UIIcon::EyeOpen: {
            Microsoft::WRL::ComPtr<ID2D1PathGeometry> geo;
            Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
            if (SUCCEEDED(m_factory->CreatePathGeometry(&geo)) && SUCCEEDED(geo->Open(&sink))) {
                sink->BeginFigure(pt(2.2f, 8.0f), D2D1_FIGURE_BEGIN_HOLLOW);
                sink->AddBezier(D2D1::BezierSegment(pt(5.2f, 3.8f), pt(10.8f, 3.8f), pt(13.8f, 8.0f)));
                sink->AddBezier(D2D1::BezierSegment(pt(10.8f, 12.2f), pt(5.2f, 12.2f), pt(2.2f, 8.0f)));
                sink->EndFigure(D2D1_FIGURE_END_OPEN);
                sink->Close();
                dc->DrawGeometry(geo.Get(), m_brush.Get(), sw, ss);
            }
            dc->FillEllipse(D2D1::Ellipse(pt(8.0f, 8.0f), 1.7f * s, 1.7f * s), m_brush.Get());
            break;
        }
        case UIIcon::EyeClosed: {
            ln(3.0f, 9.0f, 13.0f, 9.0f);
            ln(3.0f, 3.0f, 13.0f, 13.0f);
            break;
        }
        case UIIcon::MenuBars: {
            ln(2.6f, 4.4f, 13.4f, 4.4f, 1.55f);
            ln(2.6f, 8.0f, 13.4f, 8.0f, 1.55f);
            ln(2.6f, 11.6f, 13.4f, 11.6f, 1.55f);
            break;
        }
        case UIIcon::FileNew: {
            std::vector<D2D1_POINT_2F> doc = {
                pt(3.5f, 2.2f), pt(10.0f, 2.2f), pt(12.5f, 4.7f),
                pt(12.5f, 13.8f), pt(3.5f, 13.8f)
            };
            DrawClosedPoly(dc, m_factory.Get(), doc, m_brush.Get(), sw, ss);
            ln(6.2f, 9.0f, 9.8f, 9.0f, 1.35f);
            ln(8.0f, 7.2f, 8.0f, 10.8f, 1.35f);
            break;
        }
    }
}

void IconRenderer::DrawShapeIcon(ID2D1DeviceContext* dc, ShapeKind shape, float cx, float cy, float size, D2D1_COLOR_F color) {
    if (!dc || !m_brush || !m_factory) return;
    m_brush->SetColor(color);
    m_brush->SetOpacity(color.a);

    float r = size * 0.42f;
    float sw = 1.25f;
    auto ss = m_roundStroke.Get();
    std::vector<D2D1_POINT_2F> pts;

    switch (shape) {
        case ShapeKind::Line:
            dc->DrawLine(D2D1::Point2F(cx - r, cy + r), D2D1::Point2F(cx + r, cy - r), m_brush.Get(), sw, ss);
            break;
        case ShapeKind::Curve: {
            Microsoft::WRL::ComPtr<ID2D1PathGeometry> geo;
            Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
            if (SUCCEEDED(m_factory->CreatePathGeometry(&geo)) && SUCCEEDED(geo->Open(&sink))) {
                sink->BeginFigure(D2D1::Point2F(cx - r, cy + r * 0.35f), D2D1_FIGURE_BEGIN_HOLLOW);
                sink->AddBezier(D2D1::BezierSegment(
                    D2D1::Point2F(cx - r * 0.3f, cy - r * 1.1f),
                    D2D1::Point2F(cx + r * 0.3f, cy + r * 1.1f),
                    D2D1::Point2F(cx + r, cy - r * 0.35f)));
                sink->EndFigure(D2D1_FIGURE_END_OPEN);
                sink->Close();
                dc->DrawGeometry(geo.Get(), m_brush.Get(), sw, ss);
            }
            break;
        }
        case ShapeKind::Oval:
            dc->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), r, r * 0.72f), m_brush.Get(), sw);
            break;
        case ShapeKind::Rectangle:
            dc->DrawRectangle(D2D1::RectF(cx - r, cy - r * 0.72f, cx + r, cy + r * 0.72f), m_brush.Get(), sw, ss);
            break;
        case ShapeKind::RoundedRect:
            dc->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx - r, cy - r * 0.72f, cx + r, cy + r * 0.72f), 2.2f, 2.2f), m_brush.Get(), sw, ss);
            break;
        case ShapeKind::Polygon:
            pts = {
                {cx - r * 0.7f, cy - r * 0.65f}, {cx + r * 0.9f, cy - r * 0.65f},
                {cx + r * 0.5f, cy + r * 0.05f}, {cx + r * 0.95f, cy + r * 0.68f},
                {cx - r * 0.9f, cy + r * 0.68f}
            };
            DrawClosedPoly(dc, m_factory.Get(), pts, m_brush.Get(), sw, ss);
            break;
        case ShapeKind::Triangle:
            pts = { {cx, cy - r * 0.85f}, {cx + r, cy + r * 0.75f}, {cx - r, cy + r * 0.75f} };
            DrawClosedPoly(dc, m_factory.Get(), pts, m_brush.Get(), sw, ss);
            break;
        case ShapeKind::RightTriangle:
            pts = { {cx - r * 0.85f, cy - r * 0.85f}, {cx + r * 0.9f, cy + r * 0.8f}, {cx - r * 0.85f, cy + r * 0.8f} };
            DrawClosedPoly(dc, m_factory.Get(), pts, m_brush.Get(), sw, ss);
            break;
        case ShapeKind::Diamond:
            pts = { {cx, cy - r * 0.88f}, {cx + r * 0.88f, cy}, {cx, cy + r * 0.88f}, {cx - r * 0.88f, cy} };
            DrawClosedPoly(dc, m_factory.Get(), pts, m_brush.Get(), sw, ss);
            break;
        case ShapeKind::Pentagon:
            BuildPolygonPoints(pts, cx, cy + 0.4f, r * 0.92f, r * 0.92f, 5, -3.14159265f * 0.5f);
            DrawClosedPoly(dc, m_factory.Get(), pts, m_brush.Get(), sw, ss);
            break;
        case ShapeKind::Hexagon:
            BuildPolygonPoints(pts, cx, cy, r * 0.92f, r * 0.92f, 6, -3.14159265f * 0.5f);
            DrawClosedPoly(dc, m_factory.Get(), pts, m_brush.Get(), sw, ss);
            break;
        case ShapeKind::ArrowRight:
            pts = { {cx - r, cy - r * 0.32f}, {cx + r * 0.15f, cy - r * 0.32f}, {cx + r * 0.15f, cy - r * 0.72f}, {cx + r, cy}, {cx + r * 0.15f, cy + r * 0.72f}, {cx + r * 0.15f, cy + r * 0.32f}, {cx - r, cy + r * 0.32f} };
            DrawClosedPoly(dc, m_factory.Get(), pts, m_brush.Get(), sw, ss);
            break;
        case ShapeKind::ArrowLeft:
            pts = { {cx + r, cy - r * 0.32f}, {cx - r * 0.15f, cy - r * 0.32f}, {cx - r * 0.15f, cy - r * 0.72f}, {cx - r, cy}, {cx - r * 0.15f, cy + r * 0.72f}, {cx - r * 0.15f, cy + r * 0.32f}, {cx + r, cy + r * 0.32f} };
            DrawClosedPoly(dc, m_factory.Get(), pts, m_brush.Get(), sw, ss);
            break;
        case ShapeKind::ArrowUp:
            pts = { {cx - r * 0.32f, cy + r}, {cx - r * 0.32f, cy - r * 0.15f}, {cx - r * 0.72f, cy - r * 0.15f}, {cx, cy - r}, {cx + r * 0.72f, cy - r * 0.15f}, {cx + r * 0.32f, cy - r * 0.15f}, {cx + r * 0.32f, cy + r} };
            DrawClosedPoly(dc, m_factory.Get(), pts, m_brush.Get(), sw, ss);
            break;
        case ShapeKind::ArrowDown:
            pts = { {cx - r * 0.32f, cy - r}, {cx - r * 0.32f, cy + r * 0.15f}, {cx - r * 0.72f, cy + r * 0.15f}, {cx, cy + r}, {cx + r * 0.72f, cy + r * 0.15f}, {cx + r * 0.32f, cy + r * 0.15f}, {cx + r * 0.32f, cy - r} };
            DrawClosedPoly(dc, m_factory.Get(), pts, m_brush.Get(), sw, ss);
            break;
        case ShapeKind::Star4:
            BuildStarPoints(pts, cx, cy, r, r, 4, 0.38f);
            DrawClosedPoly(dc, m_factory.Get(), pts, m_brush.Get(), sw, ss);
            break;
        case ShapeKind::Star5:
            BuildStarPoints(pts, cx, cy + 0.3f, r, r, 5, 0.42f);
            DrawClosedPoly(dc, m_factory.Get(), pts, m_brush.Get(), sw, ss);
            break;
        case ShapeKind::Star6:
            BuildStarPoints(pts, cx, cy, r, r, 6, 0.48f);
            DrawClosedPoly(dc, m_factory.Get(), pts, m_brush.Get(), sw, ss);
            break;
        case ShapeKind::CalloutRounded:
            pts = {
                {cx - r, cy - r * 0.75f}, {cx + r, cy - r * 0.75f},
                {cx + r, cy + r * 0.35f}, {cx - r * 0.1f, cy + r * 0.35f},
                {cx - r * 0.55f, cy + r * 0.85f}, {cx - r * 0.45f, cy + r * 0.35f},
                {cx - r, cy + r * 0.35f}
            };
            DrawClosedPoly(dc, m_factory.Get(), pts, m_brush.Get(), sw, ss);
            break;
        case ShapeKind::CalloutOval:
            dc->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy - r * 0.12f), r * 0.95f, r * 0.62f), m_brush.Get(), sw);
            dc->DrawLine(D2D1::Point2F(cx - r * 0.45f, cy + r * 0.48f), D2D1::Point2F(cx - r * 0.7f, cy + r * 0.9f), m_brush.Get(), sw, ss);
            break;
        case ShapeKind::CalloutCloud:
            dc->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx - r * 0.35f, cy - r * 0.1f), r * 0.52f, r * 0.48f), m_brush.Get(), sw);
            dc->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx + r * 0.32f, cy - r * 0.1f), r * 0.52f, r * 0.48f), m_brush.Get(), sw);
            dc->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy - r * 0.32f), r * 0.56f, r * 0.46f), m_brush.Get(), sw);
            dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx - r * 0.58f, cy + r * 0.72f), r * 0.18f, r * 0.18f), m_brush.Get());
            break;
        default:
            break;
    }
}

} // namespace drawmee
