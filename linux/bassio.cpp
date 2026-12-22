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
    // The output stream keeps no buffer of its own (edits must reach the very next block), so the device's is all that
    // covers a late wake-up. BASS's default (10 ms slices) crackled on real hardware.
    BASS_SetConfig(BASS_CONFIG_DEV_PERIOD, 30);
    BASS_SetConfig(BASS_CONFIG_DEV_BUFFER, 150);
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
    const auto source = BASS_StreamCreateFile(FALSE, path.c_str(), 0, 0, BASS_STREAM_DECODE);
    if (!source)
        return true;  // skip unreadable files
    const bool tagged = Tags(source).Any();
    Close(source);
    return tagged;
}

Stream Decoder(const std::string& path, int rate, double start, double& duration, loudness::Tags* tags)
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
    const auto old = BASS_GetDevice();
    if (BASS_Init(device, 44100, 0, nullptr, nullptr))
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
