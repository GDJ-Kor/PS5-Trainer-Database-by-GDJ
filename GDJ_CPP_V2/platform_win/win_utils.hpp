#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <string>

namespace gdj::win {

inline std::wstring utf8_to_wide(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) return L"";
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

inline std::string wide_to_utf8(const std::wstring& w) {
    if (w.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return "";
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

inline std::string get_exe_dir_utf8() {
    wchar_t buf[MAX_PATH * 2];
    DWORD len = GetModuleFileNameW(nullptr, buf, MAX_PATH * 2);
    std::wstring p(buf, len);
    size_t sl = p.find_last_of(L"\\/");
    if (sl != std::wstring::npos) p.resize(sl);
    return wide_to_utf8(p);
}

inline std::string get_exe_path_utf8() {
    wchar_t buf[MAX_PATH * 2];
    DWORD len = GetModuleFileNameW(nullptr, buf, MAX_PATH * 2);
    return wide_to_utf8(std::wstring(buf, len));
}

} // namespace gdj::win
