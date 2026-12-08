#pragma once
#include <unknwn.h>

#include <array>
#include <string>

struct SettingsState;
struct TrackItem;

// What Midnight's own app offers on top of AIMP's services: the sound and start-up settings. AIMP does not have it.
struct IMidnightApp : IUnknown {
    virtual void ReadSettings(SettingsState& settings) = 0;
    virtual void ApplySettings(const SettingsState& settings) = 0;
    virtual std::array<float, 32> Spectrum() = 0;  // the sound heard right now, bass to treble, 0..1
    virtual int Waveform(float* stereo, int frames) = 0;  // the newest sound itself; frames written
    virtual bool ReadTrackInfo(const std::wstring& path, TrackItem& track) = 0;
};
static const GUID IID_IMidnightApp = {0x4d69646e, 0x6967, 0x6874, {0x41, 0x70, 0x70, 0x53, 0x65, 0x74, 0x00, 0x01}};
