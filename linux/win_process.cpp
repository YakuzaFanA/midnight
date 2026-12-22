#include "win_process.h"

#include <QDateTime>
#include <QLibrary>
#include <QProcess>
#include <QThreadPool>
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <future>
#include <memory>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

namespace {
struct Handle {
    int fd = -1;
    bool socket = false;
    QProcess* process = nullptr;
    std::shared_future<int> job;
};

thread_local DWORD lastError = 0;

using App = int (*)(const char*, int, int);

App Engine()
{
    static const auto app = []() -> App {
        const auto dir = QCoreApplication::applicationDirPath();
        for (const auto* path : {"/libmidnight_taste.so", "/../lib/midnight/libmidnight_taste.so"})
            if (auto run = QLibrary::resolve(dir + path, "mt_app"))
                return reinterpret_cast<App>(run);
        return nullptr;
    }();
    return app;
}

// Closing the process handle must not stop a job. Each ordered queue has its own worker.
struct Jobs {
    QThreadPool general, scrobble, phone;
    Jobs()
    {
        scrobble.setMaxThreadCount(1);
        phone.setMaxThreadCount(1);
        for (auto* pool : {&general, &scrobble, &phone})
            pool->setStackSize(8 << 20);
        std::signal(SIGPIPE, SIG_IGN);  // a dialog may close its end before Rust writes the answer
    }
};

Jobs& EngineJobs()
{
    static Jobs jobs;
    return jobs;
}

bool StartJob(QStringList args, const STARTUPINFOW* startup, PROCESS_INFORMATION* info)
{
    if (args.value(0) == "-B")
        args.removeFirst();
    const auto script = args.value(0);
    if (script != "sync.py" && script != "stats.py" && script != "lyrics.py" && script != "scrobble.py" &&
        script != "phone_sync.py")
        return false;
    const auto run = Engine();
    if (!run || std::any_of(args.begin(), args.end(), [](const QString& s) { return s.contains('\n'); }))
        return false;
    int input = -1, output = -1;
    if (startup && (startup->dwFlags & STARTF_USESTDHANDLES)) {
        auto keep = [](HANDLE h) {
            return h && h != INVALID_HANDLE_VALUE ? fcntl(static_cast<Handle*>(h)->fd, F_DUPFD_CLOEXEC, 3) : -1;
        };
        input = keep(startup->hStdInput);
        output = keep(startup->hStdOutput);
        if (input < 0 || output < 0) {
            if (input >= 0)
                close(input);
            if (output >= 0)
                close(output);
            return false;
        }
    }
    auto& jobs = EngineJobs();
    auto& pool = script == "phone_sync.py" ? jobs.phone : script == "scrobble.py" ? jobs.scrobble : jobs.general;
    auto task = std::make_shared<std::packaged_task<int()>>([run, command = args.join('\n').toUtf8(), input, output] {
        return run(command.constData(), input, output);
    });
    auto* handle = new Handle;
    handle->job = task->get_future();
    info->hProcess = handle;
    pool.start([task] { (*task)(); });
    return true;
}

HANDLE FileHandle(int fd, bool socket = false)
{
    if (fd < 0) {
        lastError = errno;
        return INVALID_HANDLE_VALUE;
    }
    return new Handle{fd, socket};
}

// The shared host uses Windows quoting, including double backslashes before a quote.
QStringList Arguments(const wchar_t* command)
{
    QStringList args;
    std::wstring current;
    bool quoted = false, started = false;
    while (*command) {
        if (!quoted && std::iswspace(*command)) {
            if (started)
                args.append(QString::fromStdWString(current));
            current.clear();
            started = false;
            ++command;
            continue;
        }
        started = true;
        size_t slashes = 0;
        while (*command == L'\\') {
            ++slashes;
            ++command;
        }
        if (*command == L'"') {
            current.append(slashes / 2, L'\\');
            if (slashes % 2)
                current += L'"';
            else
                quoted = !quoted;
            ++command;
        } else {
            current.append(slashes, L'\\');
            if (*command && (quoted || !std::iswspace(*command)))
                current += *command++;
        }
    }
    if (started)
        args.append(QString::fromStdWString(current));
    return args;
}
}

DWORD GetLastError() { return lastError; }

bool RustEngineAvailable() { return Engine() != nullptr; }

void FinishEngineJobs()
{
    auto& jobs = EngineJobs();
    for (auto* pool : {&jobs.general, &jobs.scrobble, &jobs.phone})
        pool->waitForDone();
}

HANDLE CreateFileW(const wchar_t* path, DWORD access, DWORD, void*, DWORD mode, DWORD, HANDLE)
{
    const auto file = QString::fromWCharArray(path).toUtf8();
    int flags = (access & GENERIC_READ) && (access & GENERIC_WRITE) ? O_RDWR
                : access & (GENERIC_WRITE | FILE_APPEND_DATA) ? O_WRONLY : O_RDONLY;
    if (access & FILE_APPEND_DATA)
        flags |= O_APPEND;
    if (mode == OPEN_ALWAYS || mode == CREATE_ALWAYS)
        flags |= O_CREAT;
    if (mode == CREATE_ALWAYS)
        flags |= O_TRUNC;
    return FileHandle(open(file.constData(), flags | O_CLOEXEC, 0600));
}

BOOL CreatePipe(HANDLE* readEnd, HANDLE* writeEnd, SECURITY_ATTRIBUTES*, DWORD)
{
    int ends[2];
    if (pipe2(ends, O_CLOEXEC) != 0) {
        lastError = errno;
        return FALSE;
    }
    *readEnd = FileHandle(ends[0]);
    *writeEnd = FileHandle(ends[1]);
    return TRUE;
}

BOOL SetHandleInformation(HANDLE handle, DWORD, DWORD flags)
{
    return handle && fcntl(static_cast<Handle*>(handle)->fd, F_SETFD, flags & HANDLE_FLAG_INHERIT ? 0 : FD_CLOEXEC) == 0;
}

BOOL CreateProcessW(const wchar_t*, wchar_t* command, void*, void*, BOOL, DWORD flags, void*, const wchar_t* cwd,
                    STARTUPINFOW* startup, PROCESS_INFORMATION* info)
{
    auto args = Arguments(command);
    if (args.isEmpty() || args.front().isEmpty()) {
        lastError = EINVAL;
        return FALSE;
    }
    QString program = args.takeFirst();
    if (program == "python" || program == "pythonw")
        program = "python3";
    const auto folder = QString::fromWCharArray(cwd);
    *info = {};
    if (program == "python3" && StartJob(args, startup, info))
        return TRUE;
    if (flags & DETACHED_PROCESS) {
        const bool started = QProcess::startDetached(program, args, folder);
        if (!started)
            lastError = ENOENT;
        return started;
    }

    auto child = std::make_unique<QProcess>();
    child->setWorkingDirectory(folder);
    child->setProcessChannelMode(QProcess::ForwardedChannels);
    if (startup && (startup->dwFlags & STARTF_USESTDHANDLES)) {
        if (!startup->hStdInput || !startup->hStdOutput) {
            lastError = EBADF;
            return FALSE;
        }
        const int input = static_cast<Handle*>(startup->hStdInput)->fd;
        const int output = static_cast<Handle*>(startup->hStdOutput)->fd;
        const int error = startup->hStdError ? static_cast<Handle*>(startup->hStdError)->fd : STDERR_FILENO;
        child->setChildProcessModifier([input, output, error] {
            if (dup2(input, STDIN_FILENO) < 0 || dup2(output, STDOUT_FILENO) < 0 || dup2(error, STDERR_FILENO) < 0)
                _exit(126);
        });
    }
    child->start(program, args);
    if (!child->waitForStarted()) {
        lastError = ENOENT;
        return FALSE;
    }
    child->closeWriteChannel();
    auto* handle = new Handle;
    handle->process = child.release();
    info->hProcess = handle;
    return TRUE;
}

BOOL CloseHandle(HANDLE value)
{
    if (!value || value == INVALID_HANDLE_VALUE)
        return FALSE;
    std::unique_ptr<Handle> handle(static_cast<Handle*>(value));
    if (handle->fd >= 0)
        close(handle->fd);
    if (auto* child = handle->process) {
        if (child->state() == QProcess::NotRunning)
            child->deleteLater();
        else
            QObject::connect(child, &QProcess::finished, child, &QObject::deleteLater);
    }
    return TRUE;
}

DWORD WaitForSingleObject(HANDLE value, DWORD ms)
{
    auto& job = static_cast<Handle*>(value)->job;
    if (job.valid())
        return job.wait_for(std::chrono::milliseconds(ms)) == std::future_status::ready ? WAIT_OBJECT_0 : WAIT_TIMEOUT;
    auto* child = static_cast<Handle*>(value)->process;
    if (!child)
        return WAIT_FAILED;
    if (child->state() == QProcess::NotRunning || (ms && child->waitForFinished(int(ms))))
        return WAIT_OBJECT_0;
    return WAIT_TIMEOUT;
}

BOOL GetExitCodeProcess(HANDLE value, DWORD* code)
{
    auto& job = static_cast<Handle*>(value)->job;
    if (job.valid()) {
        if (WaitForSingleObject(value, 0) != WAIT_OBJECT_0)
            return FALSE;
        *code = DWORD(job.get());
        return TRUE;
    }
    auto* child = static_cast<Handle*>(value)->process;
    if (!child || child->state() != QProcess::NotRunning || child->exitStatus() != QProcess::NormalExit)
        return FALSE;
    *code = DWORD(child->exitCode());
    return TRUE;
}

BOOL TerminateProcess(HANDLE value, UINT)
{
    auto* child = static_cast<Handle*>(value)->process;
    if (!child)
        return FALSE;
    child->kill();
    return TRUE;
}

BOOL PeekNamedPipe(HANDLE value, void*, DWORD, DWORD*, DWORD* available, DWORD*)
{
    int n = 0;
    if (ioctl(static_cast<Handle*>(value)->fd, FIONREAD, &n) != 0)
        return FALSE;
    *available = DWORD(n);
    return TRUE;
}

HANDLE OpenDiscordSocket(const std::string& path)
{
    sockaddr_un address{};
    if (path.size() >= sizeof address.sun_path)
        return INVALID_HANDLE_VALUE;
    address.sun_family = AF_UNIX;
    std::memcpy(address.sun_path, path.c_str(), path.size() + 1);
    const int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (fd < 0)
        return INVALID_HANDLE_VALUE;
    if (connect(fd, reinterpret_cast<sockaddr*>(&address), sizeof address) == 0)
        return FileHandle(fd, true);
    close(fd);
    return INVALID_HANDLE_VALUE;
}

BOOL ReadFile(HANDLE value, void* buffer, DWORD bytes, DWORD* done, void*)
{
    const auto& handle = *static_cast<Handle*>(value);
    *done = 0;
    do {
        if (handle.socket) {
            pollfd activity{handle.fd, POLLIN, 0};
            if (poll(&activity, 1, 250) <= 0)
                return FALSE;
        }
        auto n = read(handle.fd, static_cast<char*>(buffer) + *done, bytes - *done);
        if (n <= 0)
            return n == 0;
        *done += DWORD(n);
    } while (handle.socket && *done < bytes);
    return TRUE;
}

BOOL WriteFile(HANDLE value, const void* buffer, DWORD bytes, DWORD* done, void*)
{
    const auto& handle = *static_cast<Handle*>(value);
    auto n = handle.socket ? send(handle.fd, buffer, bytes, MSG_NOSIGNAL) : write(handle.fd, buffer, bytes);
    *done = n < 0 ? 0 : DWORD(n);
    return n >= 0;
}

BOOL GetFileAttributesExW(const wchar_t* path, int, WIN32_FILE_ATTRIBUTE_DATA* data)
{
    const QFileInfo file(QString::fromWCharArray(path));
    if (!file.exists())
        return FALSE;
    const auto ms = std::uint64_t(file.lastModified().toMSecsSinceEpoch());
    *data = {file.isDir() ? FILE_ATTRIBUTE_DIRECTORY : DWORD(0), {DWORD(ms), DWORD(ms >> 32)}};
    return TRUE;
}

int CompareFileTime(const FILETIME* a, const FILETIME* b)
{
    const auto value = [](const FILETIME& t) { return (std::uint64_t(t.dwHighDateTime) << 32) | t.dwLowDateTime; };
    return (value(*a) > value(*b)) - (value(*a) < value(*b));
}
