#include "bassio.h"

#include <dirent.h>
#include <cstring>

#include "bass.h"
#include "bassmix.h"

namespace bassio {

std::vector<std::string> Devices()
{
    std::vector<std::string> names;
    BASS_DEVICEINFO info;
    for (int i = 1; BASS_GetDeviceInfo(i, &info); ++i)
        if ((info.flags & BASS_DEVICE_ENABLED) && info.name)
            names.emplace_back(info.name);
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

bool Init(int device, const std::string& pluginDir)
{
    if (!BASS_Init(device, 44100, 0, nullptr, nullptr) && BASS_ErrorGetCode() != BASS_ERROR_ALREADY) {
        // The ALSA default is not routed to the sound server on some systems (minimal installs, WSL): try the sound server itself.
        bool started = false;
        BASS_DEVICEINFO info;
        for (int i = 1; !started && device == -1 && BASS_GetDeviceInfo(i, &info); ++i)
            if ((info.flags & BASS_DEVICE_ENABLED) && info.name && (strstr(info.name, "PulseAudio") || strstr(info.name, "PipeWire")))
                started = BASS_Init(i, 44100, 0, nullptr, nullptr);
        if (!started)
            return false;
    }
    // flac, opus, aac/m4a, wavpack, ape and alac come as add-on libraries next to libbass.so
    if (DIR* dir = opendir(pluginDir.c_str())) {
        while (const dirent* entry = readdir(dir))
            if (!strncmp(entry->d_name, "libbass", 7) && strcmp(entry->d_name, "libbass.so") &&
                strcmp(entry->d_name, "libbassmix.so") && strstr(entry->d_name, ".so"))
                BASS_PluginLoad((pluginDir + "/" + entry->d_name).c_str(), 0);
        closedir(dir);
    }
    return true;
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
