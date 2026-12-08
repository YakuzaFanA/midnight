#pragma once
#include <shlobj.h>
#include <windows.h>

#include <string>

// Where Midnight keeps what it saves: %APPDATA%\Midnight, or the folder in MIDNIGHT_DIR (tests, portable copies).
// Earlier versions used another folder name: it is moved here once, so nothing is lost. When it cannot be moved
// (a program still has it open), that folder is used as it is for now.
inline std::wstring DataDirectory(const std::wstring& roaming)
{
    wchar_t fixed[MAX_PATH];
    const DWORD length = GetEnvironmentVariableW(L"MIDNIGHT_DIR", fixed, MAX_PATH);
    if (length > 0 && length < MAX_PATH)
        return fixed;
    const std::wstring mine = roaming + L"\\Midnight", earlier = roaming + L"\\AIMP-Spotify";
    auto exists = [](const std::wstring& path) { return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES; };
    // An empty Midnight folder made by something else must not hide the older data (RemoveDirectory only removes empty ones)
    // A junction or link named Midnight is somebody's choice of where the data lives: it is never removed
    auto link = [](const std::wstring& path) {
        const DWORD attributes = GetFileAttributesW(path.c_str());
        return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_REPARSE_POINT);
    };
    if (exists(earlier) && !link(mine) && (!exists(mine) || RemoveDirectoryW(mine.c_str())))
        return MoveFileExW(earlier.c_str(), mine.c_str(), 0) ? mine : earlier;
    return mine;
}

inline std::wstring RoamingFolder()
{
    PWSTR roaming = nullptr;
    std::wstring dir;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &roaming)))
        dir = roaming;
    CoTaskMemFree(roaming);
    return dir;
}

inline std::wstring DataDirectory()
{
    return DataDirectory(RoamingFolder());
}
