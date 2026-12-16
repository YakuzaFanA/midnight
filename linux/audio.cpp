#include "../app/audio.h"
#include "bassio.h"
#include "../app/audio_band.h"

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
#include <tuple>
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

enum class Command { Play, Pause, Resume, Seek, Stop, Volume, Next, Fade, Equalizer };
enum class Reply { Devices, Output, Progress, Samples, Advanced, End, Failed };

template<class... Args>
QByteArray Packet(const Args&... args)
{
    QByteArray data;
    QDataStream stream(&data, QIODevice::WriteOnly);
    (stream << ... << args);
    return data;
}

// BASS plays the song in this child process, so a stalled sound server can freeze it without freezing Midnight.
struct Backend {
    QFile pipe;
    QTimer clock;
    QString device, path;
    struct Track {
        bassio::Stream decoder = 0;
        qint64 length = 0;

        void Open(const QString& file, int rate, qint64 ms = 0)
        {
            Close();
            if (file.isEmpty())
                return;
            double duration = 0;
            decoder = bassio::Decoder(file.toStdString(), rate, ms / 1000.0, duration);
            if (decoder)
                length = std::llround(duration * rate);
        }

        void Close()
        {
            bassio::Close(decoder);
            decoder = 0;
            length = 0;
        }
    };

    Track current, next, tail;
    QString following;
    bassio::Stream stream = 0;
    qint64 previousLength = 0, written = 0, origin = 0, overlap = 0, fade = 0;
    std::optional<qint64> boundary;
    std::array<midnight_audio::Band, Audio::kBands> bands{};
    double headroom = 1;
    bool draining = false;
    int generation = 0, deviceIndex = -2, rate = kRate;
    bool direct = false, changeRate = false;
    float volume = 1;
    bool active = false, paused = false, ready = false;

    Backend()
    {
        pipe.open(stdout, QIODevice::WriteOnly);
        clock.setInterval(25);
        QObject::connect(&clock, &QTimer::timeout, &clock, [this] { Tick(); });
        SendDevices();
        bassio::LoadPlugins(PluginDir().toStdString());
    }

    ~Backend()
    {
        Release();
    }

    template<class... Args>
    void Send(Reply reply, const Args&... args)
    {
        pipe.write(Packet(Packet(reply, generation, args...)));
        pipe.flush();
    }

    qint64 Heard() const
    {
        return std::max<qint64>(0, std::llround(bassio::Position(stream) * rate));
    }

    qint64 PositionMs() const { return (Heard() - origin) * 1000 / rate; }
    qint64 DurationMs() const { return ((boundary ? previousLength : current.length) * 1000 + rate / 2) / rate; }

    void FreeStreams()
    {
        current.Close();
        next.Close();
        tail.Close();
        bassio::Close(stream);
        stream = 0;
        boundary.reset();
        origin = 0;
        for (auto& band : bands)
            band.z1[0] = band.z1[1] = band.z2[0] = band.z2[1] = 0;
    }

    // The add-ons sit next to the program when it is built in place, in /usr/lib/midnight when installed.
    static QString PluginDir()
    {
        const QString here = QCoreApplication::applicationDirPath();
        return QFile::exists(here + "/libbassflac.so") ? here : QStringLiteral("/usr/lib/midnight");
    }

    void Release()
    {
        FreeStreams();
        if (ready)
            bassio::Free();
        ready = direct = false;
        rate = kRate;
        deviceIndex = -2;
    }

    void PrepareNext()
    {
        const int native = direct && !following.isEmpty() ? bassio::NativeRate(following.toStdString()) : 0;
        changeRate = native && native != rate;
        if (changeRate)
            next.Close();
        else
            next.Open(following, rate);
    }

    void Equalize(float* samples, int count)
    {
        for (int i = 0; i < count * 2; ++i) {
            double x = samples[i] * headroom;
            for (auto& band : bands)
                if (band.on)
                    x = band.Run(x, i & 1);
            samples[i] = float(x);
        }
    }

    // Both songs use the same output clock. Change the displayed song only once the device reaches the join.
    void Advance(qint64 heard)
    {
        if (!boundary || heard < *boundary)
            return;
        const auto elapsed = *boundary - origin;
        origin = *boundary;
        boundary.reset();
        path = following;
        following.clear();
        Send(Reply::Advanced, (heard - origin) * 1000 / rate, DurationMs(), elapsed);
    }

    bool Pump(qint64 heard)
    {
        constexpr int block = 1024;
        float samples[2 * block], outgoing[2 * block];
        while (!draining && written < heard + rate / 5) {
            int wanted = block;
            qint64 at = written - boundary.value_or(origin);
            if (next.decoder && !tail.decoder) {
                const auto left = current.length - at;
                const auto limit = direct ? 0 : std::min({fade, current.length / 2, next.length / 2});
                if (limit && left > 0 && left <= limit) {
                    previousLength = current.length;
                    overlap = left;
                    std::swap(tail, current);
                    std::swap(current, next);
                    boundary = written;
                    at = 0;
                } else if (left > limit) {
                    wanted = int(std::min<qint64>(block, left - limit));
                }
            }
            const int count = bassio::Read(current.decoder, samples, wanted);
            if (!count) {
                if (next.decoder) {
                    tail.Close();
                    previousLength = current.length;
                    current.Close();
                    std::swap(current, next);
                    boundary = written;
                    continue;
                }
                draining = true;
                return bassio::Push(stream, nullptr, 0);
            }
            if (tail.decoder) {
                const int n = bassio::Read(tail.decoder, outgoing, int(std::min<qint64>(count, overlap - at)));
                for (int i = 0; i < n; ++i) {
                    const double angle = (at + i) * std::numbers::pi / (2 * overlap);
                    for (int j = 2 * i; j < 2 * i + 2; ++j)
                        samples[j] = float(samples[j] * std::sin(angle) + outgoing[j] * std::cos(angle));
                }
                if (!n || at + count >= overlap)
                    tail.Close();
            }
            if (!direct)
                Equalize(samples, count);
            if (!bassio::Push(stream, samples, count))
                return false;
            Send(Reply::Samples, at, bool(boundary),
                 QByteArray::fromRawData(reinterpret_cast<const char*>(samples), count * 2 * sizeof(float)));
            written += count;
        }
        return true;
    }

    bool OpenStream(qint64 ms)
    {
        current.Open(path, rate, ms);
        if (!current.decoder)
            return false;
        stream = bassio::Output(rate);
        if (!stream)
            return false;
        origin = -ms * rate / 1000;
        written = 0;
        draining = false;
        PrepareNext();
        Send(Reply::Output, rate);
        bassio::SetVolume(stream, volume);
        if (!Pump(0) || (!paused && !bassio::Play(stream)))
            return false;
        clock.start();
        return true;
    }

    void SendDevices()
    {
        QStringList names, hardware;
        for (const auto& output : bassio::Devices()) {
            names.append(QString::fromStdString(output.name));
            if (output.hardware)
                hardware.append(names.last());
        }
        Send(Reply::Devices, names, hardware);
    }

    void StartOutput(qint64 ms, bool tryDirect)
    {
        const int wanted = tryDirect && paused ? 0 : bassio::FindDevice(device.toStdString());
        if (tryDirect && !paused && bassio::Hardware(wanted)) {
            // Decode-only streams still need an initialized BASS device to probe the source rate.
            if (!ready)
                ready = bassio::InitShared(0);
            const int native = ready ? bassio::NativeRate(path.toStdString()) : 0;
            Release();
            if (bassio::InitDirect(wanted, native)) {
                ready = direct = true;
                rate = native;
                if (OpenStream(ms))
                    return;
                Release();
            }
            qWarning("Midnight: direct ALSA output unavailable at %d Hz, using shared playback.", native);
        }
        if (ready && (direct || deviceIndex != wanted))
            Release();
        if (!ready) {
            ready = bassio::InitShared(wanted);
            deviceIndex = wanted;
        }
        if (!ready)
            return Finish(Reply::Failed);
        if (!OpenStream(ms))
            Finish(current.decoder ? Reply::Failed : Reply::End);
    }

    void Progress()
    {
        if (active)
            Send(Reply::Progress, PositionMs(), DurationMs(), direct);
    }

    void Finish(Reply result)
    {
        if (!active)
            return;
        active = false;
        clock.stop();
        // BASS's position trails the sound it has already handed to the device, so a song that ended is at its end.
        const qint64 duration = DurationMs();
        Send(result, result == Reply::End ? duration : PositionMs(), duration, changeRate);
        if (direct)
            Release();
        else
            FreeStreams();
    }

    void Tick()
    {
        if (!active)
            return;
        const auto heard = Heard();
        Advance(heard);
        if (!paused && bassio::Stopped(stream)) {
            if (direct && !draining)
                return StartOutput(PositionMs(), false);
            if (draining)
                Advance(written);
            return Finish(draining ? Reply::End : Reply::Failed);
        }
        if (!paused && !Pump(heard)) {
            if (direct)
                return StartOutput(PositionMs(), false);
            return Finish(Reply::Failed);
        }
        Progress();
    }

    void Reopen(qint64 ms)
    {
        FreeStreams();
        if (!OpenStream(ms)) {
            if (direct)
                return StartOutput(ms, false);
            Finish(Reply::Failed);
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
            if (command == Command::Stop) {
                if (direct)
                    Release();
                return;
            }
            following.clear();
            bool exclusive;
            qint64 startPosition;
            in >> path >> paused >> startPosition >> device >> exclusive;
            changeRate = false;
            active = true;
            SendDevices();  // a device plugged in since the last song shows up in the list
            StartOutput(startPosition, exclusive);
        } else if (command == Command::Volume) {
            in >> volume;
            bassio::SetVolume(stream, volume);
        } else if (command == Command::Fade) {
            double seconds;
            in >> seconds;
            const auto frames = std::llround(seconds * kRate);
            if (frames != fade) {
                fade = frames;
                if (boundary && !direct)
                    Reopen(PositionMs());
            }
        } else if (command == Command::Equalizer) {
            float loudest = 0;
            for (int i = 0; i < Audio::kBands; ++i) {
                float gain;
                in >> gain;
                bands[i] = {};
                bands[i].Set(31.25 * (1 << i), gain, kRate);
                loudest = std::max(loudest, gain);
            }
            headroom = std::pow(10.0, -loudest / 20);
        } else if (active) {
            if (command == Command::Next) {
                in >> following;
                if (boundary || draining)
                    Reopen(PositionMs());
                else
                    PrepareNext();
            } else if (command == Command::Seek) {
                qint64 ms;
                in >> ms;
                Reopen(ms);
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
        qint64 start;  // frame relative to the audible song, negative across a join
    };

    QProcess backend;
    QTimer watchdog;
    std::deque<Decoded> decoded, upcoming;
    double fade = 0;
    std::array<float, Audio::kBands> gains{};
    std::vector<std::wstring> names, hardware;
    int rate = kRate;
    bool exclusive = false, direct = false;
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
        direct = false;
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

    void SendEqualizer()
    {
        std::apply([this](auto... gain) { Send(Command::Equalizer, gain...); }, gains);
    }

    void Connect()
    {
        if (backend.state() != QProcess::NotRunning)
            return;
        failed = false;
        backend.start(QCoreApplication::applicationFilePath(), {"--audio-backend"});
        Send(Command::Volume, silent ? 0.f : volume);
        Send(Command::Fade, fade);
        SendEqualizer();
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
            QStringList list, devices;
            in >> list >> devices;
            hardware.clear();
            for (const auto& name : devices)
                hardware.push_back(name.toStdWString());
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
        if (reply == Reply::Output) {
            in >> rate;
            decoded.clear();
            upcoming.clear();
            return;
        }
        if (reply == Reply::Samples) {
            qint64 start;
            bool future;
            QByteArray data;
            in >> start >> future >> data;
            QAudioFormat format;
            format.setSampleRate(rate);
            format.setChannelCount(2);
            format.setSampleFormat(QAudioFormat::Float);
            (future ? upcoming : decoded).push_back({QAudioBuffer(data, format), start});
            return;
        }
        qint64 now;
        in >> now >> duration;
        if (reply == Reply::Progress)
            in >> direct;
        if (reply == Reply::Advanced) {
            ++serial;
            path = next;
            next.clear();
            requestedNext = false;
            unplayable = 0;
            qint64 elapsed;
            in >> elapsed;
            for (auto& chunk : decoded)
                chunk.start -= elapsed;
            decoded.insert(decoded.end(), upcoming.begin(), upcoming.end());
            upcoming.clear();
            Post(AudioEvent::Advanced);
        }
        if ((reply == Reply::Advanced || now > position) && !paused)
            watchdog.start();
        position = now;
        while (!decoded.empty() && decoded.front().start + decoded.front().buffer.frameCount() < (position - kHistoryMs) * rate / 1000)
            decoded.pop_front();
        if (reply == Reply::End) {
            direct = false;
            bool changeRate;
            in >> changeRate;
            if (changeRate && !next.empty()) {
                const auto following = next;
                Start(following, false);
                Post(AudioEvent::Advanced);
                return;
            }
            unplayable = duration > 0 ? 0 : unplayable + 1;
            if (unplayable >= 20)
                return Fail();
            watchdog.stop();
            active = paused = false;
            Post(AudioEvent::Ended);
        } else if (!requestedNext && duration > 0 && duration - position <= 15000 + fade * 1000) {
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
        direct = false;
        path = file;
        next.clear();
        decoded.clear();
        upcoming.clear();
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

    void Restart()
    {
        direct = false;
        if (active && !failed) {
            ++generation;
            Play();
        }
    }

    void Play()
    {
        Connect();
        if (failed) {
            paused = true;
            return;
        }
        Send(Command::Play, QFileInfo(QString::fromStdWString(path)).absoluteFilePath(), paused, position,
             QString::fromStdWString(device), exclusive && !silent);
        if (!next.empty())
            Send(Command::Next, QString::fromStdWString(next));
        if (paused)
            watchdog.stop();
        else
            watchdog.start();
    }

    int Samples(float* stereo, int frames, int delayMs) const
    {
        if (!active || paused || frames <= 0)
            return 0;
        const qint64 end = std::max<qint64>(0, position - delayMs) * rate / 1000;
        const qint64 start = end - frames;
        std::fill_n(stereo, frames * 2, 0.0f);
        int copied = 0;
        for (const auto& [b, first] : decoded) {
            const auto format = b.format();
            if (format.sampleRate() != rate || format.channelCount() < 1)
                continue;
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
    auto& d = *impl_;
    const bool valid = path.empty() || ReadableAudio(path);
    if (valid && path == d.next)
        return true;
    d.upcoming.clear();
    d.next = valid ? path : L"";
    d.Send(Command::Next, QString::fromStdWString(d.next));
    return valid;
}

void Audio::Pause()
{
    auto& d = *impl_;
    if (d.active) {
        d.paused = true;
        d.watchdog.stop();
        if (d.exclusive)
            d.Restart();
        else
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
        else if (d.exclusive)
            d.Restart();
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
    d.upcoming.clear();
    d.Send(Command::Seek, d.position);
    return true;
}

void Audio::SetVolume(float level)
{
    impl_->volume = std::clamp(level, 0.f, 1.f);
    impl_->Send(Command::Volume, impl_->silent ? 0.f : impl_->volume);
}
void Audio::SetCrossfade(double seconds)
{
    impl_->fade = std::clamp(seconds, 0.0, 12.0);
    impl_->Send(Command::Fade, impl_->fade);
}
void Audio::SetLevelling(bool) {}
void Audio::SetEqualizer(bool on, const std::array<float, kBands>& gains)
{
    const auto values = on ? gains : std::array<float, kBands>{};
    if (impl_->gains == values)
        return;
    impl_->gains = values;
    impl_->SendEqualizer();
}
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
        const auto edge = [this](int i) {
            return std::min(kFft / 2, int(std::lround(50 * std::pow(320.0, double(i) / kSpectrum) * kFft / impl_->rate)));
        };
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
    if (d.device != name) {
        d.device = name;
        d.Restart();
    }
    return true;
}
void Audio::SetExclusive(bool on)
{
    if (impl_->exclusive != on) {
        impl_->exclusive = on;
        impl_->Restart();
    }
}

bool Audio::ExclusiveAvailable() const
{
    const auto& d = *impl_;
    return !d.silent && std::find(d.hardware.begin(), d.hardware.end(), d.device) != d.hardware.end();
}

bool Audio::ExclusiveActive() const { return impl_->direct; }
void Audio::OnExclusiveDeviceChange(LPARAM) {}
