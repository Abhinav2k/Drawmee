#pragma once

#include <windows.h>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace drawmee {

struct TouchpadInfo {
    bool hasPrecisionTouchpad = false;
    bool hasExternalMouse = false;
    std::wstring touchpadName = L"Precision Touchpad";
    std::wstring externalMouseName;

    float physicalWidthMm = 115.0f;
    float physicalHeightMm = 72.0f;

    LONG logicalMinX = 0;
    LONG logicalMaxX = 3200;
    LONG logicalMinY = 0;
    LONG logicalMaxY = 2000;
};

struct TouchpadFinger {
    int id = 0;
    bool tipDown = false;
    float normX = 0.0f; // 0.0 .. 1.0 across physical touchpad width
    float normY = 0.0f; // 0.0 .. 1.0 across physical touchpad height
};

struct TouchpadContactEvent {
    bool valid = false;
    int reportedContactCount = 0;
    std::vector<TouchpadFinger> activeFingers;
};

class TouchpadManager {
public:
    TouchpadManager();
    ~TouchpadManager();

    bool Init(HWND hwnd);
    void Shutdown();
    void RefreshDevices();

    const TouchpadInfo& Info() const { return m_info; }

    // Enables active cursor-lock when Paint Pad is locked (HID touchpad still stays registered for gestures)
    void SetCaptureActive(bool active);
    bool IsCaptureActive() const { return m_captureActive; }

    // Enables/disables raw HID digitizer registration and WinRT 3/4-finger gesture capture while foreground
    void SetForegroundActive(bool foregroundActive);

    // Optional UI-thread callback invoked when Windows 11 TouchpadGesturesController intercepts 3/4-finger swipes
    using ContactFrameCallback = std::function<void(const TouchpadContactEvent&)>;
    void SetGlobalGestureCallback(ContactFrameCallback cb) { m_globalGestureCb = std::move(cb); }
    bool HasGlobalGestureSuppression() const;

    // Handles WM_INPUT and WM_INPUT_DEVICE_CHANGE; populates 0..N complete multi-finger frames
    bool ProcessRawInput(LPARAM lParam, std::vector<TouchpadContactEvent>& outContacts, POINT& anchorCursorScreen, bool& shouldRestoreCursor);

    // Tracks external vs touchpad mouse origins so touchpad never moves UI cursor while locked
    bool LastMouseWasExternal() const { return m_lastMouseWasExternal; }
    bool IsFingerCurrentlyDown() const { return m_fingerDown; }
    void RecordExternalCursorScreenPos(POINT pt) { m_externalScreenPt = pt; m_hasExternalScreenPt = true; }
    POINT ExternalCursorScreenPos() const { return m_externalScreenPt; }

    std::wstring DiagnosticSummary() const;

private:
    struct ContactSlot {
        USHORT link = 0;
        USHORT linkTip = 0;
        bool hasTipSwitch = false;
        bool hasContactId = false;
        USHORT linkContactId = 0;
        LONG logMinX = 0, logMaxX = 3200;
        LONG logMinY = 0, logMaxY = 2000;
        bool hasX = false, hasY = false;
    };

    struct HidTouchpadCap {
        HANDLE hDevice = nullptr;
        std::vector<uint8_t> preparsed;
        std::vector<ContactSlot> slots;
        float physWidthMm = 115.0f;
        float physHeightMm = 72.0f;
        bool hasContactCount = false;
        USHORT linkContactCount = 0;
        // Pending hybrid continuation packet buffer
        int pendingExpected = 0;
        int pendingSeen = 0;
        std::vector<TouchpadFinger> pendingFingers;
    };

    static std::wstring ExtractParentKey(const std::wstring& devPath);
    bool ParseTouchpadCaps(HANDLE hDev, const std::wstring& devPath, HidTouchpadCap& outCap);

    struct GlobalGestureImpl;
    std::unique_ptr<GlobalGestureImpl> m_globalCtrl;
    ContactFrameCallback m_globalGestureCb;
    bool m_controllerInGesture = false;
    uint64_t m_controllerLastEventMs = 0;

    HWND m_hwnd = nullptr;
    TouchpadInfo m_info;
    std::vector<HidTouchpadCap> m_touchpads;
    std::vector<HANDLE> m_touchpadMouseHandles;
    std::vector<HANDLE> m_externalMouseHandles;

    bool m_captureActive = false;
    bool m_foregroundActive = true;
    bool m_lastMouseWasExternal = true;
    bool m_fingerDown = false;
    uint64_t m_lastTouchpadEventMs = 0;
    POINT m_externalScreenPt{ 0, 0 };
    bool m_hasExternalScreenPt = false;
};

} // namespace drawmee
