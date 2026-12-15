#include "bassio.h"

#include <dirent.h>
#include <cstring>

#include "bass.h"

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
            if (!strncmp(entry->d_name, "libbass", 7) && strcmp(entry->d_name, "libbass.so") && strstr(entry->d_name, ".so"))
                BASS_PluginLoad((pluginDir + "/" + entry->d_name).c_str(), 0);
        closedir(dir);
    }
    return true;
}

void Free() { BASS_Free(); }

Stream Open(const std::string& path, bool decode)
{
    return BASS_StreamCreateFile(FALSE, path.c_str(), 0, 0, BASS_SAMPLE_FLOAT | BASS_STREAM_PRESCAN | (decode ? BASS_STREAM_DECODE : 0));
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

double Length(Stream stream)
{
    const QWORD bytes = stream ? BASS_ChannelGetLength(stream, BASS_POS_BYTE) : QWORD(-1);
    return bytes == QWORD(-1) ? -1.0 : BASS_ChannelBytes2Seconds(stream, bytes);
}

bool Seek(Stream stream, double seconds)
{
    if (!stream)
        return false;
    const QWORD bytes = BASS_ChannelSeconds2Bytes(stream, seconds);
    return bytes != QWORD(-1) && BASS_ChannelSetPosition(stream, bytes, BASS_POS_BYTE);
}

void SetVolume(Stream stream, float level)
{
    if (stream)
        BASS_ChannelSetAttribute(stream, BASS_ATTRIB_VOL, level);
}

bool GetInfo(Stream stream, Info& info)
{
    BASS_CHANNELINFO channel;
    if (!stream || !BASS_ChannelGetInfo(stream, &channel))
        return false;
    info.rate = int(channel.freq);
    info.channels = int(channel.chans);
    return true;
}

int Read(Stream decoder, float* frames, int count)
{
    BASS_CHANNELINFO channel;
    if (!decoder || !BASS_ChannelGetInfo(decoder, &channel) || channel.chans < 1)
        return 0;
    const DWORD got = BASS_ChannelGetData(decoder, frames, DWORD(count * int(channel.chans) * int(sizeof(float))) | BASS_DATA_FLOAT);
    if (got == DWORD(-1))
        return 0;
    return int(got / (channel.chans * sizeof(float)));
}
}
