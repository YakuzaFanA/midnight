#pragma once
#include <windows.h>

#include <array>
#include <memory>
#include <string>
#include <vector>

DWORD PickExclusiveRate(DWORD nativeRate, const std::vector<DWORD>& acceptedRates);

// Plays songs through BASS. Every method is called on the UI thread; BASS's own threads only post messages to it.
enum class AudioEvent {
    NeedNext = 1,  // the song is about to end: call SetNext now (posted once per song, 15 s before its end or fade)
    Advanced = 2,  // the song given to SetNext has started and is now the current one
    Ended = 3,     // the song ended and there was no next one, or the next one could not be opened
    ExclusiveDeviceChanged = 4,  // LPARAM identifies the output session
};

class Audio {
public:
    static constexpr int kBands = 10;  // 31, 62, 125, 250, 500, 1k, 2k, 4k, 8k, 16k Hz
    static constexpr int kSpectrum = 32;

    Audio();
    ~Audio();
    // Events arrive as PostMessage(window, message, (WPARAM)AudioEvent, (LPARAM)Serial() of the song they are about).
    // deviceName "" means the Windows default, followed when the user changes it. silent uses BASS's "no sound" device.
    bool Open(HWND window, UINT message, const std::wstring& deviceName = L"", bool silent = false);
    void Close();

    // Replaces the current song. False when the file cannot be played; whatever was playing has stopped by then.
    bool Play(const std::wstring& path, bool startPaused = false);
    // The song that follows the current one without a gap (or fades in, with crossfade on). "" clears it.
    // May be called again at any time before the change happens; the last call wins.
    bool SetNext(const std::wstring& path);
    void Pause();
    void Resume();
    void Stop();
    bool Playing() const;
    bool Paused() const;
    LONG Serial() const;  // goes up every time a different song becomes the current one

    double Position() const;  // seconds
    double Duration() const;  // seconds
    bool SetPosition(double seconds);

    void SetVolume(float level);         // 0..1
    void SetCrossfade(double seconds);   // 0 is off
    void SetLevelling(bool on);          // plays every song about equally loud
    void SetEqualizer(bool on, const std::array<float, kBands>& gains);  // dB, -15..15

    // The bars show what was heard this many ms ago (default 80). More if they look early, less if they look late.
    void SetSpectrumDelay(int ms);
    // How loud each part of the sound heard right now is, 0..1, from 50 Hz to 16 kHz. All 0 while nothing plays.
    std::array<float, kSpectrum> Spectrum() const;
    // The newest sound itself, left and right in turn. How many frames were written; 0 while nothing plays.
    int Waveform(float* stereo, int frames) const;

    std::vector<std::wstring> Devices() const;  // names of the usable outputs, without the "Default" entry
    std::wstring Device() const;                // "" while following the Windows default
    bool SetDevice(const std::wstring& name);   // moves the playing song over without restarting it
    void SetExclusive(bool on);
    bool ExclusiveAvailable() const;
    bool ExclusiveActive() const;
    void OnExclusiveDeviceChange(LPARAM session);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
