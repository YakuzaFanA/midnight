// One output stream pulls sound from the current song, and from the next one when it ends or fades.
#define NOMINMAX
#include "audio.h"
#include "audio_band.h"
#include "loudness.h"

#include <bass.h>
#include <bassloud.h>
#include <bassmix.h>
#include <basswasapi.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <deque>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <thread>
#include <utility>

#ifdef MIDNIGHT_AUDIO_TEST
HMODULE LoadWasapi(bool silent);
FARPROC WasapiProc(HMODULE module, const char* name);
void UnloadWasapi(HMODULE module);
#endif

DWORD PickExclusiveRate(DWORD nativeRate, const std::vector<DWORD>& acceptedRates)
{
    DWORD best = 0;
    std::pair<int, DWORD> bestScore{5, 0};
    const DWORD family = nativeRate % 44100 == 0 ? 44100 : nativeRate % 48000 == 0 ? 48000 : 0;
    for (DWORD rate : acceptedRates) {
        if (rate == nativeRate)
            return rate;
        const bool above = rate > nativeRate;
        const bool sameFamily = family && rate % family == 0;
        const int priority = sameFamily ? (above ? 0 : 1) : rate == 48000 ? 2 : above ? 3 : 4;
        const auto score = std::make_pair(priority, above ? rate - nativeRate : nativeRate - rate);
        if (score < bestScore) {
            best = rate;
            bestScore = score;
        }
    }
    return best;
}

namespace {

void WriteExclusiveLog(const std::wstring& path, const char* why, int code)
{
    WIN32_FILE_ATTRIBUTE_DATA file{};
    if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &file) &&
        (file.nFileSizeHigh || file.nFileSizeLow > 1024 * 1024) &&
        !MoveFileExW(path.c_str(), (path + L".old").c_str(), MOVEFILE_REPLACE_EXISTING))
        return;

    FILE* f = nullptr;
    if (_wfopen_s(&f, path.c_str(), L"a") == 0 && f) {
        SYSTEMTIME now;
        GetLocalTime(&now);
        std::fprintf(f, "%02d:%02d:%02d.%03d ", now.wHour, now.wMinute, now.wSecond, now.wMilliseconds);
        if (code)
            std::fprintf(f, "%s (bass error %d)\n", why, code);
        else
            std::fprintf(f, "%s\n", why);
        std::fclose(f);
    }
}

// Exclusive output decisions go to %APPDATA%\Midnight\exclusive.log.
void ExclusiveLog(const char* why, int code = 0)
{
#ifdef MIDNIGHT_AUDIO_TEST
    (void)why, (void)code;  // the tests must not write into the real data folder
#else
    wchar_t dir[MAX_PATH];
    DWORD n = GetEnvironmentVariableW(L"APPDATA", dir, MAX_PATH);
    if (!n || n >= MAX_PATH - 24)
        return;
    WriteExclusiveLog(std::wstring(dir) + L"\\Midnight\\exclusive.log", why, code);
#endif
}

constexpr int kDefaultDevice = 1;     // BASS's own "Default" entry, which follows the Windows setting
constexpr double kNeedNextLead = 15.0;
constexpr DWORD kFrame = 2 * sizeof(float);
constexpr double kTargetLoudness = -18.0 + 0.75;  // ReplayGain's level, plus a 0.75 dB preamp
constexpr double kUnmeasuredGain = 0.5;  // until a song is measured (a third of a second), about right for most music
constexpr double kSkipFade = 0.3;
constexpr DWORD kVolumeSlideMs = 150;
constexpr double kPi = 3.14159265358979323846;

std::wstring FromUtf8(const char* text)
{
    std::wstring out(MultiByteToWideChar(CP_UTF8, 0, text, -1, nullptr, 0), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text, -1, out.data(), (int)out.size());
    out.resize(wcslen(out.c_str()));
    return out;
}

// Calls use(device, name) for every output that has a driver behind it, which leaves out "No sound" and "Default"
template <class F>
void EachDevice(F use)
{
    BASS_DEVICEINFO info;
    for (int i = kDefaultDevice + 1; BASS_GetDeviceInfo(i, &info); ++i)
        if (info.flags & BASS_DEVICE_ENABLED)
            use(i, FromUtf8(info.name));
}

bool InitDevice(int device, HWND window)
{
    return BASS_Init(device, 44100, 0, window, nullptr) || BASS_ErrorGetCode() == BASS_ERROR_ALREADY;
}

#ifndef MIDNIGHT_AUDIO_TEST
HMODULE LoadWasapi(bool silent)
{
    return silent ? nullptr : LoadLibraryExW(L"basswasapi.dll", nullptr, LOAD_LIBRARY_SEARCH_APPLICATION_DIR | LOAD_LIBRARY_SEARCH_USER_DIRS);
}

FARPROC WasapiProc(HMODULE module, const char* name) { return GetProcAddress(module, name); }
void UnloadWasapi(HMODULE module) { FreeLibrary(module); }
#endif

struct Wasapi {
    HMODULE module = nullptr;
#define WASAPI_FUNCTIONS(X) \
    X(Init) X(Free) X(Start) X(GetData) X(GetInfo) X(GetDevice) X(GetDeviceInfo) X(SetNotify)
#define DECLARE(name) decltype(&BASS_WASAPI_##name) name = nullptr;
    WASAPI_FUNCTIONS(DECLARE)
#undef DECLARE
    decltype(&BASS_WASAPI_CheckFormat) CheckFormat = nullptr;  // optional: needed for rate fallback

    void Load(bool silent)
    {
        module = LoadWasapi(silent);
        if (!module)
            return;
#define LOAD(name) name = reinterpret_cast<decltype(name)>(WasapiProc(module, "BASS_WASAPI_" #name)); \
        if (!name) { Unload(); return; }
        WASAPI_FUNCTIONS(LOAD)
#undef LOAD
        CheckFormat = reinterpret_cast<decltype(CheckFormat)>(WasapiProc(module, "BASS_WASAPI_CheckFormat"));
    }

    void Unload()
    {
        if (module)
            UnloadWasapi(module);
        module = nullptr;
    }
};
#undef WASAPI_FUNCTIONS

loudness::Cache loudnessCache;

// The multiplier that brings a song to the target without going past full scale
double LevelGain(double gainDb, double peak)
{
    // shortcut: a tag without a peak is never boosted, since nothing says how much room it has
    return std::min(std::pow(10.0, gainDb / 20), peak > 0 ? 1.0 / peak : 1.0);
}

double TagGain(const loudness::Tags& tags) { return LevelGain(tags.Gain() + (kTargetLoudness + 18.0), tags.Peak()); }

// Decodes the whole file. False when cancelled, unreadable or silent.
bool MeasureFile(const std::wstring& path, const std::atomic<bool>& cancel, double& lufs, double& peak)
{
    HSTREAM copy = BASS_StreamCreateFile(FALSE, path.c_str(), 0, 0, BASS_STREAM_DECODE | BASS_SAMPLE_FLOAT | BASS_UNICODE);
    if (!copy)
        return false;
    HLOUDNESS meter = BASS_Loudness_Start(copy, BASS_LOUDNESS_INTEGRATED | BASS_LOUDNESS_PEAK, 0);
    std::vector<float> buffer(1 << 15);
    DWORD got = 0;
    while (!cancel && got != (DWORD)-1)
        got = BASS_ChannelGetData(copy, buffer.data(), (DWORD)(buffer.size() * sizeof(float)));
    float loudest = 0, level = 0;
    const bool done = !cancel && BASS_Loudness_GetLevel(meter, BASS_LOUDNESS_INTEGRATED, &level) && level > -70 &&
                      BASS_Loudness_GetLevel(meter, BASS_LOUDNESS_PEAK, &loudest) && loudest > 0;
    BASS_Loudness_Stop(meter);
    BASS_StreamFree(copy);
    lufs = level;
    peak = loudest;
    return done;
}

loudness::Tags FileTags(HSTREAM stream)
{
    loudness::Tags tags;
    loudness::ReadList(tags, BASS_ChannelGetTags(stream, BASS_TAG_OGG));
    loudness::ReadList(tags, BASS_ChannelGetTags(stream, BASS_TAG_APE));
    loudness::ReadList(tags, BASS_ChannelGetTags(stream, BASS_TAG_MP4));
    loudness::ReadId3v2(tags, BASS_ChannelGetTags(stream, BASS_TAG_ID3V2));
    return tags;
}

// A song decoded to stereo at the output's rate
struct Track {
    HSTREAM source = 0, mixer = 0;
    HSTREAM resampler = 0;
    DWORD resampledRate = 0;
    float sharedSrc = 0;
    DWORD freq;
    BASS_CHANNELINFO format{};
    double length = 0, start = 0;
    QWORD frames = 0;  // read since `start`
    bool asked = false;  // NeedNext was posted
    std::atomic<double> levelled{kUnmeasuredGain};
    std::atomic<bool> known{false};  // `levelled` came from tags, the cache or measuring
    std::atomic<bool> closing{false};
    double gain = 0;  // what is applied now, moving towards `levelled`; 0 before the first sound
    std::thread measuring;

    Track(const std::wstring& path, DWORD freq) : freq(freq)
    {
        source = BASS_StreamCreateFile(FALSE, path.c_str(), 0, 0, BASS_STREAM_DECODE | BASS_SAMPLE_FLOAT |
                                           BASS_STREAM_PRESCAN | BASS_ASYNCFILE | BASS_UNICODE);
        BASS_ChannelGetInfo(source, &format);
        mixer = CreateMixer(freq);
        if (ConnectMixer(mixer))
            length = std::max(0.0, BASS_ChannelBytes2Seconds(source, BASS_ChannelGetLength(source, BASS_POS_BYTE)));
        if (length <= 0)
            return;
        const loudness::Tags tags = FileTags(source);
        double lufs = 0, peak = 0;
        if (tags.Any())
            levelled = TagGain(tags), known = true;
        else if (loudnessCache.Find(path, lufs, peak))
            levelled = LevelGain(kTargetLoudness - lufs, peak), known = true;
        else
            measuring = std::thread([this, path] { Measure(path); });
    }
    ~Track()
    {
        closing = true;
        if (measuring.joinable())
            measuring.join();
        if (resampler)
            BASS_StreamFree(resampler);
        BASS_StreamFree(mixer);
        BASS_StreamFree(source);
    }
    static HSTREAM CreateMixer(DWORD rate)
    {
        return BASS_Mixer_StreamCreate(rate, 2, BASS_STREAM_DECODE | BASS_SAMPLE_FLOAT | BASS_MIXER_END);
    }
    bool ConnectMixer(HSTREAM stream)
    {
        return BASS_Mixer_StreamAddChannel(stream, source, BASS_MIXER_CHAN_NORAMPIN | BASS_MIXER_CHAN_DOWNMIX) != FALSE;
    }
    bool Resample(DWORD rate, bool log = true)
    {
        HSTREAM stream = CreateMixer(rate);
        if (!stream)
            return false;
        if (!BASS_ChannelGetAttribute(source, BASS_ATTRIB_SRC, &sharedSrc) ||
            !BASS_ChannelSetAttribute(source, BASS_ATTRIB_SRC, 4)) {
            BASS_StreamFree(stream);
            return false;
        }
        BASS_Mixer_ChannelRemove(source);
        if (!ConnectMixer(stream)) {
            BASS_StreamFree(stream);
            ConnectMixer(mixer);
            BASS_ChannelSetAttribute(source, BASS_ATTRIB_SRC, sharedSrc);
            return false;
        }
        resampler = stream;
        resampledRate = rate;
        if (log) {
            char line[96];
            std::snprintf(line, sizeof line, "resampling %lu Hz to %lu Hz for exclusive output",
                          (unsigned long)format.freq, (unsigned long)rate);
            ExclusiveLog(line);
        }
        return true;
    }
    void StopResampling()
    {
        if (!resampler)
            return;
        BASS_StreamFree(resampler);
        resampler = 0;
        resampledRate = 0;
        BASS_ChannelSetAttribute(source, BASS_ATTRIB_SRC, sharedSrc);
        ConnectMixer(mixer);
    }
    void Measure(const std::wstring& path)
    {
        double lufs = 0, peak = 0;
        if (MeasureFile(path, closing, lufs, peak)) {
            levelled = LevelGain(kTargetLoudness - lufs, peak);  // never into distortion
            known = true;
            loudnessCache.Add(path, lufs, peak);
        }
    }
    double Decoded(DWORD rate) const { return start + (double)frames / rate; }
    bool CanTryExclusive() const { return format.freq && Fits(format.freq, BASS_WASAPI_FORMAT_FLOAT); }
    bool SameFormat(const Track& other) const
    {
        return format.freq == other.format.freq && format.chans == other.format.chans && format.origres == other.format.origres;
    }
    bool Fits(DWORD rate, DWORD outputFormat) const
    {
        if (format.chans != 2 || format.freq != rate)
            return false;
        // The decoder and WASAPI exchange floats, which can preserve up to 24 bits of integer PCM.
        DWORD bits = LOWORD(format.origres);
        if (format.origres & BASS_ORIGRES_FLOAT)
            return outputFormat == BASS_WASAPI_FORMAT_FLOAT && bits == 32;
        if (bits > 24)
            return false;
        if (outputFormat == BASS_WASAPI_FORMAT_FLOAT || outputFormat == BASS_WASAPI_FORMAT_32BIT)
            return true;
        DWORD outputBits = outputFormat == BASS_WASAPI_FORMAT_24BIT ? 24 : outputFormat == BASS_WASAPI_FORMAT_16BIT ? 16 : 8;
        return outputBits >= (bits ? bits : 24);
    }
    DWORD ReadDirect(float* out, DWORD count)
    {
        DWORD got = BASS_ChannelGetData(source, out, count * kFrame);
        got = got == (DWORD)-1 ? 0 : got / kFrame;
        frames += got;
        return got;
    }
    DWORD ReadMixer(float* out, DWORD count)
    {
        if (resampler) {
            // The sinc filter can produce a tail beyond the song's duration.
            const QWORD total = (QWORD)std::llround((length - start) * resampledRate);
            if (frames >= total)
                return 0;
            count = (DWORD)std::min<QWORD>(count, total - frames);
        }
        DWORD got = BASS_ChannelGetData(resampler ? resampler : mixer, out, count * kFrame);
        got = got == (DWORD)-1 ? 0 : got / kFrame;
        frames += got;
        return got;
    }
    DWORD Read(float* out, DWORD count, bool level)
    {
        DWORD got = ReadMixer(out, count);
        double target = level ? levelled.load() : 1.0;
        if (gain == 0)
            gain = target;
        for (DWORD i = 0; i < got; ++i) {
            gain += (target - gain) * 5 / freq;
            out[i * 2] *= (float)gain;
            out[i * 2 + 1] *= (float)gain;
        }
        return got;
    }
    bool Seek(double seconds)
    {
        seconds = std::clamp(seconds, 0.0, length);
        if (!BASS_Mixer_ChannelSetPosition(source, BASS_ChannelSeconds2Bytes(source, seconds), BASS_POS_BYTE))
            return false;
        BASS_ChannelSetPosition(resampler ? resampler : mixer, 0, BASS_POS_BYTE);
        start = seconds;
        frames = 0;
        return true;
    }
};

using midnight_audio::Band;

}  // namespace

#ifdef MIDNIGHT_AUDIO_TEST
void TestWriteExclusiveLog(const std::wstring& path, const char* why)
{
    WriteExclusiveLog(path, why, 0);
}
#endif

struct Audio::Impl {
    HWND window = nullptr;
    UINT message = 0;
    HSTREAM out = 0;
    DWORD freq = 44100;
    std::unique_ptr<Track> current, next, leaving;  // leaving is fading out under current
    std::vector<float> voice;  // a spoken line, mono; mixed over the exclusive output (Fill, with the stream locked)
    DWORD voiceRate = 0;
    double voicePos = 0;  // in frames of voice
    bool voiceOn = false;
    std::deque<std::pair<std::chrono::steady_clock::time_point, std::array<float, Audio::kSpectrum>>> spectra;  // what Spectrum() has seen
    double crossfade = 0;
    int spectrumDelayMs = 80;  // the bars show what was heard this long ago; the Visualizer sync setting moves it
    QWORD fadeFrames = 0, faded = 0;
    QWORD silent = 0;  // frames of silence since the last song ran out
    LONG serial = 0;
    bool paused = false;
    bool level = true;

    Impl()
    {
        for (int i = 0; i < kBands; ++i)
            wanted_[i].hz = midnight_audio::DefaultHz()[i];
    }
    std::thread scan;  // measures the library ahead of time, one song after another
    std::atomic<bool> stopScan{false}, scanning{false};

    void StopScan()
    {
        stopScan = true;
        if (scan.joinable())
            scan.join();
        stopScan = false;
    }
    void Scan(std::vector<std::wstring> paths)
    {
        // Background mode lowers both processor and disk priority, so it stays out of the way of games and playback
        SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_BEGIN);
        for (const std::wstring& path : paths) {
            if (stopScan)
                break;
            double lufs = 0, peak = 0;
            if (loudnessCache.Find(path, lufs, peak))
                continue;
            const HSTREAM stream = BASS_StreamCreateFile(FALSE, path.c_str(), 0, 0, BASS_STREAM_DECODE | BASS_UNICODE);
            if (!stream)
                continue;
            const bool tagged = FileTags(stream).Any();
            BASS_StreamFree(stream);
            if (!tagged && MeasureFile(path, stopScan, lufs, peak))
                loudnessCache.Add(path, lufs, peak);
        }
        scanning = false;
    }
    float volume = 1;
    Band bands[kBands];
    struct Point {
        double hz = 0, gain = 0, q = midnight_audio::kPeakQ;
        int type = midnight_audio::kPeak;
    };
    Point wanted_[kBands], heard_[kBands];  // where each point is meant to be, and where its filter is now
    std::array<float, kBands> gains{};
    bool gliding = false;
    bool dither = true;

    // Moves the filters a little toward their points, so a dragged point never clicks
    void Glide()
    {
        gliding = false;
        for (int i = 0; i < kBands; ++i) {
            Point& now = heard_[i];
            const Point& to = wanted_[i];
            if (now.hz == to.hz && now.gain == to.gain && now.q == to.q && now.type == to.type)
                continue;
            auto toward = [](double& value, double target) {
                value += (target - value) * 0.1;
                if (std::fabs(target - value) <= 0.002 * std::max(1.0, std::fabs(target)))
                    value = target;
            };
            toward(now.hz, to.hz), toward(now.gain, to.gain), toward(now.q, to.q);
            now.type = to.type;
            bands[i].Set(now.hz, now.gain, freq, now.q, now.type);
            gliding = true;
        }
    }
    // After any change: the targets, and the room Auto-Preamp has to leave for the curve's highest point
    void AimEqualizer()
    {
        Band curve[kBands];
        for (int i = 0; i < kBands; ++i) {
            wanted_[i].gain = equalizing ? gains[i] : 0;
            if (!heard_[i].hz)
                heard_[i] = {wanted_[i].hz, heard_[i].gain, wanted_[i].q, wanted_[i].type};
            curve[i].Set(wanted_[i].hz, wanted_[i].gain, freq, wanted_[i].q, wanted_[i].type);
        }
        loudestBoost = midnight_audio::CurvePeakDb(curve, freq);
        gliding = true;
        AimHeadroom();
    }
    double headroom = 1;  // what every sample is multiplied by ahead of the equalizer; it slides towards headroomTarget
    double headroomTarget = 1;
    double preamp = 0, loudestBoost = 0;  // dB
    bool autoPreamp = true, equalizing = false;
    double limit = 1;  // the limiter's gain; 1 while nothing would clip
    float ditherStep = 0;  // one step of a 16 or 24-bit exclusive device
    uint32_t noise = 0x9E3779B9;

    float Noise()  // -0.5..0.5 (xorshift)
    {
        noise ^= noise << 13;
        noise ^= noise >> 17;
        noise ^= noise << 5;
        return noise * (1.0f / 4294967296.0f) - 0.5f;
    }
    // Turns the sound down just enough, at once, where it would go past full scale, and lets go over about 50 ms.
    // shortcut: no look-ahead, so a hard peak is shaved rather than eased into
    void Limit(float* buffer, DWORD count)
    {
        for (DWORD i = 0; i < count; ++i) {
            float* frame = buffer + i * 2;
            const double peak = std::max(std::fabs(frame[0]), std::fabs(frame[1]));
            if (peak * limit > 1)
                limit = 1 / peak;
            else if (limit < 1)
                limit = std::min(1.0, limit + (1 - limit) * 0.0005 + 1e-6);
            if (limit < 1) {
                frame[0] = (float)(frame[0] * limit);
                frame[1] = (float)(frame[1] * limit);
            }
        }
    }
    // Only for samples that were changed: untouched ones go to the device bit for bit
    void Dither(float* buffer, DWORD count)
    {
        for (DWORD s = 0; s < count * 2; ++s)
            buffer[s] = std::clamp(buffer[s] + (Noise() + Noise()) * ditherStep, -1.0f, 1.0f);
    }

    void AimHeadroom()
    {
        headroomTarget = equalizing ? std::pow(10.0, (preamp - (autoPreamp ? loudestBoost : 0)) / 20) : 1;
    }
    std::vector<float> scratch;
    Wasapi wasapi;
    bool exclusive = false;
    bool notifying = false;
    bool exclusiveReady = false;
    BASS_WASAPI_INFO output{};
    float exclusiveGain = 1;
    LPARAM session = 0;
    std::atomic<LPARAM> activeSession{0};
    std::atomic<DWORD> exclusiveDevice{0};
    std::atomic<bool> followsDefault{false};
    std::atomic<bool> defaultOutputChanged{false};

    // Everything above is shared with Fill, which runs on BASS's thread with the stream locked
    int rateCacheDevice = -1;
    std::map<DWORD, DWORD> exclusiveRates;

    struct Lock {
        HSTREAM out;
        explicit Lock(const Impl& impl) : out(impl.out) { BASS_ChannelLock(out, TRUE); }
        ~Lock() { BASS_ChannelLock(out, FALSE); }
    };

    void Post(AudioEvent event) { PostMessageW(window, message, (WPARAM)event, serial); }

    bool Ended() const { return silent > freq / 4; }  // longer than what BASS has waiting to be heard

    void Advance()
    {
        current = std::move(next);
        ++serial;
        Post(AudioEvent::Advanced);
    }

    void Fade(double seconds)  // current fades out under the song that takes its place
    {
        leaving = std::move(current);
        fadeFrames = std::max<QWORD>(1, (QWORD)(seconds * freq));
        faded = 0;
    }

    void Clear()
    {
        FreeExclusive();
        BASS_ChannelStop(out);
        Lock lock(*this);
        current.reset();
        next.reset();
        leaving.reset();
        silent = 0;
        paused = false;
    }

    void MixVoice(float* buffer, DWORD wanted, DWORD rate)
    {
        const double step = (double)voiceRate / rate;
        for (DWORD i = 0; voiceOn && i < wanted; ++i, voicePos += step) {
            const size_t at = (size_t)voicePos;
            if (at + 1 >= voice.size()) {
                voiceOn = false;
                break;
            }
            const float frac = (float)(voicePos - at);
            const float s = voice[at] + (voice[at + 1] - voice[at]) * frac;
            for (DWORD c = i * 2; c < i * 2 + 2; ++c)
                buffer[c] = std::clamp(buffer[c] + s, -1.0f, 1.0f);
        }
    }

    DWORD Fill(float* buffer, DWORD wanted, bool exclusiveOutput = false)
    {
        std::fill(buffer, buffer + wanted * 2, 0.0f);
        if (!current)
            return BASS_STREAMPROC_END;
        const DWORD rate = exclusiveOutput ? output.freq : freq;
        double left = current->length - current->Decoded(rate);
        // A different format gets a fresh exclusive attempt even after a track fell back to shared.
        const bool reopen = next && (exclusiveOutput ?
            next->resampledRate != rate && !next->Fits(rate, output.format) :
            exclusive && wasapi.module && next->CanTryExclusive() && !next->SameFormat(*current));
        double fade = exclusiveOutput || reopen ? 0 : std::min(crossfade, current->length / 2);
        if (!current->asked && left <= kNeedNextLead + fade) {
            current->asked = true;
            Post(AudioEvent::NeedNext);
        }
        if (next && fade > 0 && left > 0 && left <= std::min(fade, next->length / 2)) {
            Fade(left);
            Advance();
        }

        DWORD done = 0;
        while (done < wanted) {
            float* samples = buffer + done * 2;
            DWORD got = exclusiveOutput
                ? (current->resampler ? current->ReadMixer(samples, wanted - done) : current->ReadDirect(samples, wanted - done))
                : current->Read(samples, wanted - done, level);
            done += got;
            if (got)
                continue;
            if (!next || reopen)
                break;
            Advance();
        }
        if (leaving) {
            scratch.assign(wanted * 2, 0.0f);
            leaving->Read(scratch.data(), wanted, level);
            for (DWORD i = 0; i < wanted; ++i, ++faded) {
                double angle = std::min(1.0, (double)faded / fadeFrames) * kPi / 2;
                for (DWORD s = i * 2; s < i * 2 + 2; ++s)
                    buffer[s] = (float)(buffer[s] * std::sin(angle) + scratch[s] * std::cos(angle));
            }
            if (faded >= fadeFrames)
                leaving.reset();
        }
        if (exclusiveOutput) {
            const float step = 1000.0f / (rate * kVolumeSlideMs);
            for (DWORD i = 0; i < done; ++i) {
                exclusiveGain += std::clamp(volume - exclusiveGain, -step, step);
                buffer[i * 2] *= exclusiveGain;
                buffer[i * 2 + 1] *= exclusiveGain;
            }
            const bool voicing = voiceOn;
            MixVoice(buffer, wanted, rate);
            if (dither && ditherStep && (voicing || exclusiveGain != 1 || (current && current->resampler)))
                Dither(buffer, voicing ? wanted : done);
        } else {
            for (DWORD s = 0; s < wanted * 2; ++s) {
                if (gliding && s % 64 == 0)
                    Glide();
                headroom += (headroomTarget - headroom) * 0.001;  // about 10 ms, so a dragged slider never clicks
                double x = buffer[s] * headroom;
                for (Band& band : bands)
                    if (band.on)
                        x = band.Run(x, s & 1);
                buffer[s] = (float)x;
            }
            Limit(buffer, wanted);
        }

        // The end is told once the last of the song has been heard; a next song given before then still plays
        silent = done ? 0 : silent + wanted;
        if (silent > rate / 4) {
            Post(AudioEvent::Ended);
            return BASS_STREAMPROC_END;
        }
        return wanted * kFrame;
    }

    static DWORD CALLBACK FillProc(HSTREAM, void* buffer, DWORD length, void* user)
    {
        return ((Impl*)user)->Fill((float*)buffer, length / kFrame);
    }

    static DWORD CALLBACK ExclusiveFill(void* buffer, DWORD length, void* user)
    {
        auto& impl = *(Impl*)user;
        Lock lock(impl);
        if (impl.exclusiveReady && impl.silent <= impl.output.freq / 4)
            impl.Fill((float*)buffer, length / kFrame, true);
        else
            std::memset(buffer, 0, length);
        return length;
    }

    static void CALLBACK ExclusiveNotify(DWORD notify, DWORD device, void* user)
    {
        auto& impl = *(Impl*)user;
        char line[96];
        std::snprintf(line, sizeof line, "windows told us: notify %lu, device %lu (ours %lu)", (unsigned long)notify,
                      (unsigned long)device, (unsigned long)impl.exclusiveDevice);
        ExclusiveLog(line);
        if (notify == BASS_WASAPI_NOTIFY_DEFOUTPUT)
            impl.defaultOutputChanged = true;
        LPARAM currentSession = impl.activeSession;
        if (!currentSession)
            return;
        if (notify == BASS_WASAPI_NOTIFY_DEFOUTPUT && impl.followsDefault)
            currentSession = -currentSession;
        else if ((notify != BASS_WASAPI_NOTIFY_FAIL && notify != BASS_WASAPI_NOTIFY_DISABLED) ||
                 device != impl.exclusiveDevice)
            return;
        PostMessageW(impl.window, impl.message, (WPARAM)AudioEvent::ExclusiveDeviceChanged, currentSession);
    }

    void FreeExclusive()
    {
        if (activeSession) {
            wasapi.Free();
            activeSession = 0;
            exclusiveReady = false;
            output = {};
            current->StopResampling();
            if (next)
                next->StopResampling();
        }
    }

    DWORD FindExclusiveRate(DWORD device, DWORD nativeRate, bool nativeFailed)
    {
        if (!wasapi.CheckFormat)
            return 0;
        if (!nativeFailed && wasapi.CheckFormat(device, nativeRate, 2, BASS_WASAPI_EXCLUSIVE) != (DWORD)-1)
            return nativeRate;
        std::vector<DWORD> accepted;
        char line[96];
        if (nativeFailed) {
            std::snprintf(line, sizeof line, "  wanted %lu Hz stereo", (unsigned long)nativeRate);
            ExclusiveLog(line);
        }
        for (DWORD rate : {44100u, 48000u, 88200u, 96000u, 176400u, 192000u, 352800u}) {
            if (!nativeFailed && rate == nativeRate)
                continue;
            DWORD format = wasapi.CheckFormat(device, rate, 2, BASS_WASAPI_EXCLUSIVE);
            if (nativeFailed) {
                std::snprintf(line, sizeof line, "  device takes %lu Hz stereo exclusively: format %d",
                              (unsigned long)rate, (int)format);
                ExclusiveLog(line);
            }
            if (rate != nativeRate && (format != (DWORD)-1 || (!nativeFailed && rate == output.freq)))
                accepted.push_back(rate);
        }
        return PickExclusiveRate(nativeRate, accepted);
    }

    void PrepareExclusiveNext(Track& track)
    {
        if (track.format.freq == output.freq || !track.CanTryExclusive())
            return;
        const auto cached = exclusiveRates.find(track.format.freq);
        if (cached != exclusiveRates.end()) {
            if (cached->second == output.freq)
                track.Resample(output.freq, false);
        } else if (FindExclusiveRate(exclusiveDevice, track.format.freq, false) == output.freq) {
            track.Resample(output.freq);
        }
    }

    bool TryExclusive(double seconds)
    {
        if (!exclusive || !wasapi.module || !current->CanTryExclusive()) {
            if (exclusive)
                ExclusiveLog(!wasapi.module ? "basswasapi.dll not loaded" : "song format cannot go exclusive");
            return false;
        }
        int device = -1;
        DWORD sharedDevice = BASS_ChannelGetDevice(out);
        if (sharedDevice > kDefaultDevice && sharedDevice != (DWORD)-1) {
            BASS_DEVICEINFO shared;
            if (!BASS_GetDeviceInfo(sharedDevice, &shared) || !shared.driver)
                return false;
            BASS_WASAPI_DEVICEINFO info;
            for (device = 0;; ++device) {
                if (!wasapi.GetDeviceInfo(device, &info))
                    return false;
                if ((info.flags & BASS_DEVICE_ENABLED) && !(info.flags & (BASS_DEVICE_INPUT | BASS_DEVICE_LOOPBACK)) &&
                    info.id && std::strcmp(info.id, shared.driver) == 0)
                    break;
            }
        }
        if (!notifying)
            notifying = wasapi.SetNotify(ExclusiveNotify, this) != FALSE;
        if (!notifying) {
            ExclusiveLog("SetNotify failed", BASS_ErrorGetCode());
            return false;
        }
        auto init = [&](DWORD rate) {
            return wasapi.Init(device, rate, 2, BASS_WASAPI_EXCLUSIVE | BASS_WASAPI_BUFFER,
                               0.10f, 0, ExclusiveFill, this) != FALSE;
        };
        const bool defaultChanged = defaultOutputChanged.exchange(false);
        if (device != rateCacheDevice || (device == -1 && defaultChanged)) {
            exclusiveRates.clear();
            rateCacheDevice = device;
        }
        const DWORD nativeRate = current->format.freq;
        const auto cached = exclusiveRates.find(nativeRate);
        if (cached != exclusiveRates.end()) {
            const DWORD rate = cached->second;
            if (current->Resample(rate, false) && init(rate) && StartExclusive(device, rate, seconds, true))
                return true;
            ExclusiveLog("cached exclusive rate failed; retrying negotiation", BASS_ErrorGetCode());
            exclusiveRates.erase(nativeRate);
            current->StopResampling();
        }
        DWORD rate = nativeRate;
        if (!init(rate)) {
            ExclusiveLog("BASS_WASAPI_Init failed", BASS_ErrorGetCode());
            rate = FindExclusiveRate((DWORD)device, rate, true);
            if (!rate)
                return false;
            if (!current->Resample(rate)) {
                ExclusiveLog("could not create exclusive resampler", BASS_ErrorGetCode());
                return false;
            }
            if (!init(rate)) {
                ExclusiveLog("BASS_WASAPI_Init failed at resampled rate", BASS_ErrorGetCode());
                return false;
            }
        }
        return StartExclusive(device, rate, seconds);
    }

    bool StartExclusive(int device, DWORD rate, double seconds, bool cached = false)
    {
        const DWORD openedDevice = wasapi.GetDevice();
        const bool deviceChanged = openedDevice != exclusiveDevice;
        if (deviceChanged)
            exclusiveRates.clear();
        if (!wasapi.GetInfo(&output) || output.chans != 2 || output.freq != rate ||
            (cached && deviceChanged) ||
            (!current->resampler && !current->Fits(output.freq, output.format)) ||
            !current->Seek(seconds)) {
            ExclusiveLog("opened, but format or seek did not fit", BASS_ErrorGetCode());
            wasapi.Free();
            output = {};
            return false;
        }
        ditherStep = output.format == BASS_WASAPI_FORMAT_16BIT ? 1.0f / 32768 :
                     output.format == BASS_WASAPI_FORMAT_24BIT ? 1.0f / 8388608 : 0;
        followsDefault = device == -1;
        exclusiveDevice = openedDevice;
        exclusiveGain = volume;
        activeSession = ++session;
        if (wasapi.Start()) {
            if (current->resampler)
                exclusiveRates[current->format.freq] = rate;
            if (next)
                PrepareExclusiveNext(*next);
            // Start can request a buffer before returning, including when it fails.
            Lock lock(*this);
            exclusiveReady = true;
            return true;
        }
        FreeExclusive();
        return false;
    }

    // Exclusive mode leaves BASS's own output stopped (BASS_ERROR_START), so start it and try again
    bool PlayOut(BOOL restart)
    {
        if (BASS_ChannelPlay(out, restart))
            return true;
        return BASS_ErrorGetCode() == BASS_ERROR_START && BASS_Start() && BASS_ChannelPlay(out, restart);
    }

    bool StartOutput(double seconds, bool allowExclusive = true)
    {
        FreeExclusive();
        BASS_ChannelStop(out);
        leaving.reset();
        silent = 0;
        spectra.clear();
        if (allowExclusive && TryExclusive(seconds))
            return true;
        current->StopResampling();
        if (!current->Seek(seconds))
            return false;
        BASS_ChannelSetAttribute(out, BASS_ATTRIB_VOL, volume);
        return PlayOut(TRUE);
    }

    DWORD OutputData(void* buffer, DWORD length) const
    {
        return activeSession ? wasapi.GetData(buffer, length) : BASS_ChannelGetData(out, buffer, length);
    }

    // The fade after Pause has ended
    static void CALLBACK VolumeReached(HSYNC, DWORD out, DWORD, void* user)
    {
        Lock lock(*(Impl*)user);
        if (((Impl*)user)->paused)
            BASS_ChannelPause(out);
    }

    // The output was unplugged: carry on with the Windows default
    static void CALLBACK DeviceLost(HSYNC, DWORD out, DWORD, void* user)
    {
        if (((Impl*)user)->activeSession)
            return;
        InitDevice(kDefaultDevice, nullptr);
        BASS_ChannelSetDevice(out, kDefaultDevice);
        if (!((Impl*)user)->paused)
            BASS_ChannelPlay(out, FALSE);
    }
};

Audio::Audio() : impl_(std::make_unique<Impl>()) {}
Audio::~Audio() { Close(); }

bool Audio::Open(HWND window, UINT message, const std::wstring& deviceName, bool silent)
{
    BASS_SetConfig(BASS_CONFIG_UNICODE, TRUE);
    BASS_SetConfig(BASS_CONFIG_DEV_DEFAULT, TRUE);
    BASS_SetConfig(BASS_CONFIG_BUFFER, 200);
    BASS_SetConfig(BASS_CONFIG_UPDATEPERIOD, 20);
    int device = silent ? 0 : kDefaultDevice;
    if (!silent)
        EachDevice([&](int i, const std::wstring& name) { device = name == deviceName ? i : device; });
    if (!InitDevice(device, window) && (silent || !InitDevice(device = kDefaultDevice, window)))
        return false;
    BASS_SetDevice(device);
    BASS_PluginLoad("bassflac.dll", 0);

    BASS_INFO info;
    if (BASS_GetInfo(&info) && info.freq)
        impl_->freq = info.freq;
    impl_->window = window;
    impl_->message = message;
    impl_->out = BASS_StreamCreate(impl_->freq, 2, BASS_SAMPLE_FLOAT, Impl::FillProc, impl_.get());
    BASS_ChannelSetSync(impl_->out, BASS_SYNC_DEV_FAIL | BASS_SYNC_THREAD, 0, Impl::DeviceLost, impl_.get());
    BASS_ChannelSetSync(impl_->out, BASS_SYNC_SLIDE | BASS_SYNC_THREAD, 0, Impl::VolumeReached, impl_.get());
    if (impl_->out)
        impl_->wasapi.Load(silent);
    return impl_->out != 0;
}

void Audio::Close()
{
    impl_->StopScan();  // before BASS goes away
    if (!impl_->out)
        return;
    impl_->Clear();
    impl_->exclusiveRates.clear();
    if (impl_->notifying) {
        impl_->wasapi.SetNotify(nullptr, nullptr);
        impl_->notifying = false;
    }
    impl_->wasapi.Unload();
    BASS_StreamFree(impl_->out);
    impl_->out = 0;
    BASS_DEVICEINFO info;
    for (int i = 0; BASS_GetDeviceInfo(i, &info); ++i)
        if (info.flags & BASS_DEVICE_INIT && BASS_SetDevice(i))
            BASS_Free();
}

bool Audio::Play(const std::wstring& path, bool startPaused)
{
    auto track = std::make_unique<Track>(path, impl_->freq);
    impl_->spectra.clear();  // a new song starts with no history
    if (track->length > 0 && !startPaused && !(impl_->exclusive && ExclusiveAvailable()) && Playing()) {
        double heard = Position();
        Impl::Lock lock(*impl_);
        ++impl_->serial;
        impl_->next.reset();
        impl_->silent = 0;
        impl_->current->Seek(heard);
        impl_->Fade(kSkipFade);
        impl_->current = std::move(track);
        BASS_ChannelSetPosition(impl_->out, 0, BASS_POS_BYTE);
        return true;
    }
    impl_->Clear();
    ++impl_->serial;
    if (track->length <= 0)
        return false;
    impl_->current = std::move(track);
    impl_->paused = startPaused;
    if (startPaused) {
        BASS_ChannelSetAttribute(impl_->out, BASS_ATTRIB_VOL, impl_->volume);
        return true;
    }
    if (impl_->exclusive && ExclusiveAvailable())
        return impl_->StartOutput(0);
    BASS_ChannelSetAttribute(impl_->out, BASS_ATTRIB_VOL, impl_->volume);
    return impl_->PlayOut(TRUE);
}

bool Audio::SetNext(const std::wstring& path)
{
    auto track = path.empty() ? nullptr : std::make_unique<Track>(path, impl_->freq);
    bool ok = !track || track->length > 0;
    if (!ok)
        track.reset();
    if (track && ExclusiveActive())
        impl_->PrepareExclusiveNext(*track);
    Impl::Lock lock(*impl_);
    std::swap(impl_->next, track);
    return ok;
}

bool Audio::PlayVoice(const std::wstring& path)
{
    if (!impl_ || !Playing() || impl_->paused || !ExclusiveActive())
        return false;
    HSTREAM stream = BASS_StreamCreateFile(FALSE, path.c_str(), 0, 0, BASS_STREAM_DECODE | BASS_SAMPLE_FLOAT | BASS_UNICODE);
    if (!stream)
        return false;
    BASS_CHANNELINFO info{};
    std::vector<float> mono;
    const QWORD bytes = BASS_ChannelGetLength(stream, BASS_POS_BYTE);
    bool ok = BASS_ChannelGetInfo(stream, &info) && info.chans > 0 && bytes != (QWORD)-1 && bytes < 64u * 1024 * 1024;
    if (ok) {
        std::vector<float> all(bytes / sizeof(float));
        const DWORD got = BASS_ChannelGetData(stream, all.data(), (DWORD)(all.size() * sizeof(float)));
        ok = got != (DWORD)-1;
        if (ok) {
            all.resize(got / sizeof(float));
            mono.assign(all.size() / info.chans, 0.0f);
            for (size_t f = 0; f < mono.size(); ++f) {
                float sum = 0;
                for (DWORD c = 0; c < info.chans; ++c)
                    sum += all[f * info.chans + c];
                mono[f] = sum / info.chans;
            }
        }
    }
    BASS_StreamFree(stream);
    if (!ok || mono.size() < 2)
        return false;
    Audio::Impl::Lock lock(*impl_);
    impl_->voice = std::move(mono);
    impl_->voiceRate = info.freq;
    impl_->voicePos = 0;
    impl_->voiceOn = true;
    return true;
}

void Audio::StopVoice()
{
    if (!impl_)
        return;
    Audio::Impl::Lock lock(*impl_);
    impl_->voiceOn = false;
}

bool Audio::VoicePlaying() const
{
    if (!impl_)
        return false;
    Audio::Impl::Lock lock(*impl_);
    return impl_->voiceOn;
}

double Audio::VoicePosition() const
{
    if (!impl_)
        return 0;
    Audio::Impl::Lock lock(*impl_);
    return impl_->voiceRate ? impl_->voicePos / impl_->voiceRate : 0;
}

void Audio::Pause()
{
    if (Playing()) {
        if (ExclusiveActive()) {
            const double heard = Position();
            impl_->FreeExclusive();
            impl_->current->Seek(heard);
            impl_->silent = 0;
            impl_->paused = true;
            BASS_ChannelSetAttribute(impl_->out, BASS_ATTRIB_VOL, 0);
            return;
        }
        impl_->paused = true;
        BASS_ChannelSlideAttribute(impl_->out, BASS_ATTRIB_VOL, 0, kVolumeSlideMs);
    }
}

void Audio::Resume()
{
    if (Paused()) {
        if (impl_->exclusive && ExclusiveAvailable()) {
            const double heard = Position();
            impl_->paused = false;
            impl_->StartOutput(heard);
            return;
        }
        Impl::Lock lock(*impl_);
        impl_->paused = false;
        impl_->PlayOut(FALSE);
        BASS_ChannelSlideAttribute(impl_->out, BASS_ATTRIB_VOL, impl_->volume, kVolumeSlideMs);
    }
}

void Audio::Stop() { impl_->Clear(); }

bool Audio::Playing() const
{
    Impl::Lock lock(*impl_);
    if (ExclusiveActive())
        return impl_->current && impl_->silent <= impl_->output.freq / 4;
    DWORD state = BASS_ChannelIsActive(impl_->out);
    return !impl_->paused && !impl_->Ended() && (state == BASS_ACTIVE_PLAYING || state == BASS_ACTIVE_STALLED);
}

bool Audio::Paused() const { return impl_->paused; }

LONG Audio::Serial() const
{
    Impl::Lock lock(*impl_);
    return impl_->serial;
}

double Audio::Position() const
{
    const bool exclusiveOutput = ExclusiveActive();
    DWORD waiting = exclusiveOutput ? impl_->OutputData(nullptr, BASS_DATA_AVAILABLE) : 0;
    Impl::Lock lock(*impl_);
    if (!impl_->current)
        return 0;
    if (!exclusiveOutput)
        waiting = impl_->OutputData(nullptr, BASS_DATA_AVAILABLE);
    if (waiting == (DWORD)-1)
        waiting = exclusiveOutput ? impl_->output.buflen : 0;
    const DWORD rate = exclusiveOutput ? impl_->output.freq : impl_->freq;
    double unheard = (double)waiting / kFrame / rate;
    return std::clamp(impl_->current->Decoded(rate) - unheard, 0.0, impl_->current->length);
}

double Audio::Duration() const
{
    Impl::Lock lock(*impl_);
    return impl_->current ? impl_->current->length : 0;
}

bool Audio::SetPosition(double seconds)
{
    if (ExclusiveActive())
        return impl_->StartOutput(seconds);
    Impl::Lock lock(*impl_);
    if (!impl_->current || !impl_->current->Seek(seconds))
        return false;
    impl_->leaving.reset();
    impl_->silent = 0;
    impl_->spectra.clear();  // what the bars saw before the jump is not what is heard after it
    BASS_ChannelSetPosition(impl_->out, 0, BASS_POS_BYTE);  // drops what was buffered
    return true;
}

void Audio::SetVolume(float level)
{
    {
        Impl::Lock lock(*impl_);
        impl_->volume = level;
    }
    if (!ExclusiveActive() && !impl_->paused)
        BASS_ChannelSlideAttribute(impl_->out, BASS_ATTRIB_VOL, level, kVolumeSlideMs);
}

void Audio::SetLoudnessCache(const std::wstring& file) { loudnessCache.Open(file); }

bool Audio::LevelDb(double& db, bool& measuring) const
{
    if (ExclusiveActive())
        return false;
    Impl::Lock lock(*impl_);
    if (!impl_->level || !impl_->current)
        return false;
    measuring = !impl_->current->known;
    const double gain = impl_->current->levelled;
    db = gain > 0 ? 20 * std::log10(gain) : 0;
    return true;
}

void Audio::ScanLibrary(std::vector<std::wstring> paths)
{
    impl_->StopScan();
    if (paths.empty() || !impl_->out)
        return;
    impl_->scanning = true;
    impl_->scan = std::thread(&Impl::Scan, impl_.get(), std::move(paths));
}

bool Audio::Scanning() const { return impl_->scanning; }

void Audio::SetLevelling(bool on)
{
    Impl::Lock lock(*impl_);
    impl_->level = on;
}

void Audio::SetCrossfade(double seconds)
{
    Impl::Lock lock(*impl_);
    impl_->crossfade = seconds;
}

void Audio::SetSpectrumDelay(int ms)
{
    impl_->spectrumDelayMs = std::clamp(ms, 0, 400);
    impl_->spectra.clear();
}

void Audio::SetEqualizer(bool on, const std::array<float, kBands>& gains)
{
    Impl::Lock lock(*impl_);
    impl_->gains = gains;
    impl_->equalizing = on;
    impl_->AimEqualizer();
}

void Audio::SetEqualizerShape(const std::array<float, kBands>& hz, const std::array<float, kBands>& q,
                              const std::array<int, kBands>& types)
{
    Impl::Lock lock(*impl_);
    for (int i = 0; i < kBands; ++i) {
        impl_->wanted_[i].hz = std::clamp(hz[i], 20.0f, 20000.0f);
        impl_->wanted_[i].q = std::clamp(q[i], 0.2f, 10.0f);
        impl_->wanted_[i].type = std::clamp(types[i], 0, 2);
    }
    impl_->AimEqualizer();
}

void Audio::SetDither(bool on)
{
    Impl::Lock lock(*impl_);
    impl_->dither = on;
}

void Audio::SetPreamp(float db, bool automatic)
{
    Impl::Lock lock(*impl_);
    impl_->preamp = std::clamp(db, -12.0f, 12.0f);
    impl_->autoPreamp = automatic;
    impl_->AimHeadroom();
}

// Each part of the spectrum is read through a window that suits it: the bass needs a long one to be told apart, while a
// window that long smears a snare or a hi-hat over a tenth of a second. The shorter windows react sooner, and look less far
// ahead of what is heard, so each part is shown a little less late to line up with the bass.
static const struct SpectrumWindow {
    DWORD flag;
    int size;        // samples in the window
    int firstBand;   // the first of the 32 bands it serves
    int aheadMs;     // how much sooner than the long window it shows a sound
} kSpectrumWindows[] = {{BASS_DATA_FFT4096, 4096, 0, 0}, {BASS_DATA_FFT2048, 2048, 12, 45}, {BASS_DATA_FFT1024, 1024, 20, 66}};

std::array<float, Audio::kSpectrum> Audio::Spectrum() const
{
    std::array<float, kSpectrum> levels{};
    float fft[2048];
    if (!Playing()) {
        impl_->spectra.clear();
        return levels;
    }
    const DWORD rate = ExclusiveActive() ? impl_->output.freq : impl_->freq;
    for (const SpectrumWindow& window : kSpectrumWindows) {
        if (impl_->OutputData(fft, window.flag) == (DWORD)-1) {
            impl_->spectra.clear();
            return levels;
        }
        auto bin = [&](int edge) { return 50 * std::pow(320.0, (double)edge / kSpectrum) * window.size / rate; };
        const int half = window.size / 2;
        const int end = (&window + 1) != std::end(kSpectrumWindows) ? (&window + 1)->firstBand : kSpectrum;
        for (int i = window.firstBand; i < end; ++i) {
            int first = std::clamp((int)std::lround(bin(i)), 1, half - 1);
            int last = std::clamp((int)std::lround(bin(i + 1)), first + 1, half);
            double peak = *std::max_element(fft + first, fft + last);
            double db = 20 * std::log10(peak + 1e-6) + 0.8 * i;  // music gets quieter towards the treble
            levels[i] = (float)std::pow(std::clamp((db + 60) / 50, 0.0, 1.0), 1.6);
        }
    }
    // BASS's windows look ahead of what is heard: a tone shows up about 80 ms early. Show what they saw that long ago.
    using Clock = std::chrono::steady_clock;
    auto& seen = impl_->spectra;
    seen.push_back({Clock::now(), levels});
    const auto now = Clock::now();
    auto age = [&](size_t i) { return std::chrono::duration<double, std::milli>(now - seen[i].first).count(); };
    // forget what is older than the longest delay needs
    while (seen.size() > 1 && age(1) >= impl_->spectrumDelayMs)
        seen.pop_front();
    if (age(0) < impl_->spectrumDelayMs)
        return {};  // the first moments of a song: nothing has been heard yet
    std::array<float, kSpectrum> shown{};
    for (const SpectrumWindow& window : kSpectrumWindows) {
        const double delay = std::max(0, impl_->spectrumDelayMs - window.aheadMs);
        // the nearest of the readings kept to that delay
        size_t pick = 0;
        for (size_t i = 0; i < seen.size(); ++i)
            if (std::fabs(age(i) - delay) < std::fabs(age(pick) - delay))
                pick = i;
        const int end = (&window + 1) != std::end(kSpectrumWindows) ? (&window + 1)->firstBand : kSpectrum;
        for (int i = window.firstBand; i < end; ++i)
            shown[i] = seen[pick].second[i];
    }
    return shown;
}

int Audio::Waveform(float* stereo, int frames) const
{
    if (!Playing())
        return 0;
    DWORD got = impl_->OutputData(stereo, (DWORD)(frames * kFrame) | BASS_DATA_FLOAT);
    return got == (DWORD)-1 ? 0 : (int)(got / (2 * sizeof(float)));
}

std::vector<std::wstring> Audio::Devices() const
{
    std::vector<std::wstring> names;
    EachDevice([&](int, const std::wstring& name) { names.push_back(name); });
    return names;
}

std::wstring Audio::Device() const
{
    std::wstring current;
    int device = (int)BASS_ChannelGetDevice(impl_->out);
    EachDevice([&](int i, const std::wstring& name) { current = i == device ? name : current; });
    return current;
}

bool Audio::SetDevice(const std::wstring& name)
{
    int device = name.empty() ? kDefaultDevice : 0;
    EachDevice([&](int i, const std::wstring& found) { device = found == name ? i : device; });
    // The previous output stays open until Close, because closing it would also free the songs opened on it
    if (!device || !InitDevice(device, impl_->window))
        return false;
    const DWORD previous = BASS_ChannelGetDevice(impl_->out);
    const bool restart = impl_->exclusive && ExclusiveAvailable() && Playing();
    const double heard = restart ? Position() : 0;
    if (restart)
        impl_->FreeExclusive();
    const bool moved = BASS_ChannelSetDevice(impl_->out, device) != FALSE;
    if (moved && previous != (DWORD)device)
        impl_->exclusiveRates.clear();
    if (restart)
        impl_->StartOutput(heard);
    return moved;
}

void Audio::SetExclusive(bool on)
{
    if (impl_->exclusive == on)
        return;
    {
        Impl::Lock lock(*impl_);
        impl_->exclusive = on;
    }
    if (!on)
        impl_->exclusiveRates.clear();
    if ((ExclusiveActive() || (on && ExclusiveAvailable())) && Playing())
        impl_->StartOutput(Position());
}

bool Audio::ExclusiveAvailable() const { return impl_->wasapi.module != nullptr; }
bool Audio::ExclusiveActive() const { return impl_->activeSession != 0; }

void Audio::OnExclusiveDeviceChange(LPARAM session)
{
    const bool defaultChanged = session < 0;
    if (!session || impl_->activeSession != (defaultChanged ? -session : session))
        return;
    ExclusiveLog(defaultChanged ? "restarting: the default output changed" : "restarting: our exclusive output was lost");
    impl_->exclusiveRates.clear();
    const double heard = Position();
    impl_->FreeExclusive();
    if (!defaultChanged && BASS_ChannelGetDevice(impl_->out) != 0 && InitDevice(kDefaultDevice, impl_->window))
        BASS_ChannelSetDevice(impl_->out, kDefaultDevice);
    impl_->StartOutput(heard, defaultChanged);
}
