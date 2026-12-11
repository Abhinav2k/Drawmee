#include "platform/Win32Window.h"

#include <dwmapi.h>
#include <shobjidl.h>
#include <windowsx.h>
#ifdef IsMaximized
#undef IsMaximized
#endif
#include <wrl/client.h>

#ifndef DWMWA_WINDOW_CORNER_PREFERENCE
#define DWMWA_WINDOW_CORNER_PREFERENCE 33
#endif
#ifndef DWMWCP_ROUND
#define DWMWCP_ROUND 2
#endif

namespace drawmee {

Win32Window::~Win32Window() {
    if (m_hwnd) {
        DestroyWindow(m_hwnd);
        m_hwnd = nullptr;
    }
}

bool Win32Window::Create(HINSTANCE hInstance, const wchar_t* title, int widthDip, int heightDip, Callbacks cb) {
    m_hInstance = hInstance;
    m_cb = std::move(cb);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
    wc.lpfnWndProc = StaticWndProc;
    wc.hInstance = hInstance;
    wc.hCursor = ::LoadCursorW(nullptr, IDC_ARROW);
    HICON hAppIcon = ::LoadIconW(hInstance, MAKEINTRESOURCEW(101));
    wc.hIcon = hAppIcon ? hAppIcon : ::LoadIconW(nullptr, IDI_APPLICATION);
    wc.hIconSm = hAppIcon ? hAppIcon : wc.hIcon;
    wc.lpszClassName = L"DrawmeeNativeWindowClass";
    RegisterClassExW(&wc);

    // Get initial monitor DPI before sizing window
    POINT pt{0, 0};
    GetCursorPos(&pt);
    HMONITOR mon = MonitorFromPoint(pt, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(mon, &mi);

    UINT sysDpi = GetDpiForSystem();
    m_dpiScale = sysDpi / 96.0f;

    int winW = static_cast<int>(widthDip * m_dpiScale + 0.5f);
    int winH = static_cast<int>(heightDip * m_dpiScale + 0.5f);

    int workW = mi.rcWork.right - mi.rcWork.left;
    int workH = mi.rcWork.bottom - mi.rcWork.top;
    if (winW > workW - 32) winW = workW - 32;
    if (winH > workH - 32) winH = workH - 32;

    int posX = mi.rcWork.left + (workW - winW) / 2;
    int posY = mi.rcWork.top + (workH - winH) / 2;

    DWORD style = WS_POPUP | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_SYSMENU | WS_CLIPCHILDREN;
    m_hwnd = CreateWindowExW(
        WS_EX_APPWINDOW,
        wc.lpszClassName,
        title,
        style,
        posX, posY, winW, winH,
        nullptr, nullptr, hInstance, this
    );
    if (!m_hwnd) return false;

    // Ask DWM for crisp Windows 11 rounded corners + shadow even without standard NC frame
    int cornerPref = DWMWCP_ROUND;
    DwmSetWindowAttribute(m_hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &cornerPref, sizeof(cornerPref));
    MARGINS shadow{0, 0, 0, 1};
    DwmExtendFrameIntoClientArea(m_hwnd, &shadow);

    // Recompute exact window DPI once created
    UINT hwndDpi = GetDpiForWindow(m_hwnd);
    if (hwndDpi > 0) m_dpiScale = hwndDpi / 96.0f;

    RECT rc{};
    GetClientRect(m_hwnd, &rc);
    m_clientWidthPx = rc.right - rc.left;
    m_clientHeightPx = rc.bottom - rc.top;

    ShowWindow(m_hwnd, SW_SHOW);
    UpdateWindow(m_hwnd);
    return true;
}

bool Win32Window::IsMaximized() const {
    return m_hwnd && ::IsZoomed(m_hwnd) != FALSE;
}

void Win32Window::Minimize() {
    if (m_hwnd) ShowWindow(m_hwnd, SW_MINIMIZE);
}

void Win32Window::ToggleMaximizeRestore() {
    if (!m_hwnd) return;
    ShowWindow(m_hwnd, IsMaximized() ? SW_RESTORE : SW_MAXIMIZE);
}

void Win32Window::Close() {
    if (m_hwnd) PostMessageW(m_hwnd, WM_CLOSE, 0, 0);
}

void Win32Window::ForceClose() {
    if (m_hwnd) DestroyWindow(m_hwnd);
}

void Win32Window::SetCursor(CursorKind kind) {
    if (m_cursorKind != kind) {
        m_cursorKind = kind;
        ::SetCursor(LoadCursorForKind(kind));
    }
}

void Win32Window::SetCapture(bool capture) {
    if (!m_hwnd) return;
    if (capture) ::SetCapture(m_hwnd);
    else if (::GetCapture() == m_hwnd) ::ReleaseCapture();
}

void Win32Window::RequestRepaint() {
    if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
}

HCURSOR Win32Window::LoadCursorForKind(CursorKind kind) const {
    switch (kind) {
        case CursorKind::Crosshair: return ::LoadCursorW(nullptr, IDC_CROSS);
        case CursorKind::HandOpen:  return ::LoadCursorW(nullptr, IDC_HAND);
        case CursorKind::HandClosed:return ::LoadCursorW(nullptr, IDC_SIZEALL);
        case CursorKind::IBeam:     return ::LoadCursorW(nullptr, IDC_IBEAM);
        case CursorKind::SizeNS:    return ::LoadCursorW(nullptr, IDC_SIZENS);
        case CursorKind::SizeWE:    return ::LoadCursorW(nullptr, IDC_SIZEWE);
        case CursorKind::Pipette:   return ::LoadCursorW(nullptr, IDC_CROSS);
        case CursorKind::Arrow:
        default:                    return ::LoadCursorW(nullptr, IDC_ARROW);
    }
}

uint32_t Win32Window::CurrentModifiers(WPARAM wParam) const {
    uint32_t mods = 0;
    if ((GetKeyState(VK_CONTROL) & 0x8000) != 0) mods |= MK_CONTROL;
    if ((GetKeyState(VK_SHIFT) & 0x8000) != 0) mods |= MK_SHIFT;
    if ((GetKeyState(VK_MENU) & 0x8000) != 0) mods |= 0x20; // Alt
    if ((wParam & MK_LBUTTON) != 0) mods |= MK_LBUTTON;
    if ((wParam & MK_RBUTTON) != 0) mods |= MK_RBUTTON;
    if ((wParam & MK_MBUTTON) != 0) mods |= MK_MBUTTON;
    return mods;
}

LRESULT CALLBACK Win32Window::StaticWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    Win32Window* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<Win32Window*>(cs->lpCreateParams);
        self->m_hwnd = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    } else {
        self = reinterpret_cast<Win32Window*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }

    if (self) {
        return self->HandleMessage(msg, wParam, lParam);
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT Win32Window::HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_NCCALCSIZE: {
            if (wParam == TRUE && lParam != 0) {
                auto* params = reinterpret_cast<NCCALCSIZE_PARAMS*>(lParam);
                if (::IsZoomed(m_hwnd)) {
                    // Trim border overhang when maximized so window aligns with monitor work area
                    HMONITOR mon = MonitorFromWindow(m_hwnd, MONITOR_DEFAULTTONEAREST);
                    MONITORINFO mi{sizeof(mi)};
                    if (GetMonitorInfoW(mon, &mi)) {
                        params->rgrc[0] = mi.rcWork;
                    }
                }
                return 0;
            }
            return 0;
        }

        case WM_NCHITTEST: {
            POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            ScreenToClient(m_hwnd, &pt);
            RECT rc{};
            GetClientRect(m_hwnd, &rc);

            if (!::IsZoomed(m_hwnd)) {
                const int border = static_cast<int>(7 * m_dpiScale);
                bool left = pt.x < border;
                bool right = pt.x >= rc.right - border;
                bool top = pt.y < border;
                bool bottom = pt.y >= rc.bottom - border;

                if (top && left) return HTTOPLEFT;
                if (top && right) return HTTOPRIGHT;
                if (bottom && left) return HTBOTTOMLEFT;
                if (bottom && right) return HTBOTTOMRIGHT;
                if (left) return HTLEFT;
                if (right) return HTRIGHT;
                if (top) return HTTOP;
                if (bottom) return HTBOTTOM;
            }

            if (m_cb.isCaptionDragRegion && m_cb.isCaptionDragRegion(ToDip(pt.x), ToDip(pt.y))) {
                return HTCAPTION;
            }
            return HTCLIENT;
        }

        case WM_GETMINMAXINFO: {
            auto* mmi = reinterpret_cast<MINMAXINFO*>(lParam);
            mmi->ptMinTrackSize.x = static_cast<LONG>(1060 * m_dpiScale);
            mmi->ptMinTrackSize.y = static_cast<LONG>(640 * m_dpiScale);
            return 0;
        }

        case WM_DPICHANGED: {
            UINT newDpi = HIWORD(wParam);
            m_dpiScale = newDpi / 96.0f;
            auto* suggested = reinterpret_cast<RECT*>(lParam);
            SetWindowPos(
                m_hwnd, nullptr,
                suggested->left, suggested->top,
                suggested->right - suggested->left,
                suggested->bottom - suggested->top,
                SWP_NOZORDER | SWP_NOACTIVATE
            );
            return 0;
        }

        case WM_SIZE: {
            m_clientWidthPx = LOWORD(lParam);
            m_clientHeightPx = HIWORD(lParam);
            if (m_clientWidthPx > 0 && m_clientHeightPx > 0 && m_cb.onResize) {
                m_cb.onResize(m_clientWidthPx, m_clientHeightPx, m_dpiScale);
            }
            return 0;
        }

        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT: {
            PAINTSTRUCT ps{};
            BeginPaint(m_hwnd, &ps);
            if (m_cb.onPaintNeeded) m_cb.onPaintNeeded();
            EndPaint(m_hwnd, &ps);
            return 0;
        }

        case WM_SETCURSOR: {
            if (LOWORD(lParam) == HTCLIENT) {
                ::SetCursor(LoadCursorForKind(m_cursorKind));
                return TRUE;
            }
            break;
        }

        case WM_LBUTTONDOWN:
        case WM_RBUTTONDOWN:
        case WM_MBUTTONDOWN: {
            int btn = (msg == WM_LBUTTONDOWN) ? 0 : (msg == WM_RBUTTONDOWN ? 2 : 1);
            if (m_cb.onPointerDown) {
                m_cb.onPointerDown(ToDip(GET_X_LPARAM(lParam)), ToDip(GET_Y_LPARAM(lParam)), btn, CurrentModifiers(wParam));
            }
            return 0;
        }

        case WM_MOUSEMOVE: {
            if (!m_trackingMouseLeave) {
                TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, m_hwnd, 0};
                TrackMouseEvent(&tme);
                m_trackingMouseLeave = true;
            }
            if (m_cb.onPointerMove) {
                m_cb.onPointerMove(ToDip(GET_X_LPARAM(lParam)), ToDip(GET_Y_LPARAM(lParam)), CurrentModifiers(wParam));
            }
            return 0;
        }

        case WM_MOUSELEAVE: {
            m_trackingMouseLeave = false;
            if (m_cb.onMouseLeave) m_cb.onMouseLeave();
            return 0;
        }

        case WM_LBUTTONUP:
        case WM_RBUTTONUP:
        case WM_MBUTTONUP: {
            int btn = (msg == WM_LBUTTONUP) ? 0 : (msg == WM_RBUTTONUP ? 2 : 1);
            if (m_cb.onPointerUp) {
                m_cb.onPointerUp(ToDip(GET_X_LPARAM(lParam)), ToDip(GET_Y_LPARAM(lParam)), btn, CurrentModifiers(wParam));
            }
            return 0;
        }

        case WM_MOUSEWHEEL:
        case WM_MOUSEHWHEEL: {
            POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            ScreenToClient(m_hwnd, &pt);
            float delta = GET_WHEEL_DELTA_WPARAM(wParam) / static_cast<float>(WHEEL_DELTA);
            if (m_cb.onWheel) {
                m_cb.onWheel(ToDip(pt.x), ToDip(pt.y), delta, msg == WM_MOUSEHWHEEL, CurrentModifiers(wParam));
            }
            return 0;
        }

        case WM_KEYDOWN:
        case WM_SYSKEYDOWN: {
            if (m_cb.onKey) m_cb.onKey(static_cast<uint32_t>(wParam), true, CurrentModifiers(0));
            return 0;
        }

        case WM_KEYUP:
        case WM_SYSKEYUP: {
            if (m_cb.onKey) m_cb.onKey(static_cast<uint32_t>(wParam), false, CurrentModifiers(0));
            return 0;
        }

        case WM_CHAR: {
            if (m_cb.onChar) m_cb.onChar(static_cast<wchar_t>(wParam));
            return 0;
        }

        case WM_INPUT: {
            if (m_cb.onRawInput) m_cb.onRawInput(lParam);
            return DefWindowProcW(m_hwnd, msg, wParam, lParam);
        }

        case WM_INPUT_DEVICE_CHANGE: {
            if (m_cb.onInputDeviceChange) m_cb.onInputDeviceChange();
            return 0;
        }

        case WM_ACTIVATE: {
            if (m_cb.onActivateChanged) m_cb.onActivateChanged(LOWORD(wParam) != WA_INACTIVE);
            return 0;
        }

        case WM_CLOSE: {
            if (m_cb.onCloseRequested && !m_cb.onCloseRequested()) {
                return 0;
            }
            DestroyWindow(m_hwnd);
            return 0;
        }

        case WM_DESTROY: {
            PostQuitMessage(0);
            return 0;
        }
    }
    return DefWindowProcW(m_hwnd, msg, wParam, lParam);
}

std::wstring Win32Window::ShowOpenImageDialog() {
    Microsoft::WRL::ComPtr<IFileOpenDialog> dlg;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&dlg)))) return L"";

    COMDLG_FILTERSPEC filters[] = {
        { L"Image Files (*.png;*.jpg;*.jpeg;*.bmp)", L"*.png;*.jpg;*.jpeg;*.bmp" },
        { L"All Files (*.*)", L"*.*" }
    };
    dlg->SetFileTypes(ARRAYSIZE(filters), filters);
    dlg->SetTitle(L"Open Image in Drawmee");

    if (FAILED(dlg->Show(m_hwnd))) return L"";
    Microsoft::WRL::ComPtr<IShellItem> item;
    if (FAILED(dlg->GetResult(&item))) return L"";

    PWSTR path = nullptr;
    std::wstring result;
    if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path) {
        result = path;
        CoTaskMemFree(path);
    }
    return result;
}

std::wstring Win32Window::ShowSaveImageDialog(const std::wstring& defaultName) {
    Microsoft::WRL::ComPtr<IFileSaveDialog> dlg;
    if (FAILED(CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&dlg)))) return L"";

    COMDLG_FILTERSPEC filters[] = {
        { L"PNG Image (*.png)", L"*.png" },
        { L"JPEG Image (*.jpg)", L"*.jpg" },
        { L"Bitmap Image (*.bmp)", L"*.bmp" }
    };
    dlg->SetFileTypes(ARRAYSIZE(filters), filters);
    dlg->SetDefaultExtension(L"png");
    dlg->SetTitle(L"Save Drawing");
    if (!defaultName.empty()) {
        std::wstring base = defaultName;
        auto pos = base.rfind(L".drawmee");
        if (pos != std::wstring::npos) base.replace(pos, 8, L".png");
        dlg->SetFileName(base.c_str());
    }

    if (FAILED(dlg->Show(m_hwnd))) return L"";
    Microsoft::WRL::ComPtr<IShellItem> item;
    if (FAILED(dlg->GetResult(&item))) return L"";

    PWSTR path = nullptr;
    std::wstring result;
    if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path) {
        result = path;
        CoTaskMemFree(path);
    }
    return result;
}

} // namespace drawmee
