#pragma once

#include "app/AppState.h"
#include <d2d1_1.h>
#include <wrl/client.h>
#include <unordered_map>
#include <cstdint>

namespace drawmee {

struct GlassStyle {
    float cornerRadius = 18.0f;
    float blurStdDev = 0.72f;        // ~1.5px crystal micro-blur (NOT frosted)
    float refractionScale = 26.0f;   // DIP displacement near curved bezel
    float rimWidth = 15.0f;
    float tintTopAlpha = 0.34f;
    float tintBottomAlpha = 0.18f;
    float borderAlpha = 0.88f;
    float panelOpacity = 1.0f;
    float shadowOpacity = 1.0f;
    float shadowElevation = 1.0f;
    bool elevatedPopover = false;
    bool blueTintedAccent = false;
    bool darkMode = false;
};

class LiquidGlassRenderer {
public:
    bool Init(ID2D1DeviceContext* dc, ID2D1Factory1* factory);
    void Shutdown();
    void ClearCache();

    // Renders curved-edge refractive Liquid Glass over live sceneBitmap at rect
    void DrawGlassPanel(
        ID2D1DeviceContext* dc,
        ID2D1Bitmap1* sceneBitmap,
        const RectF& rect,
        const GlassStyle& style,
        bool enableRefraction = true
    );

    // Draws soft macOS ambient multi-stop shadow behind rounded panel
    void DrawAmbientShadow(
        ID2D1DeviceContext* dc,
        const RectF& rect,
        float cornerRadius,
        bool elevated = false,
        float opacity = 1.0f,
        float elevation = 1.0f
    );

private:
    struct CacheKey {
        uint16_t w;
        uint16_t h;
        uint16_t r;
        uint16_t rim;
        uint16_t dpi;
        bool operator==(const CacheKey& o) const {
            return w == o.w && h == o.h && r == o.r && rim == o.rim && dpi == o.dpi;
        }
    };
    struct CacheHash {
        size_t operator()(const CacheKey& k) const {
            return (static_cast<size_t>(k.w) << 48) ^
                   (static_cast<size_t>(k.h) << 32) ^
                   (static_cast<size_t>(k.r) << 18) ^
                   (static_cast<size_t>(k.rim) << 8) ^
                   static_cast<size_t>(k.dpi);
        }
    };

    ID2D1Bitmap1* GetOrBuildLensMap(ID2D1DeviceContext* dc, float w, float h, float r, float rimW);

    Microsoft::WRL::ComPtr<ID2D1Factory1> m_factory;
    Microsoft::WRL::ComPtr<ID2D1Effect> m_cropEffect;
    Microsoft::WRL::ComPtr<ID2D1Effect> m_translateEffect;
    Microsoft::WRL::ComPtr<ID2D1Effect> m_dispEffect;
    Microsoft::WRL::ComPtr<ID2D1Effect> m_blurEffect;
    Microsoft::WRL::ComPtr<ID2D1Effect> m_shadowEffect;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> m_shadowBrush;
    std::unordered_map<CacheKey, Microsoft::WRL::ComPtr<ID2D1Bitmap1>, CacheHash> m_lensCache;
};

} // namespace drawmee
