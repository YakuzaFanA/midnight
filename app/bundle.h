#pragma once
#include <windows.h>

#include <cstdio>
#include <string>

#include "data_dir.h"

// A downloaded copy (Setup.exe or the portable zip) carries the engine DLL and FFmpeg in bin\ beside Midnight.exe.
// With portable.txt there too, everything Midnight saves stays in the data folder next to it.
inline void UseBundledTools(const std::wstring& app, const std::wstring& roaming)
{
    auto exists = [](const std::wstring& path) { return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES; };
    if (!exists(app + L"\\bin\\midnight_taste.dll") && !exists(app + L"\\python\\python.exe"))
        return;  // a developer's build: it uses what the PC has installed
    std::wstring data;
    if (exists(app + L"\\portable.txt")) {  // decided first: a portable copy must not move the installed data folder
        data = app + L"\\data";
        SetEnvironmentVariableW(L"MIDNIGHT_DIR", data.c_str());  // the app and the engine both read this
    } else {
        data = DataDirectory(roaming);
    }
    // Everything Midnight starts looks here first
    std::wstring path(32767, L'\0');
    path.resize(GetEnvironmentVariableW(L"PATH", &path[0], (DWORD)path.size()));
    SetEnvironmentVariableW(L"PATH", (app + L"\\bin;" + app + L"\\python;" + app + L"\\ffmpeg;" + path).c_str());

    CreateDirectoryW(data.c_str(), nullptr);
    const std::wstring pointer = data + L"\\engine_path.txt";
    FILE* file = nullptr;
    if (!exists(pointer)) {
        // First start only: the DJ needs a voice setup these downloads don't have, and online lookups and the
        // Discord status stay off until the person turns them on in Settings
        for (const wchar_t* flag : {L"\\no_dj", L"\\no_online", L"\\no_discord"})
            if (_wfopen_s(&file, (data + flag).c_str(), L"wb") == 0)
                fclose(file);
    }
    // Written every start, so a portable folder can be moved
    const std::wstring engine = app + L"\\engine";
    const int size = WideCharToMultiByte(CP_UTF8, 0, engine.c_str(), -1, nullptr, 0, nullptr, nullptr);
    std::string utf8(size, '\0');
    WideCharToMultiByte(CP_UTF8, 0, engine.c_str(), -1, &utf8[0], size, nullptr, nullptr);
    utf8.back() = '\n';
    if (_wfopen_s(&file, pointer.c_str(), L"wb") == 0) {
        fwrite(utf8.data(), 1, utf8.size(), file);
        fclose(file);
    }
}
