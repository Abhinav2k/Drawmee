#include "app/DrawmeeApp.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>

namespace drawmee {

bool DrawmeeApp::Init(HINSTANCE hInstance, bool demoMode, bool startWithBrushesOpen) {
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&m_wic)))) {
        return false;
    }

    Win32Window::Callbacks cb;
    cb.onResize = [this](int w, int h, float d) { OnResize(w, h, d); };
    cb.onPointerDown = [this](float x, float y, int b, uint32_t m) { OnPointerDown(x, y, b, m); };
    cb.onPointerMove = [this](float x, float y, uint32_t m) { OnPointerMove(x, y, m); };
    cb.onPointerUp   = [this](float x, float y, int b, uint32_t m) { OnPointerUp(x, y, b, m); };
    cb.onWheel       = [this](float x, float y, float d, bool h, uint32_t m) { OnWheel(x, y, d, h, m); };
    cb.onKey         = [this](uint32_t k, bool down, uint32_t m) { OnKey(k, down, m); };
    cb.onChar        = [this](wchar_t ch) { OnChar(ch); };
    cb.onRawInput    = [this](LPARAM lp) { OnRawInput(lp); };
    cb.onInputDeviceChange = [this]() { OnInputDeviceChange(); };
    cb.onActivateChanged   = [this](bool active) { OnActivateChanged(active); };
    cb.onMouseLeave  = [this]() { OnMouseLeave(); };
    cb.isCaptionDragRegion = [this](float x, float y) { return m_ui.IsCaptionDragPoint(x, y, m_state); };
    cb.onPaintNeeded = [this]() { m_needsRedraw = true; Render(); };
    cb.onCloseRequested = [this]() -> bool {
        if (m_forceExit) return true;
        if (!m_state.dirty && !m_state.placedShape.active && !m_state.selection.floatingBitmap) {
            return true;
        }
        if (m_state.menuTargetOpen) CloseMenu();
        m_state.exitPromptOpen = true;
        m_state.exitPromptSpring.target = 1.0f;
        m_needsRedraw = true;
        return false;
    };

    if (!m_window.Create(hInstance, L"Drawmee", 1440, 844, std::move(cb))) {
        return false;
    }

    if (!InitFonts()) return false;
    if (!InitDeviceResources()) return false;
    if (!CreateSizeDependentTargets(m_window.ClientWidthPx(), m_window.ClientHeightPx(), m_window.DpiScale())) {
        return false;
    }

    int initW = std::max(64, static_cast<int>(std::round(m_window.ClientWidthDip())));
    int initH = std::max(64, static_cast<int>(std::round(m_window.ClientHeightDip())));
    m_state.canvasWidth = initW;
    m_state.canvasHeight = initH;

    if (!m_canvas.Init(m_dc.Get(), m_d2dFactory.Get(), m_wic.Get(), initW, initH)) {
        return false;
    }
    m_canvas.SyncLayerMeta(m_state.layers);

    m_glass.Init(m_dc.Get(), m_d2dFactory.Get());
    m_icons.Init(m_dc.Get(), m_d2dFactory.Get());
    m_touchpad.Init(m_window.Handle());
    m_touchpad.SetGlobalGestureCallback([this](const TouchpadContactEvent& ev) {
        HandleTouchpadContactFrame(ev);
        m_needsRedraw = true;
        m_window.RequestRepaint();
    });
    SyncTouchpadDeviceInfo();

    {
        float dashes[] = { 6.0f, 5.0f };
        D2D1_STROKE_STYLE_PROPERTIES sp = D2D1::StrokeStyleProperties(
            D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
            D2D1_LINE_JOIN_ROUND, 4.0f, D2D1_DASH_STYLE_CUSTOM, 0.0f
        );
        m_d2dFactory->CreateStrokeStyle(&sp, dashes, 2, &m_padDashStroke);
    }
    if (FAILED(m_dwrite->CreateTextFormat(L"Inter", m_fontCollection.Get(), DWRITE_FONT_WEIGHT_SEMI_BOLD,
            DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 11.5f, L"en-US", &m_padBadgeFmt))) {
        m_dwrite->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD,
            DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 11.5f, L"en-US", &m_padBadgeFmt);
    }
    if (m_padBadgeFmt) {
        m_padBadgeFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        m_padBadgeFmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }

    UIActionCallbacks uiCb;
    uiCb.onClose = [this]() { m_window.Close(); };
    uiCb.onMinimize = [this]() { m_window.Minimize(); };
    uiCb.onMaximizeRestore = [this]() { m_window.ToggleMaximizeRestore(); };

    uiCb.onNewProject = [this]() {
        CreateNewProject(CanvasBgPreset::White);
        CloseMenu();
    };
    uiCb.onNewProjectWithBg = [this](CanvasBgPreset preset) {
        CreateNewProject(preset);
        CloseMenu();
    };
    uiCb.onResolveExitPrompt = [this](int choice) {
        m_state.exitPromptOpen = false;
        m_state.exitPromptSpring.target = 0.0f;
        m_needsRedraw = true;
        if (choice == 1) {
            CommitActiveText();
            CommitActiveShape();
            m_canvas.CommitFloatingSelection(m_state.selection);
            std::wstring path = m_state.filePath;
            if (path.empty()) path = m_window.ShowSaveImageDialog(m_state.docTitle);
            if (path.empty()) return;
            if (m_canvas.SaveToFile(path)) {
                m_state.filePath = path;
                m_state.docTitle = std::filesystem::path(path).filename().wstring();
                m_state.dirty = false;
                m_forceExit = true;
                m_window.ForceClose();
            }
        } else if (choice == 2) {
            m_forceExit = true;
            m_window.ForceClose();
        }
    };
    uiCb.onResolveImageLinesPrompt = [this](bool includeLines) {
        m_state.imageLinesPromptOpen = false;
        m_state.imageLinesSpring.target = 0.0f;
        if (m_state.pendingImageObjId == 0) return;

        if (includeLines) {
            std::vector<uint64_t> ids;
            ids.push_back(m_state.pendingImageObjId);
            ids.insert(ids.end(), m_state.pendingOverlapIds.begin(), m_state.pendingOverlapIds.end());
            m_canvas.LiftObjectsToSelection(ids, m_state.selection);
            m_state.ShowToast(L"Selected image with lines", 1.6);
        } else {
            RectF sbBounds{};
            auto sbBmp = m_canvas.CompositeObjectsToBitmap(m_state.pendingOverlapIds, sbBounds);
            m_canvas.LiftObjectsToSelection({ m_state.pendingImageObjId }, m_state.selection, m_state.pendingOverlapIds);
            if (sbBmp) {
                m_state.slideBack.active = true;
                m_state.slideBack.bounds = sbBounds;
                m_state.slideBack.bitmap = sbBmp;
                m_state.slideBack.progress = 0.0f;
                m_state.slideBack.hiddenObjIds = m_state.pendingOverlapIds;
            }
            m_state.ShowToast(L"Image separated \u2014 lines returned", 1.6);
        }
        m_state.pendingImageObjId = 0;
        m_state.pendingOverlapIds.clear();
        m_state.dirty = true;
        m_needsRedraw = true;
    };
    uiCb.onOpenMenu = [this]() { OpenMenu(); };
    uiCb.onCloseMenu = [this]() { CloseMenu(); };

    uiCb.onOpenFile = [this]() {
        std::wstring path = m_window.ShowOpenImageDialog();
        if (!path.empty()) {
            int w = 0, h = 0;
            if (m_canvas.LoadFromFile(path, w, h)) {
                m_state.canvasWidth = w;
                m_state.canvasHeight = h;
                m_state.fillViewport = false;
                m_state.zoom = 1.0f;
                m_state.panX = std::max(0.0f, (m_window.ClientWidthDip() - w) * 0.5f);
                m_state.panY = std::max(0.0f, (m_window.ClientHeightDip() - h) * 0.5f);
                m_state.filePath = path;
                m_state.docTitle = std::filesystem::path(path).filename().wstring();
                m_state.dirty = false;
                m_canvas.SyncLayerMeta(m_state.layers);
                SyncScrollTargetsFromState();
                if (m_state.menuTargetOpen) CloseMenu();
                m_needsRedraw = true;
            }
        }
    };
    uiCb.onSaveFile = [this]() {
        std::wstring path = m_state.filePath;
        if (path.empty()) path = m_window.ShowSaveImageDialog(m_state.docTitle);
        if (!path.empty() && m_canvas.SaveToFile(path)) {
            m_state.filePath = path;
            m_state.docTitle = std::filesystem::path(path).filename().wstring();
            m_state.dirty = false;
            m_state.ShowToast(L"Saved " + m_state.docTitle);
            m_needsRedraw = true;
        }
    };
    uiCb.onExportFile = [this]() {
        std::wstring path = m_window.ShowSaveImageDialog(m_state.docTitle);
        if (!path.empty() && m_canvas.SaveToFile(path)) {
            m_state.ShowToast(L"Exported PNG to " + std::filesystem::path(path).filename().wstring());
            m_needsRedraw = true;
        }
    };
    uiCb.onUndo = [this]() {
        if (m_canvas.Undo()) {
            m_state.canvasWidth = m_canvas.Width();
            m_state.canvasHeight = m_canvas.Height();
            m_canvas.SyncLayerMeta(m_state.layers);
            m_state.activeLayerIndex = m_canvas.ActiveLayerIndex();
            m_needsRedraw = true;
        }
    };
    uiCb.onRedo = [this]() {
        if (m_canvas.Redo()) {
            m_state.canvasWidth = m_canvas.Width();
            m_state.canvasHeight = m_canvas.Height();
            m_canvas.SyncLayerMeta(m_state.layers);
            m_state.activeLayerIndex = m_canvas.ActiveLayerIndex();
            m_needsRedraw = true;
        }
    };

    uiCb.onToggleGrid = [this]() {
        m_state.showGrid = !m_state.showGrid;
        m_needsRedraw = true;
    };
    uiCb.onToggleRefraction = [this]() {
        m_state.glassRefraction = !m_state.glassRefraction;
        m_needsRedraw = true;
    };
    uiCb.onToggleDarkMode = [this]() {
        m_state.darkMode = !m_state.darkMode;
        m_state.ShowToast(m_state.darkMode ? L"Dark Mode enabled" : L"Light Mode enabled", 1.8);
        m_needsRedraw = true;
    };
    uiCb.onClearCanvas = [this]() {
        m_canvas.ClearAll(true);
        m_state.selection.active = false;
        m_state.selection.floatingBitmap.Reset();
        m_state.dirty = true;
        m_needsRedraw = true;
    };
    uiCb.onPaintDemoWaves = [this]() {
        m_canvas.PaintDemoWaves();
        m_state.dirty = true;
        m_needsRedraw = true;
    };

    uiCb.onCropToSelection = [this]() {
        if (m_canvas.CropToSelection(m_state.selection)) {
            m_state.canvasWidth = m_canvas.Width();
            m_state.canvasHeight = m_canvas.Height();
            m_state.fillViewport = false;
            m_state.panX = std::max(0.0f, (m_window.ClientWidthDip() - m_state.canvasWidth * m_state.zoom) * 0.5f);
            m_state.panY = std::max(0.0f, (m_window.ClientHeightDip() - m_state.canvasHeight * m_state.zoom) * 0.5f);
            m_state.dirty = true;
            m_needsRedraw = true;
        } else {
            m_state.ShowToast(L"Draw a Selection marquee first to Crop");
            m_needsRedraw = true;
        }
    };
    uiCb.onRotate = [this](int degCW) {
        if (m_state.placedShape.active) {
            m_state.placedShape.angleDeg += static_cast<float>(degCW);
            m_needsRedraw = true;
            return;
        }
        m_canvas.CommitFloatingSelection(m_state.selection);
        m_state.selection.active = false;
        m_canvas.RotateDocument(degCW);
        m_state.canvasWidth = m_canvas.Width();
        m_state.canvasHeight = m_canvas.Height();
        m_state.dirty = true;
        m_needsRedraw = true;
    };
    uiCb.onFlip = [this](bool horiz) {
        if (m_state.placedShape.active) {
            if (horiz) m_state.placedShape.flippedH = !m_state.placedShape.flippedH;
            else m_state.placedShape.flippedV = !m_state.placedShape.flippedV;
            m_needsRedraw = true;
            return;
        }
        m_canvas.CommitFloatingSelection(m_state.selection);
        m_canvas.FlipDocument(horiz);
        m_state.dirty = true;
        m_needsRedraw = true;
    };
    uiCb.onInvertColors = [this]() {
        if (m_state.placedShape.active) {
            m_state.placedShape.inverted = !m_state.placedShape.inverted;
            m_needsRedraw = true;
            return;
        }
        m_canvas.InvertActiveLayerColors();
        m_state.dirty = true;
        m_needsRedraw = true;
    };
    uiCb.onResizeCanvas = [this](int w, int h, bool stretch) {
        m_canvas.ResizeDocument(w, h, stretch);
        m_state.canvasWidth = m_canvas.Width();
        m_state.canvasHeight = m_canvas.Height();
        m_state.fillViewport = false;
        m_state.zoom = 1.0f;
        m_state.panX = std::max(0.0f, (m_window.ClientWidthDip() - w) * 0.5f);
        m_state.panY = std::max(0.0f, (m_window.ClientHeightDip() - h) * 0.5f);
        SyncScrollTargetsFromState();
        m_state.dirty = true;
        m_needsRedraw = true;
    };
    uiCb.onSetZoom = [this](float z) {
        m_zoomAnchorDipX = m_window.ClientWidthDip() * 0.5f;
        m_zoomAnchorDipY = m_window.ClientHeightDip() * 0.5f;
        m_targetZoom = std::clamp(z, 0.25f, 4.0f);
        m_smoothZoomActive = true;
        m_needsRedraw = true;
    };
    uiCb.onResetView = [this]() {
        int vw = std::max(64, static_cast<int>(std::round(m_window.ClientWidthDip())));
        int vh = std::max(64, static_cast<int>(std::round(m_window.ClientHeightDip())));
        m_state.fillViewport = true;
        m_state.zoom = 1.0f;
        m_state.panX = 0.0f;
        m_state.panY = 0.0f;
        SyncScrollTargetsFromState();
        m_canvas.ResizeDocument(vw, vh, false);
        m_state.canvasWidth = m_canvas.Width();
        m_state.canvasHeight = m_canvas.Height();
        m_needsRedraw = true;
    };

    uiCb.onSelectAll = [this]() {
        m_canvas.CommitFloatingSelection(m_state.selection);
        m_state.selection.active = true;
        m_state.selection.x = 0.0f;
        m_state.selection.y = 0.0f;
        m_state.selection.w = static_cast<float>(m_canvas.Width());
        m_state.selection.h = static_cast<float>(m_canvas.Height());
        m_state.activeTool = ToolKind::SelectRect;
        m_needsRedraw = true;
    };
    uiCb.onDeleteSelection = [this]() {
        if (m_state.selection.active) {
            if (m_state.selection.floatingBitmap) {
                m_state.selection.floatingBitmap.Reset();
            } else {
                m_canvas.DeleteSelectionArea(m_state.selection);
            }
            m_state.selection.active = false;
            m_state.dirty = true;
            m_needsRedraw = true;
        }
    };
    uiCb.onDeselect = [this]() {
        m_canvas.CommitFloatingSelection(m_state.selection);
        m_state.selection.active = false;
        m_needsRedraw = true;
    };

    uiCb.onAddLayer = [this]() {
        wchar_t name[32];
        std::swprintf(name, 32, L"Layer %zu", m_state.layers.size() + 1);
        m_state.activeLayerIndex = m_canvas.AddLayer(name);
        m_canvas.SyncLayerMeta(m_state.layers);
        m_needsRedraw = true;
    };
    uiCb.onDeleteLayer = [this](int idx) {
        if (m_canvas.DeleteLayer(idx)) {
            m_canvas.SyncLayerMeta(m_state.layers);
            m_state.activeLayerIndex = m_canvas.ActiveLayerIndex();
            m_needsRedraw = true;
        }
    };
    uiCb.onSelectLayer = [this](int idx) {
        m_canvas.SetActiveLayerIndex(idx);
        m_state.activeLayerIndex = m_canvas.ActiveLayerIndex();
        m_needsRedraw = true;
    };
    uiCb.onToggleLayerVisible = [this](int idx, bool vis) {
        m_canvas.SetLayerVisible(idx, vis);
        m_canvas.SyncLayerMeta(m_state.layers);
        m_needsRedraw = true;
    };
    uiCb.onTogglePaintPad = [this]() {
        if (m_state.paintPadEnabled) ExitPaintPadMode();
        else EnterPaintPadPlacing();
    };
    uiCb.onExitPaintPad = [this]() { ExitPaintPadMode(); };
    uiCb.onRepositionPaintPad = [this]() { EnterPaintPadPlacing(); };
    uiCb.onSetPadCalibration = [this](float sc) {
        m_state.padCalibrationScale = std::clamp(sc, 0.50f, 2.0f);
        if (m_state.paintPadEnabled) {
            UpdatePaintPadPlacement(m_lastMouseDipX, m_lastMouseDipY);
        }
        m_needsRedraw = true;
    };
    uiCb.onInsertImageHere = [this](float ax, float ay) {
        StartInsertImageAt(ax, ay);
    };
    uiCb.onPickColorAt = [this](float cx, float cy) {
        ColorF4 picked = m_canvas.PickCompositeColor(static_cast<int>(std::round(cx)), static_cast<int>(std::round(cy)));
        if (m_state.activeColorSlot == 2) m_state.color2 = picked;
        else m_state.color1 = picked;
        m_state.ShowToast(L"Color sampled", 1.4);
        m_needsRedraw = true;
    };

    m_ui.Init(m_dc.Get(), m_d2dFactory.Get(), m_dwrite.Get(), m_fontCollection.Get(), &m_glass, &m_icons, std::move(uiCb));
    m_ui.Layout(m_window.ClientWidthDip(), m_window.ClientHeightDip(), m_state);

    if (demoMode) {
        m_canvas.PaintDemoWaves();
        m_state.dirty = false;
    }
    if (startWithBrushesOpen) {
        m_state.openPopover = PopoverKind::Brushes;
        m_state.animatingPopover = PopoverKind::Brushes;
        m_state.popoverSpring.value = 1.0f;
        m_state.popoverSpring.target = 1.0f;
    }

    m_needsRedraw = true;
    Render();
    return true;
}

void DrawmeeApp::Shutdown() {
    m_touchpad.Shutdown();
    m_padDashStroke.Reset();
    m_padBadgeFmt.Reset();
    m_ui.Shutdown();
    m_icons.Shutdown();
    m_glass.Shutdown();
    m_canvas.Shutdown();
    DiscardSizeDependentTargets();
    if (m_dwrite && m_inMemFontLoader) {
        m_dwrite->UnregisterFontFileLoader(m_inMemFontLoader.Get());
    }
    m_inMemFontLoader.Reset();
    m_fontCollection.Reset();
    m_canvasTextFmt.Reset();
    m_dwrite.Reset();
    m_dc.Reset();
    m_d2dDevice.Reset();
    m_d2dFactory.Reset();
    m_swapChain.Reset();
    m_d3dContext.Reset();
    m_d3dDevice.Reset();
    m_wic.Reset();
}

bool DrawmeeApp::InitFonts() {
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory5), reinterpret_cast<IUnknown**>(m_dwrite.GetAddressOf())))) {
        return false;
    }

    wchar_t exePath[MAX_PATH]{};
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    std::filesystem::path fontDir = std::filesystem::path(exePath).parent_path() / L"assets" / L"fonts";

    if (std::filesystem::exists(fontDir) &&
        SUCCEEDED(m_dwrite->CreateInMemoryFontFileLoader(&m_inMemFontLoader)) &&
        SUCCEEDED(m_dwrite->RegisterFontFileLoader(m_inMemFontLoader.Get()))) {
        Microsoft::WRL::ComPtr<IDWriteFontSetBuilder1> fsBuilder;
        if (SUCCEEDED(m_dwrite->CreateFontSetBuilder(&fsBuilder))) {
            const wchar_t* files[4] = {
                L"Inter-Regular.ttf", L"Inter-Medium.ttf", L"Inter-SemiBold.ttf", L"Inter-Bold.ttf"
            };
            for (const auto* f : files) {
                std::filesystem::path fp = fontDir / f;
                std::ifstream in(fp, std::ios::binary | std::ios::ate);
                if (!in) continue;
                auto sz = static_cast<size_t>(in.tellg());
                in.seekg(0, std::ios::beg);
                std::vector<uint8_t> bytes(sz);
                if (in.read(reinterpret_cast<char*>(bytes.data()), sz)) {
                    // Load private font into Windows GDI as well + DirectWrite InMemory loader
                    AddFontResourceExW(fp.c_str(), FR_PRIVATE, 0);
                    Microsoft::WRL::ComPtr<IDWriteFontFile> ff;
                    if (SUCCEEDED(m_inMemFontLoader->CreateInMemoryFontFileReference(
                            m_dwrite.Get(), bytes.data(), static_cast<UINT32>(bytes.size()), nullptr, &ff))) {
                        fsBuilder->AddFontFile(ff.Get());
                    }
                }
            }
            Microsoft::WRL::ComPtr<IDWriteFontSet> fontSet;
            if (SUCCEEDED(fsBuilder->CreateFontSet(&fontSet)) && fontSet->GetFontCount() > 0) {
                m_dwrite->CreateFontCollectionFromFontSet(fontSet.Get(), &m_fontCollection);
            }
        }
    }

    m_dwrite->CreateTextFormat(
        L"Inter", m_fontCollection.Get(),
        DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
        22.0f, L"en-US", &m_canvasTextFmt
    );
    return true;
}

bool DrawmeeApp::InitDeviceResources() {
    D2D1_FACTORY_OPTIONS opts{};
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory1), &opts, reinterpret_cast<void**>(m_d2dFactory.GetAddressOf())))) {
        return false;
    }

    UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
    D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0 };
    HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, levels, ARRAYSIZE(levels),
                                   D3D11_SDK_VERSION, &m_d3dDevice, nullptr, &m_d3dContext);
    if (FAILED(hr)) {
        hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flags, levels, ARRAYSIZE(levels),
                               D3D11_SDK_VERSION, &m_d3dDevice, nullptr, &m_d3dContext);
    }
    if (FAILED(hr)) return false;

    Microsoft::WRL::ComPtr<IDXGIDevice> dxgiDevice;
    if (FAILED(m_d3dDevice.As(&dxgiDevice))) return false;
    if (FAILED(m_d2dFactory->CreateDevice(dxgiDevice.Get(), &m_d2dDevice))) return false;
    if (FAILED(m_d2dDevice->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &m_dc))) return false;

    Microsoft::WRL::ComPtr<IDXGIAdapter> adapter;
    Microsoft::WRL::ComPtr<IDXGIFactory2> dxgiFactory;
    if (FAILED(dxgiDevice->GetAdapter(&adapter))) return false;
    if (FAILED(adapter->GetParent(IID_PPV_ARGS(&dxgiFactory)))) return false;

    DXGI_SWAP_CHAIN_DESC1 scDesc{};
    scDesc.Width = static_cast<UINT>(std::max(1, m_window.ClientWidthPx()));
    scDesc.Height = static_cast<UINT>(std::max(1, m_window.ClientHeightPx()));
    scDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    scDesc.SampleDesc.Count = 1;
    scDesc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    scDesc.BufferCount = 2;
    scDesc.Scaling = DXGI_SCALING_NONE;
    scDesc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    scDesc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;

    if (FAILED(dxgiFactory->CreateSwapChainForHwnd(dxgiDevice.Get(), m_window.Handle(), &scDesc, nullptr, nullptr, &m_swapChain))) {
        return false;
    }
    return true;
}

void DrawmeeApp::DiscardSizeDependentTargets() {
    if (m_dc) m_dc->SetTarget(nullptr);
    m_backBufferBitmap.Reset();
    m_sceneBitmap.Reset();
}

bool DrawmeeApp::CreateSizeDependentTargets(int widthPx, int heightPx, float dpiScale) {
    if (!m_dc || !m_swapChain || widthPx <= 0 || heightPx <= 0) return false;
    DiscardSizeDependentTargets();

    HRESULT hr = m_swapChain->ResizeBuffers(0, static_cast<UINT>(widthPx), static_cast<UINT>(heightPx), DXGI_FORMAT_UNKNOWN, 0);
    if (FAILED(hr)) return false;

    Microsoft::WRL::ComPtr<IDXGISurface> backSurface;
    if (FAILED(m_swapChain->GetBuffer(0, IID_PPV_ARGS(&backSurface)))) return false;

    float dpi = 96.0f * dpiScale;
    D2D1_BITMAP_PROPERTIES1 bbProps = D2D1::BitmapProperties1(
        D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE),
        dpi, dpi
    );
    if (FAILED(m_dc->CreateBitmapFromDxgiSurface(backSurface.Get(), &bbProps, &m_backBufferBitmap))) return false;

    // Scene bitmap IS drawable as input to CLSID_D2D1DisplacementMap
    D2D1_BITMAP_PROPERTIES1 sceneProps = D2D1::BitmapProperties1(
        D2D1_BITMAP_OPTIONS_TARGET,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
        dpi, dpi
    );
    if (FAILED(m_dc->CreateBitmap(D2D1::SizeU(widthPx, heightPx), nullptr, 0, &sceneProps, &m_sceneBitmap))) {
        return false;
    }

    m_dc->SetDpi(dpi, dpi);
    return true;
}

void DrawmeeApp::OnResize(int widthPx, int heightPx, float dpiScale) {
    if (!m_dc) return;
    CreateSizeDependentTargets(widthPx, heightPx, dpiScale);
    if (m_state.fillViewport && m_canvas.Width() > 0) {
        int vw = std::max(64, static_cast<int>(std::round(widthPx / dpiScale)));
        int vh = std::max(64, static_cast<int>(std::round(heightPx / dpiScale)));
        if (!m_state.dirty) {
            m_canvas.ResizeDocument(vw, vh, false);
        } else if (vw > m_canvas.Width() || vh > m_canvas.Height()) {
            m_canvas.ResizeDocument(std::max(vw, m_canvas.Width()), std::max(vh, m_canvas.Height()), false);
        }
        m_state.canvasWidth = m_canvas.Width();
        m_state.canvasHeight = m_canvas.Height();
    }
    m_ui.Layout(widthPx / dpiScale, heightPx / dpiScale, m_state);
    m_needsRedraw = true;
    Render();
}

CanvasPoint DrawmeeApp::DipToCanvas(float xDip, float yDip) const {
    return {
        (xDip - m_state.panX) / std::max(0.05f, m_state.zoom),
        (yDip - m_state.panY) / std::max(0.05f, m_state.zoom)
    };
}

void DrawmeeApp::ApplyMenuTimeline(float u) {
    u = std::clamp(u, 0.0f, 1.0f);
    m_state.menuTimeline = u;

    auto easeOutCubic = [](float t) {
        t = std::clamp(t, 0.0f, 1.0f);
        float inv = 1.0f - t;
        return 1.0f - inv * inv * inv;
    };
    auto easeInOutQuad = [](float t) {
        t = std::clamp(t, 0.0f, 1.0f);
        return (t < 0.5f) ? (2.0f * t * t) : (1.0f - std::pow(-2.0f * t + 2.0f, 2.0f) * 0.5f);
    };
    auto smoothstep = [](float e0, float e1, float x) {
        float t = std::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
        return t * t * (3.0f - 2.0f * t);
    };

    m_state.menuChromeProgress = easeOutCubic(u / 0.38f);
    m_state.menuPastelProgress = easeInOutQuad((u - 0.10f) / 0.76f);
    m_state.menuItemsAlpha     = smoothstep(0.66f, 1.00f, u);
    m_state.menuOpen           = (u > 0.001f);
}

void DrawmeeApp::OpenMenu() {
    CommitActiveText();
    m_ui.ClosePopover(m_state);
    if (m_state.paintPadEnabled) {
        ExitPaintPadMode();
    }
    m_state.toastRemainingSec = 0.0;
    m_state.toastMessage.clear();
    m_state.menuTargetOpen = true;
    m_state.menuAnimating = true;
    m_state.menuOpen = true;
    UpdateCursor(m_lastMouseDipX, m_lastMouseDipY);
    m_needsRedraw = true;
}

void DrawmeeApp::CloseMenu() {
    m_state.menuTargetOpen = false;
    m_state.menuAnimating = true;
    UpdateCursor(m_lastMouseDipX, m_lastMouseDipY);
    m_needsRedraw = true;
}

void DrawmeeApp::CreateNewProject(CanvasBgPreset preset) {
    CommitActiveText();
    CommitActiveShape();
    m_canvas.CommitFloatingSelection(m_state.selection);
    m_state.selection.active = false;
    int vw = std::max(64, static_cast<int>(std::round(m_window.ClientWidthDip())));
    int vh = std::max(64, static_cast<int>(std::round(m_window.ClientHeightDip())));
    m_state.fillViewport = true;
    m_state.zoom = 1.0f;
    m_state.panX = 0.0f;
    m_state.panY = 0.0f;
    m_canvas.ResizeDocument(vw, vh, false);
    m_canvas.ClearAll(true);
    if (preset == CanvasBgPreset::Dark) {
        m_canvas.FloodFill(0, 0, ColorF4{ 0.09f, 0.11f, 0.14f, 1.0f }, 255);
    } else if (preset == CanvasBgPreset::SelectedColor) {
        m_canvas.FloodFill(0, 0, m_state.color1, 255);
    }
    m_canvas.SyncLayerMeta(m_state.layers);
    m_state.activeLayerIndex = m_canvas.ActiveLayerIndex();
    m_state.canvasWidth = m_canvas.Width();
    m_state.canvasHeight = m_canvas.Height();
    m_state.filePath.clear();
    m_state.docTitle = L"Untitled.drawmee";
    m_state.dirty = false;
    SyncScrollTargetsFromState();
    m_state.ShowToast(preset == CanvasBgPreset::Dark ? L"Created dark canvas"
                      : (preset == CanvasBgPreset::SelectedColor ? L"Created colored canvas" : L"Created new canvas"), 1.8);
    m_needsRedraw = true;
}

void DrawmeeApp::CommitActiveShape() {
    if (!m_state.placedShape.active) return;
    const auto& s = m_state.placedShape;
    auto invCol = [&](const ColorF4& c) -> ColorF4 {
        if (!s.inverted) return c;
        return { 1.0f - c.r, 1.0f - c.g, 1.0f - c.b, c.a };
    };
    ColorF4 c1 = invCol(s.color1);
    ColorF4 c2 = invCol(s.color2);
    float x0 = s.x + s.u0 * s.w;
    float y0 = s.y + s.v0 * s.h;
    float x1 = s.x + s.u1 * s.w;
    float y1 = s.y + s.v1 * s.h;

    if (std::fabs(s.angleDeg) < 0.01f && !s.flippedH && !s.flippedV) {
        AppState tmp = m_state;
        tmp.color1 = c1;
        tmp.color2 = c2;
        tmp.shapeOutline = s.outline;
        tmp.shapeFill = s.fill;
        tmp.shapeThickness = s.thickness;
        tmp.opacity = s.opacity;
        m_canvas.CommitShape(s.kind, x0, y0, x1, y1, tmp);
    } else {
        float diag = std::hypot(s.w, s.h) + s.thickness * 2.0f + 24.0f;
        float cx = s.x + s.w * 0.5f;
        float cy = s.y + s.h * 0.5f;
        int ix = std::clamp(static_cast<int>(std::floor(cx - diag * 0.5f)), 0, m_canvas.Width() - 1);
        int iy = std::clamp(static_cast<int>(std::floor(cy - diag * 0.5f)), 0, m_canvas.Height() - 1);
        int rx = std::clamp(static_cast<int>(std::ceil(cx + diag * 0.5f)), ix + 1, m_canvas.Width());
        int ry = std::clamp(static_cast<int>(std::ceil(cy + diag * 0.5f)), iy + 1, m_canvas.Height());
        int iw = rx - ix;
        int ih = ry - iy;
        if (iw >= 1 && ih >= 1) {
            auto bmp = m_canvas.CreateTargetBitmap(iw, ih, false);
            if (bmp) {
                Microsoft::WRL::ComPtr<ID2D1Image> prevTarget;
                m_dc->GetTarget(&prevTarget);
                float dpiX = 96.0f, dpiY = 96.0f;
                m_dc->GetDpi(&dpiX, &dpiY);

                m_dc->SetTarget(bmp.Get());
                m_dc->SetDpi(96.0f, 96.0f);
                m_dc->BeginDraw();
                m_dc->SetTransform(D2D1::Matrix3x2F::Identity());
                m_dc->Clear(D2D1::ColorF(0, 0, 0, 0));

                D2D1_MATRIX_3X2_F localTx =
                    D2D1::Matrix3x2F::Scale(s.flippedH ? -1.0f : 1.0f, s.flippedV ? -1.0f : 1.0f, D2D1::Point2F(cx, cy)) *
                    D2D1::Matrix3x2F::Rotation(s.angleDeg, D2D1::Point2F(cx, cy)) *
                    D2D1::Matrix3x2F::Translation(static_cast<float>(-ix), static_cast<float>(-iy));
                m_dc->SetTransform(localTx);
                m_canvas.RenderShapeOnDC(m_dc.Get(), s.kind, x0, y0, x1, y1, c1, c2, s.outline, s.fill, s.thickness, s.opacity);
                m_dc->EndDraw();

                m_dc->SetTransform(D2D1::Matrix3x2F::Identity());
                m_dc->SetDpi(dpiX, dpiY);
                m_dc->SetTarget(prevTarget.Get());
                m_canvas.StampBitmap(bmp.Get(), { static_cast<float>(ix), static_cast<float>(iy), static_cast<float>(iw), static_cast<float>(ih) }, 1.0f);
            }
        }
    }

    m_state.placedShape.active = false;
    m_state.dirty = true;
    m_needsRedraw = true;
}

int DrawmeeApp::HitTestActiveShapeHandle(float canvasX, float canvasY) const {
    if (!m_state.placedShape.active) return -1;
    const auto& s = m_state.placedShape;
    float cx = s.x + s.w * 0.5f;
    float cy = s.y + s.h * 0.5f;
    float rad = -s.angleDeg * (3.14159265f / 180.0f);
    float c = std::cos(rad), sn = std::sin(rad);
    float dx = canvasX - cx;
    float dy = canvasY - cy;
    float lx = cx + dx * c - dy * sn;
    float ly = cy + dx * sn + dy * c;

    float hr = 9.0f / std::max(0.25f, m_state.zoom);
    float rotY = s.y - 24.0f / std::max(0.25f, m_state.zoom);
    if (std::hypot(lx - cx, ly - rotY) <= hr * 1.25f) return 8;

    const float hx[8] = { s.x, cx, s.x + s.w, s.x + s.w, s.x + s.w, cx, s.x, s.x };
    const float hy[8] = { s.y, s.y, s.y, cy, s.y + s.h, s.y + s.h, s.y + s.h, cy };
    for (int i = 0; i < 8; ++i) {
        if (std::fabs(lx - hx[i]) <= hr && std::fabs(ly - hy[i]) <= hr) return i;
    }
    if (lx >= s.x - hr * 0.5f && lx <= s.x + s.w + hr * 0.5f &&
        ly >= s.y - hr * 0.5f && ly <= s.y + s.h + hr * 0.5f) {
        return 9;
    }
    return -1;
}

void DrawmeeApp::RenderActiveShapeOverlay(ID2D1DeviceContext* dc) {
    if (!dc || !m_state.placedShape.active) return;
    const auto& s = m_state.placedShape;
    auto invCol = [&](const ColorF4& c) -> ColorF4 {
        if (!s.inverted) return c;
        return { 1.0f - c.r, 1.0f - c.g, 1.0f - c.b, c.a };
    };
    ColorF4 c1 = invCol(s.color1);
    ColorF4 c2 = invCol(s.color2);
    float cx = s.x + s.w * 0.5f;
    float cy = s.y + s.h * 0.5f;
    float x0 = s.x + s.u0 * s.w;
    float y0 = s.y + s.v0 * s.h;
    float x1 = s.x + s.u1 * s.w;
    float y1 = s.y + s.v1 * s.h;

    D2D1_MATRIX_3X2_F oldTx;
    dc->GetTransform(&oldTx);
    D2D1_MATRIX_3X2_F shapeTx =
        D2D1::Matrix3x2F::Scale(s.flippedH ? -1.0f : 1.0f, s.flippedV ? -1.0f : 1.0f, D2D1::Point2F(cx, cy)) *
        D2D1::Matrix3x2F::Rotation(s.angleDeg, D2D1::Point2F(cx, cy));
    dc->SetTransform(shapeTx * oldTx);
    m_canvas.RenderShapeOnDC(dc, s.kind, x0, y0, x1, y1, c1, c2, s.outline, s.fill, s.thickness, s.opacity);

    dc->SetTransform(D2D1::Matrix3x2F::Rotation(s.angleDeg, D2D1::Point2F(cx, cy)) * oldTx);
    float invZ = 1.0f / std::max(0.25f, m_state.zoom);
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> blueBrush, whiteBrush;
    dc->CreateSolidColorBrush(D2D1::ColorF(0.039f, 0.518f, 1.0f, 0.92f), &blueBrush);
    dc->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.98f), &whiteBrush);
    if (blueBrush && whiteBrush) {
        dc->DrawRectangle(D2D1::RectF(s.x, s.y, s.x + s.w, s.y + s.h), blueBrush.Get(), 1.4f * invZ);
        float rotStemY = s.y - 24.0f * invZ;
        dc->DrawLine(D2D1::Point2F(cx, s.y), D2D1::Point2F(cx, rotStemY), blueBrush.Get(), 1.4f * invZ);
        float rr = 5.5f * invZ;
        dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, rotStemY), rr, rr), whiteBrush.Get());
        dc->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, rotStemY), rr, rr), blueBrush.Get(), 1.6f * invZ);

        float hs = 4.2f * invZ;
        const float hx[8] = { s.x, cx, s.x + s.w, s.x + s.w, s.x + s.w, cx, s.x, s.x };
        const float hy[8] = { s.y, s.y, s.y, cy, s.y + s.h, s.y + s.h, s.y + s.h, cy };
        for (int i = 0; i < 8; ++i) {
            D2D1_RECT_F hr = D2D1::RectF(hx[i] - hs, hy[i] - hs, hx[i] + hs, hy[i] + hs);
            dc->FillRectangle(hr, whiteBrush.Get());
            dc->DrawRectangle(hr, blueBrush.Get(), 1.5f * invZ);
        }
    }
    dc->SetTransform(oldTx);
}

void DrawmeeApp::SyncScrollTargetsFromState() {
    m_targetZoom = m_state.zoom;
    m_targetPanX = m_state.panX;
    m_targetPanY = m_state.panY;
    m_smoothZoomActive = false;
    m_smoothPanActive = false;
}

void DrawmeeApp::CommitActiveText() {
    if (m_state.textEntry.active) {
        if (!m_state.textEntry.text.empty()) {
            float sz = std::clamp(m_state.brushSize * 1.4f + 8.0f, 12.0f, 96.0f);
            Microsoft::WRL::ComPtr<IDWriteTextFormat> fmt;
            m_dwrite->CreateTextFormat(L"Inter", m_fontCollection.Get(), DWRITE_FONT_WEIGHT_MEDIUM,
                DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, sz, L"en-US", &fmt);
            m_canvas.StampText(m_state.textEntry.canvasX, m_state.textEntry.canvasY, m_state.textEntry.text,
                               fmt ? fmt.Get() : m_canvasTextFmt.Get(), m_state.color1);
            m_state.dirty = true;
        }
        m_state.textEntry.active = false;
        m_state.textEntry.text.clear();
        m_needsRedraw = true;
    }
}

void DrawmeeApp::ConstrainShapeEndpoint(float x0, float y0, float& x1, float& y1, ShapeKind kind, bool shiftHeld) const {
    if (!shiftHeld) return;
    float dx = x1 - x0;
    float dy = y1 - y0;
    if (kind == ShapeKind::Line) {
        float adx = std::fabs(dx), ady = std::fabs(dy);
        if (adx > ady * 2.0f) y1 = y0;
        else if (ady > adx * 2.0f) x1 = x0;
        else {
            float m = std::max(adx, ady);
            x1 = x0 + (dx >= 0 ? m : -m);
            y1 = y0 + (dy >= 0 ? m : -m);
        }
    } else {
        float m = std::max(std::fabs(dx), std::fabs(dy));
        x1 = x0 + (dx >= 0 ? m : -m);
        y1 = y0 + (dy >= 0 ? m : -m);
    }
}

void DrawmeeApp::OnPointerDown(float xDip, float yDip, int button, uint32_t mods) {
    m_lastMouseDipX = xDip;
    m_lastMouseDipY = yDip;
    m_shiftDown = (mods & MK_SHIFT) != 0;

    // When Paint Pad is locked, block accidental clicks injected by the touchpad's mouse emulator
    if (m_state.paintPadPhase == PaintPadPhase::Locked &&
        (!m_touchpad.LastMouseWasExternal() || m_touchpad.IsFingerCurrentlyDown())) {
        return;
    }

    if (m_ui.OnPointerDown(xDip, yDip, button, m_state)) {
        m_window.SetCapture(true);
        UpdateCursor(xDip, yDip);
        m_needsRedraw = true;
        return;
    }

    if (m_state.imagePlace.phase == ImagePlacePhase::Sizing) {
        if (button == 0) {
            m_state.imagePlace.phase = ImagePlacePhase::Spawning;
            m_state.imagePlace.spawnT = 0.0f;
            m_needsRedraw = true;
        } else if (button == 2) {
            m_state.imagePlace.phase = ImagePlacePhase::Off;
            m_state.imagePlace.bitmap.Reset();
            m_needsRedraw = true;
        }
        return;
    }
    if (m_state.imagePlace.phase == ImagePlacePhase::Spawning) {
        return;
    }

    if (m_state.paintPadPhase == PaintPadPhase::Placing) {
        if (button == 0) {
            UpdatePaintPadPlacement(xDip, yDip);
            m_state.paintPadPhase = PaintPadPhase::Locked;
            m_touchpad.SetCaptureActive(true);
            UpdateCursor(xDip, yDip);
            m_needsRedraw = true;
        } else if (button == 2) {
            ExitPaintPadMode();
        }
        return;
    }

    if (m_state.paintPadPhase == PaintPadPhase::Locked) {
        if (button == 2) {
            EnterPaintPadPlacing();
            return;
        }
        if (button == 1 || (button == 0 && m_spaceDown)) {
            m_canvasDrag = CanvasDrag::Pan;
            m_panStartDipX = xDip;
            m_panStartDipY = yDip;
            m_panOrigX = m_state.panX;
            m_panOrigY = m_state.panY;
            m_window.SetCapture(true);
            UpdateCursor(xDip, yDip);
            return;
        }
        return;
    }

    if (m_state.textEntry.active) {
        CommitActiveText();
    }

    // Middle mouse or Space+Left -> Pan
    if (button == 1 || (button == 0 && m_spaceDown)) {
        m_canvasDrag = CanvasDrag::Pan;
        m_panStartDipX = xDip;
        m_panStartDipY = yDip;
        m_panOrigX = m_state.panX;
        m_panOrigY = m_state.panY;
        m_window.SetCapture(true);
        UpdateCursor(xDip, yDip);
        return;
    }

    CanvasPoint pt = DipToCanvas(xDip, yDip);

    // Ctrl + Click -> Direct Object Selection (or Image-with-Lines prompt)
    if ((mods & MK_CONTROL) != 0 && button == 0) {
        CommitActiveShape();
        m_canvas.CommitFloatingSelection(m_state.selection);
        uint64_t objId = 0;
        CanvasObjectKind objKind = CanvasObjectKind::Stroke;
        if (m_canvas.HitTestObject(pt.x, pt.y, objId, objKind)) {
            if (objKind == CanvasObjectKind::Image) {
                auto overlaps = m_canvas.FindOverlappingTopObjects(objId);
                if (!overlaps.empty()) {
                    m_state.pendingImageObjId = objId;
                    m_state.pendingOverlapIds = std::move(overlaps);
                    m_state.imageLinesPromptDipX = xDip;
                    m_state.imageLinesPromptDipY = yDip;
                    m_state.imageLinesPromptOpen = true;
                    m_state.imageLinesSpring.target = 1.0f;
                    m_needsRedraw = true;
                    return;
                }
            }
            if (m_canvas.LiftObjectsToSelection({ objId }, m_state.selection)) {
                m_canvasDrag = CanvasDrag::SelectMove;
                m_dragStartCanvasX = pt.x;
                m_dragStartCanvasY = pt.y;
                m_selOrigX = m_state.selection.x;
                m_selOrigY = m_state.selection.y;
                m_state.dirty = true;
                m_window.SetCapture(true);
                UpdateCursor(xDip, yDip);
                m_needsRedraw = true;
            }
        }
        return;
    }

    // Active Placed Shape Handle / Move / Commit interaction
    if (m_state.placedShape.active && button == 0) {
        int hitH = HitTestActiveShapeHandle(pt.x, pt.y);
        if (hitH >= 0) {
            m_activeShapeHandle = hitH;
            m_dragStartCanvasX = pt.x;
            m_dragStartCanvasY = pt.y;
            m_shapeOrigX = m_state.placedShape.x;
            m_shapeOrigY = m_state.placedShape.y;
            m_shapeOrigW = m_state.placedShape.w;
            m_shapeOrigH = m_state.placedShape.h;
            m_shapeOrigAngle = m_state.placedShape.angleDeg;
            if (hitH == 8) m_canvasDrag = CanvasDrag::ShapeRotate;
            else if (hitH == 9) m_canvasDrag = CanvasDrag::ShapeMove;
            else m_canvasDrag = CanvasDrag::ShapeResize;
            m_window.SetCapture(true);
            UpdateCursor(xDip, yDip);
            m_needsRedraw = true;
            return;
        }
        CommitActiveShape();
    }

    // Canvas right-click -> Liquid Glass Context Menu (except Eyedropper / Magnifier which have dedicated right-click actions)
    if (button == 2 && m_state.activeTool != ToolKind::Eyedropper && m_state.activeTool != ToolKind::Magnifier) {
        m_ui.OpenContextMenu(xDip, yDip, pt.x, pt.y, m_state);
        UpdateCursor(xDip, yDip);
        m_needsRedraw = true;
        return;
    }

    if (m_state.activeTool == ToolKind::Eyedropper) {
        ColorF4 picked = m_canvas.PickCompositeColor(static_cast<int>(std::round(pt.x)), static_cast<int>(std::round(pt.y)));
        if (button == 2 || m_state.activeColorSlot == 2) m_state.color2 = picked;
        else m_state.color1 = picked;
        m_state.ShowToast(L"Color sampled");
        m_needsRedraw = true;
        return;
    }

    if (m_state.activeTool == ToolKind::Magnifier) {
        float factor = (button == 2) ? 0.80f : 1.25f;
        m_zoomAnchorDipX = xDip;
        m_zoomAnchorDipY = yDip;
        m_targetZoom = std::clamp(m_targetZoom * factor, 0.25f, 4.0f);
        m_smoothZoomActive = true;
        m_needsRedraw = true;
        return;
    }

    if (m_state.activeTool == ToolKind::Bucket && button == 0) {
        if (m_canvas.FloodFill(static_cast<int>(std::round(pt.x)), static_cast<int>(std::round(pt.y)), m_state.color1)) {
            m_state.dirty = true;
            m_needsRedraw = true;
        }
        return;
    }

    if (m_state.activeTool == ToolKind::Text && button == 0) {
        m_state.textEntry.active = true;
        m_state.textEntry.canvasX = pt.x;
        m_state.textEntry.canvasY = pt.y;
        m_state.textEntry.text.clear();
        m_state.textEntry.caretBlinkTimer = 0.0;
        m_needsRedraw = true;
        return;
    }

    if ((m_state.activeTool == ToolKind::SelectRect || m_state.activeTool == ToolKind::SelectFree) && button == 0) {
        auto& s = m_state.selection;
        if (s.active && pt.x >= s.x && pt.x <= s.x + s.w && pt.y >= s.y && pt.y <= s.y + s.h) {
            m_canvas.LiftSelection(s);
            m_canvasDrag = CanvasDrag::SelectMove;
            m_dragStartCanvasX = pt.x;
            m_dragStartCanvasY = pt.y;
            m_selOrigX = s.x;
            m_selOrigY = s.y;
        } else {
            m_canvas.CommitFloatingSelection(s);
            m_canvasDrag = CanvasDrag::SelectNew;
            m_dragStartCanvasX = pt.x;
            m_dragStartCanvasY = pt.y;
            s.active = true;
            s.x = pt.x; s.y = pt.y; s.w = 0; s.h = 0;
        }
        m_window.SetCapture(true);
        m_needsRedraw = true;
        return;
    }

    if (m_state.activeTool == ToolKind::Shape && button == 0) {
        m_canvasDrag = CanvasDrag::Shape;
        m_dragStartCanvasX = pt.x;
        m_dragStartCanvasY = pt.y;
        m_dragCurCanvasX = pt.x;
        m_dragCurCanvasY = pt.y;
        m_window.SetCapture(true);
        m_needsRedraw = true;
        return;
    }

    if (button == 0) {
        m_canvasDrag = CanvasDrag::Stroke;
        m_canvas.BeginStroke(pt.x, pt.y, m_state);
        m_state.dirty = true;
        m_window.SetCapture(true);
        m_needsRedraw = true;
    }
}

void DrawmeeApp::OnPointerMove(float xDip, float yDip, uint32_t mods) {
    m_lastMouseDipX = xDip;
    m_lastMouseDipY = yDip;
    m_shiftDown = (mods & MK_SHIFT) != 0;

    if (m_state.paintPadPhase == PaintPadPhase::Locked &&
        (!m_touchpad.LastMouseWasExternal() || m_touchpad.IsFingerCurrentlyDown())) {
        return;
    }

    if (m_state.imagePlace.phase == ImagePlacePhase::Sizing) {
        CanvasPoint pt = DipToCanvas(xDip, yDip);
        UpdateImagePlacementSize(pt.x, pt.y);
        UpdateCursor(xDip, yDip);
        m_needsRedraw = true;
        return;
    }

    if (m_state.paintPadPhase == PaintPadPhase::Placing) {
        if (!m_ui.IsPointInChrome(xDip, yDip, m_state)) {
            UpdatePaintPadPlacement(xDip, yDip);
            m_needsRedraw = true;
        }
        m_ui.OnPointerMove(xDip, yDip, m_state);
        UpdateCursor(xDip, yDip);
        return;
    }

    if (m_canvasDrag == CanvasDrag::None) {
        if (m_ui.OnPointerMove(xDip, yDip, m_state)) {
            UpdateCursor(xDip, yDip);
            m_needsRedraw = true;
            return;
        }
        UpdateCursor(xDip, yDip);
        return;
    }

    if (m_canvasDrag == CanvasDrag::Pan) {
        m_state.panX = m_panOrigX + (xDip - m_panStartDipX);
        m_state.panY = m_panOrigY + (yDip - m_panStartDipY);
        SyncScrollTargetsFromState();
        m_needsRedraw = true;
        return;
    }

    CanvasPoint pt = DipToCanvas(xDip, yDip);

    if (m_canvasDrag == CanvasDrag::Stroke) {
        m_canvas.ContinueStroke(pt.x, pt.y, m_state);
        m_needsRedraw = true;
    } else if (m_canvasDrag == CanvasDrag::Shape) {
        m_dragCurCanvasX = pt.x;
        m_dragCurCanvasY = pt.y;
        ConstrainShapeEndpoint(m_dragStartCanvasX, m_dragStartCanvasY, m_dragCurCanvasX, m_dragCurCanvasY, m_state.activeShape, m_shiftDown);
        m_needsRedraw = true;
    } else if (m_canvasDrag == CanvasDrag::ShapeMove) {
        m_state.placedShape.x = m_shapeOrigX + (pt.x - m_dragStartCanvasX);
        m_state.placedShape.y = m_shapeOrigY + (pt.y - m_dragStartCanvasY);
        m_needsRedraw = true;
    } else if (m_canvasDrag == CanvasDrag::ShapeRotate) {
        float cx = m_shapeOrigX + m_shapeOrigW * 0.5f;
        float cy = m_shapeOrigY + m_shapeOrigH * 0.5f;
        float ang = std::atan2(pt.y - cy, pt.x - cx) * (180.0f / 3.14159265f) + 90.0f;
        if (m_shiftDown) ang = std::round(ang / 15.0f) * 15.0f;
        m_state.placedShape.angleDeg = ang;
        m_needsRedraw = true;
    } else if (m_canvasDrag == CanvasDrag::ShapeResize) {
        float rad = -m_shapeOrigAngle * (3.14159265f / 180.0f);
        float c = std::cos(rad), s = std::sin(rad);
        float ddx = pt.x - m_dragStartCanvasX;
        float ddy = pt.y - m_dragStartCanvasY;
        float lx = ddx * c - ddy * s;
        float ly = ddx * s + ddy * c;
        float nx = m_shapeOrigX, ny = m_shapeOrigY, nw = m_shapeOrigW, nh = m_shapeOrigH;
        int h = m_activeShapeHandle;
        if (h == 0 || h == 6 || h == 7) { nx += lx; nw -= lx; }
        if (h == 2 || h == 3 || h == 4) { nw += lx; }
        if (h == 0 || h == 1 || h == 2) { ny += ly; nh -= ly; }
        if (h == 4 || h == 5 || h == 6) { nh += ly; }
        if (nw < 10.0f) { if (h == 0 || h == 6 || h == 7) nx -= (10.0f - nw); nw = 10.0f; }
        if (nh < 10.0f) { if (h == 0 || h == 1 || h == 2) ny -= (10.0f - nh); nh = 10.0f; }
        m_state.placedShape.x = nx;
        m_state.placedShape.y = ny;
        m_state.placedShape.w = nw;
        m_state.placedShape.h = nh;
        m_needsRedraw = true;
    } else if (m_canvasDrag == CanvasDrag::SelectNew) {
        m_state.selection.x = std::min(m_dragStartCanvasX, pt.x);
        m_state.selection.y = std::min(m_dragStartCanvasY, pt.y);
        m_state.selection.w = std::fabs(pt.x - m_dragStartCanvasX);
        m_state.selection.h = std::fabs(pt.y - m_dragStartCanvasY);
        m_needsRedraw = true;
    } else if (m_canvasDrag == CanvasDrag::SelectMove) {
        m_state.selection.x = m_selOrigX + (pt.x - m_dragStartCanvasX);
        m_state.selection.y = m_selOrigY + (pt.y - m_dragStartCanvasY);
        m_needsRedraw = true;
    }
}

void DrawmeeApp::OnPointerUp(float xDip, float yDip, int button, uint32_t mods) {
    m_shiftDown = (mods & MK_SHIFT) != 0;

    if (m_ui.OnPointerUp(xDip, yDip, button, m_state)) {
        m_window.SetCapture(false);
        m_needsRedraw = true;
        return;
    }

    if (m_canvasDrag == CanvasDrag::None) return;

    m_window.SetCapture(false);
    CanvasPoint pt = DipToCanvas(xDip, yDip);

    if (m_canvasDrag == CanvasDrag::Stroke) {
        m_canvas.EndStroke(m_state);
    } else if (m_canvasDrag == CanvasDrag::Shape) {
        ConstrainShapeEndpoint(m_dragStartCanvasX, m_dragStartCanvasY, pt.x, pt.y, m_state.activeShape, m_shiftDown);
        if (std::hypot(pt.x - m_dragStartCanvasX, pt.y - m_dragStartCanvasY) > 2.0f) {
            float minX = std::min(m_dragStartCanvasX, pt.x);
            float minY = std::min(m_dragStartCanvasY, pt.y);
            float bw = std::max(8.0f, std::fabs(pt.x - m_dragStartCanvasX));
            float bh = std::max(8.0f, std::fabs(pt.y - m_dragStartCanvasY));
            auto& as = m_state.placedShape;
            as = ActiveShapeState{};
            as.active = true;
            as.kind = m_state.activeShape;
            as.x = minX;
            as.y = minY;
            as.w = bw;
            as.h = bh;
            as.u0 = (m_dragStartCanvasX - minX) / bw;
            as.v0 = (m_dragStartCanvasY - minY) / bh;
            as.u1 = (pt.x - minX) / bw;
            as.v1 = (pt.y - minY) / bh;
            as.color1 = m_state.color1;
            as.color2 = m_state.color2;
            as.outline = m_state.shapeOutline;
            as.fill = m_state.shapeFill;
            as.thickness = m_state.shapeThickness;
            as.opacity = m_state.opacity;
            m_state.dirty = true;
        }
    } else if (m_canvasDrag == CanvasDrag::SelectNew) {
        if (m_state.selection.w < 4.0f || m_state.selection.h < 4.0f) {
            m_state.selection.active = false;
        }
    }

    m_canvasDrag = CanvasDrag::None;
    UpdateCursor(xDip, yDip);
    m_needsRedraw = true;
}

void DrawmeeApp::OnWheel(float xDip, float yDip, float wheelDelta, bool horizontal, uint32_t mods) {
    if (m_state.menuOpen || m_state.menuChromeProgress > 0.02f || m_state.menuPastelProgress > 0.02f) {
        // Ignore wheel canvas zoom/pan while Menu page or transition is active
        return;
    }
    if (m_ui.OnWheel(xDip, yDip, wheelDelta, m_state)) {
        m_needsRedraw = true;
        return;
    }
    if (m_state.paintPadPhase == PaintPadPhase::Locked && !m_touchpad.LastMouseWasExternal()) {
        // Locked 1:1 raw HID handles 2-finger erase & pinch cleanly without unwanted pan/zoom
        return;
    }
    if (!m_touchpad.LastMouseWasExternal() && (mods & MK_CONTROL) != 0 && m_state.paintPadPhase != PaintPadPhase::Placing) {
        // Trackpad pinch-zoom adjusts stroke thickness cleanly
        m_state.brushSize = std::clamp(std::round(m_state.brushSize + wheelDelta * 5.0f), 1.0f, 96.0f);
        m_needsRedraw = true;
        return;
    }
    if ((mods & MK_CONTROL) != 0 || m_state.paintPadPhase == PaintPadPhase::Placing) {
        float factor = std::pow(1.14f, wheelDelta);
        m_zoomAnchorDipX = xDip;
        m_zoomAnchorDipY = yDip;
        m_targetZoom = std::clamp(m_targetZoom * factor, 0.25f, 4.0f);
        m_smoothZoomActive = true;
    } else if ((mods & MK_SHIFT) != 0 || horizontal) {
        if (!m_smoothPanActive) m_targetPanX = m_state.panX;
        m_targetPanX += wheelDelta * 76.0f;
        m_smoothPanActive = true;
    } else {
        if (!m_smoothPanActive) m_targetPanY = m_state.panY;
        m_targetPanY += wheelDelta * 76.0f;
        m_smoothPanActive = true;
    }
    m_needsRedraw = true;
}

void DrawmeeApp::OnKey(uint32_t vkey, bool isDown, uint32_t mods) {
    bool ctrl = (mods & MK_CONTROL) != 0;
    if (vkey == VK_SPACE) {
        m_spaceDown = isDown;
        UpdateCursor(m_lastMouseDipX, m_lastMouseDipY);
    }
    if (vkey == VK_SHIFT) {
        m_shiftDown = isDown;
    }
    if (!isDown) return;

    if (m_state.exitPromptOpen) {
        if (vkey == VK_ESCAPE) {
            m_state.exitPromptOpen = false;
            m_state.exitPromptSpring.target = 0.0f;
            m_needsRedraw = true;
        } else if (vkey == VK_RETURN) {
            CommitActiveText();
            CommitActiveShape();
            m_canvas.CommitFloatingSelection(m_state.selection);
            m_state.exitPromptOpen = false;
            m_state.exitPromptSpring.target = 0.0f;
            std::wstring path = m_state.filePath;
            if (path.empty()) path = m_window.ShowSaveImageDialog(m_state.docTitle);
            if (!path.empty() && m_canvas.SaveToFile(path)) {
                m_state.dirty = false;
                m_forceExit = true;
                m_window.ForceClose();
            }
            m_needsRedraw = true;
        }
        return;
    }

    if (m_state.textEntry.active) {
        if (vkey == VK_ESCAPE) {
            m_state.textEntry.active = false;
            m_state.textEntry.text.clear();
            m_needsRedraw = true;
        } else if (vkey == VK_RETURN) {
            CommitActiveText();
        }
        return;
    }

    if (m_state.menuTargetOpen && (vkey == VK_ESCAPE || vkey == 'M')) {
        CloseMenu();
        return;
    }

    if (ctrl && vkey == 'N') {
        CreateNewProject();
        if (m_state.menuTargetOpen) CloseMenu();
        return;
    }

    if (!ctrl && vkey == 'M' && !m_state.menuTargetOpen) {
        OpenMenu();
        return;
    }

    if (ctrl && vkey == 'Z') {
        if (m_canvas.Undo()) {
            m_state.canvasWidth = m_canvas.Width();
            m_state.canvasHeight = m_canvas.Height();
            m_canvas.SyncLayerMeta(m_state.layers);
            m_needsRedraw = true;
        }
    } else if (ctrl && vkey == 'Y') {
        if (m_canvas.Redo()) {
            m_state.canvasWidth = m_canvas.Width();
            m_state.canvasHeight = m_canvas.Height();
            m_canvas.SyncLayerMeta(m_state.layers);
            m_needsRedraw = true;
        }
    } else if (ctrl && vkey == 'S') {
        std::wstring path = m_state.filePath;
        if (path.empty()) path = m_window.ShowSaveImageDialog(m_state.docTitle);
        if (!path.empty() && m_canvas.SaveToFile(path)) {
            m_state.filePath = path;
            m_state.docTitle = std::filesystem::path(path).filename().wstring();
            m_state.dirty = false;
            m_state.ShowToast(L"Saved " + m_state.docTitle);
            m_needsRedraw = true;
        }
    } else if (ctrl && vkey == 'O') {
        std::wstring path = m_window.ShowOpenImageDialog();
        if (!path.empty()) {
            int w = 0, h = 0;
            if (m_canvas.LoadFromFile(path, w, h)) {
                m_state.canvasWidth = w;
                m_state.canvasHeight = h;
                m_state.fillViewport = false;
                m_state.zoom = 1.0f;
                m_state.panX = std::max(0.0f, (m_window.ClientWidthDip() - w) * 0.5f);
                m_state.panY = std::max(0.0f, (m_window.ClientHeightDip() - h) * 0.5f);
                m_state.filePath = path;
                m_state.docTitle = std::filesystem::path(path).filename().wstring();
                m_state.dirty = false;
                m_canvas.SyncLayerMeta(m_state.layers);
                m_needsRedraw = true;
            }
        }
    } else if (ctrl && vkey == 'A') {
        m_state.selection.active = true;
        m_state.selection.x = 0; m_state.selection.y = 0;
        m_state.selection.w = static_cast<float>(m_canvas.Width());
        m_state.selection.h = static_cast<float>(m_canvas.Height());
        m_needsRedraw = true;
    } else if (ctrl && (vkey == '0' || vkey == VK_NUMPAD0)) {
        m_state.zoom = 1.0f; m_state.panX = 0.0f; m_state.panY = 0.0f;
        SyncScrollTargetsFromState();
        m_needsRedraw = true;
    } else if (ctrl && vkey >= '1' && vkey <= '6') {
        static constexpr BrushKind kOrder[6] = {
            BrushKind::Acrylic, BrushKind::Calligraphy, BrushKind::Oil,
            BrushKind::Airbrush, BrushKind::NaturalPencil, BrushKind::Watercolor
        };
        m_state.activeDockGroup = DockGroup::Brushes;
        m_state.activeBrush = kOrder[vkey - '1'];
        m_state.activeTool = ToolKind::Brush;
        m_needsRedraw = true;
    } else if (vkey == VK_OEM_4) { // [
        m_state.brushSize = std::max(1.0f, m_state.brushSize - 2.0f);
        m_needsRedraw = true;
    } else if (vkey == VK_OEM_6) { // ]
        m_state.brushSize = std::min(96.0f, m_state.brushSize + 2.0f);
        m_needsRedraw = true;
    } else if (vkey == VK_DELETE && m_state.placedShape.active) {
        m_state.placedShape.active = false;
        m_needsRedraw = true;
    } else if (vkey == VK_RETURN && m_state.placedShape.active) {
        CommitActiveShape();
    } else if (!ctrl && vkey == 'I' && m_state.placedShape.active) {
        m_state.placedShape.inverted = !m_state.placedShape.inverted;
        m_needsRedraw = true;
    } else if (vkey == VK_DELETE && m_state.selection.active) {
        if (m_state.selection.floatingBitmap) m_state.selection.floatingBitmap.Reset();
        else m_canvas.DeleteSelectionArea(m_state.selection);
        m_state.selection.active = false;
        m_state.dirty = true;
        m_needsRedraw = true;
    } else if (vkey == 'R' && m_state.paintPadEnabled) {
        EnterPaintPadPlacing();
    } else if (vkey == VK_ESCAPE) {
        m_ui.CloseContextMenu(m_state);
        m_ui.ClosePopover(m_state);
        if (m_state.placedShape.active) {
            CommitActiveShape();
        }
        if (m_state.imagePlace.phase != ImagePlacePhase::Off) {
            m_state.imagePlace.phase = ImagePlacePhase::Off;
            m_state.imagePlace.bitmap.Reset();
            m_needsRedraw = true;
            return;
        }
        if (m_state.paintPadEnabled) {
            ExitPaintPadMode();
            return;
        }
        if (m_state.selection.active) {
            m_canvas.CommitFloatingSelection(m_state.selection);
            m_state.selection.active = false;
        }
        m_needsRedraw = true;
    }
}

void DrawmeeApp::OnChar(wchar_t ch) {
    if (!m_state.textEntry.active) return;
    if (ch == L'\b') {
        if (!m_state.textEntry.text.empty()) m_state.textEntry.text.pop_back();
    } else if (ch >= 32 && ch != 127) {
        m_state.textEntry.text.push_back(ch);
    }
    m_needsRedraw = true;
}

void DrawmeeApp::OnMouseLeave() {
    m_ui.OnPointerMove(-1000.0f, -1000.0f, m_state);
    m_needsRedraw = true;
}

void DrawmeeApp::SyncTouchpadDeviceInfo() {
    const auto& info = m_touchpad.Info();
    m_state.padHasTouchpad = info.hasPrecisionTouchpad;
    m_state.padHasExternalMouse = info.hasExternalMouse;
    m_state.padPhysicalW_mm = info.physicalWidthMm;
    m_state.padPhysicalH_mm = info.physicalHeightMm;
    m_state.padDeviceName = info.touchpadName;
    m_state.extMouseName = info.externalMouseName;
}

void DrawmeeApp::UpdatePaintPadPlacement(float centerDipX, float centerDipY) {
    float scrW = m_state.padPhysicalW_mm * (96.0f / 25.4f) * m_state.padCalibrationScale;
    float scrH = m_state.padPhysicalH_mm * (96.0f / 25.4f) * m_state.padCalibrationScale;
    float cw = scrW / std::max(0.05f, m_state.zoom);
    float ch = scrH / std::max(0.05f, m_state.zoom);
    CanvasPoint center = DipToCanvas(centerDipX, centerDipY);
    m_state.padCanvasRect = { center.x - cw * 0.5f, center.y - ch * 0.5f, cw, ch };
}

void DrawmeeApp::EnterPaintPadPlacing() {
    m_touchpad.RefreshDevices();
    SyncTouchpadDeviceInfo();

    if (!m_state.padHasTouchpad) {
        m_state.ShowToast(L"Precision Touchpad (HID Digitizer) not detected");
        m_ui.TogglePopover(PopoverKind::PadCalibration, m_state);
        m_needsRedraw = true;
        return;
    }
    if (!m_state.padHasExternalMouse) {
        m_state.ShowToast(L"Connect an external mouse to position & lock Paint Pad (1:1)", 3.2);
        m_ui.TogglePopover(PopoverKind::PadCalibration, m_state);
        m_needsRedraw = true;
        return;
    }

    if (m_state.padTouchDown) {
        m_canvas.EndStroke(m_state);
        m_state.padTouchDown = false;
        m_padDrawingShape = false;
    }
    m_touchpad.SetCaptureActive(false);
    m_state.paintPadEnabled = true;
    m_state.paintPadPhase = PaintPadPhase::Placing;
    UpdatePaintPadPlacement(m_lastMouseDipX, m_lastMouseDipY);
    m_needsRedraw = true;
}

void DrawmeeApp::ExitPaintPadMode() {
    if (m_state.padTouchDown) {
        if (m_padDrawingShape) m_padDrawingShape = false;
        else m_canvas.EndStroke(m_state);
        m_state.padTouchDown = false;
    }
    m_touchpad.SetCaptureActive(false);
    m_state.paintPadEnabled = false;
    m_state.paintPadPhase = PaintPadPhase::Off;
    m_state.ShowToast(L"Mouse mode restored", 1.8);
    UpdateCursor(m_lastMouseDipX, m_lastMouseDipY);
    m_needsRedraw = true;
}

void DrawmeeApp::OnInputDeviceChange() {
    m_touchpad.RefreshDevices();
    SyncTouchpadDeviceInfo();
    if (m_state.paintPadEnabled && !m_state.padHasExternalMouse) {
        ExitPaintPadMode();
        m_state.ShowToast(L"External mouse disconnected — exited Paint Pad mode");
    }
    m_needsRedraw = true;
}

void DrawmeeApp::OnActivateChanged(bool active) {
    m_touchpad.SetForegroundActive(active);
    if (!active && m_state.paintPadPhase == PaintPadPhase::Locked) {
        EndActiveTouchpadAction();
        m_touchpad.SetCaptureActive(false);
    } else if (active && m_state.paintPadPhase == PaintPadPhase::Locked) {
        m_touchpad.SetCaptureActive(true);
    }
}

void DrawmeeApp::EndActiveTouchpadAction() {
    if (!m_state.padTouchDown) return;
    m_state.padTouchDown = false;
    if (m_padDrawingShape) {
        m_padDrawingShape = false;
        if (std::hypot(m_dragCurCanvasX - m_dragStartCanvasX, m_dragCurCanvasY - m_dragStartCanvasY) > 2.0f) {
            m_canvas.CommitShape(m_state.activeShape, m_dragStartCanvasX, m_dragStartCanvasY, m_dragCurCanvasX, m_dragCurCanvasY, m_state);
            m_state.dirty = true;
        }
    } else if (m_state.padErasing || m_state.activeTool == ToolKind::Brush || m_state.activeTool == ToolKind::Pencil || m_state.activeTool == ToolKind::Eraser) {
        m_canvas.EndStroke(m_state);
    }
    m_state.padErasing = false;
}

void DrawmeeApp::SwitchToolInGroup(int dir) {
    m_ui.ClosePopover(m_state);
    switch (m_state.activeDockGroup) {
        case DockGroup::Selection: {
            m_state.activeTool = (m_state.activeTool == ToolKind::SelectRect) ? ToolKind::SelectFree : ToolKind::SelectRect;
            m_state.ShowToast(m_state.activeTool == ToolKind::SelectRect ? L"Selection \u00B7 Rectangular" : L"Selection \u00B7 Free-Form", 1.1);
            break;
        }
        case DockGroup::Tools: {
            static constexpr ToolKind kTools[6] = {
                ToolKind::Pencil, ToolKind::Bucket, ToolKind::Text,
                ToolKind::Eraser, ToolKind::Eyedropper, ToolKind::Magnifier
            };
            static constexpr const wchar_t* kNames[6] = {
                L"Pencil", L"Fill Bucket", L"Text", L"Eraser", L"Eyedropper", L"Magnifier"
            };
            int cur = 0;
            for (int i = 0; i < 6; ++i) {
                if (m_state.activeTool == kTools[i]) { cur = i; break; }
            }
            int nxt = (cur + dir + 6) % 6;
            m_state.activeTool = kTools[nxt];
            m_state.lastToolsGroupTool = kTools[nxt];
            m_state.ShowToast(std::wstring(L"Tools \u00B7 ") + kNames[nxt], 1.1);
            break;
        }
        case DockGroup::Brushes: {
            static constexpr BrushKind kBrushes[6] = {
                BrushKind::Acrylic, BrushKind::Calligraphy, BrushKind::Oil,
                BrushKind::Airbrush, BrushKind::NaturalPencil, BrushKind::Watercolor
            };
            int cur = 0;
            for (int i = 0; i < 6; ++i) {
                if (m_state.activeBrush == kBrushes[i]) { cur = i; break; }
            }
            int nxt = (cur + dir + 6) % 6;
            m_state.activeBrush = kBrushes[nxt];
            m_state.activeTool = ToolKind::Brush;
            m_state.ShowToast(std::wstring(L"Brushes \u00B7 ") + m_state.ActiveBrushShortName(), 1.1);
            break;
        }
        case DockGroup::Shapes: {
            int total = static_cast<int>(ShapeKind::Count);
            int cur = static_cast<int>(m_state.activeShape);
            int nxt = (cur + dir + total) % total;
            m_state.activeShape = static_cast<ShapeKind>(nxt);
            m_state.activeTool = ToolKind::Shape;
            wchar_t msg[48];
            std::swprintf(msg, 48, L"Shapes \u00B7 #%d / %d", nxt + 1, total);
            m_state.ShowToast(msg, 1.1);
            break;
        }
        case DockGroup::Colours: {
            int nxt = (m_state.activePaletteIndex + dir + 20) % 20;
            m_state.activePaletteIndex = nxt;
            ColorF4 chosen = ColorF4::FromHex(kMsPaintPaletteHex[nxt]);
            if (m_state.activeColorSlot == 2) m_state.color2 = chosen;
            else m_state.color1 = chosen;
            wchar_t msg[48];
            std::swprintf(msg, 48, L"Colours \u00B7 Swatch %d / 20", nxt + 1);
            m_state.ShowToast(msg, 1.1);
            break;
        }
    }
}

void DrawmeeApp::SwitchDockGroup(int dir) {
    m_ui.ClosePopover(m_state);
    constexpr int kGroupCount = 5;
    int cur = static_cast<int>(m_state.activeDockGroup);
    int nxt = (cur + dir + kGroupCount) % kGroupCount;
    m_state.activeDockGroup = static_cast<DockGroup>(nxt);

    switch (m_state.activeDockGroup) {
        case DockGroup::Selection:
            m_state.activeTool = ToolKind::SelectRect;
            m_state.ShowToast(L"Group \u00B7 Selection", 1.1);
            break;
        case DockGroup::Tools:
            m_state.activeTool = m_state.lastToolsGroupTool;
            m_state.ShowToast(L"Group \u00B7 Tools", 1.1);
            break;
        case DockGroup::Brushes:
            m_state.activeTool = ToolKind::Brush;
            m_state.ShowToast(std::wstring(L"Group \u00B7 Brushes (") + m_state.ActiveBrushShortName() + L")", 1.1);
            break;
        case DockGroup::Shapes:
            m_state.activeTool = ToolKind::Shape;
            m_state.ShowToast(L"Group \u00B7 Shapes", 1.1);
            break;
        case DockGroup::Colours:
            m_state.ShowToast(L"Group \u00B7 Colours (3-finger slides swatches)", 1.2);
            break;
    }
}

void DrawmeeApp::HandleTouchpadContactFrame(const TouchpadContactEvent& frame) {
    int n = static_cast<int>(frame.activeFingers.size());
    uint64_t nowMs = GetTickCount64();
    float physW = std::max(40.0f, m_state.padPhysicalW_mm);
    float physH = std::max(30.0f, m_state.padPhysicalH_mm);

    if (n >= 2) {
        m_lastMultiFingerMs = nowMs;
    }

    if (n != m_prevFingerCount) {
        EndActiveTouchpadAction();
        m_twoFingerMode = TwoFingerMode::Undecided;

        if (n == 2) {
            const auto& a = frame.activeFingers[0];
            const auto& b = frame.activeFingers[1];
            m_2fInitMidMmX = ((a.normX + b.normX) * 0.5f) * physW;
            m_2fInitMidMmY = ((a.normY + b.normY) * 0.5f) * physH;
            m_2fInitSpanMm = std::hypot((b.normX - a.normX) * physW, (b.normY - a.normY) * physH);
            m_2fLockSpanMm = m_2fInitSpanMm;
            m_2fInitBrushSize = m_state.brushSize;
        } else if (n == 3 || n == 4) {
            float sumX = 0.0f;
            for (const auto& f : frame.activeFingers) sumX += f.normX;
            m_swipeOriginX_mm = (sumX / n) * physW;
        }
        m_prevFingerCount = n;
    }

    if (n == 0) {
        EndActiveTouchpadAction();
        return;
    }

    // 3-Finger Swipe Left/Right -> Switch tool inside active group (works everywhere)
    if (n == 3) {
        float sumX = 0.0f;
        for (const auto& f : frame.activeFingers) sumX += f.normX;
        float cxMm = (sumX / 3.0f) * physW;
        float dx = cxMm - m_swipeOriginX_mm;
        while (dx <= -13.0f) {
            SwitchToolInGroup(-1);
            m_swipeOriginX_mm -= 13.0f;
            dx += 13.0f;
        }
        while (dx >= 13.0f) {
            SwitchToolInGroup(+1);
            m_swipeOriginX_mm += 13.0f;
            dx -= 13.0f;
        }
        return;
    }

    // 4-Finger Swipe Left/Right -> Switch Dock Group (works everywhere)
    if (n >= 4) {
        float sumX = 0.0f;
        for (const auto& f : frame.activeFingers) sumX += f.normX;
        float cxMm = (sumX / n) * physW;
        float dx = cxMm - m_swipeOriginX_mm;
        while (dx <= -15.0f) {
            SwitchDockGroup(-1);
            m_swipeOriginX_mm -= 15.0f;
            dx += 15.0f;
        }
        while (dx >= 15.0f) {
            SwitchDockGroup(+1);
            m_swipeOriginX_mm += 15.0f;
            dx -= 15.0f;
        }
        return;
    }

    // 2-Finger Gestures -> Pinch (Stroke Thickness) OR Parallel Scroll (1:1 Erase when Locked)
    if (n == 2) {
        const auto& a = frame.activeFingers[0];
        const auto& b = frame.activeFingers[1];
        float midNormX = (a.normX + b.normX) * 0.5f;
        float midNormY = (a.normY + b.normY) * 0.5f;
        float midMmX = midNormX * physW;
        float midMmY = midNormY * physH;
        float spanMm = std::hypot((b.normX - a.normX) * physW, (b.normY - a.normY) * physH);

        float dMidMm = std::hypot(midMmX - m_2fInitMidMmX, midMmY - m_2fInitMidMmY);
        float dSpanMm = spanMm - m_2fInitSpanMm;

        if (m_twoFingerMode == TwoFingerMode::Undecided) {
            if (dMidMm >= 3.8f || std::fabs(dSpanMm) >= 3.8f) {
                if (std::fabs(dSpanMm) > dMidMm * 1.12f) {
                    m_twoFingerMode = TwoFingerMode::PinchThickness;
                    m_2fLockSpanMm = m_2fInitSpanMm + (dSpanMm >= 0.0f ? 3.8f : -3.8f);
                    m_2fInitBrushSize = m_state.brushSize;
                } else if (m_state.paintPadPhase == PaintPadPhase::Locked) {
                    m_twoFingerMode = TwoFingerMode::Erase;
                }
            }
        }

        if (m_twoFingerMode == TwoFingerMode::PinchThickness) {
            m_state.brushSize = std::clamp(std::round(m_2fInitBrushSize + (spanMm - m_2fLockSpanMm) * 1.25f), 1.0f, 96.0f);
        } else if (m_twoFingerMode == TwoFingerMode::Erase && m_state.paintPadPhase == PaintPadPhase::Locked) {
            float ex = m_state.padCanvasRect.x + midNormX * m_state.padCanvasRect.w;
            float ey = m_state.padCanvasRect.y + midNormY * m_state.padCanvasRect.h;
            m_state.padTouchNormX = midNormX;
            m_state.padTouchNormY = midNormY;
            if (!m_state.padTouchDown) {
                m_state.padTouchDown = true;
                m_state.padErasing = true;
                m_canvas.BeginStroke(ex, ey, m_state);
                m_state.dirty = true;
            } else {
                m_canvas.ContinueStroke(ex, ey, m_state);
            }
        }
        return;
    }

    // 1-Finger -> 1:1 Touchscreen Paint inside Locked Paint Pad (guarded against multi-finger release lift)
    if (n == 1 && m_state.paintPadPhase == PaintPadPhase::Locked) {
        if (nowMs - m_lastMultiFingerMs < 140) return;

        const auto& f = frame.activeFingers[0];
        float cx = m_state.padCanvasRect.x + f.normX * m_state.padCanvasRect.w;
        float cy = m_state.padCanvasRect.y + f.normY * m_state.padCanvasRect.h;
        m_state.padTouchNormX = f.normX;
        m_state.padTouchNormY = f.normY;

        if (!m_state.padTouchDown) {
            m_state.padTouchDown = true;
            m_state.padErasing = false;
            if (m_state.activeTool == ToolKind::Bucket) {
                if (m_canvas.FloodFill(static_cast<int>(std::round(cx)), static_cast<int>(std::round(cy)), m_state.color1)) {
                    m_state.dirty = true;
                }
            } else if (m_state.activeTool == ToolKind::Eyedropper) {
                m_state.color1 = m_canvas.PickCompositeColor(static_cast<int>(std::round(cx)), static_cast<int>(std::round(cy)));
            } else if (m_state.activeTool == ToolKind::Shape) {
                m_padDrawingShape = true;
                m_dragStartCanvasX = cx; m_dragStartCanvasY = cy;
                m_dragCurCanvasX = cx;   m_dragCurCanvasY = cy;
            } else {
                if (m_state.activeTool != ToolKind::Brush && m_state.activeTool != ToolKind::Pencil && m_state.activeTool != ToolKind::Eraser) {
                    m_state.activeTool = ToolKind::Brush;
                }
                m_canvas.BeginStroke(cx, cy, m_state);
                m_state.dirty = true;
            }
        } else {
            if (m_padDrawingShape) {
                m_dragCurCanvasX = cx;
                m_dragCurCanvasY = cy;
            } else if (m_state.activeTool == ToolKind::Brush || m_state.activeTool == ToolKind::Pencil || m_state.activeTool == ToolKind::Eraser) {
                m_canvas.ContinueStroke(cx, cy, m_state);
            }
        }
    }
}

void DrawmeeApp::OnRawInput(LPARAM lParam) {
    std::vector<TouchpadContactEvent> contacts;
    POINT anchor{};
    bool restoreCursor = false;
    bool isTouchContact = m_touchpad.ProcessRawInput(lParam, contacts, anchor, restoreCursor);

    if (m_state.paintPadPhase == PaintPadPhase::Locked && restoreCursor) {
        POINT cur{};
        if (GetCursorPos(&cur) && (cur.x != anchor.x || cur.y != anchor.y)) {
            SetCursorPos(anchor.x, anchor.y);
        }
    }

    if (!isTouchContact) return;

    for (const auto& ev : contacts) {
        HandleTouchpadContactFrame(ev);
    }
    m_needsRedraw = true;
}

void DrawmeeApp::DrawPaintPadOverlay(ID2D1DeviceContext* dc) {
    if (!dc || m_state.paintPadPhase == PaintPadPhase::Off) return;
    RectF r = {
        m_state.padCanvasRect.x * m_state.zoom + m_state.panX,
        m_state.padCanvasRect.y * m_state.zoom + m_state.panY,
        m_state.padCanvasRect.w * m_state.zoom,
        m_state.padCanvasRect.h * m_state.zoom
    };
    if (r.w < 12.0f || r.h < 12.0f) return;

    bool placing = (m_state.paintPadPhase == PaintPadPhase::Placing);
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> fillB, lineB, whiteB;
    dc->CreateSolidColorBrush(D2D1::ColorF(0.039f, 0.518f, 1.0f, placing ? 0.045f : 0.014f), &fillB);
    dc->CreateSolidColorBrush(D2D1::ColorF(0.039f, 0.518f, 1.0f, placing ? 0.92f : 0.85f), &lineB);
    dc->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.95f), &whiteB);
    if (!fillB || !lineB || !whiteB) return;

    D2D1_ROUNDED_RECT rr = r.ToRounded(12.0f);
    dc->FillRoundedRectangle(rr, fillB.Get());
    dc->DrawRoundedRectangle(rr, lineB.Get(), 1.8f, placing ? m_padDashStroke.Get() : nullptr);

    // 4 Corner L-brackets
    float leg = 14.0f;
    float bw = 2.8f;
    auto corner = [&](float x, float y, float dx, float dy) {
        dc->DrawLine(D2D1::Point2F(x, y), D2D1::Point2F(x + dx * leg, y), lineB.Get(), bw);
        dc->DrawLine(D2D1::Point2F(x, y), D2D1::Point2F(x, y + dy * leg), lineB.Get(), bw);
    };
    corner(r.x, r.y, 1.0f, 1.0f);
    corner(r.Right(), r.y, -1.0f, 1.0f);
    corner(r.x, r.Bottom(), 1.0f, -1.0f);
    corner(r.Right(), r.Bottom(), -1.0f, -1.0f);

    // Center reticle when Placing
    if (placing) {
        float cx = r.CenterX(), cy = r.CenterY();
        dc->DrawLine(D2D1::Point2F(cx - 8.0f, cy), D2D1::Point2F(cx + 8.0f, cy), lineB.Get(), 1.5f);
        dc->DrawLine(D2D1::Point2F(cx, cy - 8.0f), D2D1::Point2F(cx, cy + 8.0f), lineB.Get(), 1.5f);
    } else if (m_state.padTouchDown) {
        float tx = r.x + m_state.padTouchNormX * r.w;
        float ty = r.y + m_state.padTouchNormY * r.h;
        if (m_state.padErasing) {
            float er = std::max(4.0f, m_state.brushSize * 0.5f * m_state.zoom);
            dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(tx, ty), er, er), fillB.Get());
            dc->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(tx, ty), er, er), lineB.Get(), 1.6f);
        } else {
            dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(tx, ty), 5.5f, 5.5f), whiteB.Get());
            dc->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(tx, ty), 5.5f, 5.5f), lineB.Get(), 2.0f);
        }
    }
}

void DrawmeeApp::StartInsertImageAt(float anchorCanvasX, float anchorCanvasY) {
    std::wstring path = m_window.ShowOpenImageDialog();
    if (path.empty()) return;

    Microsoft::WRL::ComPtr<ID2D1Bitmap1> bmp;
    int imgW = 0, imgH = 0;
    if (!m_canvas.DecodeImageBitmap(path, bmp, imgW, imgH) || !bmp || imgW <= 0 || imgH <= 0) {
        m_state.ShowToast(L"Could not load image");
        return;
    }

    m_state.imagePlace.bitmap = bmp;
    m_state.imagePlace.imgWidth = imgW;
    m_state.imagePlace.imgHeight = imgH;
    m_state.imagePlace.anchorCanvasX = anchorCanvasX;
    m_state.imagePlace.anchorCanvasY = anchorCanvasY;
    m_state.imagePlace.spawnT = 0.0f;
    m_state.imagePlace.phase = ImagePlacePhase::Sizing;

    // Initial aspect-locked size from current pointer (or clean default 260px width if unmoved)
    CanvasPoint cur = DipToCanvas(m_lastMouseDipX, m_lastMouseDipY);
    if (std::hypot(cur.x - anchorCanvasX, cur.y - anchorCanvasY) < 28.0f) {
        float defW = std::min(320.0f, std::max(140.0f, static_cast<float>(imgW)));
        float defH = defW * (static_cast<float>(imgH) / static_cast<float>(imgW));
        m_state.imagePlace.canvasRect = { anchorCanvasX, anchorCanvasY, defW, defH };
    } else {
        UpdateImagePlacementSize(cur.x, cur.y);
    }
    m_state.ShowToast(L"Move mouse to size \u00B7 Left-click to place", 2.4);
    m_needsRedraw = true;
}

void DrawmeeApp::UpdateImagePlacementSize(float curCanvasX, float curCanvasY) {
    auto& ip = m_state.imagePlace;
    if (ip.imgWidth <= 0 || ip.imgHeight <= 0) return;

    float dx = curCanvasX - ip.anchorCanvasX;
    float dy = curCanvasY - ip.anchorCanvasY;
    float iw = static_cast<float>(ip.imgWidth);
    float ih = static_cast<float>(ip.imgHeight);

    float scale = std::max(std::fabs(dx) / iw, std::fabs(dy) / ih);
    float minScale = 24.0f / std::max(1.0f, std::min(iw, ih));
    scale = std::max(scale, minScale);

    float w = iw * scale;
    float h = ih * scale;
    float x0 = (dx >= 0.0f) ? ip.anchorCanvasX : (ip.anchorCanvasX - w);
    float y0 = (dy >= 0.0f) ? ip.anchorCanvasY : (ip.anchorCanvasY - h);
    ip.canvasRect = { x0, y0, w, h };
}

void DrawmeeApp::DrawImagePlacementOverlay(ID2D1DeviceContext* dc) {
    const auto& ip = m_state.imagePlace;
    if (!dc || ip.phase == ImagePlacePhase::Off || !ip.bitmap) return;

    RectF sr = {
        ip.canvasRect.x * m_state.zoom + m_state.panX,
        ip.canvasRect.y * m_state.zoom + m_state.panY,
        ip.canvasRect.w * m_state.zoom,
        ip.canvasRect.h * m_state.zoom
    };
    if (sr.w < 4.0f || sr.h < 4.0f) return;

    D2D1_MATRIX_3X2_F oldTx;
    dc->GetTransform(&oldTx);

    float ghostAlpha = 0.44f;
    float glassAlpha = 1.0f;
    if (ip.phase == ImagePlacePhase::Spawning) {
        float t = std::clamp(ip.spawnT, 0.0f, 1.0f);
        float ease = 1.0f - std::pow(1.0f - t, 3.0f);
        float popScale = 0.94f + 0.06f * ease + 0.035f * std::sin(t * 3.14159265f);
        dc->SetTransform(D2D1::Matrix3x2F::Scale(popScale, popScale, D2D1::Point2F(sr.CenterX(), sr.CenterY())) * oldTx);
        ghostAlpha = 0.44f + 0.56f * ease;
        glassAlpha = 1.0f - ease;
    }

    // 1. Refractive Liquid Glass overlay at exact image aspect ratio
    float cr = std::min(12.0f, std::min(sr.w, sr.h) * 0.2f);
    if (glassAlpha > 0.02f) {
        GlassStyle gs;
        gs.cornerRadius = cr;
        gs.blurStdDev = 0.45f;
        gs.refractionScale = 22.0f;
        gs.rimWidth = 14.0f;
        gs.tintTopAlpha = 0.24f;
        gs.tintBottomAlpha = 0.12f;
        gs.panelOpacity = glassAlpha;
        gs.shadowOpacity = glassAlpha;
        gs.shadowElevation = 0.7f;
        gs.elevatedPopover = true;
        m_glass.DrawGlassPanel(dc, m_sceneBitmap.Get(), sr, gs, m_state.glassRefraction);
    }

    // 2. Translucent image preview inside rounded aspect-locked Liquid Glass frame
    Microsoft::WRL::ComPtr<ID2D1RoundedRectangleGeometry> clipGeo;
    if (SUCCEEDED(m_d2dFactory->CreateRoundedRectangleGeometry(sr.ToRounded(cr), &clipGeo))) {
        D2D1_LAYER_PARAMETERS1 lp = D2D1::LayerParameters1(sr.ToD2D(), clipGeo.Get());
        dc->PushLayer(&lp, nullptr);
        dc->DrawBitmap(ip.bitmap.Get(), sr.ToD2D(), ghostAlpha, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
        dc->PopLayer();
    }

    // 3. Crisp outline + pinned anchor vertex dot + size pill during Sizing
    if (ip.phase == ImagePlacePhase::Sizing) {
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> blueB, whiteB;
        dc->CreateSolidColorBrush(D2D1::ColorF(0.039f, 0.518f, 1.0f, 0.92f), &blueB);
        dc->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.96f), &whiteB);
        if (blueB && whiteB) {
            dc->DrawRoundedRectangle(sr.ToRounded(cr), blueB.Get(), 1.8f);
            float ax = ip.anchorCanvasX * m_state.zoom + m_state.panX;
            float ay = ip.anchorCanvasY * m_state.zoom + m_state.panY;
            dc->FillEllipse(D2D1::Ellipse(D2D1::Point2F(ax, ay), 6.0f, 6.0f), whiteB.Get());
            dc->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(ax, ay), 6.0f, 6.0f), blueB.Get(), 2.2f);

            if (m_padBadgeFmt && sr.w > 90.0f) {
                wchar_t szTxt[48];
                std::swprintf(szTxt, 48, L"%d \u00D7 %d px",
                              static_cast<int>(std::round(ip.canvasRect.w)),
                              static_cast<int>(std::round(ip.canvasRect.h)));
                RectF pillR = { sr.CenterX() - 56.0f, sr.Bottom() + 8.0f, 112.0f, 22.0f };
                dc->FillRoundedRectangle(pillR.ToRounded(11.0f), blueB.Get());
                m_padBadgeFmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
                m_padBadgeFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
                dc->DrawTextW(szTxt, static_cast<UINT32>(wcslen(szTxt)), m_padBadgeFmt.Get(), pillR.ToD2D(), whiteB.Get());
            }
        }
    }

    dc->SetTransform(oldTx);
}

void DrawmeeApp::UpdateCursor(float xDip, float yDip) {
    if (m_spaceDown || m_canvasDrag == CanvasDrag::Pan) {
        m_window.SetCursor(m_canvasDrag == CanvasDrag::Pan ? CursorKind::HandClosed : CursorKind::HandOpen);
        return;
    }
    if (m_ui.IsPointInChrome(xDip, yDip, m_state)) {
        m_window.SetCursor(CursorKind::Arrow);
        return;
    }
    switch (m_state.activeTool) {
        case ToolKind::Text:       m_window.SetCursor(CursorKind::IBeam); break;
        case ToolKind::Eyedropper: m_window.SetCursor(CursorKind::Pipette); break;
        default:                   m_window.SetCursor(CursorKind::Crosshair); break;
    }
}

bool DrawmeeApp::NeedsContinuousFrames() const {
    if (m_state.menuAnimating || m_smoothPanActive || m_smoothZoomActive) return true;
    if (m_state.imagePlace.phase == ImagePlacePhase::Spawning || m_state.slideBack.active) return true;
    if (std::fabs(m_state.ctxMenuSpring.value - m_state.ctxMenuSpring.target) > 0.001f ||
        std::fabs(m_state.ctxMenuSpring.velocity) > 0.001f) {
        return true;
    }
    if (std::fabs(m_state.imageLinesSpring.value - m_state.imageLinesSpring.target) > 0.001f ||
        std::fabs(m_state.imageLinesSpring.velocity) > 0.001f) {
        return true;
    }
    if (std::fabs(m_state.newCanvasMenuSpring.value - m_state.newCanvasMenuSpring.target) > 0.001f ||
        std::fabs(m_state.newCanvasMenuSpring.velocity) > 0.001f) {
        return true;
    }
    if (std::fabs(m_state.exitPromptSpring.value - m_state.exitPromptSpring.target) > 0.001f ||
        std::fabs(m_state.exitPromptSpring.velocity) > 0.001f) {
        return true;
    }
    if (m_canvasDrag == CanvasDrag::Stroke && m_state.activeTool == ToolKind::Brush && m_state.activeBrush == BrushKind::Airbrush) {
        return true;
    }
    if (std::fabs(m_state.popoverSpring.value - m_state.popoverSpring.target) > 0.001f ||
        std::fabs(m_state.popoverSpring.velocity) > 0.001f) {
        return true;
    }
    if (m_state.toastRemainingSec > 0.0) return true;
    if (m_state.selection.active || m_state.textEntry.active || m_state.placedShape.active) return true;
    return false;
}

bool DrawmeeApp::Tick(float dt) {
    m_elapsedTime += dt;

    if (m_state.menuAnimating) {
        float stepDt = std::clamp(dt, 0.001f, 0.033f);
        float dir = m_state.menuTargetOpen ? 1.55f : -1.65f;
        float nextU = std::clamp(m_state.menuTimeline + dir * stepDt, 0.0f, 1.0f);
        ApplyMenuTimeline(nextU);
        if ((m_state.menuTargetOpen && nextU >= 1.0f) || (!m_state.menuTargetOpen && nextU <= 0.0f)) {
            m_state.menuAnimating = false;
            UpdateCursor(m_lastMouseDipX, m_lastMouseDipY);
        }
        m_needsRedraw = true;
    }

    if (m_smoothZoomActive || m_smoothPanActive) {
        float stepDt = std::clamp(dt, 0.001f, 0.033f);
        float alpha = 1.0f - std::exp(-20.0f * stepDt);

        if (m_smoothZoomActive) {
            float anchorCanvasX = (m_zoomAnchorDipX - m_state.panX) / std::max(0.05f, m_state.zoom);
            float anchorCanvasY = (m_zoomAnchorDipY - m_state.panY) / std::max(0.05f, m_state.zoom);
            m_state.zoom += (m_targetZoom - m_state.zoom) * alpha;
            if (std::fabs(m_targetZoom - m_state.zoom) < 0.0008f) {
                m_state.zoom = m_targetZoom;
                m_smoothZoomActive = false;
            }
            m_state.panX = m_zoomAnchorDipX - anchorCanvasX * m_state.zoom;
            m_state.panY = m_zoomAnchorDipY - anchorCanvasY * m_state.zoom;
            m_targetPanX = m_state.panX;
            m_targetPanY = m_state.panY;
            if (m_state.paintPadPhase == PaintPadPhase::Placing) {
                UpdatePaintPadPlacement(m_lastMouseDipX, m_lastMouseDipY);
            }
            m_needsRedraw = true;
        } else if (m_smoothPanActive) {
            m_state.panX += (m_targetPanX - m_state.panX) * alpha;
            m_state.panY += (m_targetPanY - m_state.panY) * alpha;
            if (std::fabs(m_targetPanX - m_state.panX) < 0.15f &&
                std::fabs(m_targetPanY - m_state.panY) < 0.15f) {
                m_state.panX = m_targetPanX;
                m_state.panY = m_targetPanY;
                m_smoothPanActive = false;
            }
            m_needsRedraw = true;
        }
    }

    if (m_canvasDrag == CanvasDrag::Stroke) {
        m_canvas.TickContinuousStroke(dt, m_state);
        if (m_state.activeTool == ToolKind::Brush && m_state.activeBrush == BrushKind::Airbrush) {
            m_needsRedraw = true;
        }
    }

    if (m_state.popoverSpring.Step(dt, 285.0f, 20.5f)) {
        m_needsRedraw = true;
    } else if (m_state.openPopover == PopoverKind::None && m_state.popoverSpring.value <= 0.005f) {
        m_state.animatingPopover = PopoverKind::None;
    }

    if (m_state.ctxMenuSpring.Step(dt, 310.0f, 22.0f)) {
        m_needsRedraw = true;
    }
    if (m_state.imageLinesSpring.Step(dt, 310.0f, 22.0f)) {
        m_needsRedraw = true;
    }
    if (m_state.newCanvasMenuSpring.Step(dt, 320.0f, 22.0f)) {
        m_needsRedraw = true;
    }
    if (m_state.exitPromptSpring.Step(dt, 320.0f, 22.0f)) {
        m_needsRedraw = true;
    }
    if (m_state.slideBack.active) {
        m_state.slideBack.progress += std::clamp(dt, 0.001f, 0.033f) * 3.1f;
        if (m_state.slideBack.progress >= 1.0f) {
            m_state.slideBack.active = false;
            m_state.slideBack.progress = 1.0f;
            m_state.slideBack.bitmap.Reset();
            m_canvas.SetObjectsHidden(m_state.slideBack.hiddenObjIds, false);
            m_state.slideBack.hiddenObjIds.clear();
        }
        m_needsRedraw = true;
    }

    if (m_state.imagePlace.phase == ImagePlacePhase::Spawning) {
        m_state.imagePlace.spawnT += std::clamp(dt, 0.001f, 0.033f) * 3.6f;
        if (m_state.imagePlace.spawnT >= 1.0f) {
            m_canvas.StampBitmap(m_state.imagePlace.bitmap.Get(), m_state.imagePlace.canvasRect, 1.0f);
            m_state.imagePlace.phase = ImagePlacePhase::Off;
            m_state.imagePlace.bitmap.Reset();
            m_state.dirty = true;
            m_state.ShowToast(L"Inserted image", 1.5);
        }
        m_needsRedraw = true;
    }

    if (m_state.toastRemainingSec > 0.0) {
        m_state.toastRemainingSec -= dt;
        if (m_state.toastRemainingSec <= 0.0) {
            m_state.toastRemainingSec = 0.0;
            m_state.toastMessage.clear();
        }
        m_needsRedraw = true;
    }

    if (m_state.textEntry.active) {
        m_state.textEntry.caretBlinkTimer += dt;
        m_needsRedraw = true;
    }
    if (m_state.selection.active) {
        m_needsRedraw = true;
    }

    if (m_needsRedraw) {
        Render();
        return true;
    }
    return false;
}

void DrawmeeApp::Render() {
    RenderToTarget(m_backBufferBitmap.Get(), true);
}

bool DrawmeeApp::RenderToTarget(ID2D1Bitmap1* finalTarget, bool presentSwapChain) {
    if (!m_dc || !m_sceneBitmap || !finalTarget || !m_swapChain) return false;

    float viewW = m_window.ClientWidthDip();
    float viewH = m_window.ClientHeightDip();

    // PASS 1: Render canvas workspace + active strokes/shapes/overlays into offscreen sceneBitmap
    m_dc->SetTarget(m_sceneBitmap.Get());
    m_dc->BeginDraw();
    m_canvas.CompositeToDC(m_dc.Get(), m_state.showGrid, m_state, true);

    // Transform back to canvas coordinates for live shape/selection/text previews so they refract inside glass!
    D2D1_MATRIX_3X2_F canvasTx = D2D1::Matrix3x2F::Scale(m_state.zoom, m_state.zoom) *
                                 D2D1::Matrix3x2F::Translation(m_state.panX, m_state.panY);
    m_dc->SetTransform(canvasTx);

    if (m_canvasDrag == CanvasDrag::Shape || m_padDrawingShape) {
        m_canvas.RenderShapeOnDC(
            m_dc.Get(), m_state.activeShape,
            m_dragStartCanvasX, m_dragStartCanvasY, m_dragCurCanvasX, m_dragCurCanvasY,
            m_state.color1, m_state.color2,
            m_state.shapeOutline, m_state.shapeFill, m_state.shapeThickness, m_state.opacity
        );
    }

    if (m_state.slideBack.active && m_state.slideBack.bitmap) {
        float t = std::clamp(m_state.slideBack.progress, 0.0f, 1.0f);
        float ease = 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t);
        float ox = (1.0f - ease) * 26.0f;
        float oy = (1.0f - ease) * -20.0f;
        RectF sb = m_state.slideBack.bounds;
        m_dc->DrawBitmap(
            m_state.slideBack.bitmap.Get(),
            D2D1::RectF(sb.x + ox, sb.y + oy, sb.Right() + ox, sb.Bottom() + oy),
            0.35f + 0.65f * ease,
            D2D1_BITMAP_INTERPOLATION_MODE_LINEAR
        );
    }

    if (m_state.placedShape.active) {
        RenderActiveShapeOverlay(m_dc.Get());
    }

    if (m_state.selection.active && m_state.selection.w > 1.0f && m_state.selection.h > 1.0f) {
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> dashBrush;
        Microsoft::WRL::ComPtr<ID2D1StrokeStyle> dashSS;
        float dashes[] = { 4.0f, 4.0f };
        D2D1_STROKE_STYLE_PROPERTIES sp = D2D1::StrokeStyleProperties(
            D2D1_CAP_STYLE_FLAT, D2D1_CAP_STYLE_FLAT, D2D1_CAP_STYLE_FLAT,
            D2D1_LINE_JOIN_MITER, 4.0f, D2D1_DASH_STYLE_CUSTOM, static_cast<float>(m_elapsedTime * 12.0)
        );
        m_d2dFactory->CreateStrokeStyle(&sp, dashes, 2, &dashSS);
        m_dc->CreateSolidColorBrush(D2D1::ColorF(0.039f, 0.518f, 1.0f, 0.9f), &dashBrush);
        if (dashBrush) {
            m_dc->DrawRectangle(
                D2D1::RectF(m_state.selection.x, m_state.selection.y,
                            m_state.selection.x + m_state.selection.w, m_state.selection.y + m_state.selection.h),
                dashBrush.Get(), 1.4f / std::max(0.25f, m_state.zoom), dashSS.Get()
            );
        }
    }

    if (m_state.textEntry.active) {
        float sz = std::clamp(m_state.brushSize * 1.4f + 8.0f, 12.0f, 96.0f);
        Microsoft::WRL::ComPtr<IDWriteTextFormat> fmt;
        m_dwrite->CreateTextFormat(L"Inter", m_fontCollection.Get(), DWRITE_FONT_WEIGHT_MEDIUM,
            DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, sz, L"en-US", &fmt);
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> tb;
        m_dc->CreateSolidColorBrush(m_state.color1.ToD2D(), &tb);
        if (tb && fmt) {
            std::wstring showStr = m_state.textEntry.text;
            bool caretOn = std::fmod(m_state.textEntry.caretBlinkTimer, 1.0) < 0.55;
            if (caretOn) showStr.push_back(L'|');
            m_dc->DrawTextW(showStr.c_str(), static_cast<UINT32>(showStr.size()), fmt.Get(),
                D2D1::RectF(m_state.textEntry.canvasX, m_state.textEntry.canvasY,
                            static_cast<float>(m_canvas.Width()), static_cast<float>(m_canvas.Height())),
                tb.Get());
        }
    }

    m_dc->SetTransform(D2D1::Matrix3x2F::Identity());
    m_dc->EndDraw();

    // Update red oil-pastel offscreen sweep bitmap safely outside active Pass 2 BeginDraw
    m_ui.PrepareMenuLayer(m_dc.Get(), viewW, viewH, m_state);

    // PASS 2: Present sceneBitmap onto target + Paint Pad Overlay + GPU Clear Refractive Glass UI
    m_dc->SetTarget(finalTarget);
    m_dc->BeginDraw();
    m_dc->SetTransform(D2D1::Matrix3x2F::Identity());
    m_dc->DrawBitmap(m_sceneBitmap.Get(), D2D1::RectF(0, 0, viewW, viewH));

    DrawPaintPadOverlay(m_dc.Get());
    DrawImagePlacementOverlay(m_dc.Get());
    m_ui.Render(m_dc.Get(), m_sceneBitmap.Get(), viewW, viewH, m_state);

    HRESULT hr = m_dc->EndDraw();
    if (SUCCEEDED(hr) && presentSwapChain) {
        hr = m_swapChain->Present(1, 0);
    }
    if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET || hr == D2DERR_RECREATE_TARGET) {
        InitDeviceResources();
        CreateSizeDependentTargets(m_window.ClientWidthPx(), m_window.ClientHeightPx(), m_window.DpiScale());
        return false;
    }
    m_needsRedraw = false;
    return SUCCEEDED(hr);
}

bool DrawmeeApp::SaveBitmapAsPng(ID2D1Bitmap1* bmp, const std::wstring& outPath) {
    if (!bmp || !m_dc || !m_wic) return false;
    D2D1_SIZE_U sz = bmp->GetPixelSize();
    D2D1_BITMAP_PROPERTIES1 stProps = D2D1::BitmapProperties1(
        D2D1_BITMAP_OPTIONS_CPU_READ | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED)
    );
    Microsoft::WRL::ComPtr<ID2D1Bitmap1> staging;
    if (FAILED(m_dc->CreateBitmap(sz, nullptr, 0, &stProps, &staging))) return false;
    D2D1_POINT_2U origin{0, 0};
    D2D1_RECT_U rect{0, 0, sz.width, sz.height};
    if (FAILED(staging->CopyFromBitmap(&origin, bmp, &rect))) return false;

    D2D1_MAPPED_RECT mapped{};
    if (FAILED(staging->Map(D2D1_MAP_OPTIONS_READ, &mapped))) return false;

    Microsoft::WRL::ComPtr<IWICStream> stream;
    Microsoft::WRL::ComPtr<IWICBitmapEncoder> encoder;
    Microsoft::WRL::ComPtr<IWICBitmapFrameEncode> frame;
    bool ok = false;
    if (SUCCEEDED(m_wic->CreateStream(&stream)) &&
        SUCCEEDED(stream->InitializeFromFilename(outPath.c_str(), GENERIC_WRITE)) &&
        SUCCEEDED(m_wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder)) &&
        SUCCEEDED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache)) &&
        SUCCEEDED(encoder->CreateNewFrame(&frame, nullptr)) &&
        SUCCEEDED(frame->Initialize(nullptr)) &&
        SUCCEEDED(frame->SetSize(sz.width, sz.height))) {
        WICPixelFormatGUID pf = GUID_WICPixelFormat32bppBGRA;
        frame->SetPixelFormat(&pf);
        std::vector<uint8_t> packed(static_cast<size_t>(sz.width) * sz.height * 4);
        for (UINT32 y = 0; y < sz.height; ++y) {
            std::memcpy(packed.data() + static_cast<size_t>(y) * sz.width * 4,
                        mapped.bits + static_cast<size_t>(y) * mapped.pitch, sz.width * 4);
            for (UINT32 x = 0; x < sz.width; ++x) packed[(static_cast<size_t>(y) * sz.width + x) * 4 + 3] = 255;
        }
        frame->WritePixels(sz.height, sz.width * 4, static_cast<UINT>(packed.size()), packed.data());
        frame->Commit();
        encoder->Commit();
        ok = true;
    }
    staging->Unmap();
    return ok;
}

bool DrawmeeApp::CaptureVerificationSuite(const std::wstring& outDir) {
    if (!m_dc || !m_sceneBitmap) return false;
    std::filesystem::create_directories(outDir);

    D2D1_SIZE_U sz = m_sceneBitmap->GetPixelSize();
    float dpi = 96.0f * m_window.DpiScale();
    D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
        D2D1_BITMAP_OPTIONS_TARGET,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
        dpi, dpi
    );
    Microsoft::WRL::ComPtr<ID2D1Bitmap1> shotBmp;
    if (FAILED(m_dc->CreateBitmap(sz, nullptr, 0, &props, &shotBmp))) return false;

    // 1. Clean MS Paint Resting Window
    m_canvas.ClearAll(false);
    m_state.openPopover = PopoverKind::None;
    m_state.animatingPopover = PopoverKind::None;
    m_state.popoverSpring = { 0.0f, 0.0f, 0.0f };
    RenderToTarget(shotBmp.Get(), false);
    SaveBitmapAsPng(shotBmp.Get(), (std::filesystem::path(outDir) / L"verify_01_resting.png").wstring());

    // 2. Demo Waves + Open Brushes Drop-Up Menu (matching Figma hero view)
    m_canvas.PaintDemoWaves();
    m_state.openPopover = PopoverKind::Brushes;
    m_state.animatingPopover = PopoverKind::Brushes;
    m_state.popoverSpring = { 1.0f, 0.0f, 1.0f };
    RenderToTarget(shotBmp.Get(), false);
    SaveBitmapAsPng(shotBmp.Get(), (std::filesystem::path(outDir) / L"verify_02_brushes_open.png").wstring());

    // 3. Shapes + Live Color Picker Open
    m_state.activeTool = ToolKind::Shape;
    m_state.activeShape = ShapeKind::Star5;
    m_state.color1 = ColorF4::FromHex(0x0A84FF);
    m_state.color2 = ColorF4::FromHex(0xFFAEC9);
    m_state.shapeFill = ShapeFillStyle::Translucent;
    m_canvas.CommitShape(ShapeKind::Star5, 520.0f, 180.0f, 700.0f, 360.0f, m_state);
    m_canvas.CommitShape(ShapeKind::CalloutRounded, 760.0f, 200.0f, 960.0f, 340.0f, m_state);
    m_state.openPopover = PopoverKind::ColorPicker;
    m_state.animatingPopover = PopoverKind::ColorPicker;
    m_state.popoverSpring = { 1.0f, 0.0f, 1.0f };
    RenderToTarget(shotBmp.Get(), false);
    SaveBitmapAsPng(shotBmp.Get(), (std::filesystem::path(outDir) / L"verify_03_shapes_picker.png").wstring());

    // 4. Paint Pad 1:1 Mode Placing Overlay + PadCalibration Popover
    m_state.paintPadEnabled = true;
    m_state.paintPadPhase = PaintPadPhase::Placing;
    UpdatePaintPadPlacement(680.0f, 390.0f);
    m_state.openPopover = PopoverKind::Brushes;
    m_state.animatingPopover = PopoverKind::Brushes;
    m_state.popoverSpring = { 1.0f, 0.0f, 1.0f };
    RenderToTarget(shotBmp.Get(), false);
    SaveBitmapAsPng(shotBmp.Get(), (std::filesystem::path(outDir) / L"verify_04_paintpad.png").wstring());

    // 5. Straight black rectangle/line across header pills + Locked Paint Pad (verifies full curved refraction at 125% DPI)
    m_canvas.ClearAll(false);
    m_state.openPopover = PopoverKind::None;
    m_state.animatingPopover = PopoverKind::None;
    m_state.popoverSpring = { 0.0f, 0.0f, 0.0f };
    m_state.activeTool = ToolKind::Shape;
    m_state.activeShape = ShapeKind::Rectangle;
    m_state.color1 = ColorF4::FromHex(0x000000);
    m_state.shapeOutline = ShapeOutlineStyle::Solid;
    m_state.shapeFill = ShapeFillStyle::None;
    m_state.shapeThickness = 8.0f;
    m_state.opacity = 1.0f;
    m_canvas.CommitShape(ShapeKind::Rectangle, 40.0f, 38.0f, 520.0f, 220.0f, m_state);
    m_state.paintPadEnabled = true;
    m_state.paintPadPhase = PaintPadPhase::Locked;
    UpdatePaintPadPlacement(280.0f, 140.0f);
    RenderToTarget(shotBmp.Get(), false);
    SaveBitmapAsPng(shotBmp.Get(), (std::filesystem::path(outDir) / L"verify_05_line_behind_pills.png").wstring());

    // 6. Exercise all multi-finger trackpad gestures deterministically via HandleTouchpadContactFrame
    bool gestureOk = true;
    {
        auto sendFingers = [&](std::initializer_list<std::pair<float, float>> pts) {
            TouchpadContactEvent ev{};
            ev.valid = true;
            ev.reportedContactCount = static_cast<int>(pts.size());
            int idx = 0;
            for (const auto& p : pts) {
                ev.activeFingers.push_back({ idx++, true, p.first, p.second });
            }
            HandleTouchpadContactFrame(ev);
        };

        // Reset clean state inside Locked Paint Pad centered over the black rectangle line (y = 38)
        m_state.paintPadEnabled = true;
        m_state.paintPadPhase = PaintPadPhase::Locked;
        m_state.padCanvasRect = { 100.0f, 100.0f, 460.0f, 290.0f };
        m_state.activeDockGroup = DockGroup::Brushes;
        m_state.activeTool = ToolKind::Brush;
        m_state.activeBrush = BrushKind::Acrylic;
        m_state.brushSize = 14.0f;

        // Paint vertical black bar at pad center (0.5, 0.2..0.8), then 2-finger parallel scroll across it to erase
        m_canvas.CommitShape(ShapeKind::Line, 330.0f, 140.0f, 330.0f, 340.0f, m_state);
        ColorF4 beforeErase = m_canvas.PickCompositeColor(330, 245);
        sendFingers({ {0.42f, 0.50f}, {0.58f, 0.50f} });
        sendFingers({ {0.42f, 0.43f}, {0.58f, 0.43f} }); // >5mm parallel scroll -> Lock Erase
        sendFingers({ {0.42f, 0.50f}, {0.58f, 0.50f} });
        sendFingers({ {0.42f, 0.56f}, {0.58f, 0.56f} });
        sendFingers({});
        ColorF4 afterErase = m_canvas.PickCompositeColor(330, 245);
        bool tErase = (beforeErase.r < 0.2f && afterErase.r > 0.9f && m_state.activeTool == ToolKind::Brush);

        // 2-Finger Pinch Out -> increases stroke thickness
        float sizeBefore = m_state.brushSize;
        sendFingers({ {0.45f, 0.50f}, {0.55f, 0.50f} });
        sendFingers({ {0.35f, 0.50f}, {0.65f, 0.50f} }); // Spread apart by +24mm
        sendFingers({});
        bool tPinch = (m_state.brushSize > sizeBefore + 10.0f);

        // 4-Finger Swipe Left -> moves from Brushes to Tools
        sendFingers({ {0.4f,0.5f}, {0.5f,0.5f}, {0.6f,0.5f}, {0.7f,0.5f} });
        sendFingers({ {0.25f,0.5f}, {0.35f,0.5f}, {0.45f,0.5f}, {0.55f,0.5f} }); // slide left 18mm
        bool tGroup = (m_state.activeDockGroup == DockGroup::Tools);
        sendFingers({});

        // 3-Finger Swipe Right -> switches Pencil -> Bucket inside Tools; Swipe Left -> back to Pencil
        m_state.activeTool = ToolKind::Pencil;
        sendFingers({ {0.3f,0.5f}, {0.4f,0.5f}, {0.5f,0.5f} });
        sendFingers({ {0.46f,0.5f}, {0.56f,0.5f}, {0.66f,0.5f} }); // slide right 19.5mm
        bool tToolR = (m_state.activeTool == ToolKind::Bucket);
        sendFingers({ {0.3f,0.5f}, {0.4f,0.5f}, {0.5f,0.5f} }); // slide left 19.5mm -> Pencil
        bool tToolL = (m_state.activeTool == ToolKind::Pencil);
        sendFingers({});
        gestureOk = tErase && tPinch && tGroup && tToolR && tToolL;

        std::wofstream hfDetail(std::filesystem::path(outDir) / L"verify_gestures_detail.txt");
        if (hfDetail) {
            hfDetail << L"tErase=" << tErase << L" tPinch=" << tPinch << L" tGroup=" << tGroup
                     << L" tToolR=" << tToolR << L" tToolL=" << tToolL << L"\n";
        }
    }

    m_state.paintPadEnabled = false;
    m_state.paintPadPhase = PaintPadPhase::Off;
    m_state.toastRemainingSec = 0.0;
    m_state.toastMessage.clear();

    // 7. Capture Red Oil-Pastel Menu Page sweep mid-animation + full Menu Page with bottom-right Resume
    m_canvas.PaintDemoWaves();
    m_state.menuTargetOpen = true;
    m_state.menuAnimating = false;
    ApplyMenuTimeline(0.32f);
    RenderToTarget(shotBmp.Get(), false);
    SaveBitmapAsPng(shotBmp.Get(), (std::filesystem::path(outDir) / L"verify_06_menu_sweep.png").wstring());

    ApplyMenuTimeline(1.0f);
    RenderToTarget(shotBmp.Get(), false);
    SaveBitmapAsPng(shotBmp.Get(), (std::filesystem::path(outDir) / L"verify_07_menu_open.png").wstring());

    bool tMenuOpen = (m_state.menuChromeProgress > 0.99f && m_state.menuPastelProgress > 0.99f && m_state.menuItemsAlpha > 0.99f);
    CloseMenu();
    for (int step = 0; step < 60 && m_state.menuAnimating; ++step) {
        Tick(0.016f);
    }
    bool tMenuReverse = (!m_state.menuOpen && !m_state.menuAnimating && m_state.menuTimeline == 0.0f && m_state.menuPastelProgress == 0.0f);
    gestureOk = gestureOk && tMenuOpen && tMenuReverse;

    // 8. Capture mid-animation drop-up popover shadow alignment
    m_state.openPopover = PopoverKind::Brushes;
    m_state.animatingPopover = PopoverKind::Brushes;
    m_state.popoverSpring = { 0.38f, 1.2f, 1.0f };
    RenderToTarget(shotBmp.Get(), false);
    SaveBitmapAsPng(shotBmp.Get(), (std::filesystem::path(outDir) / L"verify_08_popover_shadow_mid.png").wstring());
    m_state.openPopover = PopoverKind::None;
    m_state.animatingPopover = PopoverKind::None;
    m_state.popoverSpring = { 0.0f, 0.0f, 0.0f };

    // 9. Verify smooth scrolling & zoom interpolation
    m_state.zoom = 1.0f;
    m_state.panX = 0.0f;
    m_state.panY = 0.0f;
    SyncScrollTargetsFromState();
    OnWheel(720.0f, 400.0f, 1.0f, false, 0);
    Tick(0.016f);
    bool tSmoothMid = (m_state.panY > 5.0f && m_state.panY < 75.5f && m_smoothPanActive);
    for (int step = 0; step < 60 && m_smoothPanActive; ++step) {
        Tick(0.016f);
    }
    bool tSmoothSettled = (!m_smoothPanActive && std::fabs(m_state.panY - 76.0f) < 0.5f);
    gestureOk = gestureOk && tSmoothMid && tSmoothSettled;

    m_state.zoom = 1.0f;
    m_state.panX = 0.0f;
    m_state.panY = 0.0f;
    SyncScrollTargetsFromState();

    // 10. Capture Right-Click Liquid Glass Context Menu + Aspect-Locked Image Placement Overlay
    m_canvas.PaintDemoWaves();
    m_ui.OpenContextMenu(540.0f, 280.0f, 540.0f, 280.0f, m_state);
    m_state.ctxMenuSpring = { 1.0f, 0.0f, 1.0f };
    RenderToTarget(shotBmp.Get(), false);
    SaveBitmapAsPng(shotBmp.Get(), (std::filesystem::path(outDir) / L"verify_09_context_menu.png").wstring());
    m_ui.CloseContextMenu(m_state);
    m_state.ctxMenuSpring = { 0.0f, 0.0f, 0.0f };

    // Synthesize a 320x180 (16:9) test image bitmap, fix top-left vertex at (340, 210), stretch to (740, 480)
    {
        std::vector<uint32_t> imgPx(320 * 180, 0xFF0A84FFu);
        D2D1_BITMAP_PROPERTIES1 bp = D2D1::BitmapProperties1(
            D2D1_BITMAP_OPTIONS_NONE,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96.0f, 96.0f);
        Microsoft::WRL::ComPtr<ID2D1Bitmap1> testBmp;
        m_dc->CreateBitmap(D2D1::SizeU(320, 180), imgPx.data(), 320 * 4, &bp, &testBmp);
        m_state.imagePlace.bitmap = testBmp;
        m_state.imagePlace.imgWidth = 320;
        m_state.imagePlace.imgHeight = 180;
        m_state.imagePlace.anchorCanvasX = 340.0f;
        m_state.imagePlace.anchorCanvasY = 210.0f;
        m_state.imagePlace.phase = ImagePlacePhase::Sizing;
        UpdateImagePlacementSize(740.0f, 480.0f);
        float ratio = m_state.imagePlace.canvasRect.w / std::max(1.0f, m_state.imagePlace.canvasRect.h);
        bool tImgRatio = (std::fabs(ratio - (320.0f / 180.0f)) < 0.01f &&
                          std::fabs(m_state.imagePlace.canvasRect.x - 340.0f) < 0.1f &&
                          std::fabs(m_state.imagePlace.canvasRect.y - 210.0f) < 0.1f);
        RenderToTarget(shotBmp.Get(), false);
        SaveBitmapAsPng(shotBmp.Get(), (std::filesystem::path(outDir) / L"verify_10_image_place.png").wstring());
        m_state.imagePlace.phase = ImagePlacePhase::Spawning;
        m_state.imagePlace.spawnT = 0.0f;
        for (int s = 0; s < 30 && m_state.imagePlace.phase == ImagePlacePhase::Spawning; ++s) Tick(0.016f);
        ColorF4 stamped = m_canvas.PickCompositeColor(420, 260);
        bool tImgSpawn = (m_state.imagePlace.phase == ImagePlacePhase::Off && stamped.b > 0.9f);
        gestureOk = gestureOk && tImgRatio && tImgSpawn;
    }

    // 11. Ctrl+Click Object Selection + Image-with-Lines Separation + Slide-Back
    {
        m_canvas.ClearAll(false);
        std::vector<uint32_t> imgPx(220 * 140, 0xFF0A84FFu);
        D2D1_BITMAP_PROPERTIES1 bp = D2D1::BitmapProperties1(
            D2D1_BITMAP_OPTIONS_NONE,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96.0f, 96.0f);
        Microsoft::WRL::ComPtr<ID2D1Bitmap1> testBmp;
        m_dc->CreateBitmap(D2D1::SizeU(220, 140), imgPx.data(), 220 * 4, &bp, &testBmp);
        m_canvas.StampBitmap(testBmp.Get(), { 300.0f, 220.0f, 220.0f, 140.0f }, 1.0f);

        m_state.activeTool = ToolKind::Brush;
        m_state.activeBrush = BrushKind::Acrylic;
        m_state.color1 = ColorF4::FromHex(0xFF3B30);
        m_state.brushSize = 14.0f;
        m_state.opacity = 1.0f;
        m_canvas.BeginStroke(330.0f, 290.0f, m_state);
        m_canvas.ContinueStroke(490.0f, 290.0f, m_state);
        m_canvas.EndStroke(m_state);

        uint64_t hitId = 0;
        CanvasObjectKind hitKind = CanvasObjectKind::Stroke;
        bool tHitImg = m_canvas.HitTestObject(360.0f, 250.0f, hitId, hitKind) && (hitKind == CanvasObjectKind::Image);
        auto overlaps = m_canvas.FindOverlappingTopObjects(hitId);
        bool tOverlap = !overlaps.empty();

        if (tHitImg && tOverlap) {
            m_state.pendingImageObjId = hitId;
            m_state.pendingOverlapIds = overlaps;
            m_state.imageLinesPromptDipX = 410.0f;
            m_state.imageLinesPromptDipY = 260.0f;
            m_state.imageLinesPromptOpen = true;
            m_state.imageLinesSpring = { 1.0f, 0.0f, 1.0f };
            RenderToTarget(shotBmp.Get(), false);
            SaveBitmapAsPng(shotBmp.Get(), (std::filesystem::path(outDir) / L"verify_11_image_lines_prompt.png").wstring());

            m_state.imageLinesPromptOpen = false;
            m_state.imageLinesSpring = { 0.0f, 0.0f, 0.0f };
            RectF sbBounds{};
            auto sbBmp = m_canvas.CompositeObjectsToBitmap(overlaps, sbBounds);
            m_canvas.LiftObjectsToSelection({ hitId }, m_state.selection, overlaps);
            m_state.slideBack.active = true;
            m_state.slideBack.bounds = sbBounds;
            m_state.slideBack.bitmap = sbBmp;
            m_state.slideBack.progress = 0.0f;
            m_state.slideBack.hiddenObjIds = overlaps;
            m_state.selection.x += 180.0f;
            for (int s = 0; s < 30 && m_state.slideBack.active; ++s) Tick(0.016f);
            ColorF4 lineAtOldSpot = m_canvas.PickCompositeColor(410, 290);
            bool tSlideBack = (!m_state.slideBack.active && lineAtOldSpot.r > 0.7f && m_state.selection.floatingBitmap != nullptr);
            gestureOk = gestureOk && tHitImg && tOverlap && tSlideBack;
        } else {
            gestureOk = false;
        }
        m_state.selection.active = false;
        m_state.selection.floatingBitmap.Reset();
    }

    // 12. Interactive Placed Shape Handles (Resize, Rotate, Invert)
    {
        m_canvas.ClearAll(false);
        auto& ps = m_state.placedShape;
        ps = ActiveShapeState{};
        ps.active = true;
        ps.kind = ShapeKind::Star5;
        ps.x = 500.0f; ps.y = 220.0f; ps.w = 180.0f; ps.h = 180.0f;
        ps.angleDeg = 18.0f;
        ps.inverted = true;
        ps.color1 = ColorF4::FromHex(0x0A84FF);
        ps.color2 = ColorF4::FromHex(0xFFAEC9);
        ps.outline = ShapeOutlineStyle::Solid;
        ps.fill = ShapeFillStyle::Translucent;
        ps.thickness = 4.0f;
        ps.opacity = 1.0f;
        RenderToTarget(shotBmp.Get(), false);
        SaveBitmapAsPng(shotBmp.Get(), (std::filesystem::path(outDir) / L"verify_12_shape_handles.png").wstring());
        CommitActiveShape();
        bool tShapeCommitted = (!m_state.placedShape.active);
        gestureOk = gestureOk && tShapeCommitted;
    }

    // 13. Save-on-Exit Prompt when closing with unsaved edits
    {
        m_canvas.PaintDemoWaves();
        m_state.dirty = true;
        m_window.Close();
        m_state.exitPromptOpen = true;
        m_state.exitPromptSpring = { 1.0f, 0.0f, 1.0f };
        RenderToTarget(shotBmp.Get(), false);
        SaveBitmapAsPng(shotBmp.Get(), (std::filesystem::path(outDir) / L"verify_13_save_exit_dialog.png").wstring());
        m_state.exitPromptOpen = false;
        m_state.exitPromptSpring = { 0.0f, 0.0f, 0.0f };
        m_state.dirty = false;
        MSG msg{};
        while (PeekMessageW(&msg, m_window.Handle(), WM_CLOSE, WM_CLOSE, PM_REMOVE)) {}
    }

    // 14. Dark Mode theme across Liquid Glass chrome, popovers, and Menu toggle
    {
        m_canvas.ClearAll(false);
        m_canvas.PaintDemoWaves();
        m_state.darkMode = true;
        m_state.openPopover = PopoverKind::Settings;
        m_state.animatingPopover = PopoverKind::Settings;
        m_state.popoverSpring = { 1.0f, 0.0f, 1.0f };
        RenderToTarget(shotBmp.Get(), false);
        SaveBitmapAsPng(shotBmp.Get(), (std::filesystem::path(outDir) / L"verify_14_dark_mode.png").wstring());
        m_state.openPopover = PopoverKind::None;
        m_state.animatingPopover = PopoverKind::None;
        m_state.popoverSpring = { 0.0f, 0.0f, 0.0f };
        m_state.darkMode = false;
    }

    m_canvas.ClearAll(false);

    {
        std::wofstream hf(std::filesystem::path(outDir) / L"verify_hid.txt");
        if (hf) {
            hf << DiagnosticHidReport() << L"\n";
            hf << L"GestureTests=" << (gestureOk ? L"PASS" : L"FAIL")
               << L" MenuTests=" << ((tMenuOpen && tMenuReverse) ? L"PASS" : L"FAIL") << L"\n";
        }
    }
    Render();
    return gestureOk;
}

} // namespace drawmee
