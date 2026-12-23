#include "../app/audio.h"
#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDBusVariant>
#include <QDBusPendingCall>
#include <QDBusVirtualObject>
#include <QFile>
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

// Stands in for the sound server, which holds card 0 until asked for it (or keeps it).
struct Holder : QDBusVirtualObject {
    const QString name = "org.freedesktop.ReserveDevice1.Audio0";
    bool gives = true;
    int asked = 0;
    QString introspect(const QString&) const override { return {}; }
    bool handleMessage(const QDBusMessage& call, const QDBusConnection& bus) override
    {
        if (call.member() != "RequestRelease")
            return false;
        ++asked;
        if (gives) {
            bus.interface()->unregisterService(name);
            QFile(qEnvironmentVariable("MIDNIGHT_DIR") + "/released").open(QIODevice::WriteOnly);
        }
        return bus.send(call.createReply(gives));
    }
    bool Hold()
    {
        auto bus = QDBusConnection::sessionBus();
        return bus.registerVirtualObject("/org/freedesktop/ReserveDevice1/Audio0", this) &&
               bus.interface()->registerService(name, QDBusConnectionInterface::DontQueueService,
                                                QDBusConnectionInterface::AllowReplacement).value() ==
                   QDBusConnectionInterface::ServiceRegistered;
    }
    bool Taken() const { return QDBusConnection::sessionBus().interface()->isServiceRegistered(name); }
};

// The largest difference between samples one period apart, or -1 without a tone. Noise shows up here.
static float Jitter(Audio& audio, int period)
{
    std::array<float, 4096> samples{};
    if (audio.Waveform(samples.data(), 2048) != 2048 || *std::max_element(samples.begin(), samples.end()) <= 0.04f)  // the tone is 0.088, less at 80%
        return -1;
    float worst = 0;
    for (int i = 0; i < 1500; ++i)
        worst = std::max(worst, std::abs(samples[2 * i] - samples[2 * (i + period)]));
    return worst;
}

// The tail of what was sent repeats every `period` frames: a 500 Hz tone does so every 96 at 48 kHz, 441 at 44.1 kHz (five cycles).
static bool Repeats(Audio& audio, int period)
{
    std::array<float, 4096> samples{};
    if (audio.Waveform(samples.data(), 2048) != 2048 || *std::max_element(samples.begin(), samples.end()) <= 0.08f)
        return false;
    for (int i = 0; i < 1500; ++i)
        if (std::abs(samples[2 * i] - samples[2 * (i + period)]) >= 0.001f)
            return false;
    return true;
}

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    if (app.arguments().at(1) == "--audio-backend")
        return RunAudioBackend();
    const auto mode = qgetenv("OUTPUT_TEST");
    const bool direct = mode == "direct";
    const bool exclusive = direct || mode == "one-rate-refused";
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
    if (mode == "skips" || mode == "no-server") {  // a card that will not open must not stall the player
        audio.SetExclusive(true);
        QElapsedTimer waited;
        waited.start();
        for (int i = 0; i < (mode == "skips" ? 4 : 1); ++i) {
            CHECK(audio.Play(tone));
            QCoreApplication::processEvents();
        }
        CHECK(WaitFor([&] { return audio.Position() > 0.1 || audio.Paused(); }) && !audio.Paused());
        CHECK(mode == "skips" || waited.elapsed() < 1200);  // with no sound server there is nothing to wait for
        std::printf("PASS %s\n", mode.constData());
        return 0;
    }
    if (mode == "renamed") {  // the desktop switched the card's profile: its sink has another name now
        const auto last = [] {
            QFile log(qEnvironmentVariable("MIDNIGHT_DIR") + "/inits-renamed");
            return log.open(QIODevice::ReadOnly) ? log.readAll().trimmed().split('\n').last() : QByteArray();
        };
        CHECK(audio.Play(tone));
        CHECK(WaitFor([&] { return audio.Position() > 0.4; }) && last() == "-1 fake_sink");
        QFile name(qEnvironmentVariable("MIDNIGHT_DIR") + "/sink-name");
        CHECK(name.open(QIODevice::WriteOnly) && name.write("other_sink") > 0);
        name.close();
        CHECK(audio.Play(tone));
        CHECK(WaitFor([&] { return last() == "-1 other_sink"; }));
        name.remove();
        std::printf("PASS %s\n", mode.constData());
        return 0;
    }
    if (mode == "server" || mode == "pulse") {  // exclusive off: a chosen card is played through the sound server, so its volume works
        const auto opens = [] {
            QFile log(qEnvironmentVariable("MIDNIGHT_DIR") + "/inits-" + qEnvironmentVariable("OUTPUT_TEST"));
            return log.open(QIODevice::ReadOnly) ? log.readAll().trimmed().split('\n') : QList<QByteArray>{};
        };
        CHECK(audio.Play(tone));
        CHECK(WaitFor([&] { return audio.Position() > 0.4; }));
        CHECK(!opens().isEmpty() && opens().last() == "-1 fake_sink" && !opens().contains("2 -"));
        CHECK(audio.SetDevice(L""));  // back to the system's own choice
        CHECK(WaitFor([&] { return opens().last() == "-1 -"; }));
        CHECK(audio.SetDevice(L"Test DAC"));
        CHECK(WaitFor([&] { return opens().last() == "-1 fake_sink"; }));
        const double at = audio.Position();
        CHECK(WaitFor([&] { return audio.Position() > at + 0.2; }));
        std::printf("PASS %s\n", mode.constData());
        return 0;
    }
    audio.SetExclusive(true);
    if (mode == "held" || mode == "kept") {
        Holder holder;
        holder.gives = mode == "held";
        CHECK(holder.Hold());
        CHECK(audio.Play(tone));
        CHECK(WaitFor([&] { return audio.Position() > 0.4; }));
        CHECK(holder.asked == 1 && audio.ExclusiveActive() == holder.gives);
        if (holder.gives) {  // ours while playing, handed back on pause
            CHECK(holder.Taken());
            // The real sound server asks for it back at once. Unanswered, it loses the card for good.
            auto ask = QDBusMessage::createMethodCall(holder.name, "/org/freedesktop/ReserveDevice1/Audio0",
                                                      "org.freedesktop.ReserveDevice1", "RequestRelease");
            ask << -20;
            auto answer = QDBusConnection::sessionBus().asyncCall(ask, 5000);
            QElapsedTimer waited;
            waited.start();
            CHECK(WaitFor([&] { return answer.isFinished(); }) && waited.elapsed() < 1000);
            CHECK(answer.reply().type() == QDBusMessage::ReplyMessage && !answer.reply().arguments().value(0).toBool());
            auto who = QDBusMessage::createMethodCall(holder.name, "/org/freedesktop/ReserveDevice1/Audio0",
                                                      "org.freedesktop.DBus.Properties", "Get");
            who << "org.freedesktop.ReserveDevice1" << "ApplicationName";
            auto name = QDBusConnection::sessionBus().asyncCall(who, 5000);
            CHECK(WaitFor([&] { return name.isFinished(); }) && name.reply().type() == QDBusMessage::ReplyMessage &&
                  name.reply().arguments().value(0).value<QDBusVariant>().variant().toString() == "Midnight");
            audio.Pause();
            CHECK(WaitFor([&] { return !audio.ExclusiveActive() && !holder.Taken(); }));
        }
        std::printf("PASS %s\n", mode.constData());
        return 0;
    }
    if (mode == "late") {  // busy for a moment: wait for the song's own rate rather than take another
        CHECK(audio.Play(tone));
        CHECK(WaitFor([&] { return audio.Position() > 0.4; }));
        CHECK(audio.ExclusiveActive() && Repeats(audio, 48));
        std::printf("PASS %s\n", mode.constData());
        return 0;
    }
    if (mode == "voice") {  // as on Windows, the volume is for the music: the DJ keeps its own level
        audio.SetVolume(0.2f);
        CHECK(audio.Play(tone));
        CHECK(WaitFor([&] { return audio.Position() > 0.3; }));
        CHECK(audio.ExclusiveActive());
        CHECK(audio.PlayVoice((qEnvironmentVariable("MIDNIGHT_DIR") + "/voice.wav").toStdWString()));
        std::array<float, 4096> heard{};
        CHECK(WaitFor([&] {
            return audio.Waveform(heard.data(), 2048) == 2048 && *std::max_element(heard.begin(), heard.end()) > 0.25f;
        }));
        std::printf("PASS %s\n", mode.constData());
        return 0;
    }
    if (mode == "visualizer") {  // a tone that starts at 1 s must reach the bars when it would on Windows
        audio.SetExclusive(false);
        audio.SetSpectrumDelay(80);  // what the player sets at sync 0
        CHECK(audio.Play((qEnvironmentVariable("MIDNIGHT_DIR") + "/onset.wav").toStdWString()));
        CHECK(WaitFor([&] { return audio.Spectrum()[12] > 0.5f; }));
        const double seen = audio.Position();
        CHECK(seen > 0.95 && seen < 1.06);
        std::printf("PASS %s\n", mode.constData());
        return 0;
    }
    if (mode == "dither") {  // as on Windows: only where exclusive mode changed the sound
        const auto noisy = [&](int period) { return Jitter(audio, period) > 0.002f; };
        const auto clean = [&](int period) { const float j = Jitter(audio, period); return j >= 0 && j < 0.001f; };
        CHECK(audio.Play(app.arguments().at(2).toStdWString()));  // resampled
        CHECK(WaitFor([&] { return audio.Position() > 0.4; }));
        CHECK(audio.ExclusiveActive() && noisy(96));
        CHECK(audio.Play(tone));  // its own rate, full volume: untouched
        CHECK(WaitFor([&] { return audio.Position() > 0.4; }));
        CHECK(audio.ExclusiveActive() && clean(48));
        audio.SetVolume(0.8f);
        CHECK(WaitFor([&] { return audio.Position() > 0.9; }));
        CHECK(noisy(48));
        audio.SetDither(false);
        CHECK(WaitFor([&] { return audio.Position() > 1.4; }));
        CHECK(clean(48));
        std::printf("PASS %s\n", mode.constData());
        return 0;
    }
    if (mode == "fixed-rate") {  // hardware with one rate: songs at another are resampled to it, still exclusive
        CHECK(audio.Play(app.arguments().at(2).toStdWString()));
        CHECK(WaitFor([&] { return audio.Position() > 0.4; }));
        CHECK(audio.ExclusiveActive() && std::abs(audio.Duration() - 2) < 0.01);
        CHECK(Repeats(audio, 96));
        const auto serial = audio.Serial();
        CHECK(audio.SetNext(tone));
        CHECK(audio.SetPosition(1.6));
        CHECK(WaitFor([&] { return audio.Serial() == serial + 1 && audio.Position() > 0.25; }));
        CHECK(audio.ExclusiveActive() && std::abs(audio.Duration() - 3) < 0.01);
        // Both ways between the two rates the card stays open, as on Windows: no gap.
        const auto opens = [] { return QFileInfo(qEnvironmentVariable("MIDNIGHT_DIR") + "/opens-fixed-rate").size(); };
        CHECK(opens() == 1);
        CHECK(audio.SetNext(app.arguments().at(2).toStdWString()));
        CHECK(audio.SetPosition(2.6));
        CHECK(WaitFor([&] { return audio.Serial() == serial + 2 && audio.Position() > 0.25; }));
        CHECK(audio.ExclusiveActive() && opens() == 1 && Repeats(audio, 96));
        std::printf("PASS %s\n", mode.constData());
        return 0;
    }
    CHECK(audio.Play(tone));
    CHECK(WaitFor([&] { return audio.Position() > 0.4; }));
    CHECK(audio.ExclusiveActive() == exclusive);
    std::array<float, 4096> samples{};
    CHECK(audio.Waveform(samples.data(), 2048) == 2048);
    const float peak = *std::max_element(samples.begin(), samples.end());
    CHECK(exclusive ? peak > 0.08f : (peak > 0.01f && peak < 0.025f));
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
        CHECK(audio.ExclusiveActive() == exclusive);
    }
    if (mode == "one-rate-refused") {  // the next song has a rate the hardware takes: it plays at its own, not resampled
        const auto serial = audio.Serial();
        CHECK(audio.SetNext(app.arguments().at(2).toStdWString()));
        CHECK(audio.SetPosition(2.6));
        CHECK(WaitFor([&] { return audio.Serial() != serial && audio.ExclusiveActive() && audio.Position() > 0.25; }));
        CHECK(Repeats(audio, 441));
    }
    if (mode == "start-fails")  // the card opened: another rate would not help, so none is tried
        CHECK(QFileInfo(qEnvironmentVariable("MIDNIGHT_DIR") + "/opens-start-fails").size() == 1);
    audio.Stop();
    CHECK(!audio.ExclusiveActive());
    // Stop left the hardware closed: the loudness scan must still measure.
    audio.ScanLibrary({tone});
    CHECK(WaitFor([&] { return !audio.Scanning(); }));
    CHECK(QFileInfo(cache).size() > 0);
    std::printf("PASS %s\n", mode.constData());
}
