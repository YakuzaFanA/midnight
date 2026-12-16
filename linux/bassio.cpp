#include "bassio.h"

#include <dirent.h>
#include <cstring>

#include "bass.h"
#include "bassmix.h"

namespace bassio {

static bool Hardware(const BASS_DEVICEINFO& info)
{
    return info.driver && !strncmp(info.driver, "hw:", 3);
}

bool Hardware(int device)
{
    BASS_DEVICEINFO info;
    return device > 0 && BASS_GetDeviceInfo(device, &info) && Hardware(info);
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

bool InitDirect(int device, int rate)
{
    if (!Hardware(device) || rate <= 0 || !BASS_Init(device, rate, BASS_DEVICE_STEREO, nullptr, nullptr))
        return false;
    // Linux BASS may silently retry through dmix or negotiate a different rate.
    BASS_INFO info;
    if (BASS_GetInfo(&info) && !(info.initflags & BASS_DEVICE_DMIX) && info.freq == DWORD(rate) && info.speakers == 2)
        return true;
    BASS_Free();
    return false;
}

bool InitShared(int device)
{
    if (Hardware(device)) {
        if (BASS_Init(device, 44100, BASS_DEVICE_DMIX, nullptr, nullptr))
            return true;
        device = -1;
    }
    if (BASS_Init(device, 44100, 0, nullptr, nullptr))
        return true;
    // Minimal installs and WSL may have no working ALSA default.
    BASS_DEVICEINFO info;
    for (int i = 1; device == -1 && BASS_GetDeviceInfo(i, &info); ++i)
        if ((info.flags & BASS_DEVICE_ENABLED) && info.name &&
            (strstr(info.name, "PulseAudio") || strstr(info.name, "PipeWire")) &&
            BASS_Init(i, 44100, 0, nullptr, nullptr))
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

void Free() { BASS_Free(); }

Stream Decoder(const std::string& path, int rate, double start, double& duration)
{
    const auto source = BASS_StreamCreateFile(FALSE, path.c_str(), 0, 0,
        BASS_SAMPLE_FLOAT | BASS_STREAM_PRESCAN | BASS_STREAM_DECODE | BASS_ASYNCFILE);
    if (!source)
        return 0;
    const auto length = BASS_ChannelGetLength(source, BASS_POS_BYTE);
    duration = length == QWORD(-1) ? 0 : BASS_ChannelBytes2Seconds(source, length);
    if (start > 0 && !BASS_ChannelSetPosition(source, BASS_ChannelSeconds2Bytes(source, start), BASS_POS_BYTE)) {
        Close(source);
        return 0;
    }
    BASS_CHANNELINFO info;
    if (BASS_ChannelGetInfo(source, &info) && info.chans == 2 && info.freq == DWORD(rate))
        return source;
    const auto mixer = BASS_Mixer_StreamCreate(rate, 2, BASS_STREAM_DECODE | BASS_SAMPLE_FLOAT | BASS_MIXER_END);
    if (mixer && BASS_Mixer_StreamAddChannel(mixer, source,
            BASS_MIXER_CHAN_NORAMPIN | BASS_MIXER_CHAN_DOWNMIX | BASS_MIXER_CHAN_AUTOFREE))
        return mixer;
    Close(mixer);
    Close(source);
    return 0;
}

Stream Output(int rate)
{
    return BASS_StreamCreate(rate, 2, BASS_SAMPLE_FLOAT, STREAMPROC_PUSH, nullptr);
}

bool Push(Stream stream, const float* data, int frames)
{
    return BASS_StreamPutData(stream, data, frames ? frames * 2 * sizeof(float) : BASS_STREAMPROC_END) != DWORD(-1);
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
