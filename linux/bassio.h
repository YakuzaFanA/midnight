#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "loudness.h"

// A small plain C++ face on the BASS audio library. It is its own file so BASS's header
// (which defines Windows-style names itself) never meets the Windows shim headers.
namespace bassio {
using Stream = std::uint32_t;  // 0 is "no stream"

struct Device {
    std::string name;
    bool hardware;
};
std::vector<Device> Devices();
int FindDevice(const std::string& name);      // BASS device number; -1 is the system default
void LoadPlugins(const std::string& pluginDir);
bool Hardware(int device);
float DitherStep(int device);                 // one step of the open hardware's 16 or 24-bit format, else 0
int Card(int device);                        // the ALSA card number of a hardware device, else -1
int NativeRate(const std::string& path);
std::vector<int> DirectRates(int native);     // rates to ask the hardware for, best first: the song's own leads
bool InitDirect(int device, int rate);
bool Busy();                                 // the last open failed only because the device was not free
bool InitShared(int device, int waitMs = 0);  // waitMs: for a card just handed back to the sound server
// True when the open shared output does not reach this device the way it should, so it has to be reopened.
bool Reroute(int device);
void Free();
bool Fft(const float* stereo, int frames, float* bins);

Stream Decoder(const std::string& path, int rate, double start, double& duration, loudness::Tags* tags = nullptr,
               bool* resampled = nullptr);
bool Tagged(const std::string& path);
struct Source {
    virtual int Render(float* samples, int frames, bool& end) = 0;
};
Stream Output(int rate, Source& source);
bool Move(Stream stream, int device);
void Close(Stream stream);
bool Play(Stream stream);
void Pause(Stream stream);
bool Stopped(Stream stream);                  // reached its end (or was stopped)
double Position(Stream stream);               // seconds, -1 on error
void SetVolume(Stream stream, float level);
int Read(Stream decoder, float* frames, int count);  // frames read (interleaved float), 0 or less at the end
}
