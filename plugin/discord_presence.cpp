#include "ui_text.h"
#include "discord_presence.h"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace discord {

const char* kClientId = "1574104344155000902";
// Midnight's icon, uploaded to the application's Rich Presence art assets (Discord named it after the file, b_glow).
// A catbox.moe link showed as a question mark: Discord does not load catbox images.
const char* kIcon = "b_glow";

namespace {

const ULONGLONG kRetryMs = 15000;  // how often to look for Discord again when it is not running
const size_t kMaxText = 120;       // Discord allows 2..128 characters per line
const unsigned int kMaxReply = 64 * 1024;  // Discord's replies are a few KB

// A cover link goes into the JSON as it is, so only plain URL characters are let through
bool SafeUrl(const std::string& url)
{
    if (url.rfind("https://", 0) != 0 || url.size() > 512)
        return false;
    for (unsigned char c : url)
        if (!(isalnum(c) || strchr(":/._~%?&=-+", c)))
            return false;
    return true;
}

std::wstring Fit(std::wstring text)
{
    if (text.size() > kMaxText)
        text = text.substr(0, kMaxText - 1) + L"…";
    while (text.size() < 2)  // a one-letter title would be refused
        text += L" ";
    return text;
}

std::wstring FileTitle(const std::wstring& path)
{
    size_t slash = path.find_last_of(L"\\/");
    std::wstring name = slash == std::wstring::npos ? path : path.substr(slash + 1);
    size_t dot = name.find_last_of(L'.');
    return dot == std::wstring::npos ? name : name.substr(0, dot);
}

}  // namespace

std::string ActivityJson(const Track& track, double now, DWORD pid)
{
    std::string head = "{\"cmd\":\"SET_ACTIVITY\",\"nonce\":\"" + std::to_string(GetTickCount64()) + "\",\"args\":{\"pid\":" +
                       std::to_string(pid) + ",\"activity\":";
    if (!track.playing || (track.path.empty() && track.title.empty()))
        return head + "null}}";
    std::wstring title = !track.title.empty() ? track.title : FileTitle(track.path);
    std::string activity = "{\"type\":2,\"details\":" + JsonString(Fit(title));
    if (!track.artist.empty())
        activity += ",\"state\":" + JsonString(Fit(L"by " + track.artist));
    if (track.duration > 0) {
        long long start = (long long)std::llround((now - track.position) * 1000.0);
        long long end = start + (long long)std::llround(track.duration * 1000.0);
        activity += ",\"timestamps\":{\"start\":" + std::to_string(start) + ",\"end\":" + std::to_string(end) + "}";
    }
    std::string large = track.coverUrl.empty() || !SafeUrl(track.coverUrl) ? kIcon : track.coverUrl;
    activity += ",\"assets\":{\"large_image\":\"" + large + "\",\"large_text\":" +
                JsonString(Fit(!track.album.empty() ? track.album : L"Midnight"));
    if (track.dj || !track.coverUrl.empty())
        activity += std::string(",\"small_image\":\"") + kIcon + "\",\"small_text\":" +
                    (track.dj ? "\"Midnight DJ is hosting\"" : "\"Midnight\"");
    activity += "}}";
    return head + activity + "}}";
}

std::string Frame(int opcode, const std::string& json)
{
    std::string out(8, '\0');
    unsigned int op = (unsigned int)opcode, size = (unsigned int)json.size();
    for (int i = 0; i < 4; ++i) {
        out[i] = (char)((op >> (8 * i)) & 0xFF);
        out[4 + i] = (char)((size >> (8 * i)) & 0xFF);
    }
    return out + json;
}

bool NeedsUpdate(const Track& sent, const Track& now, bool hasSent)
{
    if (!hasSent)
        return true;
    if (sent.path != now.path || sent.title != now.title || sent.artist != now.artist || sent.playing != now.playing ||
        sent.dj != now.dj || sent.coverUrl != now.coverUrl || sent.album != now.album)
        return true;
    // A seek: the position moved more (or less) than the clock did since the last update
    double drift = (now.position - sent.position) - (now.clock - sent.clock);
    return now.playing && std::fabs(drift) > 3.0;
}

Presence::Presence() : worker_(&Presence::Run, this) {}

Presence::~Presence()
{
    {
        std::lock_guard<std::mutex> lock(mutex_);
        quit_ = true;
    }
    wake_.notify_all();
    CancelSynchronousIo(worker_.native_handle());  // never hold up AIMP's exit on a stuck pipe
    worker_.join();
}

void Presence::Update(const Track& track)
{
    {
        std::lock_guard<std::mutex> lock(mutex_);
        wanted_ = track;
        hasWanted_ = true;
        dirty_ = true;
    }
    wake_.notify_all();
}

bool Presence::Connect()
{
    for (int i = 0; i < 10; ++i) {
        std::wstring name = L"\\\\.\\pipe\\discord-ipc-" + std::to_wstring(i);
        HANDLE pipe = CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        if (pipe == INVALID_HANDLE_VALUE)
            continue;
        pipe_ = pipe;
        if (Send(0, std::string("{\"v\":1,\"client_id\":\"") + kClientId + "\"}")) {
            std::lock_guard<std::mutex> lock(mutex_);
            hasSent_ = false;  // a new connection starts with no status
            return true;
        }
        Disconnect();
    }
    return false;
}

bool Presence::Send(int opcode, const std::string& json)
{
    if (pipe_ == INVALID_HANDLE_VALUE)
        return false;
    std::string frame = Frame(opcode, json);
    DWORD done = 0;
    if (!WriteFile(pipe_, frame.data(), (DWORD)frame.size(), &done, nullptr) || done != frame.size())
        return false;
    // Every request gets one reply frame; reading it keeps the pipe from filling up
    char header[8];
    DWORD got = 0;
    if (!ReadFile(pipe_, header, 8, &got, nullptr) || got != 8)
        return false;
    unsigned int size = 0;
    for (int i = 0; i < 4; ++i)
        size |= (unsigned int)(unsigned char)header[4 + i] << (8 * i);
    unsigned int replyOp = (unsigned char)header[0];
    if (size > kMaxReply)
        return false;  // not Discord (any program can open the pipe name): never allocate what it asks for
    std::string body(size, '\0');
    DWORD read = 0;
    while (read < size) {
        DWORD part = 0;
        if (!ReadFile(pipe_, &body[read], size - read, &part, nullptr) || part == 0)
            return false;
        read += part;
    }
    return replyOp != 2;  // 2: Discord closed the connection (a wrong client id, for one)
}

void Presence::Disconnect()
{
    if (pipe_ != INVALID_HANDLE_VALUE)
        CloseHandle(pipe_);
    pipe_ = INVALID_HANDLE_VALUE;
}

void Presence::Run()
{
    DWORD pid = GetCurrentProcessId();
    std::unique_lock<std::mutex> lock(mutex_);
    while (true) {
        wake_.wait_for(lock, std::chrono::milliseconds(kRetryMs), [&] { return quit_ || dirty_; });
        if (quit_)
            break;
        Track track = wanted_;
        bool hasWanted = hasWanted_;
        dirty_ = false;
        lock.unlock();
        if (hasWanted) {
            ULONGLONG now = GetTickCount64();
            if (pipe_ == INVALID_HANDLE_VALUE && (lastAttempt_ == 0 || now - lastAttempt_ >= kRetryMs)) {
                lastAttempt_ = now;
                Connect();
            }
            bool changed;
            {
                std::lock_guard<std::mutex> again(mutex_);
                changed = NeedsUpdate(sent_, track, hasSent_);
            }
            if (pipe_ != INVALID_HANDLE_VALUE && changed) {
                FILETIME ft;
                GetSystemTimeAsFileTime(&ft);
                ULARGE_INTEGER t{{ft.dwLowDateTime, ft.dwHighDateTime}};
                double epoch = (double)(t.QuadPart - 116444736000000000ULL) / 1e7;
                if (Send(1, ActivityJson(track, epoch, pid))) {
                    std::lock_guard<std::mutex> again(mutex_);
                    sent_ = track;
                    hasSent_ = true;
                } else {
                    Disconnect();
                    std::lock_guard<std::mutex> again(mutex_);
                    dirty_ = true;  // try again once Discord is back
                }
            }
        }
        lock.lock();
    }
    lock.unlock();
    // No goodbye message: Discord clears the status itself when the pipe closes, and a frozen Discord could
    // otherwise hold up AIMP's exit while it waits for the reply
    Disconnect();
}

}  // namespace discord
