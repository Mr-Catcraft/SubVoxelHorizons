#include "platform/system_info.hpp"

#ifdef _WIN32
#include <windows.h>
#endif

#include <filesystem>

namespace platform {

std::string getShaderDirectory() {
    std::filesystem::path exeDir = std::filesystem::current_path();
#ifdef _WIN32
    wchar_t modulePath[MAX_PATH]{};
    if (GetModuleFileNameW(nullptr, modulePath, MAX_PATH) > 0) {
        exeDir = std::filesystem::path(modulePath).parent_path();
    }
#endif
    return (exeDir / "shaders").string();
}

std::string queryCpuName() {
#ifdef _WIN32
    HKEY hKey{};
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", 0, KEY_READ, &hKey) == ERROR_SUCCESS) {
        char buf[256]{};
        DWORD size = sizeof(buf);
        if (RegQueryValueExA(hKey, "ProcessorNameString", nullptr, nullptr, reinterpret_cast<LPBYTE>(buf), &size) == ERROR_SUCCESS) {
            RegCloseKey(hKey);
            std::string s(buf);
            while (!s.empty() && s.front() == ' ') s.erase(s.begin());
            return s.empty() ? "CPU" : s;
        }
        RegCloseKey(hKey);
    }
#endif
    return "CPU";
}

} // namespace platform
