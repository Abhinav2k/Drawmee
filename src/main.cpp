#include "app/DrawmeeApp.h"
#include <windows.h>
#include <objbase.h>
#include <roapi.h>
#include <cstdio>
#include <cstring>
#include <string>

namespace {
class ScopedComWinRt {
public:
    ScopedComWinRt() {
        m_combase = LoadLibraryW(L"combase.dll");
        if (m_combase) {
            using RoInitFn = HRESULT(WINAPI*)(RO_INIT_TYPE);
            auto pRoInit = reinterpret_cast<RoInitFn>(GetProcAddress(m_combase, "RoInitialize"));
            if (pRoInit) {
                HRESULT hr = pRoInit(RO_INIT_SINGLETHREADED);
                if (SUCCEEDED(hr) || hr == S_FALSE) {
                    m_usedRo = true;
                    return;
                }
            }
        }
        HRESULT hrCo = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        m_usedCo = SUCCEEDED(hrCo);
    }
    ~ScopedComWinRt() {
        if (m_usedRo && m_combase) {
            using RoUninitFn = void(WINAPI*)();
            auto pRoUninit = reinterpret_cast<RoUninitFn>(GetProcAddress(m_combase, "RoUninitialize"));
            if (pRoUninit) pRoUninit();
        } else if (m_usedCo) {
            CoUninitialize();
        }
        if (m_combase) FreeLibrary(m_combase);
    }
private:
    HMODULE m_combase = nullptr;
    bool m_usedRo = false;
    bool m_usedCo = false;
};
} // namespace

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR lpCmdLine, int) {
    ScopedComWinRt comRuntime;

    bool demoMode = lpCmdLine && (wcsstr(lpCmdLine, L"--demo") != nullptr);
    bool openBrushes = lpCmdLine && (wcsstr(lpCmdLine, L"--brushes") != nullptr);

    std::wstring verifyOut;
    bool probeHid = lpCmdLine && (wcsstr(lpCmdLine, L"--probe-hid") != nullptr);
    if (lpCmdLine) {
        const wchar_t* tag = wcsstr(lpCmdLine, L"--verify-capture=");
        if (tag) {
            const wchar_t* val = tag + wcslen(L"--verify-capture=");
            const wchar_t* end = wcschr(val, L' ');
            verifyOut = end ? std::wstring(val, end) : std::wstring(val);
            if (verifyOut.size() >= 2 && verifyOut.front() == L'"' && verifyOut.back() == L'"') {
                verifyOut = verifyOut.substr(1, verifyOut.size() - 2);
            }
        }
    }

    drawmee::DrawmeeApp app;
    if (!app.Init(hInstance, demoMode, openBrushes)) {
        return 1;
    }

    if (probeHid) {
        if (AttachConsole(ATTACH_PARENT_PROCESS) || AllocConsole()) {
            FILE* f = nullptr;
            _wfreopen_s(&f, L"CONOUT$", L"w", stdout);
            wprintf(L"%s\n", app.DiagnosticHidReport().c_str());
        }
        app.Shutdown();
        return 0;
    }

    if (!verifyOut.empty()) {
        bool ok = app.CaptureVerificationSuite(verifyOut);
        app.Shutdown();
        return ok ? 0 : 3;
    }

    LARGE_INTEGER freq{}, last{}, now{};
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&last);

    MSG msg{};
    bool running = true;
    while (running) {
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                running = false;
                break;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (!running) break;

        QueryPerformanceCounter(&now);
        float dt = static_cast<float>(now.QuadPart - last.QuadPart) / static_cast<float>(freq.QuadPart);
        last = now;

        app.Tick(dt);

        if (!app.NeedsContinuousFrames()) {
            MsgWaitForMultipleObjects(0, nullptr, FALSE, 250, QS_ALLINPUT);
        } else {
            Sleep(4);
        }
    }

    app.Shutdown();
    return 0;
}
