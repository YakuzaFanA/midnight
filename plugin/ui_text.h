// Text helpers shared by the plugin, its window and the app
#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

inline std::wstring FromUtf8(const std::string& text)
{
    if (text.empty())
        return {};
    int size = MultiByteToWideChar(CP_UTF8, 0, text.data(), (int)text.size(), nullptr, 0);
    std::wstring out(size, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), (int)text.size(), &out[0], size);
    return out;
}

inline std::string Utf8(const std::wstring& text)
{
    if (text.empty())
        return {};
    int size = WideCharToMultiByte(CP_UTF8, 0, text.data(), (int)text.size(), nullptr, 0, nullptr, nullptr);
    if (size <= 0)
        return {};
    std::string out(size, '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), (int)text.size(), &out[0], size, nullptr, nullptr);
    return out;
}

inline std::string CleanField(const std::wstring& text)
{
    std::wstring cleaned = text;
    for (wchar_t& c : cleaned) {
        if (c == L'\t' || c == L'\r' || c == L'\n')
            c = L' ';
    }
    return Utf8(cleaned);
}

inline std::string JsonString(const std::wstring& text)
{
    std::string out = "\"";
    for (unsigned char c : Utf8(text)) {
        if (c == '"' || c == '\\') {
            out += '\\';
            out += (char)c;
        } else if (c < 0x20) {
            char buffer[8];
            snprintf(buffer, sizeof buffer, "\\u%04x", c);
            out += buffer;
        } else {
            out += (char)c;
        }
    }
    return out + "\"";
}

inline void SkipUtf8Bom(const std::string& utf8, size_t& pos)
{
    if (utf8.size() >= 3 && (unsigned char)utf8[0] == 0xEF && (unsigned char)utf8[1] == 0xBB && (unsigned char)utf8[2] == 0xBF)
        pos = 3;
}

inline std::wstring Lower(std::wstring text)
{
    std::transform(text.begin(), text.end(), text.begin(), [](wchar_t c) { return (wchar_t)towlower(c); });
    return text;
}

inline std::vector<std::wstring> Split(const std::wstring& text, wchar_t separator)
{
    std::vector<std::wstring> parts;
    size_t start = 0;
    for (;;) {
        size_t end = text.find(separator, start);
        parts.push_back(text.substr(start, end == std::wstring::npos ? end : end - start));
        if (end == std::wstring::npos)
            return parts;
        start = end + 1;
    }
}

inline int ToInt(const std::wstring& text)
{
    return text.empty() ? 0 : _wtoi(text.c_str());
}

inline std::wstring FileNameOf(const std::wstring& path)
{
    size_t slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? path : path.substr(slash + 1);
}

inline double RoundLyricOffset(double seconds)
{
    if (!std::isfinite(seconds))
        return 0.0;
    double rounded = (double)std::llround(seconds * 1000.0) / 1000.0;
    return std::fabs(rounded) < 1e-4 ? 0.0 : rounded;
}
