#include "../app/audio.h"
#include "bassio.h"

#include <QAudioBuffer>
#include <QCoreApplication>
#include <QDataStream>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QSocketNotifier>
#include <QTimer>
#include <cmath>
#include <complex>
#include <deque>
#include <limits>
#include <numbers>
#include <optional>
#include <unistd.h>

namespace {
constexpr int kRate = 44100;
constexpr int kFft = 2048;
constexpr int kHistoryMs = 650;  // maximum visualizer delay plus 150 ms of samples

bool ReadableAudio(const std::wstring& path)
{
    const QFileInfo file(QString::fromStdWString(path));
    return file.isFile() && file.isReadable();
}

enum class Command { Play, Pause, Resume, Seek, Stop, Volume, Device };
enum class Reply { Devices, Progress, Samples, End, Failed };

template<class... Args>
QByteArray Packet(const Args&... args)
{
    QByteArray data;
    QDataStream stream(&data, QIODevice::WriteOnly);
    (stream << ... << args);
    return data;
}

// BASS plays the song in this child process, so a stalled sound server can freeze it without freezing Midnight.
// A second, decode-only stream of the same file feeds the visualizer.
struct Backend {
    QFile pipe;
    QTimer clock;
    QString device, path;
    bassio::Stream stream = 0, decoder = 0;
    qint64 decodedUntil = 0, startPosition = 0;  // decodedUntil in microseconds
    int generation = 0, deviceIndex = -2;
    float volume = 1;
    bool active = false, paused = false, ready = false;

    Backend()
    {
        pipe.open(stdout, QIODevice::WriteOnly);
        clock.setInterval(25);
        QObject::connect(&clock, &QTimer::timeout, &clock, [this] { Tick(); });
        SelectDevice();
    }

    ~Backend()
    {
        FreeStreams();
        if (ready)
            bassio::Free();
    }

    template<class... Args>
    void Send(Reply reply, const Args&... args)
    {
        pipe.write(Packet(Packet(reply, generation, args...)));
        pipe.flush();
    }

    qint64 PositionMs() const
    {
        const double seconds = bassio::Position(stream);
        return seconds < 0 ? 0 : qint64(seconds * 1000.0 + 0.5);
    }

    qint64 DurationMs() const
    {
        const double seconds = bassio::Length(stream);
        return seconds < 0 ? 0 : qint64(seconds * 1000.0 + 0.5);
    }

    void FreeStreams()
    {
        bassio::Close(decoder);
        bassio::Close(stream);
        decoder = stream = 0;
    }

    // The add-ons sit next to the program when it is built in place, in /usr/lib/midnight when installed.
    static QString PluginDir()
    {
        const QString here = QCoreApplication::applicationDirPath();
        return QFile::exists(here + "/libbassflac.so") ? here : QStringLiteral("/usr/lib/midnight");
    }

    bool Init()
    {
        const int wanted = bassio::FindDevice(device.toStdString());
        if (ready && wanted == deviceIndex)
            return true;
        if (ready)
            bassio::Free();
        ready = bassio::Init(wanted, PluginDir().toStdString());
        deviceIndex = ready ? wanted : -2;
        return ready;
    }

    void ResetDecoder(qint64 ms)
    {
        decodedUntil = ms * 1000;
        if (!decoder)
            decoder = bassio::Open(path.toStdString(), true);
        if (decoder)
            bassio::Seek(decoder, ms / 1000.0);
    }

    bool OpenStream(qint64 ms)
    {
        stream = bassio::Open(path.toStdString(), false);
        if (!stream)
            return false;
        bassio::SetVolume(stream, volume);
        if (ms)
            bassio::Seek(stream, ms / 1000.0);
        ResetDecoder(ms);
        if (!paused && !bassio::Play(stream))
            return false;
        clock.start();
        return true;
    }

    void SendDevices()
    {
        QStringList names;
        for (const auto& name : bassio::Devices())
            names.append(QString::fromStdString(name));
        Send(Reply::Devices, names);
    }

    void SelectDevice()
    {
        SendDevices();
        const qint64 at = active ? PositionMs() : 0;
        const int before = deviceIndex;
        if (!Init()) {
            if (active)
                Finish(Reply::Failed);
            return;
        }
        if (active && deviceIndex != before) {  // the output changed under a playing song: carry on from the same place
            FreeStreams();
            if (!OpenStream(at))
                Finish(Reply::Failed);
        }
    }

    void Progress()
    {
        if (active)
            Send(Reply::Progress, PositionMs(), DurationMs());
    }

    void Finish(Reply result)
    {
        if (!active)
            return;
        active = false;
        clock.stop();
        // BASS's position trails the sound it has already handed to the device, so a song that ended is at its end.
        const qint64 duration = DurationMs();
        Send(result, result == Reply::End ? duration : PositionMs(), duration);
        FreeStreams();
    }

    void Tick()
    {
        if (!active)
            return;
        if (!paused && bassio::Stopped(stream))
            return Finish(Reply::End);
        Progress();
        Pump();
    }

    // Sends the decoded sound a little ahead of what is playing, with the time each piece belongs to.
    void Pump()
    {
        bassio::Info info;
        if (!decoder || !bassio::GetInfo(decoder, info) || info.rate < 8000 || info.channels < 1)
            return;
        const qint64 now = 1000 * PositionMs();
        std::vector<float> frames(size_t(4096) * size_t(info.channels));
        for (int chunk = 0; chunk < 8 && decodedUntil <= now + 250000; ++chunk) {
            const double at = bassio::Position(decoder);
            if (at < 0)
                return;
            const qint64 start = qint64(at * 1e6 + 0.5);
            const int count = bassio::Read(decoder, frames.data(), 4096);
            if (count <= 0)
                return;
            decodedUntil = start + qint64(count) * 1000000 / info.rate;
            if (decodedUntil < now - 1000 * kHistoryMs)
                continue;
            // the visualizer works at kRate: other rates are resampled linearly
            const int out = int(qint64(count) * kRate / info.rate);
            QByteArray data(int(size_t(out) * size_t(info.channels) * sizeof(float)), 0);
            auto* to = reinterpret_cast<float*>(data.data());
            for (int i = 0; i < out; ++i) {
                const double at = double(i) * info.rate / kRate;
                const int a = std::min(int(at), count - 1), b = std::min(a + 1, count - 1);
                const float t = float(at - a);
                for (int ch = 0; ch < info.channels; ++ch)
                    to[i * info.channels + ch] = frames[a * info.channels + ch] * (1 - t) + frames[b * info.channels + ch] * t;
            }
            Send(Reply::Samples, start, info.channels, int(QAudioFormat::Float), data);
        }
    }

    void Handle(const QByteArray& packet)
    {
        QDataStream in(packet);
        Command command;
        in >> command >> generation;
        if (command == Command::Play || command == Command::Stop) {
            active = false;
            clock.stop();
            FreeStreams();
            if (command == Command::Stop)
                return;
            in >> path >> paused >> startPosition;
            active = true;
            SendDevices();  // a device plugged in since the last song shows up in the list
            if (!Init())
                return Finish(Reply::Failed);
            if (!OpenStream(startPosition))  // a file BASS cannot open is skipped; a device that refuses to play is a failure
                return Finish(stream ? Reply::Failed : Reply::End);
        } else if (command == Command::Volume) {
            in >> volume;
            bassio::SetVolume(stream, volume);
        } else if (command == Command::Device) {
            in >> device;
            SelectDevice();
        } else if (active) {
            if (command == Command::Seek) {
                in >> startPosition;
                bassio::Seek(stream, startPosition / 1000.0);
                ResetDecoder(startPosition);
                if (!paused && bassio::Stopped(stream))
                    bassio::Play(stream);
            } else if (command == Command::Pause) {
                paused = true;
                bassio::Pause(stream);
            } else if (command == Command::Resume) {
                paused = false;
                if (!bassio::Play(stream))
                    Finish(Reply::Failed);
            }
        }
        Progress();
    }
};
}

int RunAudioBackend()
{
    Backend backend;
    QSocketNotifier input(STDIN_FILENO, QSocketNotifier::Read);
    QByteArray pending;
    QObject::connect(&input, &QSocketNotifier::activated, &input, [&] {
        char bytes[4096];
        const auto n = read(STDIN_FILENO, bytes, sizeof(bytes));
        if (n <= 0)
            return QCoreApplication::quit();
        pending.append(bytes, n);
        QDataStream in(&pending, QIODevice::ReadOnly);
        QByteArray packet;
        qint64 consumed = 0;
        while ((in >> packet).status() == QDataStream::Ok) {
            backend.Handle(packet);
            consumed = in.device()->pos();
        }
        pending.remove(0, consumed);
    });
    return QCoreApplication::exec();
}

struct Audio::Impl {
    struct Decoded {
        QAudioBuffer buffer;
        qint64 start;
    };

    QProcess backend;
    QTimer watchdog;
    std::deque<Decoded> decoded;
    std::vector<std::wstring> names;
    std::wstring path, next, device;
    HWND window = nullptr;
    UINT message = 0;
    LONG serial = 0;
    int generation = 0, delay = 80, unplayable = 0;  // unplayable: songs in a row that ended with nothing played
    qint64 position = 0, duration = 0;
    float volume = 1;
    bool active = false, paused = false, requestedNext = false, failed = false, silent = false;

    Impl()
    {
        watchdog.setSingleShot(true);
        watchdog.setInterval(3000);
        QObject::connect(&watchdog, &QTimer::timeout, &backend, [this] { Fail(); });
        backend.setProcessChannelMode(QProcess::ForwardedErrorChannel);
        QObject::connect(&backend, &QProcess::errorOccurred, &backend, [this] { Fail(); });
        QObject::connect(&backend, &QProcess::finished, &backend, [this] { Fail(); });
        QObject::connect(&backend, &QProcess::readyReadStandardOutput, &backend, [this] {
            QDataStream stream(&backend);
            while (backend.bytesAvailable()) {
                stream.startTransaction();
                QByteArray packet;
                stream >> packet;
                if (!stream.commitTransaction())
                    break;
                Receive(packet);
            }
        });
    }

    ~Impl()
    {
        backend.disconnect();
        backend.kill();
        backend.waitForFinished(100);
    }

    void Fail()
    {
        watchdog.stop();
        if (failed)
            return;
        ++generation;
        failed = true;
        unplayable = 0;
        paused = active;
        qWarning("Midnight: audio output unavailable or stalled. Check PulseAudio and press Play to retry.");
        backend.kill();
    }

    template<class... Args>
    void Send(Command command, const Args&... args)
    {
        if (!failed && backend.state() != QProcess::NotRunning)
            backend.write(Packet(Packet(command, generation, args...)));
    }

    void Connect()
    {
        if (backend.state() != QProcess::NotRunning)
            return;
        failed = false;
        backend.start(QCoreApplication::applicationFilePath(), {"--audio-backend"});
        Send(Command::Volume, silent ? 0.f : volume);
        Send(Command::Device, QString::fromStdWString(device));
        watchdog.start();
    }

    void Receive(const QByteArray& packet)
    {
        QDataStream in(packet);
        Reply reply;
        int id;
        in >> reply >> id;
        if (failed)
            return;
        if (reply == Reply::Devices) {
            QStringList list;
            in >> list;
            names.clear();
            for (const auto& name : list)
                names.push_back(name.toStdWString());
            if (!active)
                watchdog.stop();
            return;
        }
        if (id != generation || !active)
            return;
        if (reply == Reply::Failed)
            return Fail();
        if (reply == Reply::Samples) {
            qint64 start;
            int channels, type;
            QByteArray data;
            in >> start >> channels >> type >> data;
            QAudioFormat format;
            format.setSampleRate(kRate);
            format.setChannelCount(channels);
            format.setSampleFormat(QAudioFormat::SampleFormat(type));
            decoded.push_back({QAudioBuffer(data, format), start});
            return;
        }
        qint64 now;
        in >> now >> duration;
        if (now > position && !paused)
            watchdog.start();
        position = now;
        while (!decoded.empty() && decoded.front().start + decoded.front().buffer.duration() < (position - kHistoryMs) * 1000)
            decoded.pop_front();
        if (reply == Reply::End) {
            unplayable = duration > 0 ? 0 : unplayable + 1;
            if (unplayable >= 20)
                return Fail();
            const auto following = next;
            if (!following.empty() && ReadableAudio(following)) {
                Start(following, false);
                Post(AudioEvent::Advanced);
            } else {
                watchdog.stop();
                active = paused = false;
                Post(AudioEvent::Ended);
            }
        } else if (!requestedNext && duration > 0 && duration - position <= 15000) {
            requestedNext = true;
            Post(AudioEvent::NeedNext);
        }
    }

    void Post(AudioEvent event)
    {
        if (window)
            PostMessageW(window, message, WPARAM(event), serial);
    }

    void Start(const std::wstring& file, bool startPaused)
    {
        ++serial;
        ++generation;
        path = file;
        next.clear();
        decoded.clear();
        position = duration = 0;
        requestedNext = false;
        active = ReadableAudio(path);
        paused = active && startPaused;
        if (!active) {
            watchdog.stop();
            Send(Command::Stop);
            return;
        }
        Play();
    }

    void Play()
    {
        Connect();
        if (failed) {
            paused = true;
            return;
        }
        Send(Command::Play, QFileInfo(QString::fromStdWString(path)).absoluteFilePath(), paused, position);
        if (paused)
            watchdog.stop();
        else
            watchdog.start();
    }

    int Samples(float* stereo, int frames, int delayMs) const
    {
        if (!active || paused || frames <= 0)
            return 0;
        const qint64 end = std::max<qint64>(0, position - delayMs) * kRate / 1000;
        const qint64 start = end - frames;
        std::fill_n(stereo, frames * 2, 0.0f);
        int copied = 0;
        for (const auto& [b, time] : decoded) {
            const auto format = b.format();
            if (format.sampleRate() != kRate || format.channelCount() < 1)
                continue;
            const qint64 first = (time * kRate + 500000) / 1000000;
            const qint64 from = std::max(first, start), to = std::min(first + b.frameCount(), end);
            const auto* data = b.constData<char>();
            for (qint64 i = from; i < to; ++i) {
                const auto* sample = data + (i - first) * format.bytesPerFrame();
                stereo[2 * (i - start)] = format.normalizedSampleValue(sample);
                if (format.channelCount() > 1)
                    sample += format.bytesPerSample();
                stereo[2 * (i - start) + 1] = format.normalizedSampleValue(sample);
                ++copied;
            }
        }
        const float gain = silent ? 0.f : volume;
        for (int i = 0; i < frames * 2; ++i)
            stereo[i] *= gain;
        return copied ? frames : 0;
    }
};

Audio::Audio() : impl_(std::make_unique<Impl>()) {}
Audio::~Audio() = default;

bool Audio::Open(HWND window, UINT message, const std::wstring& device, bool silent)
{
    impl_->window = window;
    impl_->message = message;
    impl_->silent = silent;
    impl_->device = device;
    impl_->Connect();
    return true;
}

void Audio::Close()
{
    Stop();
    impl_->window = nullptr;
}

bool Audio::Play(const std::wstring& path, bool startPaused)
{
    impl_->Start(path, startPaused);
    return impl_->active;
}

bool Audio::SetNext(const std::wstring& path)
{
    impl_->next.clear();
    if (!path.empty() && !ReadableAudio(path))
        return false;
    impl_->next = path;
    return true;
}

void Audio::Pause()
{
    auto& d = *impl_;
    if (d.active) {
        d.paused = true;
        d.watchdog.stop();
        d.Send(Command::Pause);
    }
}

void Audio::Resume()
{
    auto& d = *impl_;
    if (d.active && d.paused) {
        d.paused = false;
        if (d.failed)
            d.Play();
        else {
            d.Send(Command::Resume);
            d.watchdog.start();
        }
    }
}

void Audio::Stop() { impl_->Start({}, false); }
bool Audio::Playing() const { return impl_->active && !impl_->paused; }
bool Audio::Paused() const { return impl_->active && impl_->paused; }
LONG Audio::Serial() const { return impl_->serial; }
double Audio::Position() const { return impl_->position / 1000.0; }
double Audio::Duration() const { return impl_->duration / 1000.0; }

bool Audio::SetPosition(double seconds)
{
    auto& d = *impl_;
    if (!d.active || !std::isfinite(seconds))
        return false;
    const double limit = d.duration > 0 ? Duration() : double(std::numeric_limits<int>::max());
    d.position = qint64(std::clamp(seconds, 0.0, limit) * 1000.0);
    ++d.generation;
    d.decoded.clear();
    d.Send(Command::Seek, d.position);
    return true;
}

void Audio::SetVolume(float level)
{
    impl_->volume = std::clamp(level, 0.f, 1.f);
    impl_->Send(Command::Volume, impl_->silent ? 0.f : impl_->volume);
}
void Audio::SetCrossfade(double) {}
void Audio::SetLevelling(bool) {}
void Audio::SetPreamp(float, bool) {}
void Audio::SetDither(bool) {}
void Audio::SetEqualizerShape(const std::array<float, kBands>&, const std::array<float, kBands>&, const std::array<int, kBands>&) {}
bool Audio::LevelDb(double&, bool&) const { return false; }
void Audio::ScanLibrary(std::vector<std::wstring>) {}
bool Audio::Scanning() const { return false; }
void Audio::SetLoudnessCache(const std::wstring&) {}
void Audio::SetEqualizer(bool, const std::array<float, kBands>&) {}
void Audio::SetSpectrumDelay(int ms) { impl_->delay = std::clamp(ms, -100, 500); }
int Audio::Waveform(float* stereo, int frames) const { return impl_->Samples(stereo, frames, 0); }

std::array<float, Audio::kSpectrum> Audio::Spectrum() const
{
    std::array<float, kSpectrum> bars{};
    std::array<float, kFft * 2> stereo;
    if (!impl_->Samples(stereo.data(), kFft, impl_->delay))
        return bars;

    constexpr double pi = std::numbers::pi;
    std::array<std::complex<float>, kFft> bins;
    for (unsigned i = 0, reverse = 0; i < kFft; ++i) {
        const float mono = 0.5f * (stereo[i * 2] + stereo[i * 2 + 1]);
        bins[reverse] = mono * float(0.5 - 0.5 * std::cos(2 * pi * i / (kFft - 1)));
        unsigned bit = kFft / 2;
        while (bit && (reverse & bit)) {
            reverse ^= bit;
            bit >>= 1;
        }
        reverse ^= bit;
    }
    for (int span = 2; span <= kFft; span *= 2) {
        for (int phase = 0; phase < span / 2; ++phase) {
            auto turn = std::polar(1.0f, float(-2 * pi * phase / span));
            for (int i = phase; i < kFft; i += span) {
                auto odd = bins[i + span / 2] * turn;
                bins[i + span / 2] = bins[i] - odd;
                bins[i] += odd;
            }
        }
    }
    for (int band = 0; band < kSpectrum; ++band) {
        const auto edge = [](int i) { return int(std::lround(50 * std::pow(320.0, double(i) / kSpectrum) * kFft / kRate)); };
        const int first = edge(band), last = std::max(first + 1, edge(band + 1));
        for (int bin = first; bin < last; ++bin)
            bars[band] = std::max(bars[band], std::abs(bins[bin]) * (4.0f / kFft));
        bars[band] = std::clamp(bars[band] * 1.5f, 0.0f, 1.0f);  // a little livelier than the raw level
    }
    return bars;
}

std::vector<std::wstring> Audio::Devices() const { return impl_->names; }
std::wstring Audio::Device() const { return impl_->device; }
bool Audio::SetDevice(const std::wstring& name)
{
    auto& d = *impl_;
    if (!name.empty() && std::find(d.names.begin(), d.names.end(), name) == d.names.end())
        return false;
    d.device = name;
    d.Send(Command::Device, QString::fromStdWString(name));
    return true;
}
void Audio::SetExclusive(bool) {}
bool Audio::ExclusiveAvailable() const { return false; }
bool Audio::ExclusiveActive() const { return false; }
void Audio::OnExclusiveDeviceChange(LPARAM) {}
