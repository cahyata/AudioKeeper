#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <commctrl.h>
#include <objbase.h>
#include <shlobj.h>

#include "core/config.h"
#include "ui/main_window.h"
#include "win/startup_manager.h"

#include <cstring>
#include <filesystem>
#include <string>

namespace {

std::filesystem::path GetExecutableDir() {
    std::wstring buf(MAX_PATH, L'\0');
    for (;;) {
        const DWORD len = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
        if (len == 0) {
            return {};
        }
        if (len < buf.size() - 1) {
            buf.resize(len);
            return std::filesystem::path(buf).parent_path();
        }
        if (buf.size() >= 32768) {
            return {};
        }
        buf.resize(buf.size() * 2);
    }
}

std::filesystem::path GetAppDataDir() {
    PWSTR raw = nullptr;
    std::filesystem::path result;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &raw)) && raw) {
        result = std::filesystem::path(raw);
        CoTaskMemFree(raw);
    }
    return result;
}

bool HasMinimizedFlag(const wchar_t* cmdLine) {
    if (!cmdLine) {
        return false;
    }
    return std::wcsstr(cmdLine, L"--minimized") != nullptr;
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR lpCmdLine, int) {
    const UINT showMsg = RegisterWindowMessageW(ak::ui::kShowWindowMsgName);

    HANDLE singleInstanceMutex = CreateMutexW(nullptr, TRUE, L"Local\\AudioKeeper_SingleInstance");
    if (singleInstanceMutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND existing = FindWindowW(ak::ui::kMainWindowClass, nullptr);
        if (existing) {
            PostMessageW(existing, showMsg, 0, 0);
        } else {
            PostMessageW(HWND_BROADCAST, showMsg, 0, 0);
        }
        CloseHandle(singleInstanceMutex);
        return 0;
    }

    const HRESULT hrCom = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    INITCOMMONCONTROLSEX icc{};
    icc.dwSize = sizeof(icc);
    icc.dwICC = ICC_STANDARD_CLASSES | ICC_BAR_CLASSES | ICC_LISTVIEW_CLASSES;
    InitCommonControlsEx(&icc);

    const std::filesystem::path exeDir = GetExecutableDir();
    const std::filesystem::path appDataDir = GetAppDataDir();
    const std::filesystem::path configPath = ak::ResolveConfigPath(exeDir, appDataDir);

    ak::AppConfig cfg;
    bool configExisted = false;
    ak::LoadConfigFile(configPath, cfg, &configExisted);

    ak::win::RefreshStartupPathIfEnabled();

    const bool startMinimized = HasMinimizedFlag(lpCmdLine) && configExisted;

    int exitCode = 0;
    {
        ak::ui::MainWindow mainWindow(std::move(cfg), configPath, startMinimized, showMsg);
        if (mainWindow.Create(hInstance)) {
            MSG msg{};
            while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
                if (!IsDialogMessageW(mainWindow.Handle(), &msg)) {
                    TranslateMessage(&msg);
                    DispatchMessageW(&msg);
                }
            }
            exitCode = static_cast<int>(msg.wParam);
        } else {
            exitCode = 1;
        }
    }

    if (SUCCEEDED(hrCom)) {
        CoUninitialize();
    }
    if (singleInstanceMutex) {
        ReleaseMutex(singleInstanceMutex);
        CloseHandle(singleInstanceMutex);
    }
    return exitCode;
}
