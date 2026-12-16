#pragma once
#include <cstdint>
#include <string>
#include <vector>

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
int NativeRate(const std::string& path);
bool InitDirect(int device, int rate);
bool InitShared(int device);
void Free();

Stream Decoder(const std::string& path, int rate, double start, double& duration);
Stream Output(int rate);
bool Push(Stream stream, const float* data, int frames);  // zero frames finishes the stream
void Close(Stream stream);
bool Play(Stream stream);
void Pause(Stream stream);
bool Stopped(Stream stream);                  // reached its end (or was stopped)
double Position(Stream stream);               // seconds, -1 on error
void SetVolume(Stream stream, float level);
int Read(Stream decoder, float* frames, int count);  // frames read (interleaved float), 0 or less at the end
}
