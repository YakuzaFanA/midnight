#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <string>
#include <vector>

#include "audio.h"
#include "loudness.h"
#include "bass.h"
#include "basswasapi.h"

void TestWriteExclusiveLog(const std::wstring& path, const char* why);

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr UINT kAudioMsg = WM_APP + 1;

int gFailures = 0;

#define CHECK(cond)                                                               \
    do {                                                                          \
        if (!(cond)) {                                                            \
            printf("FAIL line %d: %s\n", __LINE__, #cond);                        \
            ++gFailures;                                                          \
        }                                                                         \
    } while (0)

struct RecordedEvent {
    AudioEvent kind;
    LONG serial;
    ULONGLONG tickMs;
};

struct WindowState {
    std::vector<RecordedEvent> events;
};

LRESULT CALLBACK TestWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == kAudioMsg) {
        auto* state = reinterpret_cast<WindowState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (state)
            state->events.push_back({static_cast<AudioEvent>(wParam), static_cast<LONG>(lParam), GetTickCount64()});
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

struct MessageWindow {
    HWND hwnd = nullptr;
    WindowState state;

    bool Create()
    {
        WNDCLASSW wc{};
        wc.lpfnWndProc = TestWndProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"MidnightAudioTestWindow";
        RegisterClassW(&wc);
        hwnd = CreateWindowExW(0, wc.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, wc.hInstance, nullptr);
        if (!hwnd)
            return false;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&state));
        return true;
    }

    ~MessageWindow()
    {
        if (hwnd)
            DestroyWindow(hwnd);
    }

    void ClearEvents()
    {
        MSG msg;
        while (PeekMessageW(&msg, hwnd, 0, 0, PM_REMOVE)) {
        }
        state.events.clear();
    }

    void Pump(DWORD ms)
    {
        ULONGLONG end = GetTickCount64() + ms;
        for (;;) {
            MSG msg;
            while (PeekMessageW(&msg, hwnd, 0, 0, PM_REMOVE)) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            ULONGLONG now = GetTickCount64();
            if (now >= end)
                break;
            DWORD wait = static_cast<DWORD>(std::min<ULONGLONG>(end - now, 20));
            MsgWaitForMultipleObjects(0, nullptr, FALSE, wait, QS_POSTMESSAGE | QS_SENDMESSAGE);
        }
    }

    template <class Pred>
    bool WaitUntil(DWORD timeoutMs, Pred&& pred)
    {
        ULONGLONG end = GetTickCount64() + timeoutMs;
        for (;;) {
            MSG msg;
            while (PeekMessageW(&msg, hwnd, 0, 0, PM_REMOVE)) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            if (pred(state.events))
                return true;
            ULONGLONG now = GetTickCount64();
            if (now >= end) {
                printf("  [WaitUntil timeout %lums, events=%zu:", timeoutMs, state.events.size());
                for (const auto& e : state.events)
                    printf(" (%d,%ld)", static_cast<int>(e.kind), e.serial);
                printf("]\n");
                return false;
            }
            DWORD wait = static_cast<DWORD>(std::min<ULONGLONG>(end - now, 15));
            MsgWaitForMultipleObjects(0, nullptr, FALSE, wait, QS_POSTMESSAGE | QS_SENDMESSAGE);
        }
    }
};

struct WasapiStub {
    bool missingExport = false, busy = false, wrongRate = false, startFails = false;
    bool open = false, pullOnFree = false, dataLost = false;
    int inits = 0, starts = 0, frees = 0, unloads = 0, fftReads = 0;
    int formatChecks = 0;
    std::vector<DWORD> initRates;
    DWORD rate = 0;
    std::vector<DWORD> rates;
    WASAPIPROC* fill = nullptr;
    WASAPINOTIFYPROC* notify = nullptr;
    void* user = nullptr;
    void* notifyUser = nullptr;
    std::vector<float> samples;

    void Pull(DWORD frames)
    {
        CHECK(open && fill);
        samples.resize(frames * 2);
        DWORD bytes = DWORD(samples.size() * sizeof(float));
        CHECK(fill(samples.data(), bytes, user) == bytes);
    }
};

WasapiStub* wasapiStub = nullptr;

BOOL WINAPI StubInit(int device, DWORD rate, DWORD chans, DWORD flags, float, float, WASAPIPROC* fill, void* user)
{
    auto& stub = *wasapiStub;
    CHECK(!stub.open && device == -1 && chans == 2);
    CHECK((flags & (BASS_WASAPI_EXCLUSIVE | BASS_WASAPI_BUFFER)) == (BASS_WASAPI_EXCLUSIVE | BASS_WASAPI_BUFFER));
    CHECK(!(flags & (BASS_WASAPI_AUTOFORMAT | BASS_WASAPI_DITHER)));
    ++stub.inits;
    stub.initRates.push_back(rate);
    stub.rate = rate;
    stub.fill = fill;
    stub.user = user;
    return stub.open = !stub.busy && (stub.rates.empty() ||
        std::find(stub.rates.begin(), stub.rates.end(), rate) != stub.rates.end());
}

DWORD WINAPI StubCheckFormat(DWORD, DWORD rate, DWORD chans, DWORD flags)
{
    CHECK(chans == 2 && flags == BASS_WASAPI_EXCLUSIVE);
    auto& stub = *wasapiStub;
    ++stub.formatChecks;
    const bool supported = stub.rates.empty() ? !stub.busy :
        std::find(stub.rates.begin(), stub.rates.end(), rate) != stub.rates.end();
    return supported ? BASS_WASAPI_FORMAT_16BIT : (DWORD)-1;
}

BOOL WINAPI StubFree()
{
    auto& stub = *wasapiStub;
    CHECK(stub.open);
    if (stub.pullOnFree)
        stub.Pull(64);
    stub.open = false;
    ++stub.frees;
    return TRUE;
}

BOOL WINAPI StubStart()
{
    auto& stub = *wasapiStub;
    ++stub.starts;
    if (stub.startFails)
        stub.Pull(4096);
    return !stub.startFails;
}

BOOL WINAPI StubGetInfo(BASS_WASAPI_INFO* info)
{
    auto& stub = *wasapiStub;
    *info = {BASS_WASAPI_EXCLUSIVE, stub.wrongRate ? 32000 : stub.rate, 2, BASS_WASAPI_FORMAT_16BIT, 1024};
    return TRUE;
}

DWORD WINAPI StubGetDevice() { return 3; }
BOOL WINAPI StubGetDeviceInfo(DWORD, BASS_WASAPI_DEVICEINFO*) { return FALSE; }

BOOL WINAPI StubSetNotify(WASAPINOTIFYPROC* notify, void* user)
{
    wasapiStub->notify = notify;
    wasapiStub->notifyUser = user;
    return TRUE;
}

DWORD WINAPI StubGetData(void* buffer, DWORD length)
{
    auto& stub = *wasapiStub;
    CHECK(stub.open);
    if (!buffer)
        return stub.dataLost ? (DWORD)-1 : 0;
    // the spectrum asks for three window sizes: each gives half as many values as it has samples
    for (DWORD window : {4096, 2048, 1024}) {
        const DWORD flag = window == 4096 ? BASS_DATA_FFT4096 : (window == 2048 ? BASS_DATA_FFT2048 : BASS_DATA_FFT1024);
        if (length == flag) {
            std::fill_n((float*)buffer, window / 2, 0.1f);
            ++stub.fftReads;
            return window * 2 * sizeof(float);
        }
    }
    DWORD bytes = std::min(length & ~BASS_DATA_FLOAT, DWORD(stub.samples.size() * sizeof(float)));
    std::memcpy(buffer, stub.samples.data(), bytes);
    return bytes;
}

struct TempDir {
    std::wstring path;

    bool Create()
    {
        wchar_t base[MAX_PATH]{};
        DWORD len = GetTempPathW(MAX_PATH, base);
        if (len == 0 || len >= MAX_PATH)
            return false;
        path = std::wstring(base) + L"midnight_audio_test_" + std::to_wstring(GetCurrentProcessId());
        CreateDirectoryW(path.c_str(), nullptr);
        return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
    }

    ~TempDir()
    {
        if (path.empty())
            return;
        WIN32_FIND_DATAW fd{};
        HANDLE h = FindFirstFileW((path + L"\\*").c_str(), &fd);
        if (h != INVALID_HANDLE_VALUE) {
            do {
                if (wcscmp(fd.cFileName, L".") != 0 && wcscmp(fd.cFileName, L"..") != 0)
                    DeleteFileW((path + L"\\" + fd.cFileName).c_str());
            } while (FindNextFileW(h, &fd));
            FindClose(h);
        }
        RemoveDirectoryW(path.c_str());
    }
};

bool WriteBytes(const std::wstring& path, const std::vector<uint8_t>& bytes)
{
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE)
        return false;
    DWORD written = 0;
    BOOL ok = WriteFile(f, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr);
    CloseHandle(f);
    return ok && written == bytes.size();
}

void AppendLe16(std::vector<uint8_t>& out, uint16_t v)
{
    out.push_back(static_cast<uint8_t>(v & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
}

void AppendLe32(std::vector<uint8_t>& out, uint32_t v)
{
    out.push_back(static_cast<uint8_t>(v & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
}

// Nearly silent, with one loud 1 kHz tone from 1.0 s to 1.3 s
bool WriteBurstWav(const std::wstring& path, double hz = 1000.0)
{
    const int rate = 44100;
    const uint32_t frames = rate * 3 / 2;
    std::vector<uint8_t> out{'R', 'I', 'F', 'F'};
    AppendLe32(out, 36 + frames * 4);
    out.insert(out.end(), {'W', 'A', 'V', 'E', 'f', 'm', 't', ' '});
    AppendLe32(out, 16);
    AppendLe16(out, 1);
    AppendLe16(out, 2);
    AppendLe32(out, rate);
    AppendLe32(out, rate * 4);
    AppendLe16(out, 4);
    AppendLe16(out, 16);
    out.insert(out.end(), {'d', 'a', 't', 'a'});
    AppendLe32(out, frames * 4);
    for (uint32_t i = 0; i < frames; ++i) {
        const bool tone = i >= rate && i < rate * 13 / 10;
        const uint16_t sample = tone ? (uint16_t)(int16_t)std::lround(26000 * std::sin(2.0 * kPi * hz * i / rate)) : 0;
        AppendLe16(out, sample);
        AppendLe16(out, sample);
    }
    return WriteBytes(path, out);
}

bool WriteSineWav(const std::wstring& path, int sampleRate, int channels, double durationSec, double freqHz,
                  double amplitude = 0.5)
{
    uint32_t frames = static_cast<uint32_t>(std::round(sampleRate * durationSec));
    uint32_t dataBytes = frames * static_cast<uint32_t>(channels) * 2u;
    std::vector<uint8_t> out;
    out.reserve(44 + dataBytes);

    out.insert(out.end(), {'R', 'I', 'F', 'F'});
    AppendLe32(out, 36 + dataBytes);
    out.insert(out.end(), {'W', 'A', 'V', 'E'});
    out.insert(out.end(), {'f', 'm', 't', ' '});
    AppendLe32(out, 16);
    AppendLe16(out, 1);
    AppendLe16(out, static_cast<uint16_t>(channels));
    AppendLe32(out, static_cast<uint32_t>(sampleRate));
    AppendLe32(out, static_cast<uint32_t>(sampleRate * channels * 2));
    AppendLe16(out, static_cast<uint16_t>(channels * 2));
    AppendLe16(out, 16);
    out.insert(out.end(), {'d', 'a', 't', 'a'});
    AppendLe32(out, dataBytes);

    for (uint32_t i = 0; i < frames; ++i) {
        double s = amplitude * std::sin(2.0 * kPi * freqHz * static_cast<double>(i) / sampleRate);
        int sample = static_cast<int>(std::round(std::clamp(s, -1.0, 1.0) * 32767.0));
        uint16_t u = static_cast<uint16_t>(static_cast<int16_t>(sample));
        for (int ch = 0; ch < channels; ++ch)
            AppendLe16(out, u);
    }
    return WriteBytes(path, out);
}

uint8_t FlacCrc8(const uint8_t* data, size_t len)
{
    uint8_t crc = 0;
    for (size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int b = 0; b < 8; ++b)
            crc = (crc & 0x80) ? static_cast<uint8_t>((crc << 1) ^ 0x07) : static_cast<uint8_t>(crc << 1);
    }
    return crc;
}

uint16_t FlacCrc16(const uint8_t* data, size_t len)
{
    uint16_t crc = 0;
    for (size_t i = 0; i < len; ++i) {
        crc ^= static_cast<uint16_t>(data[i]) << 8;
        for (int b = 0; b < 8; ++b)
            crc = (crc & 0x8000) ? static_cast<uint16_t>((crc << 1) ^ 0x8005) : static_cast<uint16_t>(crc << 1);
    }
    return crc;
}

bool WriteSineFlac44100Stereo(const std::wstring& path, uint32_t blocks, double freqHz, double amplitude = 0.5)
{
    constexpr uint32_t kBlock = 4096;
    constexpr uint32_t kRate = 44100;
    constexpr uint32_t kChans = 2;
    uint64_t totalSamples = static_cast<uint64_t>(blocks) * kBlock;

    std::vector<uint8_t> out;
    out.insert(out.end(), {'f', 'L', 'a', 'C'});
    // STREAMINFO metadata block (last = 1, type = 0, len = 34)
    out.push_back(0x80);
    out.push_back(0x00);
    out.push_back(0x00);
    out.push_back(0x22);
    // min/max blocksize = 4096 (0x1000)
    out.push_back(0x10);
    out.push_back(0x00);
    out.push_back(0x10);
    out.push_back(0x00);
    // min/max framesize = 0
    for (int i = 0; i < 6; ++i)
        out.push_back(0);
    // 20b rate (44100 = 0xAC44), 3b chans-1 (1), 5b bps-1 (15), 36b totalSamples
    uint64_t packed = (static_cast<uint64_t>(kRate) << 44) |
                      (static_cast<uint64_t>(kChans - 1) << 41) |
                      (static_cast<uint64_t>(16 - 1) << 36) |
                      (totalSamples & 0xFFFFFFFFFULL);
    for (int i = 7; i >= 0; --i)
        out.push_back(static_cast<uint8_t>((packed >> (i * 8)) & 0xFF));
    // MD5 (16 zero bytes)
    for (int i = 0; i < 16; ++i)
        out.push_back(0);

    for (uint32_t b = 0; b < blocks; ++b) {
        size_t frameStart = out.size();
        out.push_back(0xFF);
        out.push_back(0xF8);
        out.push_back(0xC9);  // blocksize=4096 (0xC), sampleRate=44100 (0x9)
        out.push_back(0x18);  // 2ch L/R (0x1), 16-bit (0x4 << 1 = 0x8)
        out.push_back(static_cast<uint8_t>(b & 0x7F));
        uint8_t hdrCrc = FlacCrc8(&out[frameStart], out.size() - frameStart);
        out.push_back(hdrCrc);

        for (uint32_t ch = 0; ch < kChans; ++ch) {
            out.push_back(0x02);  // VERBATIM subframe
            for (uint32_t i = 0; i < kBlock; ++i) {
                uint64_t sampleIdx = static_cast<uint64_t>(b) * kBlock + i;
                double s = amplitude * std::sin(2.0 * kPi * freqHz * static_cast<double>(sampleIdx) / kRate);
                int16_t v = static_cast<int16_t>(std::round(std::clamp(s, -1.0, 1.0) * 32767.0));
                out.push_back(static_cast<uint8_t>((static_cast<uint16_t>(v) >> 8) & 0xFF));
                out.push_back(static_cast<uint8_t>(static_cast<uint16_t>(v) & 0xFF));
            }
        }
        uint16_t crc16 = FlacCrc16(&out[frameStart], out.size() - frameStart);
        out.push_back(static_cast<uint8_t>((crc16 >> 8) & 0xFF));
        out.push_back(static_cast<uint8_t>(crc16 & 0xFF));
    }
    return WriteBytes(path, out);
}

struct OutputCapture {
    std::mutex mu;
    bool recording = false;
    std::vector<float> stereoFrames;
    DWORD freq = 0;
    DWORD chans = 0;

    void Clear(bool record = true)
    {
        std::lock_guard<std::mutex> lock(mu);
        stereoFrames.clear();
        recording = record;
    }

    std::vector<float> Snapshot()
    {
        std::lock_guard<std::mutex> lock(mu);
        return stereoFrames;
    }
};

void CALLBACK DeviceCaptureDsp(HDSP, DWORD, void* buffer, DWORD length, void* user)
{
    auto* cap = static_cast<OutputCapture*>(user);
    std::lock_guard<std::mutex> lock(cap->mu);
    if (!cap->recording || !buffer || length == 0)
        return;
    const float* f = static_cast<const float*>(buffer);
    size_t count = length / sizeof(float);
    cap->stereoFrames.insert(cap->stereoFrames.end(), f, f + count);
}

int CountEvent(const std::vector<RecordedEvent>& events, AudioEvent kind)
{
    int count = 0;
    for (const auto& e : events)
        if (e.kind == kind)
            ++count;
    return count;
}

bool HasEvent(const std::vector<RecordedEvent>& events, AudioEvent kind, LONG serial)
{
    for (const auto& e : events)
        if (e.kind == kind && e.serial == serial)
            return true;
    return false;
}

double RmsOfTail(const std::vector<float>& samples, size_t skipSamples)
{
    if (samples.size() <= skipSamples)
        return 0.0;
    double sumSq = 0.0;
    size_t n = samples.size() - skipSamples;
    for (size_t i = skipSamples; i < samples.size(); ++i)
        sumSq += static_cast<double>(samples[i]) * samples[i];
    return std::sqrt(sumSq / static_cast<double>(n));
}

double PeakOfTail(const std::vector<float>& samples, size_t skipSamples)
{
    double peak = 0.0;
    for (size_t i = skipSamples; i < samples.size(); ++i)
        peak = std::max(peak, static_cast<double>(std::fabs(samples[i])));
    return peak;
}

}  // namespace

HMODULE LoadWasapi(bool) { return reinterpret_cast<HMODULE>(wasapiStub); }

FARPROC WasapiProc(HMODULE, const char* name)
{
    if (wasapiStub->missingExport && std::strcmp(name, "BASS_WASAPI_GetData") == 0)
        return nullptr;
#define STUB(proc) if (std::strcmp(name, "BASS_WASAPI_" #proc) == 0) return reinterpret_cast<FARPROC>(Stub##proc);
    STUB(Init)
    STUB(Free)
    STUB(Start)
    STUB(GetInfo)
    STUB(GetData)
    STUB(GetDevice)
    STUB(GetDeviceInfo)
    STUB(SetNotify)
    STUB(CheckFormat)
#undef STUB
    return nullptr;
}

void UnloadWasapi(HMODULE)
{
    CHECK(!wasapiStub->open && !wasapiStub->notify);
    ++wasapiStub->unloads;
}

static void TestExclusive(MessageWindow& win, const std::wstring& song, const std::wstring& otherRate)
{
    Audio audio;
    CHECK(audio.Open(win.hwnd, kAudioMsg, L"", true));
    CHECK(!audio.ExclusiveAvailable());
    audio.SetExclusive(true);
    CHECK(audio.Play(song) && audio.Playing() && !audio.ExclusiveActive());
    audio.Close();

    WasapiStub stub;
    wasapiStub = &stub;
    stub.missingExport = true;
    CHECK(audio.Open(win.hwnd, kAudioMsg, L"", true));
    CHECK(!audio.ExclusiveAvailable() && stub.unloads == 1);
    audio.Close();
    stub.missingExport = false;

    audio.SetExclusive(false);
    CHECK(audio.Open(win.hwnd, kAudioMsg, L"", true));
    CHECK(audio.ExclusiveAvailable() && audio.Play(song) && stub.inits == 0);
    stub.busy = true;
    audio.SetExclusive(true);
    CHECK(stub.inits == 1 && audio.Playing() && !audio.ExclusiveActive());
    stub.busy = false;
    stub.wrongRate = true;
    CHECK(audio.Play(song) && !audio.ExclusiveActive() && stub.frees == 1 && stub.starts == 0);
    stub.wrongRate = false;
    stub.startFails = true;
    CHECK(audio.Play(song) && !audio.ExclusiveActive() && stub.frees == 2 && stub.starts == 1);
    CHECK(audio.Position() < 0.08);
    stub.startFails = false;
    audio.SetCrossfade(1.0);
    audio.SetLevelling(true);
    std::array<float, Audio::kBands> boost{};
    boost[5] = 12;
    audio.SetEqualizer(true, boost);
    CHECK(audio.Play(song) && audio.ExclusiveActive() && stub.rate == 44100);
    stub.Pull(4096);
    bool exact = stub.samples[0] == 0;
    for (int i = 1; i < 4096; ++i) {
        int16_t sample = (int16_t)std::lround(std::sin(2 * kPi * 440 * i / 44100) * 0.5 * 32767);
        exact = exact && stub.samples[i * 2] == sample / 32768.0f && stub.samples[i * 2 + 1] == sample / 32768.0f;
    }
    CHECK(exact);
    CHECK(audio.Position() > 0.09 && audio.Position() < 0.10);
    float stereo[128]{};
    CHECK(audio.Waveform(stereo, 64) == 64 && stereo[2] == stub.samples[2]);
    audio.SetSpectrumDelay(0);
    CHECK(audio.Spectrum()[0] > 0 && stub.fftReads == 3);  // one read for each of the three analysis windows
    audio.SetVolume(0.25f);
    stub.Pull(8192);
    CHECK(std::abs(stub.samples[16000]) <= 0.125f + 2.0f / 32768);
    {
        // Turned down on a 16-bit device: dithered, so the two equal channels now differ by a step or so
        float apart = 0;
        for (size_t i = 8000; i + 1 < 16000; i += 2)
            apart = std::max(apart, std::fabs(stub.samples[i] - stub.samples[i + 1]));
        CHECK(apart > 0 && apart < 3.0f / 32768);
    }
    CHECK(audio.SetPosition(0.2) && audio.ExclusiveActive());
    CHECK(std::abs(audio.Position() - 0.2) < 0.001);
    {
        // A spoken line is mixed over the exclusive output at its own level, not at the music's (0.25) level
        const std::wstring voice = song.substr(0, song.rfind(L'\\')) + L"\\voice_mono_24k.wav";
        CHECK(WriteSineWav(voice, 24000, 1, 0.25, 1000.0, 0.4));
        CHECK(!audio.PlayVoice(voice + L".missing") && !audio.VoicePlaying());
        CHECK(audio.PlayVoice(voice) && audio.VoicePlaying());
        stub.Pull(4096);
        float peak = 0;
        for (int i = 0; i < 4096 * 2; ++i)
            peak = std::max(peak, std::abs(stub.samples[i]));
        CHECK(peak > 0.3f && audio.VoicePosition() > 0.05);
        stub.Pull(16384);
        CHECK(!audio.VoicePlaying());
        CHECK(audio.PlayVoice(voice));
        audio.StopVoice();
        CHECK(!audio.VoicePlaying());
        audio.Pause();
        CHECK(!audio.PlayVoice(voice));  // paused: the device is not ours, so play it another way
        audio.Resume();
        CHECK(audio.SetPosition(0.2));  // back where the checks below expect it
    }
    audio.Pause();
    CHECK(audio.Paused() && !audio.Playing() && !stub.open);
    audio.Resume();
    CHECK(audio.ExclusiveActive() && std::abs(audio.Position() - 0.2) < 0.001);

    win.ClearEvents();
    stub.notify(BASS_WASAPI_NOTIFY_FAIL, 9, stub.notifyUser);
    stub.notify(BASS_WASAPI_NOTIFY_FAIL, 3, stub.notifyUser);
    win.Pump(0);
    CHECK(win.state.events.size() == 1 && win.state.events[0].kind == AudioEvent::ExclusiveDeviceChanged);
    LONG stale = win.state.events.empty() ? 0 : win.state.events[0].serial;
    LONG songSerial = audio.Serial();
    audio.SetExclusive(false);
    CHECK(audio.Playing() && !audio.ExclusiveActive() && audio.Serial() == songSerial);
    audio.SetExclusive(true);
    int attempts = stub.inits;
    audio.SetExclusive(true);
    audio.OnExclusiveDeviceChange(stale);
    CHECK(audio.ExclusiveActive() && stub.inits == attempts && audio.Serial() == songSerial);

    win.ClearEvents();
    CHECK(audio.SetNext(otherRate));
    for (int i = 0; i < 10; ++i)
        stub.Pull(4096);
    win.Pump(0);
    CHECK(audio.Serial() == songSerial);
    CHECK(std::count_if(win.state.events.begin(), win.state.events.end(),
                        [](const RecordedEvent& event) { return event.kind == AudioEvent::Ended; }) == 1);
    CHECK(audio.Play(otherRate) && audio.ExclusiveActive() && stub.rate == 48000);

    win.ClearEvents();
    stub.Pull(8192);
    stub.dataLost = true;
    stub.notify(BASS_WASAPI_NOTIFY_FAIL, 3, stub.notifyUser);
    win.Pump(0);
    for (const auto& event : win.state.events)
        if (event.kind == AudioEvent::ExclusiveDeviceChanged)
            audio.OnExclusiveDeviceChange(event.serial);
    CHECK(audio.Playing() && !audio.ExclusiveActive() && audio.Position() > 0.10);
    const LONG fallbackSerial = audio.Serial();
    CHECK(audio.SetNext(song));
    CHECK(win.WaitUntil(3000, [&](const auto& events) {
        return std::any_of(events.begin(), events.end(), [&](const RecordedEvent& event) {
            return event.kind == AudioEvent::Ended && event.serial == fallbackSerial;
        });
    }));
    CHECK(audio.Serial() == fallbackSerial);
    CHECK(audio.Play(song) && audio.ExclusiveActive());
    CHECK(audio.SetNext(song));
    const LONG beforeGapless = audio.Serial();
    for (int i = 0; i < 10; ++i)
        stub.Pull(4096);
    CHECK(audio.ExclusiveActive() && audio.Serial() == beforeGapless + 1 && audio.Position() < 0.15);
    stub.pullOnFree = true;
    audio.Close();
    CHECK(!stub.open && !stub.notify && stub.unloads == 2);
    audio.OnExclusiveDeviceChange(stale);
    audio.Close();
    win.ClearEvents();
    wasapiStub = nullptr;
}

static void TestExclusiveRates()
{
    CHECK(PickExclusiveRate(44100, {48000}) == 48000);
    CHECK(PickExclusiveRate(44100, {48000, 88200}) == 88200);
    CHECK(PickExclusiveRate(44100, {}) == 0);
    CHECK(PickExclusiveRate(44100, {88200, 48000, 44100}) == 44100);
    CHECK(PickExclusiveRate(48000, {176400, 96000}) == 96000);
    CHECK(PickExclusiveRate(44100, {192000, 96000}) == 96000);
    CHECK(PickExclusiveRate(96000, {44100}) == 44100);
}

static void TestExclusiveResampling(MessageWindow& win, const std::wstring& song, const std::wstring& otherRate)
{
    WasapiStub stub;
    stub.rates = {48000};
    wasapiStub = &stub;
    Audio audio;
    CHECK(audio.Open(win.hwnd, kAudioMsg, L"", true));
    audio.SetExclusive(true);
    audio.SetCrossfade(1);
    audio.SetLevelling(true);
    std::array<float, Audio::kBands> boost{};
    boost[5] = 12;
    audio.SetEqualizer(true, boost);
    CHECK(audio.Play(song) && audio.ExclusiveActive() && stub.rate == 48000);
    if (audio.ExclusiveActive()) {
        CHECK(std::abs(audio.Duration() - 0.8) < 0.00001);
        stub.Pull(38400);
        CHECK(std::abs(audio.Position() - 0.8) < 0.00001);
        CHECK(std::abs(stub.samples[38399 * 2]) > 0.01f);
        CHECK(std::abs(RmsOfTail(stub.samples, 0) - 0.5 / std::sqrt(2.0)) < 0.001);
        stub.Pull(64);
        CHECK(PeakOfTail(stub.samples, 0) == 0);

        CHECK(audio.SetPosition(0.2) && audio.ExclusiveActive());
        CHECK(std::abs(audio.Position() - 0.2) < 0.00001);
        stub.Pull(4800);
        CHECK(std::abs(audio.Position() - 0.3) < 0.00001);
        CHECK(audio.SetNext(song));
        const LONG serial = audio.Serial();
        const int attempts = stub.inits;
        stub.Pull(28800);
        CHECK(audio.Serial() == serial + 1 && stub.inits == attempts && audio.ExclusiveActive());
        CHECK(std::abs(audio.Position() - 0.1) < 0.00001);
        CHECK(audio.SetNext(otherRate));
        stub.Pull(38400);
        CHECK(audio.Serial() == serial + 2 && stub.inits == attempts && audio.ExclusiveActive());
        CHECK(std::abs(audio.Position() - 0.1) < 0.00001);
        CHECK(audio.SetNext(song));
        stub.Pull(48000);
        CHECK(audio.Serial() == serial + 3 && stub.inits == attempts && audio.ExclusiveActive());
        CHECK(std::abs(audio.Position() - 0.1) < 0.00001);
        audio.SetExclusive(false);
        CHECK(audio.Playing() && !audio.ExclusiveActive() && audio.Position() >= 0.099);
    }
    audio.Close();
    win.ClearEvents();
    wasapiStub = nullptr;
}

static void TestExclusiveCachedSeek(MessageWindow& win, const std::wstring& song, const std::wstring& otherRate)
{
    WasapiStub stub;
    stub.rates = {48000, 96000};
    wasapiStub = &stub;
    Audio audio;
    CHECK(audio.Open(win.hwnd, kAudioMsg, L"", true));
    audio.SetExclusive(true);
    CHECK(audio.Play(song) && audio.ExclusiveActive() && stub.rate == 48000);
    CHECK(audio.SetPosition(0.2) && audio.ExclusiveActive());
    CHECK(audio.SetNext(song));
    stub.initRates.clear();
    stub.formatChecks = 0;
    CHECK(audio.SetPosition(0.3) && audio.ExclusiveActive());
    CHECK(stub.initRates == std::vector<DWORD>{48000});
    CHECK(stub.formatChecks == 0);
    CHECK(audio.SetNext(L""));

    stub.rates = {96000};
    stub.initRates.clear();
    stub.formatChecks = 0;
    CHECK(audio.SetPosition(0.4) && audio.ExclusiveActive());
    CHECK((stub.initRates == std::vector<DWORD>{48000, 44100, 96000}));
    CHECK(stub.formatChecks == 7);
    CHECK(std::abs(audio.Position() - 0.4) < 0.00001);
    stub.Pull(9600);
    CHECK(std::abs(audio.Position() - 0.5) < 0.00001);
    CHECK(PeakOfTail(stub.samples, 0) > 0.49);
    stub.initRates.clear();
    stub.formatChecks = 0;
    CHECK(audio.SetPosition(0.2) && audio.ExclusiveActive());
    CHECK(stub.initRates == std::vector<DWORD>{96000});
    CHECK(stub.formatChecks == 0);

    stub.rates = {48000, 96000};
    stub.initRates.clear();
    CHECK(audio.Play(otherRate) && audio.ExclusiveActive());
    CHECK(stub.initRates == std::vector<DWORD>{48000});
    stub.initRates.clear();
    CHECK(audio.Play(song) && audio.ExclusiveActive());
    CHECK(stub.initRates == std::vector<DWORD>{96000});
    CHECK(stub.formatChecks == 0);

    audio.Pause();
    stub.notify(BASS_WASAPI_NOTIFY_DEFOUTPUT, 4, stub.notifyUser);
    stub.initRates.clear();
    stub.formatChecks = 0;
    audio.Resume();
    CHECK(audio.ExclusiveActive());
    CHECK((stub.initRates == std::vector<DWORD>{44100, 48000}));
    CHECK(stub.formatChecks == 7);

    audio.SetExclusive(false);
    stub.initRates.clear();
    stub.formatChecks = 0;
    audio.SetExclusive(true);
    CHECK(audio.ExclusiveActive());
    CHECK((stub.initRates == std::vector<DWORD>{44100, 48000}));
    CHECK(stub.formatChecks == 7);
    audio.Close();
    win.ClearEvents();
    wasapiStub = nullptr;
}

static void TestLoudnessTags(const std::wstring& dir)
{
    using namespace loudness;
    Tags t;
    ReadList(t, "REPLAYGAIN_TRACK_GAIN=-6.50 dB\0REPLAYGAIN_TRACK_PEAK=0.988\0REPLAYGAIN_ALBUM_GAIN=-5.00 dB\0");
    CHECK(t.hasTrack && t.Gain() == -6.5 && t.Peak() == 0.988);
    Tags album;
    ReadList(album, "replaygain_album_gain=+2.25 dB\0replaygain_album_peak=0.5\0");
    CHECK(!album.hasTrack && album.Any() && album.Gain() == 2.25 && album.Peak() == 0.5);
    Tags opus;
    ReadList(opus, "R128_TRACK_GAIN=-1280\0");
    CHECK(opus.hasTrack && opus.Gain() == 0.0);
    Tags junk;
    ReadList(junk, "REPLAYGAIN_TRACK_GAIN=loud\0REPLAYGAIN_TRACK_GAIN=999 dB\0TITLE=x\0");
    ReadList(junk, nullptr);
    CHECK(!junk.Any());

    // An MP3's TXXX frame, then the same tag cut short
    const char text[] = "\0replaygain_track_gain\0-3.00 dB";
    std::vector<uint8_t> id3 = {'I', 'D', '3', 3, 0, 0, 0, 0, 0, uint8_t(10 + sizeof text - 1),
                                'T', 'X', 'X', 'X', 0, 0, 0, uint8_t(sizeof text - 1), 0, 0};
    id3.insert(id3.end(), text, text + sizeof text - 1);
    Tags mp3;
    ReadId3v2(mp3, id3.data());
    CHECK(mp3.hasTrack && mp3.Gain() == -3.0);
    id3[17] = 120;  // a frame longer than the tag
    Tags broken;
    ReadId3v2(broken, id3.data());
    ReadId3v2(broken, nullptr);
    CHECK(!broken.Any());

    // Measured values survive a restart, and a changed song is measured again
    const std::wstring song = dir + L"\\cached \u6771.wav", file = dir + L"\\loudness.tsv";
    CHECK(WriteBytes(song, {'a', 'b', 'c'}));
    double lufs = 0, peak = 0;
    Cache first;
    first.Open(file);
    CHECK(!first.Find(song, lufs, peak));
    first.Add(song, -9.25, 0.75);
    Cache again;
    again.Open(file);
    CHECK(again.Find(song, lufs, peak) && lufs == -9.25 && peak == 0.75);
    CHECK(WriteBytes(song, {'a', 'b', 'c', 'd'}));
    CHECK(!again.Find(song, lufs, peak));
    CHECK(!again.Find(dir + L"\\missing.wav", lufs, peak));
}

// Every readable song ends up in the cache; unreadable ones are passed over, and stopping does not hang
static void TestLibraryScan(MessageWindow& win, const std::wstring& dir)
{
    const std::wstring a = dir + L"\\scan a.wav", b = dir + L"\\scan b.wav", bad = dir + L"\\scan bad.wav";
    CHECK(WriteBurstWav(a) && WriteBurstWav(b, 500.0) && WriteBytes(bad, {'n', 'o'}));
    Audio::SetLoudnessCache(dir + L"\\scan.tsv");
    Audio audio;
    CHECK(audio.Open(win.hwnd, kAudioMsg, L"", true));
    audio.ScanLibrary({a, bad, dir + L"\\missing.wav", b});
    for (int i = 0; i < 500 && audio.Scanning(); ++i)
        Sleep(10);
    CHECK(!audio.Scanning());
    loudness::Cache cache;
    cache.Open(dir + L"\\scan.tsv");
    double lufs = 0, peak = 0;
    CHECK(cache.Find(a, lufs, peak) && cache.Find(b, lufs, peak) && peak > 0);
    CHECK(!cache.Find(bad, lufs, peak));
    audio.ScanLibrary({a, b});
    audio.ScanLibrary({});
    CHECK(!audio.Scanning());
    audio.ScanLibrary({a, b});  // closing mid-scan
    audio.Close();
}

int wmain()
{
    TempDir tmp;
    if (!tmp.Create()) {
        printf("FAIL: could not create temp dir\n");
        return 1;
    }

    {
        const auto path = tmp.path + L"\\exclusive.log";
        const auto old = path + L".old";
        constexpr size_t limit = 1024 * 1024;
        CHECK(WriteBytes(old, {'o', 'l', 'd'}));
        CHECK(WriteBytes(path, std::vector<uint8_t>(limit, 'x')));
        TestWriteExclusiveLog(path, "at the limit");
        std::error_code error;
        CHECK(std::filesystem::file_size(old, error) == 3);
        const auto size = std::filesystem::file_size(path, error);
        CHECK(!error && size > limit);
        TestWriteExclusiveLog(path, "new log");
        CHECK(std::filesystem::file_size(old, error) == size);
        std::ifstream fresh(path);
        const std::string line(std::istreambuf_iterator<char>(fresh), {});
        // every line starts with the time (hh:mm:ss.mmm), so the log can be matched to what happened
        CHECK(line.size() == 13 + 8 && line.substr(13) == "new log\n" && line[2] == ':' && line[5] == ':' &&
              line[8] == '.' && line[12] == ' ');
    }

    MessageWindow win;
    if (!win.Create()) {
        printf("FAIL: could not create message window\n");
        return 1;
    }

    const std::wstring wavA = tmp.path + L"\\a_440.wav";
    const std::wstring wavB = tmp.path + L"\\b_880.wav";
    const std::wstring wav48 = tmp.path + L"\\stereo_48k.wav";
    const std::wstring wavC = tmp.path + L"\\c_330.wav";
    const std::wstring wav1k = tmp.path + L"\\tone_1k.wav";
    const std::wstring wav250 = tmp.path + L"\\tone_250.wav";
    const std::wstring wavLong = tmp.path + L"\\long_16s.wav";
    const std::wstring wavMono22 = tmp.path + L"\\t\u00F6ne_\u65E5\u672C\u8A9E.wav";
    const std::wstring flacShort = tmp.path + L"\\short.flac";
    const std::wstring corruptFile = tmp.path + L"\\corrupt.mp3";
    const std::wstring missingFile = tmp.path + L"\\does_not_exist.flac";

    CHECK(WriteSineWav(wavA, 44100, 2, 0.8, 440.0, 0.5));
    CHECK(WriteSineWav(wavB, 44100, 2, 0.8, 880.0, 0.5));
    CHECK(WriteSineWav(wav48, 48000, 2, 1.0, 880.0, 0.5));
    CHECK(WriteSineWav(wavC, 44100, 2, 2.0, 330.0, 0.5));
    CHECK(WriteSineWav(wav1k, 44100, 2, 1.5, 1000.0, 0.8));
    CHECK(WriteSineWav(wav250, 44100, 2, 1.5, 250.0, 0.8));
    CHECK(WriteSineWav(wavLong, 44100, 2, 16.2, 440.0, 0.3));
    CHECK(WriteSineWav(wavMono22, 22050, 1, 0.6, 500.0, 0.5));
    CHECK(WriteSineFlac44100Stereo(flacShort, 6, 660.0, 0.5));  // ~0.557s
    CHECK(WriteBytes(corruptFile, {'N', 'O', 'T', '_', 'A', 'U', 'D', 'I', 'O', 0, 1, 2, 3, 4}));
    TestExclusive(win, wavA, wav48);
    TestExclusiveRates();
    TestLoudnessTags(tmp.path);
    TestLibraryScan(win, tmp.path);
    TestExclusiveResampling(win, wavA, wav48);
    TestExclusiveCachedSeek(win, wavA, wav48);

    // Exclusive mode can leave BASS output stopped; playing must start it again
    {
        Audio audio;
        CHECK(audio.Open(win.hwnd, kAudioMsg, L"", true));
        BASS_Pause();
        CHECK(audio.Play(wavA) && audio.Playing());
        audio.Close();
    }

    // 1. Open, Devices(), Device()
    {
        Audio audio;
        CHECK(audio.Open(win.hwnd, kAudioMsg, L"", true));
        CHECK(audio.Device().empty());
        CHECK(!audio.Playing());
        CHECK(!audio.Paused());
        CHECK(audio.Serial() == 0);
        CHECK(audio.Position() == 0.0);
        CHECK(audio.Duration() == 0.0);

        auto devs = audio.Devices();
        for (const auto& d : devs) {
            CHECK(d != L"Default");
            CHECK(d != L"No sound");
        }

        // A 1 kHz tone shows in the 1 kHz bar, and nothing shows when it has stopped
        CHECK(audio.Play(wav1k));
        win.Pump(300);
        for (int i = 0; i < 10; ++i) {  // the picture asks every frame; the bars show what was heard a moment ago
            win.Pump(20);
            audio.Spectrum();
        }
        auto bars = audio.Spectrum();
        auto top = std::max_element(bars.begin(), bars.end());
        CHECK(top - bars.begin() == 16 && *top > 0.5f && bars[4] < 0.2f && bars[28] < 0.2f);
        audio.Stop();
        bars = audio.Spectrum();
        CHECK(*std::max_element(bars.begin(), bars.end()) == 0.0f);

        // The bars show a sound when it is heard, not before it
        CHECK(WriteBurstWav(tmp.path + L"\\burst.wav"));
        CHECK(audio.Play(tmp.path + L"\\burst.wav"));
        auto barsLag = [&](int delayMs, const wchar_t* file = L"\\burst.wav") {   // ms from when the tone is heard to when the bars show it
            audio.SetSpectrumDelay(delayMs);
            CHECK(audio.Play(tmp.path + file));
            const auto started = std::chrono::steady_clock::now();
            double seen = -1, heard = -1;
            for (double t = 0; t < 1.6; t = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count()) {
                const auto levels = audio.Spectrum();
                if (seen < 0 && *std::max_element(levels.begin(), levels.end()) > 0.5f)
                    seen = t;
                if (heard < 0 && audio.Position() >= 1.0)
                    heard = t;
                Sleep(1);
            }
            CHECK(seen >= 0 && heard >= 0);
            return (seen - heard) * 1000;
        };
        const double normal = barsLag(80);
        printf("bars show the tone %+.0f ms from when it is heard\n", normal);
        CHECK(normal > -30 && normal < 60);
        // every part of the spectrum is shown about when it is heard, bass and treble alike
        CHECK(WriteBurstWav(tmp.path + L"\\burst100.wav", 100.0));
        CHECK(WriteBurstWav(tmp.path + L"\\burst5k.wav", 5000.0));
        const double bass = barsLag(80, L"\\burst100.wav"), treble = barsLag(80, L"\\burst5k.wav");
        printf("bars show 100 Hz %+.0f ms, 5 kHz %+.0f ms from when it is heard\n", bass, treble);
        CHECK(bass > -30 && bass < 60 && treble > -30 && treble < 60 && std::fabs(bass - treble) < 30);
        // The Visualizer sync setting moves them: later with more delay, earlier with less
        const double later = barsLag(160), earlier = barsLag(20);
        printf("with 160 ms %+.0f ms, with 20 ms %+.0f ms\n", later, earlier);
        // (the shorter windows of the middle and top cannot show a sound before they have heard it, so with little delay the
        // 1 kHz bars have less room to move earlier)
        CHECK(later - normal > 50 && later - normal < 110 && normal - earlier > 25 && normal - earlier < 90);
        audio.SetSpectrumDelay(80);
        audio.Stop();
        audio.Close();
        CHECK(BASS_GetConfig(BASS_CONFIG_HANDLES) == 0);
    }

    // Check whether STREAMPROC_DEVICE works on the silent device
    OutputCapture cap;
    HSTREAM devMix = 0;
    HDSP capDsp = 0;
    auto attachCapture = [&](bool enable) {
        if (!enable)
            return;
        BASS_INFO bi{};
        BASS_GetInfo(&bi);
        devMix = BASS_StreamCreate(0, 0, 0, STREAMPROC_DEVICE, nullptr);
        if (devMix != 0) {
            BASS_CHANNELINFO ci{};
            BASS_ChannelGetInfo(devMix, &ci);
            cap.freq = ci.freq;
            cap.chans = ci.chans;
            capDsp = BASS_ChannelSetDSP(devMix, DeviceCaptureDsp, &cap, -1000);
        } else {
            printf("NOTE: STREAMPROC_DEVICE unavailable on device 0 (err=%d)\n", BASS_ErrorGetCode());
        }
    };

    // 2. Basic playback, position, Unicode mono 22050 Hz, FLAC, missing/corrupt files
    {
        Audio audio;
        CHECK(audio.Open(win.hwnd, kAudioMsg, L"", true));
        win.ClearEvents();

        CHECK(audio.Play(wavA));
        CHECK(audio.Playing());
        CHECK(!audio.Paused());
        CHECK(audio.Serial() == 1);
        CHECK(std::fabs(audio.Duration() - 0.8) < 0.05);

        win.Pump(250);
        double pos = audio.Position();
        CHECK(pos > 0.08 && pos < 0.75);

        CHECK(win.WaitUntil(2500, [](const auto& ev) { return HasEvent(ev, AudioEvent::Ended, 1); }));
        CHECK(HasEvent(win.state.events, AudioEvent::NeedNext, 1));
        CHECK(!audio.Playing());
        CHECK(!audio.Paused());

        // Unicode mono 22050 Hz
        win.ClearEvents();
        CHECK(audio.Play(wavMono22));
        CHECK(audio.Serial() == 2);
        CHECK(std::fabs(audio.Duration() - 0.6) < 0.05);
        CHECK(win.WaitUntil(2000, [](const auto& ev) { return HasEvent(ev, AudioEvent::Ended, 2); }));

        // FLAC via BASSFLAC
        win.ClearEvents();
        CHECK(audio.Play(flacShort));
        CHECK(audio.Serial() == 3);
        CHECK(std::fabs(audio.Duration() - 0.557) < 0.05);
        CHECK(win.WaitUntil(2000, [](const auto& ev) { return HasEvent(ev, AudioEvent::Ended, 3); }));

        // Missing & corrupt files stop previous playback and return false
        CHECK(audio.Play(wavC));
        CHECK(audio.Playing());
        CHECK(!audio.Play(missingFile));
        CHECK(!audio.Playing());
        CHECK(!audio.Paused());

        CHECK(audio.Play(wavC));
        CHECK(!audio.Play(corruptFile));
        CHECK(!audio.Playing());
        CHECK(!audio.Paused());

        CHECK(audio.Play(wavA));
        CHECK(!audio.SetNext(missingFile));
        CHECK(!audio.SetNext(corruptFile));
        audio.Stop();
        audio.Close();
        CHECK(BASS_GetConfig(BASS_CONFIG_HANDLES) == 0);
    }

    // 3. Pause / Resume (regular and startPaused=true)
    {
        Audio audio;
        CHECK(audio.Open(win.hwnd, kAudioMsg, L"", true));
        win.ClearEvents();

        CHECK(audio.Play(wavC));
        win.Pump(250);
        audio.Pause();
        CHECK(audio.Paused());
        CHECK(!audio.Playing());
        double p1 = audio.Position();
        win.Pump(250);
        double p2 = audio.Position();
        CHECK(std::fabs(p2 - p1) < 0.25);  // it fades out before it stops
        CHECK(CountEvent(win.state.events, AudioEvent::Ended) == 0);

        audio.Resume();
        CHECK(audio.Playing());
        CHECK(!audio.Paused());
        win.Pump(250);
        CHECK(audio.Position() > p1 + 0.08);
        audio.Stop();

        // startPaused = true
        win.ClearEvents();
        CHECK(audio.Play(wavA, true));
        CHECK(audio.Paused());
        CHECK(!audio.Playing());
        CHECK(audio.Position() < 0.02);
        win.Pump(200);
        CHECK(audio.Paused());
        CHECK(audio.Position() < 0.02);
        audio.Resume();
        CHECK(audio.Playing());
        LONG s = audio.Serial();
        CHECK(win.WaitUntil(2500, [s](const auto& ev) { return HasEvent(ev, AudioEvent::Ended, s); }));
        audio.Close();
        CHECK(BASS_GetConfig(BASS_CONFIG_HANDLES) == 0);
    }

    // 4. Seeking
    {
        Audio audio;
        CHECK(audio.Open(win.hwnd, kAudioMsg, L"", true));
        win.ClearEvents();
        CHECK(audio.Play(wavC));  // 2.0s
        win.Pump(100);
        CHECK(audio.SetPosition(1.4));
        double p = audio.Position();
        CHECK(p >= 1.35 && p <= 1.6);
        ULONGLONG t0 = GetTickCount64();
        CHECK(win.WaitUntil(2000, [](const auto& ev) { return HasEvent(ev, AudioEvent::Ended, 1); }));
        ULONGLONG elapsed = GetTickCount64() - t0;
        CHECK(elapsed >= 350 && elapsed <= 1000);

        CHECK(audio.Play(wavC));
        CHECK(audio.SetPosition(1.5));
        CHECK(audio.SetPosition(0.2));
        CHECK(audio.Position() < 0.4);
        CHECK(audio.SetPosition(-1.0));
        CHECK(audio.Position() < 0.1);
        audio.Stop();
        audio.Close();
        CHECK(BASS_GetConfig(BASS_CONFIG_HANDLES) == 0);
    }

    // 5. NeedNext / Advanced / Ended order, serials, and > 15s NeedNext timing
    {
        Audio audio;
        CHECK(audio.Open(win.hwnd, kAudioMsg, L"", true));
        win.ClearEvents();
        CHECK(audio.Play(wavLong));  // 16.2s -> NeedNext at ~1.2s
        CHECK(CountEvent(win.state.events, AudioEvent::NeedNext) == 0);
        win.Pump(400);
        CHECK(CountEvent(win.state.events, AudioEvent::NeedNext) == 0);

        CHECK(win.WaitUntil(2500, [](const auto& ev) { return HasEvent(ev, AudioEvent::NeedNext, 1); }));
        CHECK(CountEvent(win.state.events, AudioEvent::NeedNext) == 1);

        CHECK(audio.SetNext(wavA));
        // Seeking back after NeedNext must NOT lose next, advance early, or re-post NeedNext
        CHECK(audio.SetPosition(0.2));
        win.Pump(1400);
        CHECK(audio.Serial() == 1);
        CHECK(CountEvent(win.state.events, AudioEvent::NeedNext) == 1);
        CHECK(CountEvent(win.state.events, AudioEvent::Advanced) == 0);

        // Seek near end to trigger gapless advance to wavA
        CHECK(audio.SetPosition(15.7));
        CHECK(win.WaitUntil(2500, [](const auto& ev) { return HasEvent(ev, AudioEvent::Ended, 2); }));
        CHECK(CountEvent(win.state.events, AudioEvent::NeedNext) == 2);
        CHECK(audio.Serial() == 2);

        const auto& ev = win.state.events;
        CHECK(ev.size() == 4);
        if (ev.size() == 4) {
            CHECK(ev[0].kind == AudioEvent::NeedNext && ev[0].serial == 1);
            CHECK(ev[1].kind == AudioEvent::Advanced && ev[1].serial == 2);
            CHECK(ev[2].kind == AudioEvent::NeedNext && ev[2].serial == 2);
            CHECK(ev[3].kind == AudioEvent::Ended && ev[3].serial == 2);
        }
        audio.Close();
        CHECK(BASS_GetConfig(BASS_CONFIG_HANDLES) == 0);
    }

    // 6. Gapless advance + replacing and clearing next
    {
        Audio audio;
        CHECK(audio.Open(win.hwnd, kAudioMsg, L"", true));
        audio.SetCrossfade(0.0);

        // Replace SetNext
        win.ClearEvents();
        CHECK(audio.Play(wavA));  // 0.8s
        CHECK(audio.SetNext(wavC));  // 2.0s
        CHECK(audio.SetNext(wavB));  // replace with 0.8s
        CHECK(win.WaitUntil(2500, [](const auto& ev) { return HasEvent(ev, AudioEvent::Advanced, 2); }));
        CHECK(std::fabs(audio.Duration() - 0.8) < 0.05);
        CHECK(win.WaitUntil(2000, [](const auto& ev) { return HasEvent(ev, AudioEvent::Ended, 2); }));

        // Clear SetNext
        win.ClearEvents();
        CHECK(audio.Play(wavA));  // serial 3
        CHECK(audio.SetNext(wavC));
        win.Pump(200);
        CHECK(audio.SetNext(L""));
        CHECK(win.WaitUntil(2000, [](const auto& ev) { return HasEvent(ev, AudioEvent::Ended, 3); }));
        CHECK(CountEvent(win.state.events, AudioEvent::Advanced) == 0);
        audio.Close();
        CHECK(BASS_GetConfig(BASS_CONFIG_HANDLES) == 0);
    }

    // 7. Crossfade advance, short-song crossfade clamping, seek past fade point, play/pause/stop during crossfade
    {
        Audio audio;
        CHECK(audio.Open(win.hwnd, kAudioMsg, L"", true));
        // Short-song clamping: wavA=0.8s, wavB=0.8s, crossfade=5.0s -> effFade = 0.4s
        audio.SetCrossfade(5.0);
        win.ClearEvents();
        ULONGLONG t0 = GetTickCount64();
        CHECK(audio.Play(wavA));
        CHECK(audio.SetNext(wavB));
        CHECK(win.WaitUntil(2000, [](const auto& ev) { return HasEvent(ev, AudioEvent::Advanced, 2); }));
        ULONGLONG tAdv = GetTickCount64() - t0;
        CHECK(tAdv >= 150 && tAdv <= 650);  // told up to one buffer before it is heard
        CHECK(win.WaitUntil(2000, [](const auto& ev) { return HasEvent(ev, AudioEvent::Ended, 2); }));
        ULONGLONG tEnd = GetTickCount64() - t0;
        CHECK(tEnd >= 950 && tEnd <= 1550);

        // Seek past fade point: wavC=2.0s, crossfade=0.8s -> fade point = 1.2s
        audio.SetCrossfade(0.8);
        win.ClearEvents();
        CHECK(audio.Play(wavC));  // serial 3
        CHECK(audio.SetNext(wavA));
        win.Pump(100);
        CHECK(audio.SetPosition(1.5));  // past 1.2s fade point!
        CHECK(win.WaitUntil(500, [](const auto& ev) { return HasEvent(ev, AudioEvent::Advanced, 4); }));
        CHECK(audio.Serial() == 4);
        CHECK(win.WaitUntil(2000, [](const auto& ev) { return HasEvent(ev, AudioEvent::Ended, 4); }));

        // Pause and Resume during crossfade
        audio.SetCrossfade(1.0);
        win.ClearEvents();
        CHECK(audio.Play(wavC));  // serial 5 (2.0s)
        CHECK(audio.SetNext(wavC));
        CHECK(win.WaitUntil(2000, [](const auto& ev) { return HasEvent(ev, AudioEvent::Advanced, 6); }));
        audio.Pause();
        CHECK(audio.Paused());
        double p1 = audio.Position();
        win.Pump(300);
        double p2 = audio.Position();
        CHECK(std::fabs(p2 - p1) < 0.25);  // it fades out before it stops
        CHECK(CountEvent(win.state.events, AudioEvent::Ended) == 0);
        audio.Resume();
        CHECK(audio.Playing());
        CHECK(win.WaitUntil(3500, [](const auto& ev) { return HasEvent(ev, AudioEvent::Ended, 6); }));

        // Play during crossfade silences old stream too
        audio.SetCrossfade(1.0);
        win.ClearEvents();
        CHECK(audio.Play(wavC));  // serial 7 (2.0s)
        CHECK(audio.SetNext(wavC));
        CHECK(win.WaitUntil(2000, [](const auto& ev) { return HasEvent(ev, AudioEvent::Advanced, 8); }));
        CHECK(audio.Play(flacShort));  // serial 9 (~0.557s)
        CHECK(audio.Serial() == 9);
        CHECK(std::fabs(audio.Duration() - 0.557) < 0.05);
        CHECK(win.WaitUntil(1500, [](const auto& ev) { return HasEvent(ev, AudioEvent::Ended, 9); }));
        CHECK(!HasEvent(win.state.events, AudioEvent::Ended, 8));

        // Stop during crossfade
        win.ClearEvents();
        CHECK(audio.Play(wavC));  // serial 10
        CHECK(audio.SetNext(wavC));
        CHECK(win.WaitUntil(2000, [](const auto& ev) { return HasEvent(ev, AudioEvent::Advanced, 11); }));
        audio.Stop();
        CHECK(!audio.Playing());
        CHECK(!audio.Paused());
        win.Pump(400);
        CHECK(CountEvent(win.state.events, AudioEvent::Ended) == 0);

        audio.Close();
        CHECK(BASS_GetConfig(BASS_CONFIG_HANDLES) == 0);
    }

    // 8. Equalizer + SetVolume + Gapless sample continuity (via STREAMPROC_DEVICE)
    {
        Audio audio;
        CHECK(audio.Open(win.hwnd, kAudioMsg, L"", true));
        attachCapture(true);
        if (devMix != 0) {
            std::array<float, Audio::kBands> flat{};

            // Two songs 15 dB apart come out about equally loud
            CHECK(WriteSineWav(tmp.path + L"\\quiet.wav", 44100, 2, 1.5, 1000.0, 0.14));
            double heard[2];
            for (int i = 0; i < 2; ++i) {
                audio.Stop();
                cap.Clear(true);
                CHECK(audio.Play(i ? tmp.path + L"\\quiet.wav" : wav1k));
                win.Pump(1400);
                auto samples = cap.Snapshot();
                heard[i] = RmsOfTail(samples, samples.size() / 2);
            }
            audio.Stop();
            printf("levelled: loud song %.3f, quiet song %.3f\n", heard[0], heard[1]);
            CHECK(heard[0] > 0.02 && heard[1] / heard[0] > 0.85 && heard[1] / heard[0] < 1.18);
            audio.SetLevelling(false);

            // Baseline 1 kHz flat
            audio.SetEqualizer(false, flat);
            audio.SetVolume(1.0f);
            cap.Clear(true);
            CHECK(audio.Play(wav1k));
            win.Pump(350);
            auto flatSamples = cap.Snapshot();
            audio.Stop();
            double rmsFlat1k = RmsOfTail(flatSamples, flatSamples.size() / 4);
            CHECK(rmsFlat1k > 0.45 && rmsFlat1k < 0.65);

            // A -6 dB preamp halves it
            audio.SetEqualizer(true, flat);
            audio.SetPreamp(-6.0f, false);
            cap.Clear(true);
            CHECK(audio.Play(wav1k));
            win.Pump(350);
            auto preampSamples = cap.Snapshot();
            audio.Stop();
            const double ratio = RmsOfTail(preampSamples, preampSamples.size() / 4) / rmsFlat1k;
            CHECK(ratio > 0.45 && ratio < 0.56);
            // +12 dB without Auto-Preamp would go far past full scale: the limiter holds it there
            audio.SetPreamp(12.0f, false);
            cap.Clear(true);
            CHECK(audio.Play(wav1k));
            win.Pump(350);
            auto loud = cap.Snapshot();
            audio.Stop();
            float top = 0;
            for (float sample : loud)
                top = std::max(top, std::fabs(sample));
            CHECK(top > 0.9f && top <= 1.01f);  // the capture device resamples after the limiter, which adds a hair
            audio.SetPreamp(0.0f, true);

            // +12 dB at 1 kHz (band 5): headroom -12 dB -> peak <= 0.85, 1 kHz stays near rmsFlat1k
            std::array<float, Audio::kBands> boost1k{};
            boost1k[5] = 12.0f;
            audio.SetEqualizer(true, boost1k);
            cap.Clear(true);
            CHECK(audio.Play(wav1k));
            win.Pump(350);
            auto boost1kSamples = cap.Snapshot();
            audio.Stop();
            double rmsBoost1k = RmsOfTail(boost1kSamples, boost1kSamples.size() / 4);
            double peakBoost1k = PeakOfTail(boost1kSamples, boost1kSamples.size() / 4);
            CHECK(peakBoost1k <= 0.86);
            CHECK(std::fabs(rmsBoost1k - rmsFlat1k) < 0.08);

            // 250 Hz tone with +12 dB at 1 kHz -> attenuated by -12 dB headroom (~0.251x)
            cap.Clear(true);
            CHECK(audio.Play(wav250));
            win.Pump(350);
            auto atten250Samples = cap.Snapshot();
            audio.Stop();
            double rmsAtten250 = RmsOfTail(atten250Samples, atten250Samples.size() / 4);
            CHECK(rmsAtten250 < rmsFlat1k * 0.33 && rmsAtten250 > rmsFlat1k * 0.18);

            // -12 dB at 1 kHz -> 1 kHz attenuated by -12 dB (~0.251x)
            std::array<float, Audio::kBands> cut1k{};
            cut1k[5] = -12.0f;
            audio.SetEqualizer(true, cut1k);
            cap.Clear(true);
            CHECK(audio.Play(wav1k));
            win.Pump(350);
            auto cut1kSamples = cap.Snapshot();
            audio.Stop();
            double rmsCut1k = RmsOfTail(cut1kSamples, cut1kSamples.size() / 4);
            CHECK(rmsCut1k < rmsFlat1k * 0.33 && rmsCut1k > rmsFlat1k * 0.18);

            // SetVolume(0.25f)
            audio.SetEqualizer(false, flat);
            audio.SetVolume(0.25f);
            cap.Clear(true);
            CHECK(audio.Play(wav1k));
            win.Pump(350);
            auto volSamples = cap.Snapshot();
            audio.Stop();
            double rmsVol = RmsOfTail(volSamples, volSamples.size() / 4);
            CHECK(std::fabs(rmsVol - rmsFlat1k * 0.25) < 0.04);

            // Mono 22050 Hz with +12 dB on 16 kHz (above Nyquist = 11025 Hz): must be skipped safely
            std::array<float, Audio::kBands> boost16k{};
            boost16k[9] = 12.0f;
            audio.SetVolume(1.0f);
            audio.SetEqualizer(true, boost16k);
            cap.Clear(true);
            CHECK(audio.Play(wavMono22));
            win.Pump(350);
            auto monoSamples = cap.Snapshot();
            audio.Stop();
            double rmsMono = RmsOfTail(monoSamples, monoSamples.size() / 4);
            CHECK(rmsMono > 0.05 && std::isfinite(rmsMono));

            // Each file holds whole waves, so without a gap the join is as smooth as the rest of the tone
            audio.SetEqualizer(false, flat);
            cap.Clear(true);
            CHECK(audio.Play(wavA));
            CHECK(audio.SetNext(wavA));
            win.Pump(1400);
            auto joined = cap.Snapshot();
            audio.Stop();
            size_t sounding = 0;
            float step = 0;
            for (size_t i = 2; i < joined.size(); i += 2) {
                step = std::max(step, std::fabs(joined[i] - joined[i - 2]));
                sounding += std::fabs(joined[i]) > 0.001f;
            }
            printf("join: largest step %.4f, %zu sounding frames\n", step, sounding);
            CHECK(step < 0.035f && sounding > 50000);

            BASS_ChannelRemoveDSP(devMix, capDsp);
            capDsp = 0;
            devMix = 0;
        } else {
            CHECK(false && "STREAMPROC_DEVICE unavailable on silent device");
        }
        audio.Close();
        CHECK(BASS_GetConfig(BASS_CONFIG_HANDLES) == 0);
    }

    // 9. 200 fast Play / SetNext / SetPosition calls without a hang
    {
        Audio audio;
        CHECK(audio.Open(win.hwnd, kAudioMsg, L"", true));
        ULONGLONG t0 = GetTickCount64();
        std::array<float, Audio::kBands> gains{};
        gains[2] = 6.0f;
        for (int i = 0; i < 200; ++i) {
            CHECK(audio.Play((i % 2 == 0) ? wavA : wavB));
            if (i % 3 == 0)
                CHECK(audio.SetNext(wavC));
            if (i % 5 == 0)
                CHECK(audio.SetPosition(0.3));
            if (i % 7 == 0) {
                audio.Pause();
                audio.Resume();
            }
            if (i % 11 == 0)
                audio.SetEqualizer((i % 22) == 0, gains);
            if (i % 13 == 0)
                audio.SetCrossfade((i % 26) == 0 ? 0.5 : 0.0);
        }
        audio.Stop();
        ULONGLONG elapsed = GetTickCount64() - t0;
        CHECK(elapsed < 10000);
        printf("200 rapid ops finished in %llu ms\n", static_cast<unsigned long long>(elapsed));
        audio.Close();
        CHECK(BASS_GetConfig(BASS_CONFIG_HANDLES) == 0);
    }

    printf("test_audio: %d failure(s)\n", gFailures);
    return gFailures == 0 ? 0 : 1;
}
