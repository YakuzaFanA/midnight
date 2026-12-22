#include "../app/audio.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QThread>
#include <algorithm>
#include <cmath>
#include <cstdio>

int RunAudioBackend();
BOOL PostMessageW(HWND, UINT, WPARAM, LPARAM) { return TRUE; }

static bool WaitFor(auto condition)
{
    QElapsedTimer timer;
    timer.start();
    while (!condition() && timer.elapsed() < 2500) {
        QCoreApplication::processEvents();
        QThread::msleep(5);
    }
    return condition();
}

#define CHECK(condition) do { if (!(condition)) { std::fprintf(stderr, "FAIL %s\n", #condition); return 1; } } while (0)

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    if (app.arguments().at(1) == "--audio-backend")
        return RunAudioBackend();
    const auto mode = qgetenv("OUTPUT_TEST");
    const bool direct = mode == "direct";
    const auto tone = app.arguments().at(1).toStdWString();
    const QString cache = qEnvironmentVariable("MIDNIGHT_DIR") + "/loudness-" + mode;
    Audio audio;
    audio.SetLoudnessCache(cache.toStdWString());
    CHECK(audio.Open(nullptr, 0));
    CHECK(WaitFor([&] { return !audio.Devices().empty(); }));
    CHECK(!audio.ExclusiveActive() && !audio.ExclusiveAvailable());
    CHECK(audio.SetDevice(L"Test DAC"));
    CHECK(WaitFor([&] { return audio.ExclusiveAvailable(); }));
    std::array<float, Audio::kBands> bands{};
    bands[5] = -15;
    audio.SetEqualizer(true, bands);
    audio.SetCrossfade(1);
    audio.SetExclusive(true);
    CHECK(audio.Play(tone));
    CHECK(WaitFor([&] { return audio.Position() > 0.4; }));
    CHECK(audio.ExclusiveActive() == direct);
    std::array<float, 4096> samples{};
    CHECK(audio.Waveform(samples.data(), 2048) == 2048);
    const float peak = *std::max_element(samples.begin(), samples.end());
    CHECK(direct ? peak > 0.08f : (peak > 0.01f && peak < 0.025f));
    if (direct) {
        // A 1 kHz tone at the source rate repeats every 48 frames.
        for (int i = 0; i < 2000; ++i)
            CHECK(std::abs(samples[i * 2] - samples[(i + 48) * 2]) < 0.0001f);
        const auto serial = audio.Serial();
        CHECK(audio.SetNext(tone));
        CHECK(audio.SetPosition(2.2));
        CHECK(WaitFor([&] { return audio.Position() > 2.6 || audio.Serial() != serial; }));
        CHECK(audio.Serial() == serial);
        CHECK(WaitFor([&] { return audio.Serial() == serial + 1; }));
        CHECK(audio.ExclusiveActive());
        audio.Pause();
        CHECK(WaitFor([&] { return !audio.ExclusiveActive(); }));
        audio.Resume();
        CHECK(WaitFor([&] { return audio.ExclusiveActive() && audio.Position() > 0.25; }));
        const double at = audio.Position();
        audio.SetExclusive(false);
        CHECK(WaitFor([&] { return !audio.ExclusiveActive() && audio.Position() > at + 0.1; }));
        audio.SetExclusive(true);
        CHECK(WaitFor([&] { return audio.ExclusiveActive(); }));
        CHECK(audio.SetDevice(L"Desktop"));
        CHECK(WaitFor([&] { return !audio.ExclusiveActive() && audio.Position() > at + 0.3; }));
        CHECK(audio.SetDevice(L"Test DAC"));
        CHECK(WaitFor([&] { return audio.ExclusiveActive(); }));
        CHECK(audio.SetNext(app.arguments().at(2).toStdWString()));
        CHECK(audio.SetPosition(2.6));
        CHECK(WaitFor([&] { return audio.Serial() == serial + 2 && audio.Position() > 0.15; }));
        CHECK(audio.ExclusiveActive() && std::abs(audio.Duration() - 2) < 0.01);
        CHECK(audio.Waveform(samples.data(), 2048) == 2048);
        // At 44.1 kHz a 500 Hz tone completes five cycles every 441 frames.
        CHECK(*std::max_element(samples.begin(), samples.end()) > 0.08f);
        for (int i = 0; i < 1500; ++i)
            CHECK(std::abs(samples[2 * i] - samples[2 * (i + 441)]) < 0.0001f);
    }
    if (argc > 3) {
        CHECK(audio.Play(app.arguments().at(3).toStdWString()));
        CHECK(WaitFor([&] { return audio.Position() > 0.25; }));
        CHECK(audio.ExclusiveActive() == direct);
    }
    if (mode == "one-rate-refused") {  // the next song has a rate the hardware takes: it gets its own try
        const auto serial = audio.Serial();
        CHECK(audio.SetNext(app.arguments().at(2).toStdWString()));
        CHECK(audio.SetPosition(2.6));
        CHECK(WaitFor([&] { return audio.Serial() != serial && audio.ExclusiveActive(); }));
    }
    audio.Stop();
    CHECK(!audio.ExclusiveActive());
    // Stop left the hardware closed: the loudness scan must still measure.
    audio.ScanLibrary({tone});
    CHECK(WaitFor([&] { return !audio.Scanning(); }));
    CHECK(QFileInfo(cache).size() > 0);
    std::printf("PASS %s\n", mode.constData());
}
