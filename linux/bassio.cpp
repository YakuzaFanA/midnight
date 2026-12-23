#include "bassio.h"

#include <dirent.h>
#include <unistd.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <optional>
#include <utility>

#include "bass.h"
#include "bassmix.h"

namespace bassio {

// The loudness scan reads tags on its own thread, while exclusive mode frees and reopens the device.
static std::mutex lifetime;
static bool direct;  // the open device is the hardware itself

static bool Hardware(const BASS_DEVICEINFO& info)
{
    return info.driver && !strncmp(info.driver, "hw:", 3);
}

bool Hardware(int device)
{
    BASS_DEVICEINFO info;
    return device > 0 && BASS_GetDeviceInfo(device, &info) && Hardware(info);
}

// The card and PCM numbers of a hardware device.
static bool Address(int device, int* card, int* pcm)
{
    BASS_DEVICEINFO info;
    *pcm = 0;
    return device > 0 && BASS_GetDeviceInfo(device, &info) && info.driver && sscanf(info.driver, "hw:%d,%d", card, pcm) >= 1;
}

int Card(int device)
{
    int card = -1, pcm = 0;
    return Address(device, &card, &pcm) ? card : -1;
}

float DitherStep(int device)
{
    int card = 0, pcm = 0;
    if (!Address(device, &card, &pcm))
        return 0;
    float step = 0;
    char path[64], line[64];
    snprintf(path, sizeof path, "/proc/asound/card%d/pcm%dp/sub0/hw_params", card, pcm);
    if (FILE* params = fopen(path, "r")) {
        while (fgets(line, sizeof line, params))
            if (!strncmp(line, "format: S16", 11))
                step = 1.f / 32768;
            else if (!strncmp(line, "format: S24", 11))
                step = 1.f / 8388608;
        fclose(params);
    }
    return step;
}

std::vector<Device> Devices()
{
    std::vector<Device> names;
    BASS_DEVICEINFO info;
    for (int i = 1; BASS_GetDeviceInfo(i, &info); ++i)
        if ((info.flags & BASS_DEVICE_ENABLED) && info.name)
            names.push_back({info.name, Hardware(info)});
    return names;
}

int FindDevice(const std::string& name)
{
    if (name.empty())
        return -1;
    BASS_DEVICEINFO info;
    for (int i = 1; BASS_GetDeviceInfo(i, &info); ++i)
        if ((info.flags & BASS_DEVICE_ENABLED) && info.name && name == info.name)
            return i;
    return -1;
}

// The output stream keeps no buffer of its own (edits must reach the very next block), so the device's is all that
// covers a late wake-up. BASS's default (10 ms slices) crackled on real hardware.
static void DeviceBuffer()
{
    BASS_SetConfig(BASS_CONFIG_DEV_PERIOD, 30);
    BASS_SetConfig(BASS_CONFIG_DEV_BUFFER, 150);
}

// A hardware device in shared playback goes through dmix, so other programs keep their sound.
static DWORD SharedFlags(int device) { return Hardware(device) ? BASS_DEVICE_DMIX : 0; }

int NativeRate(const std::string& path)
{
    const auto source = BASS_StreamCreateFile(FALSE, path.c_str(), 0, 0, BASS_STREAM_DECODE);
    if (!source)
        return 0;
    BASS_CHANNELINFO info;
    const int rate = BASS_ChannelGetInfo(source, &info) ? int(info.freq) : 0;
    Close(source);
    return rate;
}

// The sound server's output for a card, or empty when it has none. `server` says whether there is one to ask at all.
static std::string SinkFor(int device, bool* server = nullptr)
{
    if (server)
        *server = false;
    int card = 0, pcm = 0;
    if (!Hardware(device) || !Address(device, &card, &pcm))
        return {};
    std::string found, name;
    int atCard = -1, atPcm = -1;
    FILE* list = popen("LC_ALL=C timeout 1 pactl list sinks 2>/dev/null", "r");
    if (!list)
        return {};
    char line[512], value[400];
    while (fgets(line, sizeof line, list)) {
        if (sscanf(line, " Name: %399s", value) == 1) {
            name = value;
            atCard = atPcm = -1;
        } else if (sscanf(line, " alsa.card = \"%d\"", &atCard) != 1) {  // PipeWire lists the card first, PulseAudio the PCM
            sscanf(line, " alsa.device = \"%d\"", &atPcm);
        }
        if (found.empty() && atCard == card && atPcm == pcm)
            found = name;
    }
    const bool answered = pclose(list) == 0;
    if (server)
        *server = answered;
    return found;
}

// A chosen device is played through the sound server when it can be, as Windows shared mode does: the desktop's
// volume then works on it and other programs keep their sound. The server reads the target from the environment.
static std::string routed;   // the sink reached that way, else empty
static int sinkless = -1;    // a device whose sink did not come back: not waited for again until it is there

bool Reroute(int device)
{
    return SinkFor(device) != routed;  // another device, or its sink was renamed by a change of profile
}

// Points the sound server's clients at a sink, or puts back what the user had set.
static void Target(const std::string& sink)
{
    static const char* const names[] = {"PIPEWIRE_NODE", "PULSE_SINK"};
    static const std::optional<std::string> before[] = {
        getenv(names[0]) ? std::optional<std::string>(getenv(names[0])) : std::nullopt,
        getenv(names[1]) ? std::optional<std::string>(getenv(names[1])) : std::nullopt};
    for (int i = 0; i < 2; ++i) {
        if (!sink.empty())
            setenv(names[i], sink.c_str(), 1);
        else if (before[i])
            setenv(names[i], before[i]->c_str(), 1);
        else
            unsetenv(names[i]);
    }
}

static bool Route(int device, int waitMs)
{
    bool server = false;
    std::string sink = SinkFor(device, &server);
    if (sink.empty() && server && waitMs > 0 && device != sinkless) {
        const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(waitMs);
        while (sink.empty() && std::chrono::steady_clock::now() < end) {
            usleep(100 * 1000);
            sink = SinkFor(device);
        }
        if (sink.empty())
            sinkless = device;
    }
    if (!sink.empty())
        sinkless = -1;
    if (sink != routed) {
        Target(sink);
        routed = sink;
    }
    return !sink.empty();
}

// The same order as PickExclusiveRate on Windows: a multiple of the song's family above it, then below, then 48 kHz.
std::vector<int> DirectRates(int native)
{
    if (native <= 0)
        return {};
    const int family = native % 44100 == 0 ? 44100 : native % 48000 == 0 ? 48000 : 0;
    const auto score = [=](int rate) {
        const bool above = rate > native;
        const bool sameFamily = family && rate % family == 0;
        const int priority = rate == native ? -1 : sameFamily ? (above ? 0 : 1) : rate == 48000 ? 2 : above ? 3 : 4;
        return std::make_pair(priority, above ? rate - native : native - rate);
    };
    std::vector<int> rates{44100, 48000, 88200, 96000, 176400, 192000, 352800};
    if (std::find(rates.begin(), rates.end(), native) == rates.end())
        rates.push_back(native);
    std::sort(rates.begin(), rates.end(), [&](int a, int b) { return score(a) < score(b); });
    return rates;
}

bool InitDirect(int device, int rate)
{
    const std::lock_guard lock(lifetime);
    DeviceBuffer();
    if (!Hardware(device) || rate <= 0 || !BASS_Init(device, rate, BASS_DEVICE_STEREO, nullptr, nullptr))
        return false;
    // Linux BASS may silently retry through dmix or negotiate a different rate.
    BASS_INFO info;
    if (BASS_GetInfo(&info) && !(info.initflags & BASS_DEVICE_DMIX) && info.freq == DWORD(rate) && info.speakers == 2)
        return direct = true;
    BASS_Free();
    return false;
}

bool Busy() { return BASS_ErrorGetCode() == BASS_ERROR_BUSY; }

bool InitShared(int device, int waitMs)
{
    const std::lock_guard lock(lifetime);
    DeviceBuffer();
    direct = false;
    if (Route(device, waitMs))
        device = -1;
    if (Hardware(device)) {
        if (BASS_Init(device, 44100, BASS_DEVICE_DMIX, nullptr, nullptr) || BASS_ErrorGetCode() == BASS_ERROR_ALREADY)
            return true;
        device = -1;
    }
    if (BASS_Init(device, 44100, 0, nullptr, nullptr) || BASS_ErrorGetCode() == BASS_ERROR_ALREADY)
        return true;
    // The ALSA default is not routed to the sound server on some systems (minimal installs, WSL): try the sound server itself.
    BASS_DEVICEINFO info;
    for (int i = 1; device == -1 && BASS_GetDeviceInfo(i, &info); ++i)
        if ((info.flags & BASS_DEVICE_ENABLED) && info.name &&
            (strstr(info.name, "PulseAudio") || strstr(info.name, "PipeWire")) && BASS_Init(i, 44100, 0, nullptr, nullptr))
            return true;
    return false;
}

void LoadPlugins(const std::string& pluginDir)
{
    // flac, opus, aac/m4a, wavpack, ape and alac come as add-on libraries next to libbass.so
    if (DIR* dir = opendir(pluginDir.c_str())) {
        while (const dirent* entry = readdir(dir))
            if (!strncmp(entry->d_name, "libbass", 7) && strcmp(entry->d_name, "libbass.so") &&
                strcmp(entry->d_name, "libbassmix.so") && strstr(entry->d_name, ".so"))
                BASS_PluginLoad((pluginDir + "/" + entry->d_name).c_str(), 0);
        closedir(dir);
    }
}

void Free()
{
    const std::lock_guard lock(lifetime);
    direct = false;
    BASS_Free();
}

bool Fft(const float* stereo, int frames, float* bins)
{
    // The real output belongs to the child. Use the same BASS windows here without opening a sound device.
    static const auto stream = [] {
        if (!BASS_Init(0, 44100, 0, nullptr, nullptr) && BASS_ErrorGetCode() != BASS_ERROR_ALREADY)
            return HSTREAM(0);
        return BASS_StreamCreate(44100, 2, BASS_SAMPLE_FLOAT | BASS_STREAM_DECODE, STREAMPROC_PUSH, nullptr);
    }();
    const DWORD flag = frames == 4096 ? BASS_DATA_FFT4096 : frames == 2048 ? BASS_DATA_FFT2048 : BASS_DATA_FFT1024;
    const DWORD bytes = frames * 2 * sizeof(float);
    return stream && BASS_StreamPutData(stream, stereo, bytes) != DWORD(-1) &&
           BASS_ChannelGetData(stream, bins, flag) == bytes;
}

static loudness::Tags Tags(Stream source)
{
    loudness::Tags tags;
    for (auto format : {BASS_TAG_OGG, BASS_TAG_APE, BASS_TAG_MP4})
        loudness::ReadList(tags, BASS_ChannelGetTags(source, format));
    loudness::ReadId3v2(tags, BASS_ChannelGetTags(source, BASS_TAG_ID3V2));
    return tags;
}

bool Tagged(const std::string& path)
{
    const std::lock_guard lock(lifetime);
    const bool borrowed = BASS_GetDevice() == DWORD(-1) && BASS_Init(0, 44100, 0, nullptr, nullptr);  // nothing is open
    const auto source = BASS_StreamCreateFile(FALSE, path.c_str(), 0, 0, BASS_STREAM_DECODE);
    const bool tagged = !source || Tags(source).Any();  // skip unreadable files
    Close(source);
    if (borrowed)
        BASS_Free();
    return tagged;
}

Stream Decoder(const std::string& path, int rate, double start, double& duration, loudness::Tags* tags, bool* resampled)
{
    const auto source = BASS_StreamCreateFile(FALSE, path.c_str(), 0, 0,
        BASS_SAMPLE_FLOAT | BASS_STREAM_PRESCAN | BASS_STREAM_DECODE | BASS_ASYNCFILE);
    if (!source)
        return 0;
    if (tags)
        *tags = Tags(source);
    const auto length = BASS_ChannelGetLength(source, BASS_POS_BYTE);
    duration = length == QWORD(-1) ? 0 : BASS_ChannelBytes2Seconds(source, length);
    if (start > 0 && !BASS_ChannelSetPosition(source, BASS_ChannelSeconds2Bytes(source, start), BASS_POS_BYTE)) {
        Close(source);
        return 0;
    }
    // Exclusive on hardware without the song's rate: resample with the longer filter, as Windows does.
    BASS_CHANNELINFO info;
    if (direct && BASS_ChannelGetInfo(source, &info) && info.freq != DWORD(rate)) {
        BASS_ChannelSetAttribute(source, BASS_ATTRIB_SRC, 4);
        if (resampled)
            *resampled = true;
    }
    const auto mixer = BASS_Mixer_StreamCreate(rate, 2, BASS_STREAM_DECODE | BASS_SAMPLE_FLOAT | BASS_MIXER_END);
    // Decoders must survive freeing the old device after an output move.
    if (mixer && BASS_ChannelSetDevice(source, BASS_NODEVICE) && BASS_ChannelSetDevice(mixer, BASS_NODEVICE) &&
        BASS_Mixer_StreamAddChannel(mixer, source,
            BASS_MIXER_CHAN_NORAMPIN | BASS_MIXER_CHAN_DOWNMIX | BASS_MIXER_CHAN_AUTOFREE))
        return mixer;
    Close(mixer);
    Close(source);
    return 0;
}

static DWORD CALLBACK Render(HSTREAM, void* buffer, DWORD bytes, void* user)
{
    bool end = false;
    const int frames = static_cast<Source*>(user)->Render(static_cast<float*>(buffer), bytes / (2 * sizeof(float)), end);
    return DWORD(frames * 2 * sizeof(float)) | (end ? BASS_STREAMPROC_END : 0);
}

Stream Output(int rate, Source& source)
{
    const auto stream = BASS_StreamCreate(rate, 2, BASS_SAMPLE_FLOAT, Render, &source);
    // The source already buffers the audio. Keep edits possible up to the final device mix.
    if (stream && !BASS_ChannelSetAttribute(stream, BASS_ATTRIB_BUFFER, 0)) {
        Close(stream);
        return 0;
    }
    return stream;
}

bool Move(Stream stream, int device)
{
    const std::lock_guard lock(lifetime);
    const auto old = BASS_GetDevice();
    if (BASS_Init(device, 44100, SharedFlags(device), nullptr, nullptr))
        device = int(BASS_GetDevice());
    else if (BASS_ErrorGetCode() == BASS_ERROR_ALREADY)
        return device == -1 || DWORD(device) == old;
    else
        return false;
    if (stream && !BASS_ChannelSetDevice(stream, device)) {
        BASS_Free();
        BASS_SetDevice(old);
        return false;
    }
    if (BASS_SetDevice(old))
        BASS_Free();
    return BASS_SetDevice(device);
}

void Close(Stream stream)
{
    if (stream)
        BASS_StreamFree(stream);
}

bool Play(Stream stream) { return stream && BASS_ChannelPlay(stream, FALSE); }
void Pause(Stream stream)
{
    if (stream)
        BASS_ChannelPause(stream);
}
bool Stopped(Stream stream) { return !stream || BASS_ChannelIsActive(stream) == BASS_ACTIVE_STOPPED; }

double Position(Stream stream)
{
    const QWORD bytes = stream ? BASS_ChannelGetPosition(stream, BASS_POS_BYTE) : QWORD(-1);
    return bytes == QWORD(-1) ? -1.0 : BASS_ChannelBytes2Seconds(stream, bytes);
}

void SetVolume(Stream stream, float level)
{
    if (stream)
        BASS_ChannelSetAttribute(stream, BASS_ATTRIB_VOL, level);
}

int Read(Stream decoder, float* frames, int count)
{
    const DWORD got = BASS_ChannelGetData(decoder, frames, count * 2 * sizeof(float));
    return got == DWORD(-1) ? 0 : int(got / (2 * sizeof(float)));
}
}
