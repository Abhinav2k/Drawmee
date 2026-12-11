#include "input/TouchpadManager.h"

extern "C" {
#include <hidsdi.h>
#include <hidpi.h>
}

#include <roapi.h>
#include <winstring.h>
#include <windows.foundation.h>
#include <windows.devices.input.h>
#include <windows.ui.core.h>
#include <windows.ui.input.h>
#include <wrl/client.h>
#include <wrl/event.h>
#include <wrl/implements.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cwctype>
#include <map>
#include <vector>

namespace drawmee {

namespace {
std::wstring ToUpperStr(std::wstring s) {
    for (auto& ch : s) ch = static_cast<wchar_t>(towupper(ch));
    return s;
}

float HidUnitsToMm(LONG phyMin, LONG phyMax, ULONG unit, USHORT unitExpRaw) {
    if (phyMax <= phyMin || unit == 0) return 0.0f;
    // HID Unit nibble 0 = Length system: 1=SI (cm), 3=English (inch)
    ULONG lengthSys = unit & 0x0F;
    double scaleToMm = 0.0;
    if (lengthSys == 1) scaleToMm = 10.0;       // cm -> mm
    else if (lengthSys == 3) scaleToMm = 25.4;  // inch -> mm
    else return 0.0f;

    int expSigned = static_cast<int>(unitExpRaw & 0x0F);
    if (expSigned >= 8) expSigned -= 16;

    double val = static_cast<double>(phyMax - phyMin) * std::pow(10.0, expSigned) * scaleToMm;
    return static_cast<float>(val);
}
} // namespace

struct TouchpadManager::GlobalGestureImpl {
    TouchpadManager* owner = nullptr;
    HMODULE combase = nullptr;
    Microsoft::WRL::ComPtr<ABI::Windows::UI::Input::ITouchpadGesturesController> ctrl;
    EventRegistrationToken tokPressed{};
    EventRegistrationToken tokMoved{};
    EventRegistrationToken tokReleased{};
    EventRegistrationToken tokAction{};
    bool hasPressed = false, hasMoved = false, hasReleased = false, hasAction = false;
    bool supported = false;
    bool active = false;
    std::wstring status = L"Off";
    struct ContactEntry {
        TouchpadFinger finger;
        uint64_t lastMs = 0;
    };
    std::map<UINT32, ContactEntry> contacts;

    using PointerHandler = __FITypedEventHandler_2_Windows__CUI__CInput__CTouchpadGesturesController_Windows__CUI__CCore__CPointerEventArgs;
    using ActionHandler  = __FITypedEventHandler_2_Windows__CUI__CInput__CTouchpadGesturesController_Windows__CUI__CInput__CTouchpadGlobalActionEventArgs;

    void EmitContactsLocked(bool forceEmpty = false) {
        if (!owner || !owner->m_globalGestureCb) return;
        TouchpadContactEvent ev{};
        ev.valid = true;
        if (forceEmpty) {
            ev.reportedContactCount = 0;
            owner->m_globalGestureCb(ev);
            return;
        }
        ev.activeFingers.reserve(contacts.size());
        for (const auto& kv : contacts) {
            ev.activeFingers.push_back(kv.second.finger);
        }
        std::sort(ev.activeFingers.begin(), ev.activeFingers.end(),
                  [](const TouchpadFinger& a, const TouchpadFinger& b) { return a.id < b.id; });
        ev.reportedContactCount = static_cast<int>(ev.activeFingers.size());
        owner->m_globalGestureCb(ev);
    }

    void OnPointer(int phase, ABI::Windows::UI::Core::IPointerEventArgs* args) {
        if (!owner || !args) return;
        Microsoft::WRL::ComPtr<ABI::Windows::UI::Input::IPointerPoint> pt;
        if (FAILED(args->get_CurrentPoint(&pt)) || !pt) return;

        UINT32 pid = 0;
        if (FAILED(pt->get_PointerId(&pid))) return;

        uint64_t nowMs = GetTickCount64();
        for (auto it = contacts.begin(); it != contacts.end();) {
            if (nowMs - it->second.lastMs > 1500) it = contacts.erase(it);
            else ++it;
        }

        boolean inContact = (phase != 2) ? TRUE : FALSE;
        boolean canceled = FALSE;
        pt->get_IsInContact(&inContact);
        Microsoft::WRL::ComPtr<ABI::Windows::UI::Input::IPointerPointProperties> props;
        if (SUCCEEDED(pt->get_Properties(&props)) && props) {
            props->get_IsCanceled(&canceled);
        }

        if (phase == 2 || !inContact || canceled) {
            contacts.erase(pid);
            if (owner->m_controllerInGesture && contacts.size() < 3) {
                owner->m_controllerInGesture = false;
                owner->m_controllerLastEventMs = nowMs;
                EmitContactsLocked(true);
            }
            return;
        }

        float normX = 0.5f, normY = 0.5f;
        bool gotNorm = false;

        Microsoft::WRL::ComPtr<ABI::Windows::UI::Input::IPointerPointPhysicalPosition> physPt;
        if (SUCCEEDED(pt.As(&physPt)) && physPt) {
            boolean physSup = FALSE;
            if (SUCCEEDED(physPt->get_IsPhysicalPositionSupported(&physSup)) && physSup) {
                ABI::Windows::Foundation::Point pp{};
                if (SUCCEEDED(physPt->get_PhysicalPosition(&pp))) {
                    float physW = std::max(40.0f, owner->m_info.physicalWidthMm);
                    float physH = std::max(30.0f, owner->m_info.physicalHeightMm);
                    float originXMm = 0.0f, originYMm = 0.0f;
                    float spanXMm = physW, spanYMm = physH;
                    Microsoft::WRL::ComPtr<ABI::Windows::Devices::Input::IPointerDevice> pdev;
                    if (SUCCEEDED(pt->get_PointerDevice(&pdev)) && pdev) {
                        ABI::Windows::Foundation::Rect prect{};
                        if (SUCCEEDED(pdev->get_PhysicalDeviceRect(&prect)) && prect.Width > 1.0f && prect.Height > 1.0f) {
                            originXMm = prect.X * (25.4f / 96.0f);
                            originYMm = prect.Y * (25.4f / 96.0f);
                            spanXMm = prect.Width * (25.4f / 96.0f);
                            spanYMm = prect.Height * (25.4f / 96.0f);
                        }
                    }
                    normX = std::clamp((pp.X * (25.4f / 96.0f) - originXMm) / std::max(40.0f, spanXMm), 0.0f, 1.0f);
                    normY = std::clamp((pp.Y * (25.4f / 96.0f) - originYMm) / std::max(30.0f, spanYMm), 0.0f, 1.0f);
                    gotNorm = true;
                }
            }
        }

        if (!gotNorm) {
            ABI::Windows::Foundation::Point rp{};
            if (SUCCEEDED(pt->get_RawPosition(&rp)) || SUCCEEDED(pt->get_Position(&rp))) {
                float ox = 0.0f, oy = 0.0f;
                float sw = std::max(640.0f, static_cast<float>(GetSystemMetrics(SM_CXSCREEN)));
                float sh = std::max(480.0f, static_cast<float>(GetSystemMetrics(SM_CYSCREEN)));
                Microsoft::WRL::ComPtr<ABI::Windows::Devices::Input::IPointerDevice> pdev;
                if (SUCCEEDED(pt->get_PointerDevice(&pdev)) && pdev) {
                    ABI::Windows::Foundation::Rect srect{};
                    if (SUCCEEDED(pdev->get_ScreenRect(&srect)) && srect.Width > 1.0f && srect.Height > 1.0f) {
                        ox = srect.X; oy = srect.Y; sw = srect.Width; sh = srect.Height;
                    }
                }
                normX = std::clamp((rp.X - ox) / sw, 0.0f, 1.0f);
                normY = std::clamp((rp.Y - oy) / sh, 0.0f, 1.0f);
            }
        }

        TouchpadFinger f{};
        f.id = static_cast<int>(pid);
        f.tipDown = true;
        f.normX = normX;
        f.normY = normY;
        contacts[pid] = { f, nowMs };

        if (contacts.size() >= 3) {
            owner->m_controllerInGesture = true;
            owner->m_controllerLastEventMs = nowMs;
            EmitContactsLocked(false);
        }
    }

    bool Init(TouchpadManager* ow) {
        owner = ow;
        combase = LoadLibraryW(L"combase.dll");
        if (!combase) {
            status = L"NoCombase";
            return false;
        }
        using RoGetActFn = HRESULT(WINAPI*)(HSTRING, REFIID, void**);
        using WinStrRefFn = HRESULT(WINAPI*)(PCWSTR, UINT32, HSTRING_HEADER*, HSTRING*);
        auto pRoGetAct = reinterpret_cast<RoGetActFn>(GetProcAddress(combase, "RoGetActivationFactory"));
        auto pWinStrRef = reinterpret_cast<WinStrRefFn>(GetProcAddress(combase, "WindowsCreateStringReference"));
        if (!pRoGetAct || !pWinStrRef) {
            status = L"Unsupported(NoWinRT)";
            return false;
        }

        HSTRING_HEADER hdr{};
        HSTRING hClass = nullptr;
        const wchar_t* clsName = RuntimeClass_Windows_UI_Input_TouchpadGesturesController;
        HRESULT hr = pWinStrRef(clsName, static_cast<UINT32>(wcslen(clsName)), &hdr, &hClass);
        if (FAILED(hr)) {
            wchar_t b[40]; std::swprintf(b, 40, L"ErrStr(0x%08lX)", hr); status = b;
            return false;
        }

        Microsoft::WRL::ComPtr<ABI::Windows::UI::Input::ITouchpadGesturesControllerStatics> statics;
        hr = pRoGetAct(hClass, __uuidof(ABI::Windows::UI::Input::ITouchpadGesturesControllerStatics), &statics);
        if (FAILED(hr) || !statics) {
            status = L"Unsupported(<Win11_24H2)";
            return false;
        }

        boolean isSup = FALSE;
        hr = statics->IsSupported(&isSup);
        if (FAILED(hr) || !isSup) {
            wchar_t b[48]; std::swprintf(b, 48, L"Unsupported(sup=%d,0x%08lX)", isSup ? 1 : 0, hr); status = b;
            return false;
        }
        supported = true;

        hr = statics->CreateForProcess(&ctrl);
        if (FAILED(hr) || !ctrl) {
            wchar_t b[48]; std::swprintf(b, 48, L"CreateErr(0x%08lX)", hr); status = b;
            return false;
        }

        using Kinds = ABI::Windows::UI::Input::TouchpadGlobalGestureKinds;
        Kinds mask = static_cast<Kinds>(
            ABI::Windows::UI::Input::TouchpadGlobalGestureKinds_ThreeFingerManipulations |
            ABI::Windows::UI::Input::TouchpadGlobalGestureKinds_FourFingerManipulations |
            ABI::Windows::UI::Input::TouchpadGlobalGestureKinds_ThreeFingerActions |
            ABI::Windows::UI::Input::TouchpadGlobalGestureKinds_FourFingerActions
        );
        hr = ctrl->put_SupportedGestures(mask);
        if (FAILED(hr)) {
            wchar_t b[48]; std::swprintf(b, 48, L"KindsErr(0x%08lX)", hr); status = b;
            return false;
        }

        auto pressedCb = Microsoft::WRL::Callback<Microsoft::WRL::Implements<
            Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>, PointerHandler, Microsoft::WRL::FtmBase>>(
            [this](ABI::Windows::UI::Input::ITouchpadGesturesController*, ABI::Windows::UI::Core::IPointerEventArgs* a) -> HRESULT {
                OnPointer(0, a);
                return S_OK;
            });
        auto movedCb = Microsoft::WRL::Callback<Microsoft::WRL::Implements<
            Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>, PointerHandler, Microsoft::WRL::FtmBase>>(
            [this](ABI::Windows::UI::Input::ITouchpadGesturesController*, ABI::Windows::UI::Core::IPointerEventArgs* a) -> HRESULT {
                OnPointer(1, a);
                return S_OK;
            });
        auto releasedCb = Microsoft::WRL::Callback<Microsoft::WRL::Implements<
            Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>, PointerHandler, Microsoft::WRL::FtmBase>>(
            [this](ABI::Windows::UI::Input::ITouchpadGesturesController*, ABI::Windows::UI::Core::IPointerEventArgs* a) -> HRESULT {
                OnPointer(2, a);
                return S_OK;
            });
        auto actionCb = Microsoft::WRL::Callback<Microsoft::WRL::Implements<
            Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>, ActionHandler, Microsoft::WRL::FtmBase>>(
            [this](ABI::Windows::UI::Input::ITouchpadGesturesController*, ABI::Windows::UI::Input::ITouchpadGlobalActionEventArgs*) -> HRESULT {
                if (owner) owner->m_controllerLastEventMs = GetTickCount64();
                return S_OK;
            });

        if (pressedCb && SUCCEEDED(ctrl->add_PointerPressed(pressedCb.Get(), &tokPressed))) hasPressed = true;
        if (movedCb && SUCCEEDED(ctrl->add_PointerMoved(movedCb.Get(), &tokMoved))) hasMoved = true;
        if (releasedCb && SUCCEEDED(ctrl->add_PointerReleased(releasedCb.Get(), &tokReleased))) hasReleased = true;
        if (actionCb && SUCCEEDED(ctrl->add_GlobalActionPerformed(actionCb.Get(), &tokAction))) hasAction = true;

        hr = ctrl->put_Enabled(TRUE);
        if (FAILED(hr)) {
            wchar_t b[48]; std::swprintf(b, 48, L"EnableErr(0x%08lX)", hr); status = b;
            return false;
        }
        active = true;
        status = L"Active(3F+4F_Suppressed)";
        return true;
    }

    void SetForeground(bool fg) {
        if (!ctrl) return;
        if (!fg) {
            contacts.clear();
            if (owner && owner->m_controllerInGesture) {
                owner->m_controllerInGesture = false;
                EmitContactsLocked(true);
            }
        }
        ctrl->put_Enabled(fg ? TRUE : FALSE);
        active = fg;
    }

    void Shutdown() {
        if (ctrl) {
            if (hasPressed)  { ctrl->remove_PointerPressed(tokPressed); hasPressed = false; }
            if (hasMoved)    { ctrl->remove_PointerMoved(tokMoved); hasMoved = false; }
            if (hasReleased) { ctrl->remove_PointerReleased(tokReleased); hasReleased = false; }
            if (hasAction)   { ctrl->remove_GlobalActionPerformed(tokAction); hasAction = false; }
            ctrl->put_Enabled(FALSE);
            ctrl.Reset();
        }
        contacts.clear();
        active = false;
        if (combase) {
            FreeLibrary(combase);
            combase = nullptr;
        }
    }
};

TouchpadManager::TouchpadManager() = default;

TouchpadManager::~TouchpadManager() {
    Shutdown();
}

bool TouchpadManager::Init(HWND hwnd) {
    m_hwnd = hwnd;
    RefreshDevices();

    RAWINPUTDEVICE devs[2]{};
    devs[0].usUsagePage = 0x01; // Generic Desktop
    devs[0].usUsage     = 0x02; // Mouse
    devs[0].dwFlags     = RIDEV_DEVNOTIFY;
    devs[0].hwndTarget  = m_hwnd;
    devs[1].usUsagePage = 0x0D; // Digitizer
    devs[1].usUsage     = 0x05; // Precision Touchpad
    devs[1].dwFlags     = RIDEV_DEVNOTIFY;
    devs[1].hwndTarget  = m_hwnd;
    RegisterRawInputDevices(devs, 2, sizeof(RAWINPUTDEVICE));
    m_foregroundActive = true;

    m_globalCtrl = std::make_unique<GlobalGestureImpl>();
    m_globalCtrl->Init(this);
    return true;
}

void TouchpadManager::Shutdown() {
    SetCaptureActive(false);
    m_controllerInGesture = false;
    if (m_globalCtrl) {
        m_globalCtrl->Shutdown();
        m_globalCtrl.reset();
    }
    if (m_hwnd) {
        RAWINPUTDEVICE rem[2]{};
        rem[0].usUsagePage = 0x01;
        rem[0].usUsage     = 0x02;
        rem[0].dwFlags     = RIDEV_REMOVE;
        rem[0].hwndTarget  = nullptr;
        rem[1].usUsagePage = 0x0D;
        rem[1].usUsage     = 0x05;
        rem[1].dwFlags     = RIDEV_REMOVE;
        rem[1].hwndTarget  = nullptr;
        RegisterRawInputDevices(rem, 2, sizeof(RAWINPUTDEVICE));
    }
    m_hwnd = nullptr;
}

void TouchpadManager::SetForegroundActive(bool foregroundActive) {
    m_foregroundActive = foregroundActive;
    if (!m_hwnd) return;
    RAWINPUTDEVICE pad{};
    pad.usUsagePage = 0x0D;
    pad.usUsage     = 0x05;
    pad.dwFlags     = foregroundActive ? RIDEV_DEVNOTIFY : RIDEV_REMOVE;
    pad.hwndTarget  = foregroundActive ? m_hwnd : nullptr;
    RegisterRawInputDevices(&pad, 1, sizeof(RAWINPUTDEVICE));
    if (m_globalCtrl) {
        m_globalCtrl->SetForeground(foregroundActive);
    }
}

bool TouchpadManager::HasGlobalGestureSuppression() const {
    return m_globalCtrl && m_globalCtrl->active;
}

void TouchpadManager::SetCaptureActive(bool active) {
    m_captureActive = active;
    if (active) {
        GetCursorPos(&m_externalScreenPt);
        m_hasExternalScreenPt = true;
        m_fingerDown = false;
    } else {
        m_fingerDown = false;
    }
}

std::wstring TouchpadManager::ExtractParentKey(const std::wstring& devPath) {
    std::wstring u = ToUpperStr(devPath);
    // Pattern: \\?\HID#ELAN07FB&Col02#... -> extract "ELAN07FB" (hardware instance ID token before &COL or next #)
    size_t p1 = u.find(L"HID#");
    if (p1 == std::wstring::npos) return L"";
    p1 += 4;
    size_t p2 = u.find(L'#', p1);
    std::wstring seg = (p2 == std::wstring::npos) ? u.substr(p1) : u.substr(p1, p2 - p1);
    size_t colPos = seg.find(L"&COL");
    if (colPos != std::wstring::npos) seg = seg.substr(0, colPos);
    return seg;
}

bool TouchpadManager::ParseTouchpadCaps(HANDLE hDev, const std::wstring& devPath, HidTouchpadCap& outCap) {
    UINT ppSize = 0;
    if (GetRawInputDeviceInfoW(hDev, RIDI_PREPARSEDDATA, nullptr, &ppSize) == static_cast<UINT>(-1) || ppSize == 0) {
        return false;
    }
    outCap.preparsed.resize(ppSize);
    if (GetRawInputDeviceInfoW(hDev, RIDI_PREPARSEDDATA, outCap.preparsed.data(), &ppSize) == static_cast<UINT>(-1)) {
        return false;
    }

    auto* ppData = reinterpret_cast<PHIDP_PREPARSED_DATA>(outCap.preparsed.data());
    HIDP_CAPS caps{};
    if (HidP_GetCaps(ppData, &caps) != HIDP_STATUS_SUCCESS) return false;
    if (caps.UsagePage != 0x0D || caps.Usage != 0x05) return false;

    outCap.hDevice = hDev;

    std::map<USHORT, ContactSlot> slotMap;

    USHORT numVal = caps.NumberInputValueCaps;
    if (numVal > 0) {
        std::vector<HIDP_VALUE_CAPS> vcaps(numVal);
        if (HidP_GetValueCaps(HidP_Input, vcaps.data(), &numVal, ppData) == HIDP_STATUS_SUCCESS) {
            for (USHORT i = 0; i < numVal; ++i) {
                const auto& vc = vcaps[i];
                USHORT usage = vc.IsRange ? vc.Range.UsageMin : vc.NotRange.Usage;
                if (vc.UsagePage == 0x01 && usage == 0x30) {
                    auto& sl = slotMap[vc.LinkCollection];
                    sl.link = vc.LinkCollection;
                    sl.logMinX = vc.LogicalMin;
                    sl.logMaxX = vc.LogicalMax;
                    sl.hasX = true;
                    float mm = HidUnitsToMm(vc.PhysicalMin, vc.PhysicalMax, vc.Units, static_cast<USHORT>(vc.UnitsExp));
                    if (mm >= 30.0f && mm <= 260.0f) outCap.physWidthMm = mm;
                } else if (vc.UsagePage == 0x01 && usage == 0x31) {
                    auto& sl = slotMap[vc.LinkCollection];
                    sl.link = vc.LinkCollection;
                    sl.logMinY = vc.LogicalMin;
                    sl.logMaxY = vc.LogicalMax;
                    sl.hasY = true;
                    float mm = HidUnitsToMm(vc.PhysicalMin, vc.PhysicalMax, vc.Units, static_cast<USHORT>(vc.UnitsExp));
                    if (mm >= 20.0f && mm <= 200.0f) outCap.physHeightMm = mm;
                } else if (vc.UsagePage == 0x0D && usage == 0x51) {
                    auto& sl = slotMap[vc.LinkCollection];
                    sl.link = vc.LinkCollection;
                    sl.hasContactId = true;
                    sl.linkContactId = vc.LinkCollection;
                } else if (vc.UsagePage == 0x0D && usage == 0x54) {
                    outCap.hasContactCount = true;
                    outCap.linkContactCount = vc.LinkCollection;
                }
            }
        }
    }

    USHORT numBtn = caps.NumberInputButtonCaps;
    if (numBtn > 0) {
        std::vector<HIDP_BUTTON_CAPS> bcaps(numBtn);
        if (HidP_GetButtonCaps(HidP_Input, bcaps.data(), &numBtn, ppData) == HIDP_STATUS_SUCCESS) {
            for (USHORT i = 0; i < numBtn; ++i) {
                const auto& bc = bcaps[i];
                USHORT usage = bc.IsRange ? bc.Range.UsageMin : bc.NotRange.Usage;
                if (bc.UsagePage == 0x0D && usage == 0x42) {
                    auto it = slotMap.find(bc.LinkCollection);
                    if (it != slotMap.end()) {
                        it->second.hasTipSwitch = true;
                        it->second.linkTip = bc.LinkCollection;
                    }
                }
            }
        }
    }

    for (auto& kv : slotMap) {
        if (kv.second.hasX && kv.second.hasY && kv.second.logMaxX > kv.second.logMinX && kv.second.logMaxY > kv.second.logMinY) {
            outCap.slots.push_back(kv.second);
        }
    }

    (void)devPath;
    return !outCap.slots.empty();
}

void TouchpadManager::RefreshDevices() {
    m_touchpads.clear();
    m_touchpadMouseHandles.clear();
    m_externalMouseHandles.clear();
    m_info = TouchpadInfo{};

    UINT count = 0;
    if (GetRawInputDeviceList(nullptr, &count, sizeof(RAWINPUTDEVICELIST)) != 0 || count == 0) return;

    std::vector<RAWINPUTDEVICELIST> list(count);
    if (GetRawInputDeviceList(list.data(), &count, sizeof(RAWINPUTDEVICELIST)) == static_cast<UINT>(-1)) return;

    struct DevEntry {
        HANDLE h;
        DWORD type;
        RID_DEVICE_INFO info;
        std::wstring path;
        std::wstring parentKey;
    };
    std::vector<DevEntry> entries;
    entries.reserve(count);

    std::vector<std::wstring> padParents;

    for (UINT i = 0; i < count; ++i) {
        DevEntry e{};
        e.h = list[i].hDevice;
        e.type = list[i].dwType;
        e.info.cbSize = sizeof(RID_DEVICE_INFO);
        UINT isz = sizeof(RID_DEVICE_INFO);
        if (GetRawInputDeviceInfoW(e.h, RIDI_DEVICEINFO, &e.info, &isz) == static_cast<UINT>(-1)) continue;

        UINT nameLen = 0;
        GetRawInputDeviceInfoW(e.h, RIDI_DEVICENAME, nullptr, &nameLen);
        if (nameLen > 1) {
            std::wstring nm(nameLen, L'\0');
            if (GetRawInputDeviceInfoW(e.h, RIDI_DEVICENAME, nm.data(), &nameLen) != static_cast<UINT>(-1)) {
                while (!nm.empty() && nm.back() == L'\0') nm.pop_back();
                e.path = nm;
            }
        }
        e.parentKey = ExtractParentKey(e.path);

        if (e.type == RIM_TYPEHID && e.info.hid.usUsagePage == 0x0D && e.info.hid.usUsage == 0x05) {
            HidTouchpadCap cap{};
            if (ParseTouchpadCaps(e.h, e.path, cap)) {
                m_touchpads.push_back(std::move(cap));
                if (!e.parentKey.empty()) padParents.push_back(e.parentKey);
                m_info.hasPrecisionTouchpad = true;
                m_info.physicalWidthMm = m_touchpads[0].physWidthMm;
                m_info.physicalHeightMm = m_touchpads[0].physHeightMm;
                m_info.logicalMinX = m_touchpads[0].slots[0].logMinX;
                m_info.logicalMaxX = m_touchpads[0].slots[0].logMaxX;
                m_info.logicalMinY = m_touchpads[0].slots[0].logMinY;
                m_info.logicalMaxY = m_touchpads[0].slots[0].logMaxY;
                if (!e.parentKey.empty()) {
                    m_info.touchpadName = L"Precision Touchpad (" + e.parentKey + L")";
                }
            }
        }
        entries.push_back(std::move(e));
    }

    // Separate mouse devices into touchpad-emulated mice vs external physical mice
    for (const auto& e : entries) {
        if (e.type != RIM_TYPEMOUSE) continue;
        std::wstring up = ToUpperStr(e.path);
        // Ignore virtual RDP / synthetic terminal mice
        if (up.find(L"RDP_") != std::wstring::npos || up.find(L"ROOT#") != std::wstring::npos) continue;

        bool isPadMouse = false;
        for (const auto& pk : padParents) {
            if (!pk.empty() && e.parentKey == pk) {
                isPadMouse = true;
                break;
            }
        }
        if (isPadMouse) {
            m_touchpadMouseHandles.push_back(e.h);
        } else {
            m_externalMouseHandles.push_back(e.h);
            m_info.hasExternalMouse = true;
            if (m_info.externalMouseName.empty() && !e.parentKey.empty()) {
                m_info.externalMouseName = e.parentKey;
            }
        }
    }
}

bool TouchpadManager::ProcessRawInput(LPARAM lParam, std::vector<TouchpadContactEvent>& outContacts, POINT& anchorCursorScreen, bool& shouldRestoreCursor) {
    outContacts.clear();
    shouldRestoreCursor = false;
    UINT dwSize = 0;
    if (GetRawInputData(reinterpret_cast<HRAWINPUT>(lParam), RID_INPUT, nullptr, &dwSize, sizeof(RAWINPUTHEADER)) != 0 || dwSize == 0) {
        return false;
    }

    std::vector<uint8_t> buf(dwSize);
    if (GetRawInputData(reinterpret_cast<HRAWINPUT>(lParam), RID_INPUT, buf.data(), &dwSize, sizeof(RAWINPUTHEADER)) != dwSize) {
        return false;
    }

    const auto* raw = reinterpret_cast<const RAWINPUT*>(buf.data());
    uint64_t nowMs = GetTickCount64();

    if (raw->header.dwType == RIM_TYPEMOUSE) {
        HANDLE hDev = raw->header.hDevice;
        bool isExt = std::find(m_externalMouseHandles.begin(), m_externalMouseHandles.end(), hDev) != m_externalMouseHandles.end();
        bool fromPadMouse = !isExt;
        if (fromPadMouse) {
            m_lastMouseWasExternal = false;
            if (m_captureActive && m_hasExternalScreenPt) {
                anchorCursorScreen = m_externalScreenPt;
                shouldRestoreCursor = true;
            }
        } else {
            m_lastMouseWasExternal = true;
            if (m_captureActive) {
                POINT cur{};
                if (GetCursorPos(&cur)) {
                    m_externalScreenPt = cur;
                    m_hasExternalScreenPt = true;
                }
            }
        }
        return false;
    }

    if (raw->header.dwType == RIM_TYPEHID && m_foregroundActive) {
        HidTouchpadCap* cap = nullptr;
        for (auto& tp : m_touchpads) {
            if (tp.hDevice == raw->header.hDevice) {
                cap = &tp;
                break;
            }
        }
        if (!cap || cap->preparsed.empty() || cap->slots.empty() || raw->data.hid.dwCount == 0 || raw->data.hid.dwSizeHid == 0) return false;

        m_lastTouchpadEventMs = nowMs;
        m_lastMouseWasExternal = false;
        if (m_captureActive && m_hasExternalScreenPt) {
            anchorCursorScreen = m_externalScreenPt;
            shouldRestoreCursor = true;
        }

        auto* ppData = reinterpret_cast<PHIDP_PREPARSED_DATA>(const_cast<uint8_t*>(cap->preparsed.data()));
        ULONG repLen = raw->data.hid.dwSizeHid;
        const BYTE* basePtr = raw->data.hid.bRawData;

        for (DWORD rIdx = 0; rIdx < raw->data.hid.dwCount; ++rIdx) {
            PCHAR report = reinterpret_cast<PCHAR>(const_cast<BYTE*>(basePtr + static_cast<size_t>(rIdx) * repLen));

            int contactCount = -1;
            if (cap->hasContactCount) {
                ULONG cc = 0;
                if (HidP_GetUsageValue(HidP_Input, 0x0D, cap->linkContactCount, 0x54, &cc, ppData, report, repLen) == HIDP_STATUS_SUCCESS) {
                    contactCount = static_cast<int>(cc);
                }
            }

            if (contactCount > 0) {
                cap->pendingExpected = contactCount;
                cap->pendingSeen = 0;
                cap->pendingFingers.clear();
            } else if (contactCount == 0 && cap->pendingExpected == 0) {
                // Idle / release frame
                cap->pendingFingers.clear();
                m_fingerDown = false;
                if (!m_controllerInGesture) {
                    TouchpadContactEvent ev{};
                    ev.valid = true;
                    ev.reportedContactCount = 0;
                    outContacts.push_back(ev);
                }
                continue;
            }

            std::vector<TouchpadFinger> packetFingers;
            int packetSlotsParsed = 0;
            for (size_t sIdx = 0; sIdx < cap->slots.size(); ++sIdx) {
                const auto& sl = cap->slots[sIdx];
                bool tipDown = true;
                if (sl.hasTipSwitch) {
                    USAGE usages[8]{};
                    ULONG uCount = 8;
                    if (HidP_GetUsages(HidP_Input, 0x0D, sl.linkTip, usages, &uCount, ppData, report, repLen) == HIDP_STATUS_SUCCESS) {
                        tipDown = false;
                        for (ULONG i = 0; i < uCount; ++i) {
                            if (usages[i] == 0x42) { tipDown = true; break; }
                        }
                    }
                }
                ULONG cid = static_cast<ULONG>(sIdx);
                if (sl.hasContactId) {
                    HidP_GetUsageValue(HidP_Input, 0x0D, sl.linkContactId, 0x51, &cid, ppData, report, repLen);
                }
                ULONG rawX = 0, rawY = 0;
                bool okX = HidP_GetUsageValue(HidP_Input, 0x01, sl.link, 0x30, &rawX, ppData, report, repLen) == HIDP_STATUS_SUCCESS;
                bool okY = HidP_GetUsageValue(HidP_Input, 0x01, sl.link, 0x31, &rawY, ppData, report, repLen) == HIDP_STATUS_SUCCESS;
                if (okX && okY) {
                    ++packetSlotsParsed;
                    if (tipDown) {
                        float spanX = static_cast<float>(std::max<LONG>(1, sl.logMaxX - sl.logMinX));
                        float spanY = static_cast<float>(std::max<LONG>(1, sl.logMaxY - sl.logMinY));
                        TouchpadFinger f{};
                        f.id = static_cast<int>(cid);
                        f.tipDown = true;
                        f.normX = std::clamp((static_cast<LONG>(rawX) - sl.logMinX) / spanX, 0.0f, 1.0f);
                        f.normY = std::clamp((static_cast<LONG>(rawY) - sl.logMinY) / spanY, 0.0f, 1.0f);
                        packetFingers.push_back(f);
                    }
                }
            }

            if (cap->pendingExpected > 0) {
                cap->pendingSeen += std::max(1, packetSlotsParsed);
                for (const auto& pf : packetFingers) {
                    bool replaced = false;
                    for (auto& ex : cap->pendingFingers) {
                        if (ex.id == pf.id) { ex = pf; replaced = true; break; }
                    }
                    if (!replaced) cap->pendingFingers.push_back(pf);
                }
                bool needMore = (cap->pendingSeen < cap->pendingExpected) &&
                                (static_cast<int>(cap->slots.size()) < cap->pendingExpected) &&
                                (packetSlotsParsed > 0);
                if (!needMore) {
                    std::sort(cap->pendingFingers.begin(), cap->pendingFingers.end(),
                              [](const TouchpadFinger& a, const TouchpadFinger& b) { return a.id < b.id; });
                    m_fingerDown = !cap->pendingFingers.empty();
                    bool skipHid = m_controllerInGesture ||
                        ((nowMs - m_controllerLastEventMs) < 160 && cap->pendingFingers.size() <= 2);
                    if (!skipHid) {
                        TouchpadContactEvent ev{};
                        ev.valid = true;
                        ev.reportedContactCount = std::max(cap->pendingExpected, static_cast<int>(cap->pendingFingers.size()));
                        ev.activeFingers = cap->pendingFingers;
                        outContacts.push_back(std::move(ev));
                    }
                    cap->pendingExpected = 0;
                    cap->pendingSeen = 0;
                    cap->pendingFingers.clear();
                }
            } else {
                std::sort(packetFingers.begin(), packetFingers.end(),
                          [](const TouchpadFinger& a, const TouchpadFinger& b) { return a.id < b.id; });
                m_fingerDown = !packetFingers.empty();
                bool skipHid = m_controllerInGesture ||
                    ((nowMs - m_controllerLastEventMs) < 160 && packetFingers.size() <= 2);
                if (!skipHid) {
                    TouchpadContactEvent ev{};
                    ev.valid = true;
                    ev.reportedContactCount = static_cast<int>(packetFingers.size());
                    ev.activeFingers = std::move(packetFingers);
                    outContacts.push_back(std::move(ev));
                }
            }
        }
        return !outContacts.empty();
    }

    return false;
}

std::wstring TouchpadManager::DiagnosticSummary() const {
    wchar_t buf[384];
    size_t slotCnt = m_touchpads.empty() ? 0 : m_touchpads[0].slots.size();
    const wchar_t* ctrlStatus = m_globalCtrl ? m_globalCtrl->status.c_str() : L"None";
    std::swprintf(
        buf, 384,
        L"Touchpad: %s (%.1f x %.1f mm, log %ldx%ld, slots=%zu) | ExtMouse: %s (%s) | GestCtrl: %s",
        m_info.hasPrecisionTouchpad ? m_info.touchpadName.c_str() : L"NONE",
        m_info.physicalWidthMm, m_info.physicalHeightMm,
        m_info.logicalMaxX, m_info.logicalMaxY,
        slotCnt,
        m_info.hasExternalMouse ? L"YES" : L"NO",
        m_info.externalMouseName.empty() ? L"-" : m_info.externalMouseName.c_str(),
        ctrlStatus
    );
    return buf;
}

} // namespace drawmee
