#pragma once

// The engine in Rust (midnight_taste.dll next to Midnight.exe) does every script's job but the DJ's, on a thread,
// through the same pipes a Python process would have had. Without the DLL, Python runs as before.
#include <windows.h>
#include <shellapi.h>
#include <atomic>
#include <memory>
#include <string>

#pragma comment(lib, "shell32.lib")

namespace rust_engine {

// args are the script and its arguments, one per line; the DLL closes both handles.
// A job stands where a process did: it can be waited for, asked for its exit code and closed, but not terminated.
using App = int (*)(const char* args, HANDLE input, HANDLE output);

inline std::atomic<int> pending{0};  // jobs still running: Midnight lets them end before it closes

struct Job {
    App app;
    std::string args;
    HANDLE input, output;
    HANDLE after;  // the job of the same kind started before this one, which has to end first
};

// Settings' scrobble calls and phone sync run in the order they were asked for: a slow login must not finish after
// the disconnect that followed it, nor an old phone server take the port from the new one. UI thread only.
inline HANDLE last_scrobble = nullptr, last_phone = nullptr;

inline App Load(const std::wstring& folder)
{
    HMODULE dll = LoadLibraryW((folder + L"\\bin\\midnight_taste.dll").c_str());
    if (!dll)
        dll = LoadLibraryW((folder + L"\\midnight_taste.dll").c_str());
    return dll ? reinterpret_cast<App>(GetProcAddress(dll, "mt_app")) : nullptr;
}

// "python" sync.py ... -> "sync.py\n..."; empty for a script that stays with Python
inline std::string JobArgs(const std::wstring& command)
{
    int count = 0;
    LPWSTR* parts = CommandLineToArgvW(command.c_str(), &count);
    if (!parts)
        return {};
    std::wstring joined, script;
    for (int i = 1; i < count; ++i) {
        const std::wstring part = parts[i];
        if (script.empty() && part == L"-B")
            continue;
        if (script.empty())
            script = part;
        else
            joined += L'\n';
        joined += part;
    }
    LocalFree(parts);
    if (script != L"sync.py" && script != L"stats.py" && script != L"lyrics.py" && script != L"scrobble.py" &&
        script != L"phone_sync.py")
        return {};
    const int bytes = WideCharToMultiByte(CP_UTF8, 0, joined.data(), (int)joined.size(), nullptr, 0, nullptr, nullptr);
    std::string utf8(bytes, '\0');
    WideCharToMultiByte(CP_UTF8, 0, joined.data(), (int)joined.size(), utf8.data(), bytes, nullptr, nullptr);
    return utf8;
}

inline DWORD WINAPI Run(void* argument)
{
    std::unique_ptr<Job> job(static_cast<Job*>(argument));
    if (job->after) {
        WaitForSingleObject(job->after, INFINITE);
        CloseHandle(job->after);
    }
    const int code = job->app(job->args.c_str(), job->input, job->output);
    --pending;
    return static_cast<DWORD>(code);
}

inline HANDLE Keep(HANDLE handle)
{
    HANDLE copy = nullptr;
    if (handle && handle != INVALID_HANDLE_VALUE)
        DuplicateHandle(GetCurrentProcess(), handle, GetCurrentProcess(), &copy, 0, FALSE, DUPLICATE_SAME_ACCESS);
    return copy;
}

// Starts the job if it is the engine's: process gets the thread's handle where a process handle would be
inline bool Start(App app, const std::wstring& command, DWORD flags, const STARTUPINFOW& startup, PROCESS_INFORMATION& process)
{
    if (!app)
        return false;
    std::string args = JobArgs(command);
    if (args.empty())
        return false;
    const bool piped = (startup.dwFlags & STARTF_USESTDHANDLES) != 0;
    auto job = std::make_unique<Job>(Job{app, std::move(args), piped ? Keep(startup.hStdInput) : nullptr,
                                         piped ? Keep(startup.hStdOutput) : nullptr, nullptr});
    HANDLE* last = !piped ? nullptr
                   : job->args.compare(0, 8, "scrobble") == 0 ? &last_scrobble
                   : job->args.compare(0, 5, "phone") == 0    ? &last_phone
                                                              : nullptr;
    if (last)
        job->after = Keep(*last);
    ++pending;
    HANDLE thread = CreateThread(nullptr, 8 << 20, Run, job.get(), CREATE_SUSPENDED | STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
    if (!thread) {
        for (HANDLE handle : {job->input, job->output, job->after})
            if (handle)
                CloseHandle(handle);
        --pending;
        return false;
    }
    job.release();  // the thread owns it now
    if (flags & BELOW_NORMAL_PRIORITY_CLASS)
        SetThreadPriority(thread, THREAD_PRIORITY_BELOW_NORMAL);
    process = {};
    process.hProcess = thread;
    process.hThread = Keep(thread);
    if (last) {
        if (*last)
            CloseHandle(*last);
        *last = Keep(thread);
    }
    ResumeThread(thread);
    return true;
}

// Called as Midnight closes, so a finished song still reaches the scrobble queue
inline void Finish(DWORD milliseconds)
{
    const ULONGLONG end = GetTickCount64() + milliseconds;
    while (pending > 0 && GetTickCount64() < end)
        Sleep(50);
}

}  // namespace rust_engine
