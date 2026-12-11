#pragma once

#include <windows.h>
#include <functional>
#include <string>

namespace drawmee {

enum class CursorKind {
    Arrow = 0,
    Crosshair,
    HandOpen,
    HandClosed,
    IBeam,
    SizeNS,
    SizeWE,
    Pipette
};

class Win32Window {
public:
    struct Callbacks {
        std::function<void(int widthPx, int heightPx, float dpiScale)> onResize;
        std::function<void(float xDip, float yDip, int button, uint32_t modifiers)> onPointerDown;
        std::function<void(float xDip, float yDip, uint32_t modifiers)> onPointerMove;
        std::function<void(float xDip, float yDip, int button, uint32_t modifiers)> onPointerUp;
        std::function<void(float xDip, float yDip, float wheelDelta, bool horizontal, uint32_t modifiers)> onWheel;
        std::function<void(uint32_t vkey, bool isDown, uint32_t modifiers)> onKey;
        std::function<void(wchar_t ch)> onChar;
        std::function<void(LPARAM lParam)> onRawInput;
        std::function<void()> onInputDeviceChange;
        std::function<void(bool active)> onActivateChanged;
        std::function<void()> onMouseLeave;
        std::function<bool(float xDip, float yDip)> isCaptionDragRegion;
        std::function<void()> onPaintNeeded;
        std::function<bool()> onCloseRequested;
    };

    Win32Window() = default;
    ~Win32Window();

    bool Create(HINSTANCE hInstance, const wchar_t* title, int widthDip, int heightDip, Callbacks cb);
    HWND Handle() const { return m_hwnd; }

    float DpiScale() const { return m_dpiScale; }
    int ClientWidthPx() const { return m_clientWidthPx; }
    int ClientHeightPx() const { return m_clientHeightPx; }
    float ClientWidthDip() const { return m_clientWidthPx / m_dpiScale; }
    float ClientHeightDip() const { return m_clientHeightPx / m_dpiScale; }

    bool IsMaximized() const;
    void Minimize();
    void ToggleMaximizeRestore();
    void Close();
    void ForceClose();
    void SetCursor(CursorKind kind);
    void SetCapture(bool capture);
    void RequestRepaint();

    // Native Windows 11 File Open / Save dialogs
    std::wstring ShowOpenImageDialog();
    std::wstring ShowSaveImageDialog(const std::wstring& defaultName);

    static LRESULT CALLBACK StaticWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);

private:
    float ToDip(int px) const { return px / m_dpiScale; }
    uint32_t CurrentModifiers(WPARAM wParam) const;
    HCURSOR LoadCursorForKind(CursorKind kind) const;

    HWND m_hwnd = nullptr;
    HINSTANCE m_hInstance = nullptr;
    Callbacks m_cb;
    float m_dpiScale = 1.0f;
    int m_clientWidthPx = 1440;
    int m_clientHeightPx = 844;
    CursorKind m_cursorKind = CursorKind::Arrow;
    bool m_trackingMouseLeave = false;
};

} // namespace drawmee
