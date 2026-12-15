#pragma once
#include <cstdint>
#include <string>
#include <vector>

// A small plain C++ face on the BASS audio library. It is its own file so BASS's header
// (which defines Windows-style names itself) never meets the Windows shim headers.
namespace bassio {
using Stream = std::uint32_t;  // 0 is "no stream"

struct Info {
    int rate = 0;
    int channels = 0;
};

std::vector<std::string> Devices();           // names of the usable outputs
int FindDevice(const std::string& name);      // BASS device number; -1 is the system default
bool Init(int device, const std::string& pluginDir);  // (re)starts BASS on that output and loads the format add-ons found in pluginDir
void Free();

Stream Open(const std::string& path, bool decode);  // 0 when the file cannot be opened
void Close(Stream stream);
bool Play(Stream stream);
void Pause(Stream stream);
bool Stopped(Stream stream);                  // reached its end (or was stopped)
double Position(Stream stream);               // seconds, -1 on error
double Length(Stream stream);
bool Seek(Stream stream, double seconds);
void SetVolume(Stream stream, float level);
bool GetInfo(Stream stream, Info& info);
int Read(Stream decoder, float* frames, int count);  // frames read (interleaved float), 0 or less at the end
}
