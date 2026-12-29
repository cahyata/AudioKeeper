#include "win/startup_manager.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <string>

namespace ak::win {

namespace {

constexpr wchar_t kRunKeyPath[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t kValueName[] = L"AudioKeeper";

std::wstring GetExePath() {
    std::wstring buf(MAX_PATH, L'\0');
    for (;;) {
        const DWORD len = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
        if (len == 0) {
            return {};
        }
        if (len < buf.size() - 1) {
            buf.resize(len);
            return buf;
        }
        if (buf.size() >= 32768) {
            return {};
        }
        buf.resize(buf.size() * 2);
    }
}

std::wstring BuildCommandLine() {
    const std::wstring exePath = GetExePath();
    if (exePath.empty()) {
        return {};
    }
    return L"\"" + exePath + L"\" --minimized";
}

bool ReadRunValue(std::wstring& outValue) {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKeyPath, 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS) {
        return false;
    }

    DWORD type = 0;
    DWORD byteSize = 0;
    LONG rc = RegQueryValueExW(key, kValueName, nullptr, &type, nullptr, &byteSize);
    if (rc != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ) || byteSize == 0) {
        RegCloseKey(key);
        return false;
    }

    std::wstring data((byteSize + sizeof(wchar_t) - 1) / sizeof(wchar_t), L'\0');
    rc = RegQueryValueExW(
        key, kValueName, nullptr, &type, reinterpret_cast<BYTE*>(data.data()), &byteSize);
    RegCloseKey(key);
    if (rc != ERROR_SUCCESS) {
        return false;
    }

    while (!data.empty() && data.back() == L'\0') {
        data.pop_back();
    }
    outValue = std::move(data);
    return true;
}

} // namespace

bool IsStartupEnabled() {
    std::wstring value;
    return ReadRunValue(value) && !value.empty();
}

bool SetStartupEnabled(bool enabled) {
    HKEY key = nullptr;
    const LONG openRc = RegCreateKeyExW(
        HKEY_CURRENT_USER, kRunKeyPath, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr);
    if (openRc != ERROR_SUCCESS) {
        return false;
    }

    bool ok = false;
    if (enabled) {
        const std::wstring cmd = BuildCommandLine();
        if (!cmd.empty()) {
            const DWORD bytes = static_cast<DWORD>((cmd.size() + 1) * sizeof(wchar_t));
            ok = (RegSetValueExW(
                      key,
                      kValueName,
                      0,
                      REG_SZ,
                      reinterpret_cast<const BYTE*>(cmd.c_str()),
                      bytes) == ERROR_SUCCESS);
        }
    } else {
        const LONG delRc = RegDeleteValueW(key, kValueName);
        ok = (delRc == ERROR_SUCCESS || delRc == ERROR_FILE_NOT_FOUND);
    }

    RegCloseKey(key);
    return ok;
}

void RefreshStartupPathIfEnabled() {
    std::wstring existing;
    if (!ReadRunValue(existing)) {
        return;
    }
    const std::wstring expected = BuildCommandLine();
    if (!expected.empty() && _wcsicmp(existing.c_str(), expected.c_str()) != 0) {
        SetStartupEnabled(true);
    }
}

} // namespace ak::win
