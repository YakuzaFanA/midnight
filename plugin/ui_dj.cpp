#include "ui_painter.h"
#include "launch.h"

#include <cerrno>
#include <cstring>
#include <cstdlib>

using namespace ui_detail;
using namespace Gdiplus;

namespace {

bool Hex4(const std::string& s, size_t pos, unsigned* out)
{
    if (pos + 4 > s.size())
        return false;
    unsigned v = 0;
    for (int j = 0; j < 4; ++j) {
        char c = s[pos + j];
        v <<= 4;
        if (c >= '0' && c <= '9') v |= (unsigned)(c - '0');
        else if (c >= 'a' && c <= 'f') v |= (unsigned)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') v |= (unsigned)(c - 'A' + 10);
        else return false;
    }
    *out = v;
    return true;
}

void AppendUtf8(std::string& out, unsigned cp)
{
    if (cp <= 0x7F) {
        out.push_back((char)cp);
    } else if (cp <= 0x7FF) {
        out.push_back((char)(0xC0 | (cp >> 6)));
        out.push_back((char)(0x80 | (cp & 0x3F)));
    } else if (cp <= 0xFFFF) {
        out.push_back((char)(0xE0 | (cp >> 12)));
        out.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back((char)(0x80 | (cp & 0x3F)));
    } else if (cp <= 0x10FFFF) {
        out.push_back((char)(0xF0 | (cp >> 18)));
        out.push_back((char)(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back((char)(0x80 | (cp & 0x3F)));
    }
}

void SkipWs(const std::string& s, size_t& i)
{
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n'))
        ++i;
}

bool ParseJsonString(const std::string& s, size_t& i, std::string& out)
{
    if (i >= s.size() || s[i] != '"')
        return false;
    ++i;
    out.clear();
    while (i < s.size()) {
        char c = s[i++];
        if (c == '"')
            return true;
        if (c != '\\') {
            out.push_back(c);
            continue;
        }
        if (i >= s.size())
            return false;
        char esc = s[i++];
        switch (esc) {
        case '"': out.push_back('"'); break;
        case '\\': out.push_back('\\'); break;
        case '/': out.push_back('/'); break;
        case 'b': out.push_back('\b'); break;
        case 'f': out.push_back('\f'); break;
        case 'n': out.push_back('\n'); break;
        case 'r': out.push_back('\r'); break;
        case 't': out.push_back('\t'); break;
        case 'u': {
            unsigned cp = 0;
            if (!Hex4(s, i, &cp))
                return false;
            i += 4;
            if (cp >= 0xD800 && cp <= 0xDBFF && i + 6 <= s.size() && s[i] == '\\' && s[i + 1] == 'u') {
                unsigned lo = 0;
                if (Hex4(s, i + 2, &lo) && lo >= 0xDC00 && lo <= 0xDFFF) {
                    cp = 0x10000 + (((cp - 0xD800) << 10) | (lo - 0xDC00));
                    i += 6;
                }
            }
            AppendUtf8(out, cp);
            break;
        }
        default: return false;
        }
    }
    return false;
}

bool ParseJsonInt(const std::string& s, size_t& i, long long& out)
{
    if (i >= s.size())
        return false;
    size_t start = i;
    if (s[i] == '-')
        ++i;
    if (i >= s.size() || s[i] < '0' || s[i] > '9')
        return false;
    while (i < s.size() && s[i] >= '0' && s[i] <= '9')
        ++i;
    if (i < s.size() && (s[i] == '.' || s[i] == 'e' || s[i] == 'E'))
        return false;
    char* end = nullptr;
    errno = 0;
    long long val = strtoll(s.c_str() + start, &end, 10);
    if (errno == ERANGE || end != s.c_str() + i)
        return false;
    out = val;
    return true;
}

bool SkipJsonValue(const std::string& s, size_t& i)
{
    SkipWs(s, i);
    if (i >= s.size())
        return false;
    if (s[i] == '"') {
        std::string ignored;
        return ParseJsonString(s, i, ignored);
    }
    if (s[i] == '{' || s[i] == '[') {
        int depth = 0;
        while (i < s.size()) {
            char c = s[i];
            if (c == '"') {
                std::string ignored;
                if (!ParseJsonString(s, i, ignored))
                    return false;
                continue;
            }
            if (c == '{' || c == '[')
                ++depth;
            else if (c == '}' || c == ']') {
                --depth;
                ++i;
                if (depth == 0)
                    return true;
                continue;
            }
            ++i;
        }
        return false;
    }
    size_t start = i;
    while (i < s.size() && s[i] != ',' && s[i] != '}' && s[i] != ']' && s[i] != ' ' && s[i] != '\t' && s[i] != '\r' && s[i] != '\n')
        ++i;
    return i > start;
}

}  // namespace

std::wstring VoiceServerCommand(const std::wstring& engineDir, bool (*exists)(const std::wstring&))
{
    if (engineDir.empty())
        return L"";
    // VoxCPM2 first (the radio-host voice), then Chatterbox-Turbo, then Sesame: the first one installed.
    static const wchar_t* const voices[][2] = {
        {L".venv-voxcpm", L"voxcpm_server.py"}, {L".venv-cb", L"turbo_server.py"}, {L".venv-csm", L"sesame_server.py"}};
    for (const auto& voice : voices)
    {
        std::wstring python = engineDir + L"\\..\\tts-local\\" + voice[0] + L"\\Scripts\\python.exe";
        std::wstring script = engineDir + L"\\" + voice[1];
        if (exists(python) && exists(script))
            return L"\"" + python + L"\" \"" + script + L"\"";
    }
    return L"";
}

std::wstring FindNextTrackPath(const std::vector<std::wstring>& tracks, int currentIndex, const std::wstring& currentPath, bool repeat)
{
    if (tracks.empty())
        return {};
    if (currentIndex >= 0 && currentIndex < (int)tracks.size() &&
        (currentPath.empty() || EqualsIgnoreCase(tracks[currentIndex], currentPath))) {
        if (currentIndex + 1 < (int)tracks.size())
            return tracks[currentIndex + 1];
        if (repeat)
            return tracks[0];
        return {};
    }
    if (!currentPath.empty()) {
        for (size_t i = 0; i < tracks.size(); ++i) {
            if (EqualsIgnoreCase(tracks[i], currentPath)) {
                if (i + 1 < tracks.size())
                    return tracks[i + 1];
                if (repeat)
                    return tracks[0];
                return {};
            }
        }
    }
    return {};
}

void DjPrepTracker::OnTrackStart(const std::wstring& path)
{
    path_ = path;
    triggered_ = false;
}

void DjPrepTracker::Reset()
{
    path_.clear();
    triggered_ = false;
}

bool DjPrepTracker::ShouldPrepare(double position, double duration)
{
    if (triggered_ || path_.empty())
        return false;
    if (!std::isfinite(position) || !std::isfinite(duration) || duration <= 0.0 || position < 0.0)
        return false;
    if (duration - position <= kLeadSeconds) {
        triggered_ = true;
        return true;
    }
    return false;
}

DjBreakMachine::Effects DjBreakMachine::BeginBreak(bool hasWav)
{
    Effects e = Cancel(false);
    // Like radio: the music keeps playing, ducked under the DJ, and comes back up when the DJ is done.
    mode_ = hasWav ? Mode::Wav : Mode::Sapi;
    e.startWav = hasWav;
    e.startSapi = !hasWav;
    if (hasWav) {
        e.duck = true;
        ducked_ = true;
    }
    return e;
}

DjBreakMachine::Effects DjBreakMachine::OnWavResult(bool started)
{
    Effects e;
    if (mode_ != Mode::Wav || started)
        return e;
    mode_ = Mode::Sapi;
    e.startSapi = true;
    return e;
}

DjBreakMachine::Effects DjBreakMachine::OnSapiResult(bool started)
{
    Effects e;
    if (mode_ != Mode::Sapi)
        return e;
    if (started) {
        e.duck = !ducked_;
        ducked_ = true;
    } else {
        mode_ = Mode::Caption;
        e.unduck = ducked_;
        ducked_ = false;
    }
    return e;
}

DjBreakMachine::Effects DjBreakMachine::Poll(bool wavDone, bool sapiDone, double captionAge, double fallbackDuration)
{
    Effects e;
    if ((mode_ == Mode::Wav && wavDone) || (mode_ == Mode::Sapi && sapiDone)) {
        e.stopWav = (mode_ == Mode::Wav);
        e.unduck = ducked_;
        ducked_ = false;
        mode_ = Mode::Idle;
    } else if (mode_ == Mode::Caption && captionAge >= fallbackDuration) {
        mode_ = Mode::Idle;
    }
    return e;
}

DjBreakMachine::Effects DjBreakMachine::Cancel(bool allowResume)
{
    (void)allowResume;
    Effects e;
    e.stopWav = (mode_ == Mode::Wav);
    e.stopSapi = (mode_ == Mode::Sapi);
    e.unduck = ducked_;
    ducked_ = false;
    mode_ = Mode::Idle;
    return e;
}

bool FindReadyIntro(const std::string& tsv, const std::wstring& path, DjLine& out)
{
    size_t start = 0;
    while (start < tsv.size()) {
        size_t end = tsv.find('\n', start);
        if (end == std::string::npos)
            end = tsv.size();
        std::string row = tsv.substr(start, end - start);
        start = end + 1;
        if (!row.empty() && row.back() == '\r')
            row.pop_back();
        size_t a = row.find('\t');
        size_t b = a == std::string::npos ? std::string::npos : row.find('\t', a + 1);
        if (b == std::string::npos)
            continue;
        std::wstring rowPath = FromUtf8(row.substr(0, a));
        if (!EqualsPathIgnoreCase(rowPath, path))
            continue;
        out = DjLine{};
        out.path = rowPath;
        out.audio = FromUtf8(row.substr(a + 1, b - a - 1));
        out.text = FromUtf8(row.substr(b + 1));
        return !out.audio.empty() && !out.text.empty();
    }
    return false;
}

float FadeVolume(float from, float to, double elapsed, double duration)
{
    if (duration <= 0.0 || elapsed >= duration)
        return to;
    if (elapsed <= 0.0)
        return from;
    double t = elapsed / duration;
    double eased = 1.0 - (1.0 - t) * (1.0 - t) * (1.0 - t);
    return (float)(from + (to - from) * eased);
}

DjIntroMachine::Effects DjIntroMachine::Begin(bool hasTrack)
{
    Effects e = Cancel();
    if (!hasTrack)
        return e;
    state_ = State::Waiting;
    e.startDj = true;
    return e;
}

DjIntroMachine::Effects DjIntroMachine::OnLaunchResult(bool launched)
{
    Effects e;
    if (state_ != State::Waiting || launched)
        return e;
    state_ = State::Idle;
    e.startPlayback = true;
    return e;
}

DjIntroMachine::Effects DjIntroMachine::OnLineReady(bool hasWav)
{
    Effects e;
    if (state_ != State::Waiting)
        return e;
    if (hasWav) {
        state_ = State::Wav;
        e.startWav = true;
    } else {
        state_ = State::Sapi;
        e.startSapi = true;
    }
    return e;
}

DjIntroMachine::Effects DjIntroMachine::OnWavResult(bool started)
{
    Effects e;
    if (state_ != State::Wav || started)
        return e;
    e.stopWav = true;
    state_ = State::Sapi;
    e.startSapi = true;
    return e;
}

DjIntroMachine::Effects DjIntroMachine::OnSapiResult(bool started)
{
    Effects e;
    if (state_ != State::Sapi)
        return e;
    if (!started) {
        state_ = State::Idle;
        e.startPlayback = true;
    }
    return e;
}

DjIntroMachine::Effects DjIntroMachine::PollWait(double waitElapsed, bool processDone)
{
    Effects e;
    if (state_ != State::Waiting)
        return e;
    if (processDone || waitElapsed >= kWaitTimeoutSeconds) {
        state_ = State::Idle;
        e.startPlayback = true;
    }
    return e;
}

DjIntroMachine::Effects DjIntroMachine::PollSpeech(bool wavDone, bool sapiDone, double speechElapsed)
{
    Effects e;
    bool timedOut = speechElapsed >= kSpeechTimeoutSeconds;
    if (state_ == State::Wav && (wavDone || timedOut)) {
        e.stopWav = true;
        e.startPlayback = true;
        state_ = State::Idle;
    } else if (state_ == State::Sapi && (sapiDone || timedOut)) {
        e.stopSapi = true;
        e.startPlayback = true;
        state_ = State::Idle;
    }
    return e;
}

DjIntroMachine::Effects DjIntroMachine::Cancel()
{
    Effects e;
    if (state_ == State::Wav)
        e.stopWav = true;
    else if (state_ == State::Sapi)
        e.stopSapi = true;
    state_ = State::Idle;
    return e;
}

bool ParseWavBytes(const std::string& bytes, WavData& out)
{
    out = {};
    if (bytes.size() < 12 || memcmp(bytes.data(), "RIFF", 4) != 0 || memcmp(bytes.data() + 8, "WAVE", 4) != 0)
        return false;
    auto u16 = [&](size_t off) -> WORD {
        return (WORD)((unsigned char)bytes[off] | ((unsigned char)bytes[off + 1] << 8));
    };
    auto u32 = [&](size_t off) -> DWORD {
        return (DWORD)((unsigned char)bytes[off] | ((unsigned char)bytes[off + 1] << 8) |
                       ((unsigned char)bytes[off + 2] << 16) | ((unsigned char)bytes[off + 3] << 24));
    };
    bool hasFmt = false, hasData = false;
    size_t pos = 12;
    while (pos + 8 <= bytes.size()) {
        DWORD sz = u32(pos + 4);
        size_t payload = pos + 8;
        if (sz > bytes.size() - payload)
            break;
        if (memcmp(bytes.data() + pos, "fmt ", 4) == 0 && sz >= 16) {
            WORD tag = u16(payload);
            if (tag != 1)
                return false;
            out.channels = u16(payload + 2);
            out.sampleRate = u32(payload + 4);
            out.avgBytesPerSec = u32(payload + 8);
            out.blockAlign = u16(payload + 12);
            out.bitsPerSample = u16(payload + 14);
            hasFmt = out.channels > 0 && out.sampleRate > 0 && out.blockAlign > 0 &&
                     (out.bitsPerSample == 8 || out.bitsPerSample == 16 || out.bitsPerSample == 24 || out.bitsPerSample == 32);
        } else if (memcmp(bytes.data() + pos, "data", 4) == 0 && sz > 0) {
            out.pcm.assign(bytes.begin() + payload, bytes.begin() + payload + sz);
            hasData = true;
        }
        pos = payload + sz + (sz & 1);
    }
    if (!hasFmt || !hasData || out.pcm.size() < out.blockAlign) {
        out = {};
        return false;
    }
    return true;
}

double DjWavLevel(const WavData& wav, size_t bytePos)
{
    if (wav.bitsPerSample != 16 || wav.pcm.size() < 2)
        return 0.0;
    size_t windowBytes = std::min<size_t>(wav.pcm.size(), 960);
    size_t end = std::min(wav.pcm.size(), std::max(bytePos, windowBytes)) & ~size_t(1);
    size_t start = (end > windowBytes ? end - windowBytes : 0) & ~size_t(1);
    if (end <= start)
        return 0.0;
    double sumSq = 0.0;
    size_t count = (end - start) / 2;
    for (size_t i = start; i + 1 < end; i += 2) {
        short sample = (short)((unsigned char)wav.pcm[i] | ((unsigned char)wav.pcm[i + 1] << 8));
        double norm = sample / 32768.0;
        sumSq += norm * norm;
    }
    double rms = std::sqrt(sumSq / (double)count);
    return std::max(0.0, std::min(1.0, rms * 3.5));
}

bool DjReadyNow(bool voiceExpected, bool markerExists, double secondsSinceOpen)
{
    return !voiceExpected || markerExists || secondsSinceOpen > 150.0;
}

long long DjSeenIdOnStart(bool haveLine, const DjLine& line, const std::wstring& firstSongPath, bool audioExists, long long spokenId, bool* ready)
{
    bool isReady = haveLine && line.id > 0 && line.id > spokenId && !line.audio.empty() && audioExists && EqualsPathIgnoreCase(line.path, firstSongPath);
    if (ready)
        *ready = isReady;
    if (!haveLine)
        return 0;
    return isReady ? line.id - 1 : line.id;
}

bool ParseDjLine(const std::string& json, long long lastId, DjLine& out)
{
    size_t i = 0;
    SkipWs(json, i);
    if (i >= json.size() || json[i] != '{')
        return false;
    ++i;
    bool hasId = false, hasText = false;
    long long parsedId = 0;
    std::string parsedTextUtf8, parsedPathUtf8, parsedAudioUtf8;
    for (;;) {
        SkipWs(json, i);
        if (i >= json.size())
            return false;
        if (json[i] == '}') {
            ++i;
            break;
        }
        std::string key;
        if (!ParseJsonString(json, i, key))
            return false;
        SkipWs(json, i);
        if (i >= json.size() || json[i] != ':')
            return false;
        ++i;
        SkipWs(json, i);
        if (key == "id") {
            if (!ParseJsonInt(json, i, parsedId))
                return false;
            hasId = true;
        } else if (key == "text") {
            if (!ParseJsonString(json, i, parsedTextUtf8))
                return false;
            hasText = true;
        } else if (key == "path" && i < json.size() && json[i] == '"') {
            if (!ParseJsonString(json, i, parsedPathUtf8))
                return false;
        } else if (key == "audio" && i < json.size() && json[i] == '"') {
            if (!ParseJsonString(json, i, parsedAudioUtf8))
                return false;
        } else {
            if (!SkipJsonValue(json, i))
                return false;
        }
        SkipWs(json, i);
        if (i < json.size() && json[i] == ',') {
            ++i;
            continue;
        }
        if (i < json.size() && json[i] == '}') {
            ++i;
            break;
        }
        return false;
    }
    if (!hasId || !hasText || parsedId <= lastId)
        return false;
    std::wstring text = FromUtf8(parsedTextUtf8);
    if (text.empty())
        return false;
    out.id = parsedId;
    out.text = std::move(text);
    out.path = FromUtf8(parsedPathUtf8);
    out.audio = FromUtf8(parsedAudioUtf8);
    return true;
}

static void AppendQuotedArg(std::wstring& cmd, const std::wstring& arg)
{
    cmd.push_back(L'"');
    int backslashes = 0;
    for (wchar_t c : arg) {
        if (c == L'\\') {
            ++backslashes;
        } else if (c == L'"') {
            cmd.append((size_t)(backslashes * 2 + 1), L'\\');
            cmd.push_back(L'"');
            backslashes = 0;
        } else {
            cmd.append((size_t)backslashes, L'\\');
            backslashes = 0;
            cmd.push_back(c);
        }
    }
    cmd.append((size_t)(backslashes * 2), L'\\');
    cmd.push_back(L'"');
}

std::wstring BuildDjCommand(const std::wstring& songPath, const std::wstring& prevPath)
{
    if (songPath.empty())
        return {};
    std::wstring cmd = PythonCommand(L"dj.py ");
    AppendQuotedArg(cmd, songPath);
    if (!prevPath.empty()) {
        cmd += L" --prev ";
        AppendQuotedArg(cmd, prevPath);
    }
    return cmd;
}

size_t DjRevealCount(const std::wstring& caption, double captionAge)
{
    if (caption.empty() || std::isnan(captionAge) || captionAge <= 0.0)
        return 0;
    if (!std::isfinite(captionAge))
        return caption.size();
    double raw = captionAge * kDjCharsPerSec;
    if (raw >= (double)caption.size())
        return caption.size();
    size_t n = (size_t)std::floor(raw);
    if (n > caption.size())
        n = caption.size();
    if (n > 0 && n < caption.size() && caption[n - 1] >= 0xD800 && caption[n - 1] <= 0xDBFF)
        ++n;
    return n;
}

double DjSynthesizeLevel(double clock)
{
    if (!std::isfinite(clock))
        return 0.0;
    double v = 0.45 + 0.25 * std::sin(clock * 7.3) + 0.18 * std::sin(clock * 13.7 + 1.1) + 0.12 * std::sin(clock * 21.1 + 2.4);
    return std::max(0.0, std::min(1.0, v));
}

bool VolumeDuck::Begin(float current, float* outDucked)
{
    if (active_)
        return false;
    active_ = true;
    saved_ = current;
    if (outDucked)
        *outDucked = std::max(0.0f, std::min(1.0f, current * kDuckLevel));
    return true;
}

bool VolumeDuck::Update(float target, float* outDucked)
{
    if (!active_)
        return false;
    float clamped = std::max(0.0f, std::min(1.0f, target));
    saved_ = clamped;
    if (outDucked)
        *outDucked = std::max(0.0f, std::min(1.0f, clamped * kDuckLevel));
    return true;
}

bool VolumeDuck::End(float* outRestore)
{
    if (!active_)
        return false;
    active_ = false;
    if (outRestore)
        *outRestore = saved_;
    return true;
}

bool View::SetDj(const DjState& state)
{
    DjState before = dj_;
    dj_ = state;
    if (dj_.enabled) {
        now_.shuffle = false;
        now_.shuffleMode = ShuffleMode::Off;
        ClearSmartPicks();
    }
    if (before.enabled != dj_.enabled || before.ready != dj_.ready || before.warming != dj_.warming)
        return true;
    if (before.art != dj_.art && page_ == Page::Dj)
        return true;
    if (!dj_.enabled || page_ != Page::Dj)
        return false;
    if (before.setActive != dj_.setActive)
        return true;
    if (before.speaking != dj_.speaking)
        return true;
    if (before.clock != dj_.clock)
        return true;
    if (dj_.speaking && before.level != dj_.level)
        return true;
    if (before.caption != dj_.caption)
        return true;
    if (DjRevealCount(before.caption, before.captionAge) != DjRevealCount(dj_.caption, dj_.captionAge))
        return true;
    return false;
}

void View::StepDjBg(ULONGLONG now)
{
    bool hasTrack = !now_.path.empty() || !now_.title.empty();
    std::wstring songKey = hasTrack ? (!now_.title.empty() ? now_.title : FileNameOf(now_.path)) : std::wstring(L"DJ");
    CoverPair pair = CoverFor(songKey);
    Rgb light = dj_.enabled ? pair.light : Desaturate(pair.light, 0.35);
    Rgb dark = dj_.enabled ? pair.dark : Desaturate(pair.dark, 0.35);
    Rgb targetTop = Mix(theme.surface, Mix(light, dark, 0.22), dj_.enabled ? 0.62 : 0.36);
    Rgb targetMid = Mix(theme.surface, dark, dj_.enabled ? 0.58 : 0.32);

    if (page_ != Page::Dj || !animations_enabled || !dj_bg_init_) {
        dj_bg_cur_top_ = dj_bg_from_top_ = dj_bg_target_top_ = targetTop;
        dj_bg_cur_mid_ = dj_bg_from_mid_ = dj_bg_target_mid_ = targetMid;
        dj_bg_anim_ = false;
        dj_bg_init_ = (page_ == Page::Dj);
        return;
    }
    if (!SameRgb(targetTop, dj_bg_target_top_) || !SameRgb(targetMid, dj_bg_target_mid_)) {
        dj_bg_from_top_ = dj_bg_cur_top_;
        dj_bg_from_mid_ = dj_bg_cur_mid_;
        dj_bg_target_top_ = targetTop;
        dj_bg_target_mid_ = targetMid;
        dj_bg_anim_start_ = now;
        dj_bg_anim_ = true;
    }
    if (dj_bg_anim_) {
        float raw = AnimProgress(dj_bg_anim_start_, now, kDjBgAnimMs);
        float eased = EaseOutCubic(raw);
        dj_bg_cur_top_ = Mix(dj_bg_from_top_, dj_bg_target_top_, eased);
        dj_bg_cur_mid_ = Mix(dj_bg_from_mid_, dj_bg_target_mid_, eased);
        if (raw >= 1.0f) {
            dj_bg_anim_ = false;
            dj_bg_cur_top_ = dj_bg_target_top_;
            dj_bg_cur_mid_ = dj_bg_target_mid_;
        }
    }
}

void Painter::DjPage(int risePx)
{
    int mainW = std::max(120, (int)(v.main_.right - v.main_.left));
    int mainH = std::max(200, (int)(v.main_.bottom - v.main_.top));
    float cx = (float)v.main_.left + (float)mainW * 0.5f;
    int effCw = std::max(80, mainW - 2 * kPad);

    int topY = v.main_.top + kPad + risePx;
    v.dj_back_rect_ = v.back_btn_rect_;
    Text(L"DJ", 28.0f, true, t.text, RectF((REAL)x0, (REAL)topY, (REAL)effCw, 34.0f), StringAlignmentNear, StringAlignmentNear);
    Text(L"Midnight", 13.0f, false, t.subtext, RectF((REAL)x0, (REAL)topY + 34.0f, (REAL)effCw, 18.0f),
         StringAlignmentNear, StringAlignmentNear);

    float headerBottom = (float)topY + 56.0f;
    float bottomPad = std::min(24.0f, std::max(12.0f, (float)mainH * 0.04f));
    float bigDiam = std::min(58.0f, std::max(44.0f, (float)mainH * 0.105f));
    float offDiam = (float)std::round(bigDiam * 0.64f);
    float gapArtToText = mainH >= 540 ? 22.0f : 14.0f;
    float gapTextToBtn = mainH >= 540 ? 20.0f : 12.0f;
    float titleSize = mainH >= 540 ? 22.0f : 18.0f;
    float artistSize = mainH >= 540 ? 14.0f : 13.0f;
    float titleH = titleSize + 6.0f;
    float artistH = artistSize + 6.0f;
    float textBlockH = titleH + 2.0f + artistH;

    float topStart = headerBottom + (mainH >= 540 ? 12.0f : 6.0f);
    float bottomLimit = (float)v.main_.bottom + (float)risePx - bottomPad;
    float availH = bottomLimit - topStart - gapArtToText - textBlockH - gapTextToBtn - bigDiam;
    float availW = (float)effCw - 44.0f;
    float artSize = std::max(88.0f, std::min({284.0f, availW, availH}));
    float contentH = artSize + gapArtToText + textBlockH + gapTextToBtn + bigDiam;
    float slack = std::max(0.0f, (bottomLimit - topStart) - contentH);
    float artY = topStart + (float)std::floor(slack * 0.38f);
    RectF artRect(cx - artSize * 0.5f, artY, artSize, artSize);

    bool hasTrack = !v.now_.path.empty() || !v.now_.title.empty();
    std::wstring title = hasTrack ? (!v.now_.title.empty() ? v.now_.title : FileNameOf(v.now_.path)) : std::wstring(L"DJ");
    std::wstring art = hasTrack ? v.FindTrackArt(v.now_.path) : std::wstring();
    std::vector<std::wstring> arts;
    if (!art.empty())
        arts.push_back(art);
    bool speaking = v.dj_.enabled && v.dj_.speaking;

    Cover(title, artRect, 8.0f, arts);
    if (!v.dj_.enabled) {
        GraphicsPath dimPath;
        RoundPath(dimPath, artRect, 8.0f);
        SolidBrush dimBrush(Col(t.surface, 88));
        g.FillPath(&dimBrush, &dimPath);
    }
    if (speaking) {
        RectF frame(artRect.X - 4.0f, artRect.Y - 4.0f, artRect.Width + 8.0f, artRect.Height + 8.0f);
        GraphicsPath fp;
        RoundPath(fp, frame, 10.0f);
        Pen borderPen(Col(t.accent), 2.0f);
        g.DrawPath(&borderPen, &fp);
    }

    float textY = artRect.GetBottom() + gapArtToText;
    float textW = std::min(560.0f, (float)effCw);
    if (hasTrack) {
        Rgb titleCol = v.dj_.enabled ? t.text : Mix(t.text, t.subtext, 0.30);
        Text(title, titleSize, true, titleCol, RectF(cx - textW * 0.5f, textY, textW, titleH),
             StringAlignmentCenter, StringAlignmentCenter);
        if (!v.now_.artist.empty()) {
            Text(v.now_.artist, artistSize, false, t.subtext,
                 RectF(cx - textW * 0.5f, textY + titleH + 2.0f, textW, artistH),
                 StringAlignmentCenter, StringAlignmentCenter);
        }
    }

    float btnY = textY + textBlockH + gapTextToBtn;
    RECT djRc = Rc(cx - bigDiam * 0.5f, btnY, bigDiam, bigDiam);
    bool djReady = v.dj_.ready;
    bool djHover = djReady && Hover(djRc);
    RectF djF = F(djRc);
    {
        Rgb discCol = !djReady ? Mix(t.surface2, t.accent, 0.30)
                               : (djHover ? Mix(t.accent, t.text, 0.14) : t.accent);
        SolidBrush disc(Col(discCol));
        g.FillEllipse(&disc, djF);
    }
    {
        Rgb ink = djReady ? t.accentText : Mix(t.surface2, t.subtext, 0.65);
        HeadphonesGlyph(djF.X + djF.Width * 0.5f, djF.Y + djF.Height * 0.5f, bigDiam * 0.48f, ink, true);
    }
    if (djReady) {
        if (v.dj_.enabled)
            AddHit(djRc, false, View::Nav::Home, {Action::Next}, true);
        else
            AddHit(djRc, true, View::Nav::ActivateDj, {Action::ActivateDj, v.DjListIndex(), 0, -1}, true);
        RECT clipped{};
        v.dj_next_rect_ = IntersectRect(&clipped, &djRc, &v.main_) ? clipped : RECT{};
    }

    if (v.dj_.enabled) {
        float offGap = std::min(18.0f, std::max(10.0f, (float)effCw * 0.04f));
        float offX = djF.GetRight() + offGap;
        float offY = djF.Y + (bigDiam - offDiam) * 0.5f;
        RECT offRc = Rc(offX, offY, offDiam, offDiam);
        RectF offF = F(offRc);
        bool offHover = Hover(offRc);
        SolidBrush offBg(Col(offHover ? Mix(t.surface2, t.text, 0.14) : t.surface2));
        g.FillEllipse(&offBg, offF);
        float px = offF.X + offF.Width * 0.5f;
        float py = offF.Y + offF.Height * 0.5f;
        float ps = offDiam / 38.0f;
        Pen pwrPen(Col(offHover ? t.text : t.subtext), 1.8f);
        pwrPen.SetStartCap(LineCapRound);
        pwrPen.SetEndCap(LineCapRound);
        g.DrawArc(&pwrPen, px - 6.5f * ps, py - 5.5f * ps, 13.0f * ps, 13.0f * ps, -50.0f, 280.0f);
        g.DrawLine(&pwrPen, px, py - 7.8f * ps, px, py - 0.5f * ps);
        AddHit(offRc, true, View::Nav::DeactivateDj, {Action::ToggleDj, -1, -1, -1}, true);
        RECT clipped{};
        v.dj_off_rect_ = IntersectRect(&clipped, &offRc, &v.main_) ? clipped : RECT{};
    }
    y = (int)(btnY + bigDiam);
}
