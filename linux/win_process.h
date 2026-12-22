#pragma once
#include "windows.h"

struct SECURITY_ATTRIBUTES { DWORD nLength; void* descriptor; BOOL inherit; };
struct STARTUPINFOW {
    DWORD cb;
    DWORD dwFlags = 0;
    HANDLE hStdInput = nullptr, hStdOutput = nullptr, hStdError = nullptr;
};
struct PROCESS_INFORMATION { HANDLE hProcess, hThread; };

constexpr DWORD GENERIC_READ = 0x80000000, GENERIC_WRITE = 0x40000000, FILE_APPEND_DATA = 4,
                FILE_SHARE_READ = 1, FILE_SHARE_WRITE = 2, FILE_SHARE_DELETE = 4,
                CREATE_ALWAYS = 2, OPEN_EXISTING = 3, OPEN_ALWAYS = 4, FILE_ATTRIBUTE_NORMAL = 0,
                CREATE_NO_WINDOW = 0x08000000, BELOW_NORMAL_PRIORITY_CLASS = 0x4000, DETACHED_PROCESS = 8,
                STARTF_USESTDHANDLES = 0x100, HANDLE_FLAG_INHERIT = 1,
                WAIT_OBJECT_0 = 0, WAIT_TIMEOUT = 258, WAIT_FAILED = ~DWORD(0);

DWORD GetLastError();
bool RustEngineAvailable();
void FinishEngineJobs();
HANDLE CreateFileW(const wchar_t*, DWORD, DWORD, void*, DWORD, DWORD, HANDLE);
BOOL CreatePipe(HANDLE*, HANDLE*, SECURITY_ATTRIBUTES*, DWORD);
BOOL SetHandleInformation(HANDLE, DWORD, DWORD);
BOOL CreateProcessW(const wchar_t*, wchar_t*, void*, void*, BOOL, DWORD, void*, const wchar_t*,
                    STARTUPINFOW*, PROCESS_INFORMATION*);
BOOL CloseHandle(HANDLE);
DWORD WaitForSingleObject(HANDLE, DWORD);
BOOL GetExitCodeProcess(HANDLE, DWORD*);
BOOL TerminateProcess(HANDLE, UINT);
BOOL PeekNamedPipe(HANDLE, void*, DWORD, DWORD*, DWORD*, DWORD*);
BOOL ReadFile(HANDLE, void*, DWORD, DWORD*, void*);
BOOL WriteFile(HANDLE, const void*, DWORD, DWORD*, void*);
HANDLE OpenDiscordSocket(const std::string& path);
