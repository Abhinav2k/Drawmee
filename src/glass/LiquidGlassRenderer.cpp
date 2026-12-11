#include "glass/LiquidGlassRenderer.h"

#include <d2d1effects.h>
#include <algorithm>
#include <cmath>
#include <vector>

namespace drawmee {

namespace {
inline float SdRoundedBox(float px, float py, float halfW, float halfH, float r) {
    float hx = std::max(0.0f, halfW - r);
    float hy = std::max(0.0f, halfH - r);
    float qx = std::fabs(px) - hx;
    float qy = std::fabs(py) - hy;
    float mx = std::max(qx, 0.0f);
    float my = std::max(qy, 0.0f);
    return std::sqrt(mx * mx + my * my) + std::min(std::max(qx, qy), 0.0f) - r;
}
} // namespace

bool LiquidGlassRenderer::Init(ID2D1DeviceContext* dc, ID2D1Factory1* factory) {
    m_factory = factory;
    if (!dc || !factory) return false;

    if (FAILED(dc->CreateEffect(CLSID_D2D1Crop, &m_cropEffect))) return false;
    if (FAILED(dc->CreateEffect(CLSID_D2D12DAffineTransform, &m_translateEffect))) return false;
    if (FAILED(dc->CreateEffect(CLSID_D2D1DisplacementMap, &m_dispEffect))) return false;
    if (FAILED(dc->CreateEffect(CLSID_D2D1GaussianBlur, &m_blurEffect))) return false;
    dc->CreateEffect(CLSID_D2D1Shadow, &m_shadowEffect);

    m_dispEffect->SetValue(D2D1_DISPLACEMENTMAP_PROP_X_CHANNEL_SELECT, D2D1_CHANNEL_SELECTOR_R);
    m_dispEffect->SetValue(D2D1_DISPLACEMENTMAP_PROP_Y_CHANNEL_SELECT, D2D1_CHANNEL_SELECTOR_G);
    m_blurEffect->SetValue(D2D1_GAUSSIANBLUR_PROP_OPTIMIZATION, D2D1_GAUSSIANBLUR_OPTIMIZATION_SPEED);
    m_blurEffect->SetValue(D2D1_GAUSSIANBLUR_PROP_BORDER_MODE, D2D1_BORDER_MODE_SOFT);

    dc->CreateSolidColorBrush(D2D1::ColorF(0.058f, 0.090f, 0.165f, 1.0f), &m_shadowBrush);
    return true;
}

void LiquidGlassRenderer::Shutdown() {
    m_lensCache.clear();
    m_shadowBrush.Reset();
    m_shadowEffect.Reset();
    m_blurEffect.Reset();
    m_dispEffect.Reset();
    m_translateEffect.Reset();
    m_cropEffect.Reset();
    m_factory.Reset();
}

void LiquidGlassRenderer::ClearCache() {
    m_lensCache.clear();
}

ID2D1Bitmap1* LiquidGlassRenderer::GetOrBuildLensMap(ID2D1DeviceContext* dc, float w, float h, float r, float rimW) {
    float dpiX = 96.0f, dpiY = 96.0f;
    dc->GetDpi(&dpiX, &dpiY);
    float dpiScale = std::max(0.5f, dpiX / 96.0f);

    // Build lens map at the device context's exact pixel DPI so CLSID_D2D1DisplacementMap
    // covers 100% of the rounded glass shape at 125%, 150%, and 200% Windows scaling.
    int iw = std::max(4, static_cast<int>(std::ceil(w * dpiScale)) + 1);
    int ih = std::max(4, static_cast<int>(std::ceil(h * dpiScale)) + 1);
    float dipW = iw / dpiScale;
    float dipH = ih / dpiScale;

    int ir = std::max(1, static_cast<int>(std::round(r)));
    int irim = std::max(2, static_cast<int>(std::round(rimW)));
    int idpi = std::max(72, static_cast<int>(std::round(dpiX)));

    CacheKey key{
        static_cast<uint16_t>(std::min(iw, 65000)),
        static_cast<uint16_t>(std::min(ih, 65000)),
        static_cast<uint16_t>(std::min(ir, 65000)),
        static_cast<uint16_t>(std::min(irim, 65000)),
        static_cast<uint16_t>(std::min(idpi, 65000))
    };

    auto it = m_lensCache.find(key);
    if (it != m_lensCache.end()) {
        return it->second.Get();
    }

    if (m_lensCache.size() > 64) {
        m_lensCache.clear();
    }

    float halfW = w * 0.5f;
    float halfH = h * 0.5f;
    float rad = std::min(r, std::min(halfW, halfH));

    // Smooth meniscus profile evaluated in DIPs, blurred cleanly in device pixels
    float sigmaDip = std::clamp(std::min(rimW * 0.48f, std::min(halfW, halfH) * 0.42f), 2.2f, 7.8f);
    float sigmaPx = sigmaDip * dpiScale;
    int kRadius = static_cast<int>(std::ceil(sigmaPx * 2.5f));
    int pad = kRadius + 2;
    int gw = iw + pad * 2;
    int gh = ih + pad * 2;

    std::vector<float> kWeights(kRadius * 2 + 1);
    float wSum = 0.0f;
    for (int i = -kRadius; i <= kRadius; ++i) {
        float wt = std::exp(-(i * i) / (2.0f * sigmaPx * sigmaPx));
        kWeights[i + kRadius] = wt;
        wSum += wt;
    }
    for (float& wt : kWeights) wt /= wSum;

    std::vector<float> height(static_cast<size_t>(gw) * gh, 0.0f);
    for (int gy = 0; gy < gh; ++gy) {
        float py = ((gy - pad) + 0.5f) / dpiScale - halfH;
        for (int gx = 0; gx < gw; ++gx) {
            float px = ((gx - pad) + 0.5f) / dpiScale - halfW;
            float sd = SdRoundedBox(px, py, halfW, halfH, rad);
            height[static_cast<size_t>(gy) * gw + gx] = std::clamp(0.5f - sd * dpiScale, 0.0f, 1.0f);
        }
    }

    std::vector<float> temp(static_cast<size_t>(gw) * gh, 0.0f);
    for (int gy = 0; gy < gh; ++gy) {
        const float* row = height.data() + static_cast<size_t>(gy) * gw;
        float* dst = temp.data() + static_cast<size_t>(gy) * gw;
        for (int gx = 0; gx < gw; ++gx) {
            float acc = 0.0f;
            for (int k = -kRadius; k <= kRadius; ++k) {
                int sx = std::clamp(gx + k, 0, gw - 1);
                acc += row[sx] * kWeights[k + kRadius];
            }
            dst[gx] = acc;
        }
    }

    for (int gy = 0; gy < gh; ++gy) {
        for (int gx = 0; gx < gw; ++gx) {
            float acc = 0.0f;
            for (int k = -kRadius; k <= kRadius; ++k) {
                int sy = std::clamp(gy + k, 0, gh - 1);
                acc += temp[static_cast<size_t>(sy) * gw + gx] * kWeights[k + kRadius];
            }
            height[static_cast<size_t>(gy) * gw + gx] = acc;
        }
    }

    std::vector<uint32_t> pixels(static_cast<size_t>(iw) * ih);
    const float edgeScalePx = sigmaPx * 1.18f;

    for (int y = 0; y < ih; ++y) {
        float py = (y + 0.5f) / dpiScale - halfH;
        float cyNorm = (halfH > 1.0f) ? (py / halfH) : 0.0f;
        int gy = y + pad;

        for (int x = 0; x < iw; ++x) {
            float px = (x + 0.5f) / dpiScale - halfW;
            float cxNorm = (halfW > 1.0f) ? (px / halfW) : 0.0f;
            int gx = x + pad;

            float dhdx = (height[static_cast<size_t>(gy) * gw + (gx + 1)] -
                          height[static_cast<size_t>(gy) * gw + (gx - 1)]) * 0.5f;
            float dhdy = (height[static_cast<size_t>(gy + 1) * gw + gx] -
                          height[static_cast<size_t>(gy - 1) * gw + gx]) * 0.5f;

            float dispX = (-dhdx * edgeScalePx) - cxNorm * 0.065f;
            float dispY = (-dhdy * edgeScalePx) - cyNorm * 0.065f;

            auto encode = [](float v) -> uint32_t {
                float clamped = std::clamp(v, -0.49f, 0.49f);
                int b = static_cast<int>(std::round((clamped + 0.5f) * 255.0f));
                return static_cast<uint32_t>(std::clamp(b, 0, 255));
            };

            uint32_t rByte = encode(dispX);
            uint32_t gByte = encode(dispY);
            pixels[static_cast<size_t>(y) * iw + x] = (0xFFu << 24) | (rByte << 16) | (gByte << 8) | 0x80u;
        }
    }
    (void)dipW;
    (void)dipH;

    D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
        D2D1_BITMAP_OPTIONS_NONE,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
        dpiX, dpiY
    );
    Microsoft::WRL::ComPtr<ID2D1Bitmap1> bmp;
    if (SUCCEEDED(dc->CreateBitmap(D2D1::SizeU(iw, ih), pixels.data(), iw * 4, &props, &bmp))) {
        m_lensCache.emplace(key, bmp);
        return bmp.Get();
    }
    return nullptr;
}

void LiquidGlassRenderer::DrawAmbientShadow(
    ID2D1DeviceContext* dc,
    const RectF& rect,
    float cornerRadius,
    bool elevated,
    float opacity,
    float elevation
) {
    if (!dc || rect.w <= 2.0f || rect.h <= 2.0f || opacity <= 0.005f) return;

    float op = std::clamp(opacity, 0.0f, 1.0f);
    float elev = std::clamp(elevation, 0.0f, 1.35f);

    if (m_shadowEffect && m_shadowBrush) {
        Microsoft::WRL::ComPtr<ID2D1CommandList> cmd;
        if (SUCCEEDED(dc->CreateCommandList(&cmd))) {
            Microsoft::WRL::ComPtr<ID2D1Image> prevTarget;
            D2D1::Matrix3x2F savedTx;
            dc->GetTarget(&prevTarget);
            dc->GetTransform(&savedTx);

            dc->SetTarget(cmd.Get());
            dc->SetTransform(D2D1::Matrix3x2F::Identity());
            m_shadowBrush->SetOpacity(1.0f);
            D2D1_ROUNDED_RECT localRR = D2D1::RoundedRect(D2D1::RectF(0.0f, 0.0f, rect.w, rect.h), cornerRadius, cornerRadius);
            dc->FillRoundedRectangle(localRR, m_shadowBrush.Get());
            dc->SetTarget(prevTarget.Get());
            dc->SetTransform(savedTx);
            cmd->Close();

            m_shadowEffect->SetInput(0, cmd.Get());
            m_shadowEffect->SetValue(D2D1_SHADOW_PROP_OPTIMIZATION, D2D1_SHADOW_OPTIMIZATION_BALANCED);

            if (elevated) {
                // Smoothly expanding & softening dual-layer ambient + contact shadow matched to spring elevation
                float ambStdDev = 3.2f + 10.8f * elev;
                float ambOffY   = 1.8f + 8.2f * elev;
                float ambAlpha  = 0.145f * op;
                m_shadowEffect->SetValue(D2D1_SHADOW_PROP_BLUR_STANDARD_DEVIATION, ambStdDev);
                m_shadowEffect->SetValue(D2D1_SHADOW_PROP_COLOR, D2D1::Vector4F(0.058f, 0.090f, 0.165f, ambAlpha));
                dc->DrawImage(m_shadowEffect.Get(), D2D1::Point2F(rect.x, rect.y + ambOffY));

                float keyStdDev = 1.4f + 2.6f * elev;
                float keyOffY   = 0.8f + 1.8f * elev;
                float keyAlpha  = 0.075f * op;
                m_shadowEffect->SetValue(D2D1_SHADOW_PROP_BLUR_STANDARD_DEVIATION, keyStdDev);
                m_shadowEffect->SetValue(D2D1_SHADOW_PROP_COLOR, D2D1::Vector4F(0.058f, 0.090f, 0.165f, keyAlpha));
                dc->DrawImage(m_shadowEffect.Get(), D2D1::Point2F(rect.x, rect.y + keyOffY));
            } else {
                float stdDev = 4.5f + 1.5f * elev;
                float alpha  = 0.095f * op;
                float offY   = 2.5f + 1.0f * elev;
                m_shadowEffect->SetValue(D2D1_SHADOW_PROP_BLUR_STANDARD_DEVIATION, stdDev);
                m_shadowEffect->SetValue(D2D1_SHADOW_PROP_COLOR, D2D1::Vector4F(0.058f, 0.090f, 0.165f, alpha));
                dc->DrawImage(m_shadowEffect.Get(), D2D1::Point2F(rect.x, rect.y + offY));
            }
            return;
        }
    }

    if (!m_shadowBrush) return;
    constexpr int steps = 8;
    for (int i = steps - 1; i >= 0; --i) {
        float t = static_cast<float>(i) / (steps - 1);
        float spread = (1.5f + t * (elevated ? (4.0f + 8.5f * elev) : 7.5f));
        float offY = 1.5f + t * (elevated ? (2.0f + 6.5f * elev) : 4.5f);
        float alpha = (elevated ? 0.022f : 0.014f) * (1.0f - t * 0.72f) * op;
        m_shadowBrush->SetOpacity(alpha);
        dc->FillRoundedRectangle(
            D2D1::RoundedRect(
                D2D1::RectF(rect.x - spread, rect.y - spread * 0.35f + offY,
                            rect.Right() + spread, rect.Bottom() + spread * 0.55f + offY),
                cornerRadius + spread * 0.35f, cornerRadius + spread * 0.35f),
            m_shadowBrush.Get()
        );
    }
}

void LiquidGlassRenderer::DrawGlassPanel(
    ID2D1DeviceContext* dc,
    ID2D1Bitmap1* sceneBitmap,
    const RectF& rect,
    const GlassStyle& style,
    bool enableRefraction
) {
    if (!dc || rect.w < 4.0f || rect.h < 4.0f || style.panelOpacity <= 0.005f) return;

    float r = std::min(style.cornerRadius, std::min(rect.w, rect.h) * 0.5f);

    DrawAmbientShadow(dc, rect, r, style.elevatedPopover, style.shadowOpacity, style.shadowElevation);

    D2D1_ROUNDED_RECT localRR = D2D1::RoundedRect(D2D1::RectF(0.0f, 0.0f, rect.w, rect.h), r, r);
    Microsoft::WRL::ComPtr<ID2D1RoundedRectangleGeometry> clipGeo;
    if (FAILED(m_factory->CreateRoundedRectangleGeometry(localRR, &clipGeo))) return;

    D2D1::Matrix3x2F prevTransform;
    dc->GetTransform(&prevTransform);
    dc->SetTransform(D2D1::Matrix3x2F::Translation(rect.x, rect.y) * prevTransform);

    D2D1_LAYER_PARAMETERS1 layerParams = D2D1::LayerParameters1(
        D2D1::RectF(0.0f, 0.0f, rect.w, rect.h),
        clipGeo.Get(),
        D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
        D2D1::Matrix3x2F::Identity(),
        std::clamp(style.panelOpacity, 0.0f, 1.0f),
        nullptr,
        D2D1_LAYER_OPTIONS1_NONE
    );
    dc->PushLayer(&layerParams, nullptr);

    if (sceneBitmap && m_cropEffect && m_translateEffect && m_dispEffect && m_blurEffect) {
        constexpr float pad = 34.0f;
        D2D1_SIZE_F sceneDip = sceneBitmap->GetSize();

        D2D1_RECT_F cropRect = D2D1::RectF(
            std::max(0.0f, rect.x - pad),
            std::max(0.0f, rect.y - pad),
            std::min(sceneDip.width, rect.Right() + pad),
            std::min(sceneDip.height, rect.Bottom() + pad)
        );

        m_cropEffect->SetInput(0, sceneBitmap);
        m_cropEffect->SetValue(D2D1_CROP_PROP_RECT, cropRect);

        m_translateEffect->SetInputEffect(0, m_cropEffect.Get());
        m_translateEffect->SetValue(
            D2D1_2DAFFINETRANSFORM_PROP_TRANSFORM_MATRIX,
            D2D1::Matrix3x2F::Translation(-rect.x, -rect.y)
        );

        ID2D1Bitmap1* lensBmp = enableRefraction
            ? GetOrBuildLensMap(dc, rect.w, rect.h, r, style.rimWidth)
            : nullptr;

        if (lensBmp && enableRefraction) {
            m_dispEffect->SetInputEffect(0, m_translateEffect.Get());
            m_dispEffect->SetInput(1, lensBmp);
            m_dispEffect->SetValue(D2D1_DISPLACEMENTMAP_PROP_SCALE, style.refractionScale);

            m_blurEffect->SetInputEffect(0, m_dispEffect.Get());
            m_blurEffect->SetValue(D2D1_GAUSSIANBLUR_PROP_STANDARD_DEVIATION, style.blurStdDev);
        } else {
            m_blurEffect->SetInputEffect(0, m_translateEffect.Get());
            m_blurEffect->SetValue(D2D1_GAUSSIANBLUR_PROP_STANDARD_DEVIATION, 1.8f);
        }

        dc->DrawImage(
            m_blurEffect.Get(),
            D2D1::Point2F(0.0f, 0.0f),
            D2D1::RectF(0.0f, 0.0f, rect.w, rect.h),
            D2D1_INTERPOLATION_MODE_LINEAR
        );
    }

    // Translucent Clear Glass optical wash
    Microsoft::WRL::ComPtr<ID2D1GradientStopCollection> washStops;
    D2D1_GRADIENT_STOP stops[3];
    if (style.darkMode) {
        if (style.blueTintedAccent) {
            stops[0] = { 0.0f,  D2D1::ColorF(0.06f, 0.15f, 0.28f, std::clamp(style.tintTopAlpha + 0.42f, 0.0f, 0.88f)) };
            stops[1] = { 0.55f, D2D1::ColorF(0.05f, 0.12f, 0.24f, std::clamp(style.tintBottomAlpha + 0.48f, 0.0f, 0.86f)) };
            stops[2] = { 1.0f,  D2D1::ColorF(0.07f, 0.14f, 0.26f, std::clamp(style.tintBottomAlpha + 0.44f, 0.0f, 0.86f)) };
        } else {
            stops[0] = { 0.0f,  D2D1::ColorF(0.065f, 0.082f, 0.118f, std::clamp(style.tintTopAlpha + 0.44f, 0.0f, 0.86f)) };
            stops[1] = { 0.52f, D2D1::ColorF(0.048f, 0.062f, 0.092f, std::clamp(style.tintBottomAlpha + 0.52f, 0.0f, 0.84f)) };
            stops[2] = { 1.0f,  D2D1::ColorF(0.055f, 0.072f, 0.105f, std::clamp(style.tintTopAlpha * 0.72f + 0.48f, 0.0f, 0.84f)) };
        }
    } else if (style.blueTintedAccent) {
        stops[0] = { 0.0f, D2D1::ColorF(0.90f, 0.96f, 1.00f, style.tintTopAlpha + 0.14f) };
        stops[1] = { 0.55f, D2D1::ColorF(0.88f, 0.94f, 0.99f, (style.tintTopAlpha + style.tintBottomAlpha) * 0.5f + 0.08f) };
        stops[2] = { 1.0f, D2D1::ColorF(0.95f, 0.98f, 1.00f, style.tintBottomAlpha + 0.10f) };
    } else {
        stops[0] = { 0.0f, D2D1::ColorF(1.0f, 1.0f, 1.0f, style.tintTopAlpha) };
        stops[1] = { 0.52f, D2D1::ColorF(0.97f, 0.985f, 1.0f, style.tintBottomAlpha) };
        stops[2] = { 1.0f, D2D1::ColorF(0.95f, 0.97f, 0.995f, style.tintTopAlpha * 0.72f) };
    }

    if (SUCCEEDED(dc->CreateGradientStopCollection(stops, 3, &washStops))) {
        Microsoft::WRL::ComPtr<ID2D1LinearGradientBrush> washBrush;
        if (SUCCEEDED(dc->CreateLinearGradientBrush(
                D2D1::LinearGradientBrushProperties(D2D1::Point2F(0, 0), D2D1::Point2F(0, rect.h)),
                washStops.Get(), &washBrush))) {
            dc->FillRoundedRectangle(localRR, washBrush.Get());
        }
    }

    // Top inner specular light catch sheen (macOS Liquid Glass crescent rim)
    Microsoft::WRL::ComPtr<ID2D1GradientStopCollection> sheenStops;
    D2D1_GRADIENT_STOP sheenData[3] = {
        { 0.0f,  D2D1::ColorF(1.0f, 1.0f, 1.0f, style.darkMode ? 0.14f : 0.44f) },
        { 0.45f, D2D1::ColorF(1.0f, 1.0f, 1.0f, style.darkMode ? 0.04f : 0.14f) },
        { 1.0f,  D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.00f) }
    };
    if (SUCCEEDED(dc->CreateGradientStopCollection(sheenData, 3, &sheenStops))) {
        Microsoft::WRL::ComPtr<ID2D1LinearGradientBrush> sheenBrush;
        if (SUCCEEDED(dc->CreateLinearGradientBrush(
                D2D1::LinearGradientBrushProperties(D2D1::Point2F(0, 0), D2D1::Point2F(0, rect.h * 0.48f)),
                sheenStops.Get(), &sheenBrush))) {
            dc->FillRoundedRectangle(localRR, sheenBrush.Get());
        }
    }

    dc->PopLayer();

    // Crisp outer specular bevel rim + subtle structural inner outline
    Microsoft::WRL::ComPtr<ID2D1GradientStopCollection> rimStops;
    D2D1_GRADIENT_STOP rimData[4] = {
        { 0.0f,  D2D1::ColorF(1.0f, 1.0f, 1.0f, style.darkMode ? 0.28f : style.borderAlpha) },
        { 0.35f, D2D1::ColorF(1.0f, 1.0f, 1.0f, style.darkMode ? 0.14f : 0.45f) },
        { 0.72f, D2D1::ColorF(style.darkMode ? 0.0f : 0.058f, style.darkMode ? 0.0f : 0.090f, style.darkMode ? 0.0f : 0.165f, style.darkMode ? 0.25f : 0.11f) },
        { 1.0f,  D2D1::ColorF(1.0f, 1.0f, 1.0f, style.darkMode ? 0.20f : 0.65f) }
    };
    if (SUCCEEDED(dc->CreateGradientStopCollection(rimData, 4, &rimStops))) {
        Microsoft::WRL::ComPtr<ID2D1LinearGradientBrush> rimBrush;
        if (SUCCEEDED(dc->CreateLinearGradientBrush(
                D2D1::LinearGradientBrushProperties(D2D1::Point2F(0, 0), D2D1::Point2F(rect.w * 0.25f, rect.h)),
                rimStops.Get(), &rimBrush))) {
            dc->DrawRoundedRectangle(
                D2D1::RoundedRect(D2D1::RectF(0.6f, 0.6f, rect.w - 0.6f, rect.h - 0.6f), std::max(1.0f, r - 0.6f), std::max(1.0f, r - 0.6f)),
                rimBrush.Get(),
                1.25f
            );
        }
    }

    // Hairline subtle outer definition
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> hairline;
    D2D1_COLOR_F hairCol = style.darkMode
        ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.10f)
        : D2D1::ColorF(0.058f, 0.090f, 0.165f, 0.085f);
    if (SUCCEEDED(dc->CreateSolidColorBrush(hairCol, &hairline))) {
        dc->DrawRoundedRectangle(
            D2D1::RoundedRect(D2D1::RectF(0.0f, 0.0f, rect.w, rect.h), r, r),
            hairline.Get(),
            0.85f
        );
    }

    dc->SetTransform(prevTransform);
}

} // namespace drawmee
