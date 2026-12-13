#include "Loader.h"
#include "Protection.h"
#include "Injector.h"
#include "Webhook.h"
#include "resource.h"
#include <windows.h>
#include <shellapi.h>
#include <vector>

bool RunProtectionAndNotify() {
    Protection protector;
    if (!protector.RunChecks()) return false;

    Webhook webhook;
    webhook.SendNotification();
    return true;
}

bool RunInjection() {
    Injector injector;
    const wchar_t* gameName = L"tf_win64.exe";

    DWORD pid = injector.GetProcId(gameName);
    if (pid == 0) {
        HINSTANCE r = ShellExecuteW(nullptr, L"open", L"steam://rungameid/440", nullptr, nullptr, SW_SHOWDEFAULT);
        if ((INT_PTR)r <= 32) return false;

        for (int i = 0; i < 12 && pid == 0; ++i) {
            pid = injector.GetProcId(gameName);
            if (pid == 0) Sleep(5000);
        }
        if (pid == 0) return false;
    }

    HANDLE hProc = OpenProcess(PROCESS_ALL_ACCESS, FALSE, pid);
    if (!hProc) return false;

    std::vector<uint8_t> dllBuffer;
    HRSRC hRes = FindResource(nullptr, MAKEINTRESOURCE(IDR_DLL1), L"BINARY");
    if (hRes) {
        HGLOBAL hData = LoadResource(nullptr, hRes);
        if (hData) {
            DWORD size = SizeofResource(nullptr, hRes);
            void* data = LockResource(hData);
            if (data && size) dllBuffer.assign((uint8_t*)data, (uint8_t*)data + size);
        }
    }

    bool ok = false;
    if (!dllBuffer.empty()) ok = injector.ClassicInject(hProc, dllBuffer);

    CloseHandle(hProc);
    return ok;
}