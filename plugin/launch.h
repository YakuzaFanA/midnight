#pragma once

#include <windows.h>
#include <string>

inline std::wstring LaunchAppFolder()
{
    std::wstring exe(MAX_PATH, L'\0');
    for (;;) {
        const DWORD length = GetModuleFileNameW(nullptr, exe.data(), static_cast<DWORD>(exe.size()));
        if (!length)
            return {};
        if (length < exe.size()) {
            exe.resize(length);
            return exe.substr(0, exe.find_last_of(L'\\'));
        }
        exe.resize(exe.size() * 2);
    }
}

inline std::wstring PythonCommand(const std::wstring& args, const std::wstring& app = LaunchAppFolder())
{
    if (!app.empty()) {
        const std::wstring python = app + L"\\python\\python.exe";
        const DWORD attrs = GetFileAttributesW(python.c_str());
        if (attrs != INVALID_FILE_ATTRIBUTES && !(attrs & FILE_ATTRIBUTE_DIRECTORY))
            return L"\"" + python + L"\" " + args;
    }
    return L"python " + args;
}

inline BOOL LaunchEngineProcess(std::wstring& command, const std::wstring& engine, DWORD flags,
                                STARTUPINFOW& startup, PROCESS_INFORMATION& process, BOOL inherit = FALSE)
{
    return CreateProcessW(nullptr, command.data(), nullptr, nullptr, inherit, flags, nullptr, engine.c_str(), &startup, &process);
}
