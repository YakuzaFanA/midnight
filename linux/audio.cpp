#include "../app/audio.h"
#include "playback.h"
#include "levels.h"

#include <QElapsedTimer>
#include <QAudioBuffer>
#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDBusVariant>
#include <QDBusVirtualObject>
#include <QDataStream>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <cerrno>
#include <fcntl.h>
#include <poll.h>
#include <QTimer>
#include <QThread>
#include <QtEndian>
#include <cmath>
#include <deque>
#include <limits>
#include <map>
#include <numbers>
#include <optional>
#include <tuple>
#include <unistd.h>

namespace {
QString cacheFile;
constexpr int kRate = Playback::rate;
constexpr int kHistoryMs = 650;  // maximum visualizer delay plus 150 ms of samples

bool ReadableAudio(const std::wstring& path)
{
    const QFileInfo file(QString::fromStdWString(path));
    return file.isFile() && file.isReadable();
}

enum class Command { Play, Pause, Resume, Seek, Stop, Volume, Device, Next, Fade, Configure, Cache, Scan, Voice };
enum class Reply { Devices, Progress, Samples, Advanced, End, Failed, Voice, Level, Scanned };

template<class... Args>
QByteArray Packet(const Args&... args)
{
    QByteArray data;
    QDataStream stream(&data, QIODevice::WriteOnly);
    (stream << ... << args);
    return data;
}

// While a card is ours, says no to anyone asking for it back. The sound server asks straight away, and left without
// an answer it gives the card up for good.
struct KeepCard : QDBusVirtualObject {
    QString introspect(const QString&) const override { return {}; }
    bool handleMessage(const QDBusMessage& call, const QDBusConnection& bus) override
    {
        if (call.member() == "RequestRelease")
            return bus.send(call.createReply(false));
        const auto property = call.arguments().value(1).toString();  // so others can say who has the card
        if (call.member() != "Get" || (property != "ApplicationName" && property != "Priority"))
            return false;
        const QVariant value = property == "Priority" ? QVariant(0) : QVariant(QStringLiteral("Midnight"));
        return bus.send(call.createReply(QVariant::fromValue(QDBusVariant(value))));
    }
};

// BASS plays the song in this child process, so a stalled sound server can freeze it without freezing Midnight.
struct Backend {
    Playback output;
    Levels levels;
    bool normalize = false, scanning = false;
    int voiceId = 0;
    double reportedGain = -1;
    unsigned scanId = 0;
    QByteArray replies;
    std::vector<float> batch, tails;
    std::vector<Playback::Section> parts;
    qint64 sent = 0;
    QString device, path;
    struct Track {
        bassio::Stream decoder = 0;
        qint64 length = 0;
        QString file;
        std::shared_ptr<Playback::Gain> gain;
        bool known = false;
        unsigned version = 0;

        void Refresh(Levels& levels)
        {
            version = levels.version;
            double target;
            if (!known && decoder && levels.Lookup(file, target)) {
                gain->target = target;
                known = true;
            }
        }

        void Open(Levels& levels, const QString& file, int rate, qint64 frame = 0)
        {
            Close();
            if (file.isEmpty())
                return;
            double duration = 0;
            loudness::Tags tags;
            bool resampled = false;
            decoder = bassio::Decoder(file.toStdString(), rate, double(frame) / rate, duration, &tags, &resampled);
            if (!decoder)
                return;
            this->file = file;
            length = std::llround(duration * rate);
            gain = std::make_shared<Playback::Gain>();
            gain->resampled = resampled;
            known = tags.Any();
            if (known)
                gain->target = Levels::Gain(tags.Gain() + 0.75, tags.Peak());
            Refresh(levels);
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
    std::map<int, int> resampledTo;  // song rate to the rate this card took instead
    int resampledCard = -1, deviceIndexDirect = -1;
    QString reservation;  // the sound card name we hold on the session bus, else empty
    KeepCard keepCard;
    bool returned = false;  // a card was just handed back: the sound server needs a moment to list it again
    bassio::Stream stream = 0;
    qint64 previousLength = 0, written = 0, origin = 0, overlap = 0, fade = 0;
    std::optional<qint64> boundary;
    bool draining = false;
    int generation = 0, deviceIndex = -2, rate = kRate;
    int asked = 0;  // the song's own rate when exclusive mode was tried for it, else 0
    bool direct = false, changeRate = false;  // direct: the hardware to itself, no effects
    Effects effects;
    float volume = 1;
    bool active = false, paused = false, ready = false;

    Backend()
    {
        batch.reserve(2 * (output.ahead + 1024));
        tails.reserve(batch.capacity());
        bassio::LoadPlugins(PluginDir().toStdString());
        SelectDevice();
    }

    ~Backend()
    {
        levels.Stop();
        Release();
    }

    template<class... Args>
    void Send(Reply reply, const Args&... args)
    {
        if ((reply == Reply::Samples || reply == Reply::Progress) && replies.size() > qint64(65536) * rate / kRate)  // as long in time at any rate
            return;
        replies.append(Packet(Packet(reply, generation, args...)));
    }

    bool Flush()
    {
        if (replies.isEmpty())
            return true;
        const auto n = write(STDOUT_FILENO, replies.constData(), replies.size());
        if (n < 0)
            return errno == EAGAIN || errno == EINTR;
        replies.remove(0, n);
        return true;
    }

    void Visualize(qint64 cursor)
    {
        float samples[2048];
        while (sent < cursor) {
            const int n = int(std::min<qint64>(1024, cursor - sent));
            output.Copy(sent, samples, n);
            // Rendered samples belong to the output clock even if the queue changes.
            Send(Reply::Samples, sent - origin, rate,  // with every block: a seek can drop any one packet
                 QByteArray::fromRawData(reinterpret_cast<const char*>(samples), n * 2 * sizeof(float)));
            sent += n;
        }
    }

    qint64 Heard() const
    {
        return std::max<qint64>(0, std::llround(bassio::Position(stream) * rate));
    }

    qint64 PositionMs() const { return std::max<qint64>(0, Heard() - origin) * 1000 / rate; }
    qint64 DurationMs() const { return ((boundary ? previousLength : current.length) * 1000 + rate / 2) / rate; }

    void FreeStreams()
    {
        current.Close();
        next.Close();
        tail.Close();
        bassio::Close(stream);
        stream = 0;
        output.Reset();
        reportedGain = -1;
        voiceId = 0;
        sent = 0;
        boundary.reset();
        origin = 0;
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
        if (ready && bassio::Reroute(wanted))
            Release();
        if (ready && wanted == deviceIndex)
            return true;
        if (ready) {
            if (bassio::Move(stream, wanted))
                deviceIndex = wanted;
            return true;
        }
        ready = bassio::InitShared(wanted, returned ? 1200 : 0);
        returned = false;
        deviceIndex = ready ? wanted : -2;
        return ready;
    }

    void Release()
    {
        FreeStreams();
        if (ready)
            bassio::Free();
        GiveCardBack();
        ready = direct = false;
        rate = kRate;
        output.SetRate(kRate);
        deviceIndex = -2;
    }

    // The sound server holds every card it knows. This is the desktop's way of asking for one (as JACK does),
    // so exclusive mode starts at once, as it does on Windows. True when the card was asked for and is ours.
    bool TakeCard(int card)
    {
        auto bus = QDBusConnection::sessionBus();
        if (card < 0 || !bus.isConnected())
            return false;
        const auto name = QStringLiteral("org.freedesktop.ReserveDevice1.Audio%1").arg(card);
        auto* names = bus.interface();
        if (names->isServiceRegistered(name)) {
            auto ask = QDBusMessage::createMethodCall(name, QStringLiteral("/org/freedesktop/ReserveDevice1/Audio%1").arg(card),
                                                      "org.freedesktop.ReserveDevice1", "RequestRelease");
            ask << 0;  // above the sound server's own priority
            const auto answer = bus.call(ask, QDBus::Block, 500);
            if (answer.type() != QDBusMessage::ReplyMessage || !answer.arguments().value(0).toBool())
                return false;
        }
        if (names->registerService(name, QDBusConnectionInterface::ReplaceExistingService).value() !=
            QDBusConnectionInterface::ServiceRegistered)
            return false;
        reservation = name;
        bus.registerVirtualObject("/" + QString(name).replace('.', '/'), &keepCard);
        return true;
    }

    void GiveCardBack()
    {
        if (auto* names = QDBusConnection::sessionBus().interface(); names && !reservation.isEmpty()) {
            names->unregisterService(reservation);
            returned = true;
            QDBusConnection::sessionBus().unregisterObject("/" + QString(reservation).replace('.', '/'));
        }
        reservation.clear();
    }

    // A song with another rate waits for the output to restart, so exclusive mode is tried afresh for it. One that
    // would be resampled into the open rate joins without a gap, as on Windows.
    bool OtherRate() const
    {
        const int native = asked && !following.isEmpty() ? bassio::NativeRate(following.toStdString()) : 0;
        if (!native)
            return false;
        if (!direct)
            return native != asked;
        const auto known = resampledTo.find(native);
        return native != rate && (known == resampledTo.end() || known->second != rate);
    }

    void OpenNext()
    {
        changeRate = OtherRate();
        if (changeRate)
            next.Close();
        else
            next.Open(levels, following, rate);
    }

    void ApplyEffects()
    {
        Effects plain;
        plain.dither = effects.dither;
        output.Configure(direct ? plain : effects);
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
        reportedGain = -1;
        Send(Reply::Advanced, (heard - origin) * 1000 / rate, DurationMs(), elapsed);
    }

    qint64 FadeLength(qint64 length) const
    {
        return direct ? 0 : std::min({fade, length / 2, next.length / 2});
    }

    void Pump(bool seek = false, bool restartFade = false)
    {
        constexpr int block = 1024;
        float samples[2 * block], outgoing[2 * block];
        const qint64 first = written;
        const qint64 target = (seek ? first : output.Cursor()) + output.ahead;
        batch.clear();
        tails.clear();
        parts.clear();
        while (!draining && written < target) {
            int wanted = block;
            qint64 at = written - boundary.value_or(origin);
            if (next.decoder && !tail.decoder) {
                const auto left = current.length - at;
                const auto limit = FadeLength(current.length);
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
                break;
            }
            if (parts.empty() || parts.back().song != current.gain || bool(parts.back().tail) != bool(tail.decoder))
                parts.push_back({written - first, current.gain, tail.decoder ? tail.gain : nullptr});
            const auto offset = tails.size();
            tails.resize(offset + 2 * count);
            if (tail.decoder) {
                const int n = bassio::Read(tail.decoder, outgoing, int(std::min<qint64>(count, overlap - at)));
                for (int i = 0; i < n; ++i) {
                    const double angle = (at + i) * std::numbers::pi / (2 * overlap);
                    for (int j = 2 * i; j < 2 * i + 2; ++j) {
                        tails[offset + j] = float(outgoing[j] * std::cos(angle));
                        samples[j] *= float(std::sin(angle));
                    }
                }
                if (!n || at + count >= overlap)
                    tail.Close();
            }
            batch.insert(batch.end(), samples, samples + 2 * count);
            written += count;
        }
        const qint64 shift = output.Publish(first, batch, tails, parts, draining, seek, restartFade) - first;
        written += shift;
        origin += shift;
        if (boundary)
            *boundary += shift;
    }

    bool OpenStream(qint64 ms)
    {
        current.Open(levels, path, rate, ms * rate / 1000);
        if (normalize && !current.known && current.decoder)
            levels.Schedule({path}, true);
        if (!current.decoder)
            return false;
        stream = bassio::Output(rate, output);
        if (!stream)
            return false;
        ApplyEffects();
        origin = -ms * rate / 1000;
        written = 0;
        draining = false;
        OpenNext();
        output.Exclusive(direct, direct ? bassio::DitherStep(deviceIndexDirect) : 0.f, volume);
        bassio::SetVolume(stream, direct ? 1.f : volume);
        Pump();
        if (!paused && !bassio::Play(stream))
            return false;
        return true;
    }

    void SendDevices()
    {
        QStringList names, hardware;
        for (const auto& device : bassio::Devices()) {
            names.append(QString::fromStdString(device.name));
            if (device.hardware)
                hardware.append(names.last());
        }
        Send(Reply::Devices, names, hardware);
    }

    void SelectDevice()
    {
        SendDevices();
        if (!Init() && active)
            Finish(Reply::Failed);
    }

    // Takes the hardware for itself when asked and able to; otherwise plays through the sound server.
    void StartOutput(qint64 ms, bool tryDirect)
    {
        const int wanted = bassio::FindDevice(device.toStdString());
        const bool hardware = tryDirect && bassio::Hardware(wanted);
        if (hardware) {
            if (!ready)  // reading the file's rate needs BASS running
                ready = bassio::InitShared(0);
            asked = ready ? bassio::NativeRate(path.toStdString()) : 0;
        }
        if (hardware && !paused && asked > 0) {
            Release();
            const int card = bassio::Card(wanted);
            if (card != resampledCard)
                resampledTo.clear();
            resampledCard = card;
            // A card just handed over can take a moment to close. While it is busy, wait for the song's own rate
            // instead of taking another one; the last attempt tries every rate whatever the error says.
            bool opened = false;
            for (int attempt = 0, attempts = TakeCard(card) ? 5 : 1; attempt < attempts && !opened; ++attempt) {
                if (attempt)
                    QThread::msleep(50);
                for (const int offered : bassio::DirectRates(asked)) {
                    if (!bassio::InitDirect(wanted, offered)) {
                        if (bassio::Busy() && attempt + 1 < attempts)
                            break;
                        continue;
                    }
                    opened = true;
                    ready = direct = true;
                    deviceIndexDirect = wanted;
                    rate = offered;
                    output.SetRate(rate);
                    if (offered != asked)
                        resampledTo[asked] = offered;  // before OpenStream, which queues the next song
                    else
                        resampledTo.erase(asked);
                    if (OpenStream(ms))
                        return;
                    // The card opened, so another rate would not help.
                    resampledTo.erase(asked);
                    Release();
                    break;
                }
            }
            GiveCardBack();
            qWarning("Midnight: direct ALSA output unavailable for a %d Hz song, using shared playback.", asked);
        }
        // Paused in exclusive mode leaves the card alone: the no-sound device holds the song until Resume restarts.
        if (direct || (ready && (hardware && paused ? deviceIndex != 0 : deviceIndex == 0)))
            Release();
        if (hardware && paused) {
            if (!ready)
                ready = bassio::InitShared(0);
            deviceIndex = ready ? 0 : -2;
            if (!ready)
                return Finish(Reply::Failed);
        } else if (!Init()) {
            return Finish(Reply::Failed);
        }
        if (!OpenStream(ms))  // a file BASS cannot open is skipped; a device that refuses to play is a failure
            Finish(current.decoder ? Reply::Failed : Reply::End);
    }

    void Progress()
    {
        if (!active)
            return;
        if (normalize && !boundary && !direct) {
            const double gain = current.known ? current.gain->target.load() : 0.;
            if (reportedGain != gain) {
                reportedGain = gain;
                Send(Reply::Level, gain);
            }
        }
        if (voiceId) {
            const double at = output.VoicePosition();
            Send(Reply::Voice, voiceId, at);
            if (at < 0)
                voiceId = 0;
        }
        Send(Reply::Progress, PositionMs(), DurationMs(), direct);
    }

    void Finish(Reply result)
    {
        if (!active)
            return;
        active = false;
        // BASS's position trails the sound it has already handed to the device, so a song that ended is at its end.
        const qint64 duration = DurationMs();
        Send(result, result == Reply::End ? duration : PositionMs(), duration, changeRate);
        if (direct)
            Release();  // give the hardware back
        else
            FreeStreams();
    }

    void Tick()
    {
        if (scanning && !levels.busy) {
            scanning = false;
            Send(Reply::Scanned, scanId);
        }
        if (!active)
            return;
        for (auto* track : {&current, &next, &tail})
            if (track->decoder && !track->known && track->version != levels.version)
                track->Refresh(levels);
        Visualize(output.Cursor());
        const auto heard = Heard();
        Advance(heard);
        if (!paused && bassio::Stopped(stream)) {
            if (direct && !draining) {  // the hardware went away mid-song
                if (voiceId)
                    Send(Reply::Voice, voiceId, -1.0);  // the clip is lost: don't leave the music ducked
                return StartOutput(PositionMs(), false);
            }
            if (draining)
                Advance(written);
            return Finish(draining ? Reply::End : Reply::Failed);
        }
        if (!paused && !draining)
            Pump();
        Progress();
    }

    bool BufferedFade() const
    {
        return next.decoder && !tail.decoder && written - origin > current.length - FadeLength(current.length);
    }

    void Replace(std::optional<qint64> seek = {})
    {
        const qint64 first = output.Cursor();
        if (!seek)
            Visualize(first);
        if (!seek && boundary && first - origin >= previousLength) {
            // The device has already taken the last frame of the outgoing song.
            changeRate = OtherRate();
            if (changeRate)
                current.Close();
            else
                current.Open(levels, following, rate);
            tail.Close();
            written = first;
            boundary = first;
            draining = !current.decoder;
            if (draining) {
                current.length = previousLength;
                boundary.reset();
            }
            Pump();
            return;
        }
        if (boundary || seek)
            OpenNext();
        // Rebuild the same overlap from frame zero of the replacement, even if BASS has entered it.
        const auto limit = FadeLength(previousLength);
        const bool restartFade = !seek && boundary && limit > 0 && *boundary == origin + previousLength - limit;
        written = restartFade ? *boundary : first;
        const qint64 frame = seek ? *seek * rate / 1000 : written - origin;
        current.Open(levels, path, rate, frame);
        if (!current.decoder)
            return Finish(Reply::Failed);
        tail.Close();
        boundary.reset();
        origin = written - frame;
        draining = false;
        Pump(seek.has_value(), restartFade);
        if (seek) {
            // Keep the last 100 ms on the new timeline so the waveform spans the splice.
            const auto splice = written - qint64(batch.size() / 2);
            sent = splice - std::min({splice, frame, qint64(rate / 10)});
            Visualize(splice);
        }
    }

    void Handle(const QByteArray& packet)
    {
        QDataStream in(packet);
        Command command;
        in >> command >> generation;
        if (command == Command::Play || command == Command::Stop) {
            active = false;
            FreeStreams();
            if (command == Command::Stop) {
                if (direct)
                    Release();
                return;
            }
            following.clear();
            changeRate = false;
            asked = 0;
            bool exclusive;
            qint64 startPosition;
            in >> path >> paused >> startPosition >> device >> exclusive;
            active = true;
            SendDevices();  // a device plugged in since the last song shows up in the list
            StartOutput(startPosition, exclusive);
        } else if (command == Command::Volume) {
            in >> volume;
            output.Volume(volume);
            bassio::SetVolume(stream, direct ? 1.f : volume);
        } else if (command == Command::Device) {
            in >> device;
            SelectDevice();
        } else if (command == Command::Fade) {
            double seconds;
            in >> seconds;
            const auto frames = std::llround(seconds * kRate);
            if (frames != fade) {
                fade = frames;
                if (boundary || BufferedFade())
                    Replace();
            }
        } else if (command == Command::Cache) {
            QString file;
            in >> file;
            levels.Open(file);
        } else if (command == Command::Scan) {
            QStringList paths;
            in >> scanId >> paths;
            scanning = !paths.empty();
            levels.Schedule(std::move(paths), false);
        } else if (command == Command::Configure) {
            in >> effects;
            ApplyEffects();
            if (normalize != effects.normalize) {
                normalize = effects.normalize;
                reportedGain = -1;
                if (normalize && active)
                    levels.Schedule({path, following}, true);
            }
        } else if (command == Command::Voice) {
            QString file;
            in >> voiceId >> file;
            std::vector<float> data;
            if (active && !file.isEmpty()) {
                double duration = 0;
                auto decoder = bassio::Decoder(file.toStdString(), rate, 0, duration);
                if (decoder && duration > 0 && duration <= 180) {
                    data.resize(2 * std::llround(duration * rate));
                    int frames = 0;
                    const int total = int(data.size() / 2);
                    while (frames < total) {
                        const int n = bassio::Read(decoder, data.data() + frames * 2, total - frames);
                        if (!n)
                            break;
                        frames += n;
                    }
                    data.resize(frames * 2);
                }
                bassio::Close(decoder);
            }
            output.Speak(std::move(data));
        } else if (active) {
            if (command == Command::Next) {
                in >> following;
                if (normalize && !following.isEmpty())
                    levels.Schedule({following}, true);
                if (boundary) {
                    Replace();
                } else {
                    OpenNext();
                    if (BufferedFade())
                        Replace();
                    else if (draining && next.decoder) {
                        draining = false;
                        Pump();
                    }
                }
            } else if (command == Command::Seek) {
                qint64 ms;
                in >> ms;
                reportedGain = -1;
                Replace(ms);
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
    const int flags = fcntl(STDOUT_FILENO, F_GETFL);
    if (flags < 0 || fcntl(STDOUT_FILENO, F_SETFL, flags | O_NONBLOCK) < 0)
        return 1;
    Backend backend;
    QByteArray pending;
    for (;;) {
        QCoreApplication::processEvents();  // D-Bus calls to us arrive here; the card is only held while playing
        if (!backend.Flush())
            return 1;
        pollfd pipes[] = {{STDIN_FILENO, POLLIN, 0}, {STDOUT_FILENO, 0, 0}};
        if (!backend.replies.isEmpty())
            pipes[1].events = POLLOUT;
        if (poll(pipes, 2, backend.active ? 20 : backend.scanning ? 100 : -1) < 0) {
            if (errno == EINTR)
                continue;
            return 1;
        }
        if (pipes[0].revents) {
            char bytes[4096];
            const auto n = read(STDIN_FILENO, bytes, sizeof(bytes));
            if (n <= 0)
                return 0;
            pending.append(bytes, n);
            QDataStream in(&pending, QIODevice::ReadOnly);
            QByteArray packet;
            qint64 consumed = 0;
            while (pending.size() - consumed >= 4 &&
                   qFromBigEndian<quint32>(pending.constData() + consumed) <= pending.size() - consumed - 4) {
                in >> packet;
                if (in.status() != QDataStream::Ok)
                    return 1;
                backend.Handle(packet);
                consumed = in.device()->pos();
            }
            pending.remove(0, consumed);
        }
        if (pipes[1].revents & (POLLHUP | POLLERR))
            return 1;
        if (!pipes[1].revents || pipes[0].revents)
            backend.Tick();
    }
}

struct Audio::Impl {
    struct Decoded {
        QAudioBuffer buffer;
        qint64 start;  // frame relative to the audible song, negative across a join
    };

    QProcess backend;
    QTimer watchdog;
    std::deque<Decoded> decoded;
    double fade = 0;
    Effects effects, sentEffects;
    double voiceAt = -1, levelGain = 0;
    int voiceId = 0;
    unsigned scanId = 0;
    bool scanning = false;
    std::vector<std::wstring> names, hardware;
    std::wstring path, next, device;
    int rate = kRate;
    bool exclusive = false, direct = false;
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
        scanning = false;
        voiceAt = -1;
        unplayable = 0;
        paused = active;
        qWarning("Midnight: audio output unavailable or stalled. Check your sound output and press Play to retry.");
        backend.kill();
    }

    template<class... Args>
    void Send(Command command, const Args&... args)
    {
        if (!failed && backend.state() != QProcess::NotRunning)
            backend.write(Packet(Packet(command, generation, args...)));
    }

    void Configure(bool force = false)
    {
        if (force || effects != sentEffects) {
            Send(Command::Configure, effects);
            sentEffects = effects;
        }
    }

    void Connect()
    {
        if (backend.state() != QProcess::NotRunning)
            return;
        failed = false;
        backend.start(QCoreApplication::applicationFilePath(), {"--audio-backend"});
        Send(Command::Volume, silent ? 0.f : volume);
        Send(Command::Device, QString::fromStdWString(device));
        Send(Command::Fade, fade);
        Send(Command::Cache, cacheFile);
        Configure(true);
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
        if (reply == Reply::Scanned) {
            unsigned done;
            in >> done;
            if (done == scanId)
                scanning = false;
            return;
        }
        if (id != generation || !active)
            return;
        if (reply == Reply::Level) {
            in >> levelGain;
            return;
        }
        if (reply == Reply::Voice) {
            int current;
            double seconds;
            in >> current >> seconds;
            if (current == voiceId)
                voiceAt = seconds;
            return;
        }
        if (reply == Reply::Failed)
            return Fail();
        if (reply == Reply::Samples) {
            qint64 start;
            QByteArray data;
            int hz;
            in >> start >> hz >> data;
            if (hz != rate) {
                rate = hz;
                decoded.clear();
            }
            QAudioFormat format;
            format.setSampleRate(rate);
            format.setChannelCount(2);
            format.setSampleFormat(QAudioFormat::Float);
            decoded.push_back({QAudioBuffer(data, format), start});
            return;
        }
        qint64 now;
        in >> now >> duration;
        if (reply == Reply::Progress)
            in >> direct;
        if (reply == Reply::Advanced) {
            ++serial;
            path = next;
            levelGain = 0;
            next.clear();
            requestedNext = false;
            unplayable = 0;
            qint64 elapsed;
            in >> elapsed;
            for (auto& chunk : decoded)
                chunk.start -= elapsed;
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
            if (changeRate && !next.empty()) {  // the next song needs the hardware at another rate
                const auto following = next;
                unplayable = 0;
                Start(following, false);
                Post(active ? AudioEvent::Advanced : AudioEvent::Ended);  // gone since it was queued: let the player skip it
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

    void Restart()
    {
        direct = false;
        voiceAt = -1;
        if (active && !failed) {
            ++generation;
            decoded.clear();
            Play();
        }
    }

    void Start(const std::wstring& file, bool startPaused)
    {
        ++serial;
        ++generation;
        direct = false;
        path = file;
        next.clear();
        decoded.clear();
        position = duration = 0;
        voiceAt = -1;
        levelGain = 0;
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
        if (d.exclusive && ExclusiveAvailable())
            d.Restart();  // a paused song leaves the hardware free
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
        else if (d.exclusive && ExclusiveAvailable())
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
void Audio::SetLoudnessCache(const std::wstring& file) { cacheFile = QString::fromStdWString(file); }

void Audio::ScanLibrary(std::vector<std::wstring> paths)
{
    QStringList songs;
    for (const auto& path : paths)
        songs.push_back(QString::fromStdWString(path));
    impl_->scanning = !songs.empty() && !impl_->failed;
    impl_->Send(Command::Scan, ++impl_->scanId, songs);
}

bool Audio::Scanning() const { return impl_->scanning; }

bool Audio::LevelDb(double& db, bool& measuring) const
{
    if (!impl_->active || impl_->direct || !impl_->effects.normalize)
        return false;
    measuring = impl_->levelGain <= 0;
    db = measuring ? 0 : 20 * std::log10(impl_->levelGain);
    return true;
}

bool Audio::PlayVoice(const std::wstring& path)
{
    if (!Playing() || !ReadableAudio(path))
        return false;
    impl_->voiceAt = 0;
    impl_->Send(Command::Voice, ++impl_->voiceId, QString::fromStdWString(path));
    return true;
}
void Audio::StopVoice()
{
    impl_->voiceAt = -1;
    impl_->Send(Command::Voice, ++impl_->voiceId, QString());
}
bool Audio::VoicePlaying() const { return impl_->active && impl_->voiceAt >= 0; }
double Audio::VoicePosition() const { return VoicePlaying() ? impl_->voiceAt : 0; }

void Audio::SetLevelling(bool on)
{
    impl_->effects.normalize = on;
    impl_->Configure();
}
void Audio::SetEqualizer(bool on, const std::array<float, kBands>& gains)
{
    impl_->effects.equalizer = on;
    impl_->effects.gain = gains;
    impl_->Configure();
}
void Audio::SetEqualizerShape(const std::array<float, kBands>& hz, const std::array<float, kBands>& q,
                              const std::array<int, kBands>& types)
{
    for (int i = 0; i < kBands; ++i) {
        impl_->effects.hz[i] = std::clamp(hz[i], 20.f, 20000.f);
        impl_->effects.q[i] = std::clamp(q[i], 0.2f, 10.f);
        impl_->effects.type[i] = std::clamp(types[i], 0, 2);
    }
    impl_->Configure();
}
void Audio::SetDither(bool on)
{
    impl_->effects.dither = on;
    impl_->Configure();
}
void Audio::SetPreamp(float db, bool automatic)
{
    impl_->effects.preamp = std::clamp(db, -12.f, 12.f);
    impl_->effects.automatic = automatic;
    impl_->Configure();
}
void Audio::SetSpectrumDelay(int ms) { impl_->delay = std::clamp(ms, 0, 400); }
int Audio::Waveform(float* stereo, int frames) const
{
    const int got = impl_->Samples(stereo, frames, 0);
    // In exclusive mode the samples already carry the volume.
    const float gain = impl_->direct ? 1.f : impl_->silent ? 0.f : impl_->volume;
    for (int i = 0; i < got * 2; ++i)
        stereo[i] *= gain;
    return got;
}

std::array<float, Audio::kSpectrum> SpectrumLevels(const std::array<float, 4096 * 2>& stereo, int rate)
{
    std::array<float, Audio::kSpectrum> levels{};
    float fft[2048];
    // Each window is the last `size` frames given.
    constexpr int windows[][3] = {{4096, 0, 12}, {2048, 12, 20}, {1024, 20, 32}};
    for (const auto& [size, firstBand, end] : windows) {
        if (!bassio::Fft(stereo.data() + (4096 - size) * 2, size, fft))
            return {};
        auto bin = [&](int edge) { return 50 * std::pow(320.0, double(edge) / Audio::kSpectrum) * size / rate; };
        const int half = size / 2;
        for (int i = firstBand; i < end; ++i) {
            int first = std::clamp((int)std::lround(bin(i)), 1, half - 1);
            int last = std::clamp((int)std::lround(bin(i + 1)), first + 1, half);
            double peak = *std::max_element(fft + first, fft + last);
            double db = 20 * std::log10(peak + 1e-6) + 0.8 * i;
            levels[i] = (float)std::pow(std::clamp((db + 60) / 50, 0.0, 1.0), 1.6);
        }
    }
    return levels;
}

// Timed as on Windows, where BASS's windows look forward from what is heard and are then held back by the delay:
// a long one for the bass, and shorter ones for the mids and highs, each held back a little less.
std::array<float, Audio::kSpectrum> Audio::Spectrum() const
{
    constexpr struct { int size, firstBand, end, aheadMs; } windows[] = {{4096, 0, 12, 0}, {2048, 12, 20, 45}, {1024, 20, 32, 66}};
    std::array<float, kSpectrum> shown{};
    std::array<float, 4096 * 2> stereo;
    for (const auto& window : windows) {
        // The window ends at the end of the buffer, its own length after the moment being shown.
        const int after = window.size * 1000 / impl_->rate;
        if (!impl_->Samples(stereo.data(), 4096, std::max(0, impl_->delay - window.aheadMs) - after))
            return {};
        const auto levels = SpectrumLevels(stereo, impl_->rate);
        std::copy(levels.begin() + window.firstBand, levels.begin() + window.end, shown.begin() + window.firstBand);
    }
    return shown;
}

std::vector<std::wstring> Audio::Devices() const { return impl_->names; }
std::wstring Audio::Device() const { return impl_->device; }
bool Audio::SetDevice(const std::wstring& name)
{
    auto& d = *impl_;
    if (!name.empty() && std::find(d.names.begin(), d.names.end(), name) == d.names.end())
        return false;
    if (d.device == name)
        return true;
    const bool was = ExclusiveAvailable();
    d.device = name;
    if (d.active && (was || ExclusiveAvailable()))  // a sound card is opened afresh, not moved to
        d.Restart();
    else
        d.Send(Command::Device, QString::fromStdWString(name));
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
