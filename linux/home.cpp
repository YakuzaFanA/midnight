#include "discord_presence.h"
#include "ui_text.h"
#include "ui_view.h"
#include "gdiplus.h"
#include "../app/audio.h"
#include "library.h"
#include "playback.h"
#include <QProcess>

#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFileInfo>
#include <QFontDatabase>
#include <QTimer>
#include <QThread>
#include <cmath>
#include <numbers>
#include <QMouseEvent>
#include <QTemporaryDir>
#include <QWidget>
#include <cstdio>
#include <fstream>
#include <functional>

int RunHost(bool test, bool silent = false);
int RunAudioBackend();

static constexpr int kHomeWidth = 1280;
static constexpr int kHomeHeight = 800;

static bool ShowcaseHome(View& sv, const std::wstring& folder)
{
#include "home_fixture.inc"
    return sv.library.lists.size() == 17 && sv.library.lists[1].name == L"Daily Mix 1" &&
           QFileInfo::exists(QString::fromStdWString(cov1)) && QFileInfo::exists(QString::fromStdWString(cov4));
}

class FixtureWindow final : public QWidget {
public:
    FixtureWindow(View& view, Audio* audio = nullptr, std::string testFile = {})
        : view_(view), audio_(audio), testFile_(std::move(testFile))
    {
        if (audio_) {
            timer_.setInterval(100);
            QObject::connect(&timer_, &QTimer::timeout, this, [this] { SyncFromAudio(); });
            timer_.start();
        }
        setWindowTitle(QStringLiteral("Midnight"));
        setMinimumSize(760, 520);
        resize(kHomeWidth, kHomeHeight);
        setMouseTracking(true);
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QImage frame(size(), PixelFormat32bppPARGB);
        view_.Paint(&frame, width(), height());
        QPainter(this).drawImage(0, 0, frame);
    }

    void mousePressEvent(QMouseEvent* event) override
    {
        const QPoint pos = event->position().toPoint();
        if (event->button() == Qt::LeftButton) {
            Action action;
            const bool wasSearching = view_.search_focused();
            const bool changed = view_.Click(pos.x(), pos.y(), &action);
            if (ApplyAction(action) || changed || wasSearching != view_.search_focused())
                update();
        } else if (event->button() == Qt::RightButton && view_.RightClick(pos.x(), pos.y())) {
            update();
        }
    }

    void mouseReleaseEvent(QMouseEvent* event) override
    {
        const QPoint pos = event->position().toPoint();
        Action action;
        if (event->button() == Qt::LeftButton) {
            const bool changed = view_.MouseUp(pos.x(), pos.y(), &action);
            if (ApplyAction(action) || changed)
                update();
        }
    }

    void mouseDoubleClickEvent(QMouseEvent* event) override
    {
        if (event->button() != Qt::LeftButton)
            return;
        const QPoint pos = event->position().toPoint();
        Action action;
        const bool changed = view_.DoubleClick(pos.x(), pos.y(), &action);
        if (ApplyAction(action) || changed)
            update();
    }

    void mouseMoveEvent(QMouseEvent* event) override
    {
        const QPoint pos = event->position().toPoint();
        if (view_.MouseMove(pos.x(), pos.y()))
            update();
    }

    void leaveEvent(QEvent*) override
    {
        if (!view_.dragging() && view_.MouseMove(-1, -1))
            update();
    }

    void wheelEvent(QWheelEvent* event) override
    {
        const QPoint pos = event->position().toPoint();
        const bool moved = view_.MouseMove(pos.x(), pos.y());
        const int delta = event->pixelDelta().isNull() ? event->angleDelta().y() : 2 * event->pixelDelta().y();
        if ((delta != 0 && view_.Wheel(delta)) || moved)
            update();
    }

private:
    bool ApplyAction(const Action& action)
    {
        if (audio_) {
            if (action.type == Action::Seek && started_) {
                audio_->SetPosition(action.position);
                return false;
            }
            if (action.type == Action::PlayTrack || action.type == Action::PlayList) {
                started_ = audio_->Play(FromUtf8(testFile_));
                return SyncFromAudio();
            }
            if (action.type != Action::TogglePlay)
                return false;
            if (audio_->Playing())
                audio_->Pause();
            else if (!audio_->Paused()) {
                started_ = audio_->Play(FromUtf8(testFile_));
            } else {
                audio_->Resume();
            }
            return SyncFromAudio();
        }
        if (action.type != Action::TogglePlay || view_.now_playing().path.empty())
            return false;
        NowPlaying state = view_.now_playing();
        state.state = state.state == 2 ? 1 : 2;
        return view_.SetNowPlaying(state);
    }

    bool SyncFromAudio()
    {
        if (!started_ || view_.dragging_seek())
            return false;
        NowPlaying state = view_.now_playing();
        state.position = audio_->Position();
        if (audio_->Duration() > 0)
            state.duration = audio_->Duration();
        state.state = audio_->Playing() ? 2 : 1;
        const bool changed = view_.SetNowPlaying(state);
        if (changed)
            update();
        return changed;
    }

    View& view_;
    Audio* audio_;
    std::string testFile_;
    bool started_ = false;
    QTimer timer_;
};

static void Wait(int ms)
{
    QEventLoop loop;
    QTimer::singleShot(ms, &loop, &QEventLoop::quit);
    loop.exec();
}

static bool WaitFor(const std::function<bool()>& cond, int ms)
{
    QElapsedTimer t;
    t.start();
    while (!cond() && t.elapsed() < ms)
        Wait(20);
    return cond();
}

static bool Check(bool ok, const char* name, double value)
{
    std::printf("%s %s (%.3f)\n", ok ? "PASS" : "FAIL", name, value);
    return ok;
}

// Tone: generated 3 s WAV. Play supplied clips to the end.
static bool CheckAudio(const QString& tone, const QString& realFile)
{
    bool ok = true;
    Audio a;
    if (!a.Open(nullptr, 0) || !a.Play(tone.toStdWString()))
        return Check(false, "opens generated tone", 0);
    const bool durationLoaded = WaitFor([&] { return a.Duration() > 0; }, 3000);
    ok &= Check(durationLoaded, "duration loads", a.Duration());
    ok &= Check(std::fabs(a.Duration() - 3.0) < 0.1, "duration is about 3 s", a.Duration());
    const bool playing = WaitFor([&] { return a.Playing(); }, 1000);
    ok &= Check(playing, "isPlaying after play", a.Playing());
    Wait(300);  // let the output start before timing
    const double p0 = a.Position();
    Wait(1000);
    const double adv = a.Position() - p0;
    ok &= Check(adv > 0.7 && adv < 1.3, "position advances in real time (1 s wait)", adv);
    const auto spectrum = a.Spectrum();
    const auto peak = std::max_element(spectrum.begin(), spectrum.end());
    const auto band = peak - spectrum.begin();
    ok &= Check(*peak > 0.5f && band >= 11 && band <= 13, "spectrum finds the 440 Hz tone", double(band));
    a.Pause();
    Wait(400);  // BASS's position keeps settling for about 0.25 s after a pause
    const double p1 = a.Position();
    Wait(500);
    ok &= Check(!a.Playing() && std::fabs(a.Position() - p1) < 0.05, "pause holds position", a.Position() - p1);
    a.SetPosition(2.0);
    Wait(300);
    ok &= Check(a.Position() > 1.9 && a.Position() < 2.2 && !a.Playing(), "seek while paused", a.Position());
    a.Resume();
    Wait(500);  // BASS takes about 0.3 s to start moving after a resume
    ok &= Check(a.Playing() && a.Position() > 2.1, "resume continues after seek", a.Position());
    const bool reachedEnd = WaitFor([&] { return !a.Playing() && a.Position() >= 2.9; }, 3000);
    ok &= Check(reachedEnd, "reaches end", a.Position());
    const QString high = tone + ".high.wav";
    if (!WriteTone(high, 2, 1000))
        return Check(false, "writes second tone", 0);
    const auto amplitude = [&](int hz) {
        std::array<float, 4410 * 2> samples{};
        a.Waveform(samples.data(), 4410);
        double x = 0, y = 0;
        for (int i = 0; i < 4410; ++i) {
            const double angle = 2 * std::numbers::pi * hz * i / 44100;
            x += samples[2 * i] * std::sin(angle);
            y += samples[2 * i] * std::cos(angle);
        }
        return 2 * std::hypot(x, y) / 4410;
    };
    const QString longTone = tone + ".long.wav";
    if (!WriteTone(longTone, 8, 1000))
        return Check(false, "writes long tone", 0);
    a.Play(longTone.toStdWString());
    const bool started = WaitFor([&] { return a.Position() >= 0.5; }, 3000);
    const double start = a.Position();
    QElapsedTimer elapsed;
    elapsed.start();
    QThread::msleep(2000);  // QProcess cannot drain stdout while the parent sleeps.
    const bool caughtUp = WaitFor([&] { return a.Position() >= start + 1.95; }, 400);
    const double lost = elapsed.elapsed() / 1000.0 - (a.Position() - start);
    ok &= Check(started && caughtUp && std::fabs(lost) < 0.08, "output advances with an unread pipe", lost);

    elapsed.restart();
    a.SetPosition(5);
    const bool sought = WaitFor([&] { return a.Position() >= 5.2; }, 1500);
    const double seekGap = elapsed.elapsed() / 1000.0 - (a.Position() - 5);
    ok &= Check(sought && std::fabs(seekGap) < 0.08, "playing seek keeps the output clock", seekGap);
    const auto checkTone = [&](int frames, const char* name, bool fade = false) {
        std::vector<float> samples(2 * frames);
        const int got = a.Waveform(samples.data(), frames);
        const int end = int(std::llround(a.Position() * 1000)) * 44100 / 1000;
        const int first = end - frames - (fade ? 0 : 5 * 44100);
        double error = 0;
        for (int i = 0; i < frames; ++i) {
            const int frame = first + i;
            if (!fade && frame < 0)
                continue;
            const double angle = fade && frame > 0 ? std::numbers::pi * frame / 88200 : 0;
            double expected = 8000.0 / 32768 * std::sin(2 * std::numbers::pi * 1000 * frame / 44100) *
                                    (std::cos(angle) + std::sin(angle));
            if (!fade && frame < 220 && i >= 441) {
                // The outgoing tone repeats every 441 frames, whatever its phase at the seek.
                const double old = samples[2 * (i - 441)];
                expected = old + (expected - old) * (frame + 1) / 220;
            }
            error = std::max(error, std::fabs(samples[2 * i] - expected));
        }
        return Check(first <= (fade ? -8820 : -441) && got == frames && error < 0.001, name, error);
    };
    ok &= checkTone(15435, "continuous tone after playing seek");
    a.SetCrossfade(1);
    a.SetNext(tone.toStdWString());
    const auto queued = a.Serial();
    const bool late = WaitFor([&] { return a.Position() >= 6.85; }, 3000);
    const double change = a.Position();
    elapsed.restart();
    a.SetNext(high.toStdWString());
    const bool switched = WaitFor([&] { return a.Serial() != queued && a.Position() >= 0.12; }, 1500);
    const double changeGap = elapsed.elapsed() / 1000.0 - (7 - change) - a.Position();
    ok &= Check(late && switched && a.Serial() == queued + 1 && std::fabs(changeGap) < 0.08,
                "late queue replacement keeps the output clock", changeGap);
    ok &= checkTone(17640, "continuous samples through late replacement", true);

    a.Play(tone.toStdWString());
    const auto before = a.Serial();
    a.SetNext(tone.toStdWString());
    a.SetNext(high.toStdWString());
    WaitFor([&] { return a.Serial() != before && a.Position() >= 0.5; }, 5000);
    const double low = amplitude(440), upper = amplitude(1000);
    ok &= Check(a.Serial() == before + 1 && low > 0.12 && low < 0.22 && upper > 0.12 && upper < 0.22,
                "equal-power overlap at the fade midpoint", low);
    a.SetCrossfade(0);
    std::array<float, Audio::kBands> gains{};
    gains[5] = -12;
    a.SetEqualizer(true, gains);
    a.Play(high.toStdWString());
    const auto serial = a.Serial();
    a.SetNext(high.toStdWString());
    WaitFor([&] { return a.Position() >= 0.5; }, 2500);
    const double cut = amplitude(1000);
    ok &= Check(cut > 0.05 && cut < 0.07, "1 kHz EQ cuts 12 dB", cut);
    a.SetEqualizer(false, gains);
    WaitFor([&] { return a.Position() >= 1.7; }, 2500);
    QElapsedTimer boundary;
    boundary.start();
    const double left = a.Duration() - a.Position();
    const bool advanced = WaitFor([&] { return a.Serial() != serial && a.Position() >= 0.15; }, 2000);
    const double gap = boundary.elapsed() / 1000.0 - left - a.Position();
    ok &= Check(advanced && a.Serial() == serial + 1 && std::fabs(gap) < 0.08, "gapless handoff (seconds lost)", gap);
    // The same whole-second tone on both sides must be continuous down to the sample.
    std::vector<float> join(2 * 13230);
    a.Waveform(join.data(), 13230);
    double error = 0;
    const int end = int(std::llround(a.Position() * 1000)) * 44100 / 1000;
    for (int i = 0; i < 13230; ++i) {
        const double expected = 8000.0 / 32768 * std::sin(2 * std::numbers::pi * 1000 * (end - 13230 + i) / 44100);
        error = std::max(error, std::fabs(join[2 * i] - expected));
    }
    ok &= Check(end < 13230 && error < 0.001, "no missing or repeated samples at the join", error);
    ok &= Check(amplitude(1000) > 0.23, "EQ bypass restores level", amplitude(1000));
    a.Stop();

    // An extra EQ point at 1 kHz, plus preamp, then the same curve with auto headroom.
    auto hz = midnight_audio::DefaultHz(), q = midnight_audio::DefaultQ();
    std::array<int, Audio::kBands> types{};
    hz[12] = 1000;
    q[12] = 3;
    gains.fill(0);
    gains[12] = 6;
    a.SetEqualizerShape(hz, q, types);
    a.SetPreamp(-12, false);
    a.SetEqualizer(true, gains);
    a.Play(longTone.toStdWString());
    WaitFor([&] { return a.Position() >= 0.5; }, 3000);
    const double manual = amplitude(1000);
    ok &= Check(manual > 0.115 && manual < 0.13, "parametric point and manual preamp", manual);
    a.SetPreamp(-12, true);
    Wait(350);
    const double automatic = amplitude(1000);
    ok &= Check(automatic > 0.055 && automatic < 0.07, "auto preamp follows the curve peak", automatic);
    a.SetEqualizer(false, gains);
    const bool speaking = a.PlayVoice(tone.toStdWString()) && WaitFor([&] { return a.VoicePosition() > 0.4; }, 1500);
    ok &= Check(speaking && a.VoicePlaying() && amplitude(440) > 0.19 && amplitude(1000) > 0.19,
                "DJ voice and song reach the same output", amplitude(440));
    a.StopVoice();
    Wait(350);
    ok &= Check(!a.VoicePlaying() && amplitude(440) < 0.01, "stopping DJ leaves the song", amplitude(1000));
    a.Stop();

    const QString tagged = tone + ".tagged.flac";
    if (QProcess::execute("ffmpeg", {"-loglevel", "error", "-nostdin", "-i", high,
            "-metadata", "REPLAYGAIN_TRACK_GAIN=-6.75 dB", tagged}) != 0)
        return Check(false, "create tagged FLAC", 0);
    a.SetLevelling(true);
    a.Play(tagged.toStdWString());
    WaitFor([&] { return a.Position() >= 0.55; }, 2500);
    double db = 0;
    bool measuring = true;
    const double levelled = amplitude(1000);
    const bool taggedGain = a.LevelDb(db, measuring) && !measuring;
    ok &= Check(taggedGain && std::abs(db + 6) < 0.05 && levelled > 0.115 && levelled < 0.13,
                "ReplayGain from FLAC tags", db);
    const QString quiet = tone + ".quiet.wav";
    if (QProcess::execute("ffmpeg", {"-loglevel", "error", "-nostdin", "-i", high, "-af", "volume=-15dB",
                                    "-t", "1.5", quiet}) != 0)
        return Check(false, "create quiet mono clip", 0);
    for (const auto& file : {high, quiet}) {
        a.Play(file.toStdWString());
        WaitFor([&] { return a.Position() >= 1.3; }, 3000);
        const double measured = amplitude(1000);
        // Mono 1 kHz at -17.25 LUFS has a peak near -14.2 dBFS.
        ok &= Check(a.LevelDb(db, measuring) && !measuring && measured > 0.18 && measured < 0.205,
                    "untagged loudness reaches buffered samples", measured);
    }
    a.Stop();
    a.ScanLibrary({tone.toStdWString(), tagged.toStdWString()});
    ok &= Check(WaitFor([&] { return !a.Scanning(); }, 3500), "background loudness scan completes", db);
    a.SetLevelling(false);

    Playback dsp;
    Effects effects;
    effects.equalizer = true;
    const auto render = [&](float value) {
        dsp.Reset();
        dsp.Configure(effects);
        std::vector<float> pcm(512, value);
        dsp.Publish(0, pcm, pcm, {{0, std::make_shared<Playback::Gain>(), nullptr}}, true, false, false);
        bool done;
        dsp.Render(pcm.data(), 256, done);
        return pcm;
    };
    const auto noise = render(0);
    effects.dither = false;
    const auto clean = render(0);
    ok &= Check(clean == std::vector<float>(512) && noise != clean &&
                std::all_of(noise.begin(), noise.end(), [](float x) { return std::abs(x) < 1.2e-7f; }),
                "dither switch changes only the noise floor", noise[0]);
    effects.preamp = 12;
    const auto limited = render(0.9f);
    ok &= Check(limited[0] > 0.99f && *std::max_element(limited.begin(), limited.end()) <= 1,
                "limiter holds full scale", limited[0]);

    if (!realFile.isEmpty()) {
        a.Play(high.toStdWString(), true);
        const auto first = a.Serial();
        a.SetNext(realFile.toStdWString());
        a.SetPosition(1.5);
        a.Resume();
        const bool joined = WaitFor([&] { return a.Serial() != first && a.Position() > 0.1; }, 3500);
        ok &= Check(joined && a.Playing(), "queued real file follows a paused seek", a.Position());
        a.Stop();
    }
    {  // songs that cannot be opened are skipped, and a run of them stops playback instead of looping through the queue
        const QString junk = tone + ".junk.wma";
        QFile file(junk);
        file.open(QIODevice::WriteOnly);
        file.write("this is not audio");
        file.close();
        int tries = 0;
        while (tries < 25 && !a.Paused()) {
            ++tries;
            a.Play(junk.toStdWString());
            WaitFor([&] { return !a.Playing(); }, 1500);
        }
        QFile::remove(junk);
        ok &= Check(a.Paused() && tries >= 19 && tries <= 21, "20 unplayable songs in a row stop playback", tries);
    }
    if (!realFile.isEmpty()) {
        if (!a.Play(realFile.toStdWString()))
            return Check(false, "opens supplied audio file", 0);
        const bool realLoaded = WaitFor([&] { return a.Duration() > 1; }, 5000);
        ok &= Check(realLoaded, "real file duration loads", a.Duration());
        Wait(500);
        const double r0 = a.Position();
        Wait(1000);
        ok &= Check(a.Position() - r0 > 0.7 && a.Playing(), "real file position advances", a.Position() - r0);
        const double duration = a.Duration();
        const bool finished = WaitFor([&] { return !a.Playing(); }, int(duration * 1000) + 3000);
        ok &= Check(finished && !a.Paused() && a.Position() >= duration - 0.1, "real file reaches end", a.Position());
    }
    return ok;
}

// Discord heads the status with the activity's name.
static bool CheckDiscordName()
{
    discord::Track track;
    track.playing = true;
    track.title = L"Song";
    const auto status = discord::ActivityJson(track, 0, 1);
    const bool name = Check(status.find("\"name\":\"Midnight on \xF0\x9F\x90\xA7\"") != std::string::npos, "Discord status names the penguin", 1);
    return Check(status.find("midnight-linux-512.png") != std::string::npos, "Discord status shows the pink icon", 1) && name;
}

// The queue looks every queued song up in the library, so a long list makes hundreds of thousands of comparisons.
static bool CheckPathCompare()
{
    bool ok = Check(!EqualsPathIgnoreCase(L"/music/A/Song.flac", L"/Music/a/song.FLAC"), "other case is another file on Linux", 1);
    ok &= Check(EqualsPathIgnoreCase(L"/music/a/song.flac", L"/music//b/../a/song.flac"), "same path, written longer", 1);
    ok &= Check(!EqualsPathIgnoreCase(L"/music/a/song.flac", L"/music/b/song.flac"), "same name, other folder", 1);
    std::vector<std::wstring> paths;
    for (int i = 0; i < 1000; ++i)
        paths.push_back(L"/media/someone/drive/Music/Artist/Album/" + std::to_wstring(i) + L" - Song.flac");
    QElapsedTimer timer;
    timer.start();
    int same = 0;
    for (int i = 0; i < 400; ++i)
        for (const auto& path : paths)
            same += EqualsPathIgnoreCase(paths[i], path);
    const auto ms = timer.elapsed();
    return Check(same == 400 && ms < 500, "400,000 path comparisons (ms)", double(ms)) && ok;
}

static bool CheckSpectrum()
{
    std::array<float, 4096 * 2> samples;
    for (int i = 0; i < 4096; ++i)
        samples[2 * i] = samples[2 * i + 1] = float(0.05 * std::sin(2 * std::numbers::pi * 440 * i / Playback::rate));
    auto levels = SpectrumLevels(samples);
    const auto peak = std::max_element(levels.begin(), levels.end());
    bool ok = Check(peak - levels.begin() == 12 && *peak > 0.5f && levels[28] < 0.01f, "quiet 440 Hz peak", *peak);
    std::uint32_t seed = 17;
    for (int i = 0; i < 4096; ++i) {
        seed = seed * 1664525u + 1013904223u;
        samples[2 * i] = samples[2 * i + 1] = float((seed / 2147483648.0 - 1) * 0.05);
    }
    levels = SpectrumLevels(samples);
    double mean = 0;
    for (float value : levels)
        mean += value / levels.size();
    return Check(mean > 0.10 && mean < 0.35 && levels[31] > levels[0], "quiet noise mean", mean) && ok;
}

static bool CheckClicks(FixtureWindow& window, View& view)
{
    const auto send = [&](QEvent::Type type, const RECT& rect) {
        const QPointF position((rect.left + rect.right) / 2, (rect.top + rect.bottom) / 2);
        const auto buttons = type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton;
        QMouseEvent event(type, position, window.mapToGlobal(position), Qt::LeftButton, buttons, Qt::NoModifier);
        QApplication::sendEvent(&window, &event);
    };
    const auto click = [&](RECT rect) {
        send(QEvent::MouseButtonPress, rect);
        send(QEvent::MouseButtonRelease, rect);
    };
    window.grab();
    if (IsRectEmpty(&view.phone_sync_btn_rect()) == RustEngineAvailable())
        return false;
    if (!QFontDatabase::families().contains("Figtree")) {
        qCritical("Figtree font did not load");
        return false;
    }
    click(view.search_rect());
    if (view.page() != View::Page::Search || !view.search_focused())
        return false;
    window.grab();
    click(view.home_btn_rect());
    if (view.page() != View::Page::Home)
        return false;
    window.grab();
    send(QEvent::MouseButtonPress, view.seek_rect());
    if (!view.dragging())
        return false;
    send(QEvent::MouseButtonRelease, view.seek_rect());
    if (view.dragging() || view.now_playing().position <= 52.0)
        return false;
    if (view.home_show_all_rects().empty())
        return false;
    click(view.home_show_all_rects().front());
    if (view.expanded_shelf() < 0)
        return false;
    window.grab();
    click(view.queue_btn_rect());
    if (!view.queue_open())
        return false;
    window.grab();
    click(view.play_rect());
    if (view.now_playing().state != 1) {
        qCritical("Play/Pause did not pause the fixture track");
        return false;
    }
    window.grab();
    click(view.play_rect());
    if (view.now_playing().state != 2)
        return false;

    SettingsState settings = view.settings();
    settings.ownPlayer = true;
    settings.visualizer = true;
    view.SetSettings(settings);
    window.grab();
    click(view.avatar_rect());
    window.grab();
    if (!view.menu_open())
        return false;
    const RECT visMenu{view.menu_rect().left + 16, view.menu_rect().bottom - 28,
                       view.menu_rect().right - 16, view.menu_rect().bottom - 12};
    click(visMenu);
    if (view.page() != View::Page::Visualizer)
        return false;
    window.grab();
    View::Spectrum levels{};
    levels.fill(0.8f);
    view.SetSpectrum(levels, 1.0 / 30);
    view.DrawTunnel();
    int pw = 0, ph = 0;
    uint32_t* picture = view.PictureBuffer(pw, ph);
    if (!picture || pw <= 0 || ph <= 0)
        return false;
    bool hasTunnel = false;
    for (int i = 0; i < pw * ph; ++i) {
        if ((picture[i] & 0x00ffffffu) != 0) {
            hasTunnel = true;
            break;
        }
    }
    if (!hasTunnel)
        return false;
    const QImage visFrame = window.grab().toImage();
    const RECT& sr = view.spectrum_page_rect();
    bool paintedTunnel = false;
    for (int y = sr.top + 8; y < sr.bottom - 8 && !paintedTunnel; y += 8)
        for (int x = sr.left + 8; x < sr.right - 8; x += 8)
            if (visFrame.pixelColor(x, y) != QColor(0, 0, 0)) {
                paintedTunnel = true;
                break;
            }
    return paintedTunnel;
}

static bool CheckLibrary(View& view)
{
    QTemporaryDir folder;
    if (!folder.isValid())
        return false;
    const QDir data(folder.filePath(QString::fromUtf8("library-\xc3\xa9")));
    if (!MakeSampleLibrary(data) || !WriteTone(data.filePath("extra.wav"), 1) ||
        !SaveAddedSongsFile(data.filePath("added_songs.tsv").toStdWString(), {TrackFromPath(L"extra.wav")}))
        return false;

    LoadLibrary(view, data);
    const auto aboutFile = data.filePath("artists.tsv").toStdWString();
    view.OpenArtistPage(L"Paper Observatory");
    auto page = [&] {
        QImage frame(kHomeWidth, kHomeHeight, PixelFormat32bppPARGB);
        frame.fill(Qt::transparent);
        view.Paint(&frame, frame.width(), frame.height());
        return frame;
    };
    const auto before = page();
    if (view.AboutArtist(L"Paper Observatory") ||
        !AtomicWriteBytes(aboutFile, "Paper Observatory\tFormed in 2001\tA band from London.\tWikipedia\n"))
        return false;
    const auto* about = view.AboutArtist(L"Paper Observatory");
    if (!about || about->facts != L"Formed in 2001" || about->intro != L"A band from London." ||
        about->source != L"Wikipedia" || view.AboutArtist(L"Nobody") || page() == before)
        return false;
    std::printf("PASS About the artist loads after opening the page and changes the rendering\n");
    const DWORD pixels[] = {0xff123456, 0x80224466};
    Gdiplus::Bitmap wheel(2, 1, 8, PixelFormat32bppARGB, (BYTE*)pixels);
    if (wheel.pixels.pixel(1, 0) != pixels[1])
        return false;
    const int index = view.LibraryListIndex();
    if (index < 0)
        return false;
    const auto& tracks = view.library.lists[index].tracks;
    const auto user = std::find_if(view.library.lists.begin(), view.library.lists.end(),
                                  [](const PlaylistItem& list) { return list.kind == L"user"; });
    const auto has = [&](const std::wstring& title) {
        return std::any_of(tracks.begin(), tracks.end(), [&](const TrackItem& track) { return track.title == title; });
    };
    return tracks.size() == 4 && tracks.front().title == L"Violet Water" && has(L"Tiny Signal") && has(L"extra") &&
           user != view.library.lists.end() && user->tracks.size() == 2 && user->tracks.front().artist == L"Paper Observatory" &&
           view.IsLiked(tracks.front().path) && !QImage(QString::fromStdWString(tracks.front().art)).isNull() &&
           !QImage(QString::fromStdWString(user->cover)).isNull();
}

int main(int argc, char** argv)
{
    if (argc == 2 && std::strcmp(argv[1], "--audio-backend") == 0) {
        QCoreApplication app(argc, argv);
        return RunAudioBackend();
    }
    if (argc == 2 && std::strcmp(argv[1], "--test-host") == 0 && qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);
    const QStringList args = app.arguments();
    const QString mode = args.value(1);
    if (args.size() == 1 || (mode == "--silent" && args.size() == 2))
        return RunHost(false, mode == "--silent");
    if (mode == "--test-host" && args.size() == 2)
        return RunHost(true);
    if ((mode == "--test-audio" || mode == "--test-audio-stall") && args.size() <= 3) {
        QTemporaryDir dir;
        const QString tone = dir.path() + "/tone.wav";
        if (!dir.isValid() || !WriteTone(tone, 3))
            return 1;
        if (mode == "--test-audio-stall") {
            QElapsedTimer elapsed;
            elapsed.start();
            Audio audio;
            audio.Open(nullptr, 0);
            audio.Play(tone.toStdWString());
            Wait(100);
            bool ok = Check(elapsed.elapsed() < 500, "UI timer during audio startup (ms)", elapsed.elapsed());
            const bool paused = WaitFor([&] { return audio.Paused(); }, 4000);
            ok &= Check(paused && !audio.Playing(), "failed output pauses", elapsed.elapsed());
            ok &= Check(audio.Position() == 0, "no output, no progress", audio.Position());
            return ok ? 0 : 1;
        }
        const bool ok = CheckAudio(tone, args.size() > 2 ? args.at(2) : QString());
        std::printf(ok ? "ALL PASS\n" : "SOME FAILED\n");
        return ok ? 0 : 1;
    }
    if (mode == "--make-sample" && args.size() == 3 && !args.at(2).isEmpty()) {
        if (MakeSampleLibrary(QDir(args.at(2))))
            return 0;
        qCritical("Could not write the sample library. Use a writable, empty directory.");
        return 1;
    }
    View::animations_enabled = false;
    View view;
    view.SetUserName(L"Bailey");
    if (mode == "--test-library" && args.size() == 2) {
        const bool paths = CheckPathCompare();
        const bool discord = CheckDiscordName();
        const bool ok = CheckLibrary(view) && paths && discord;
        std::printf("%s sample library load\n", ok ? "PASS" : "FAIL");
        return ok ? 0 : 1;
    }
    if (!((mode == "--fixture" && args.size() <= 3) || (mode == "--test-click" && args.size() == 2))) {
        qCritical("Usage: midnight [--fixture [output.png] | --test-click | --test-audio [file] | --test-audio-stall | --test-library | --test-host | --make-sample DIR | --silent]");
        return 1;
    }

    QTemporaryDir fixture;
    if (!fixture.isValid() || !ShowcaseHome(view, fixture.path().toStdWString())) {
        qCritical("Could not create the Home test fixture");
        return 1;
    }

    if (args.size() == 2 && mode == "--fixture") {
        QString file = qEnvironmentVariable("MIDNIGHT_AUDIO");
        if (file.isEmpty()) {
            file = fixture.filePath("tone.wav");
            if (!WriteTone(file, 60)) {
                qCritical("Could not write the fixture tone");
                return 1;
            }
        }
        Audio audio;
        FixtureWindow window(view, &audio, file.toStdString());
        window.show();
        return app.exec();
    }
    if (mode == "--test-click") {
        FixtureWindow window(view);
        const bool ok = CheckSpectrum() && CheckClicks(window, view);
        std::printf("%s home window click and visualizer test\n", ok ? "PASS" : "FAIL");
        return ok ? 0 : 1;
    }

    QImage frame(kHomeWidth, kHomeHeight, PixelFormat32bppPARGB);
    view.Paint(&frame, frame.width(), frame.height());

    const QString output = args.at(2);
    const bool layout = view.page() == View::Page::Home && !view.effective_library_collapsed() &&
                        view.top_bar_rect().top == 8 && view.top_bar_rect().right == 1272 &&
                        !IsRectEmpty(&view.home_add_rect()) && !IsRectEmpty(&view.phone_sync_btn_rect()) == RustEngineAvailable() &&
                        view.home_show_all_rects().size() >= 2 &&
                        view.library_chip_rects().size() == 4;
    const bool painted = frame.pixelColor(0, 0) == QColor(32, 2, 21) &&
                         frame.pixelColor(16, 120) != frame.pixelColor(0, 0);
    if (!layout || !painted || !frame.save(output, "PNG")) {
        qCritical("Home render failed its layout, pixel, or PNG check");
        return 1;
    }
    qInfo("Home rendered at %dx%d to %s", frame.width(), frame.height(), qPrintable(output));
}
