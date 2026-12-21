#include "library.h"
#include "ui_host.h"

#include <QApplication>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QKeyEvent>
#include <QLockFile>
#include <QMouseEvent>
#include <QTemporaryDir>
#include <QTimer>
#include <QWidget>
#include <cstdio>
#include <optional>

namespace {
bool CreateInitialFile(const QString& path, const QByteArray& contents = {})
{
    if (QFileInfo::exists(path))
        return true;
    return AtomicWriteBytes(path.toStdWString(), contents.toStdString());
}

bool PrepareData(const QDir& dir, bool test)
{
    const QString pointer = dir.filePath("engine_path.txt");
    if (test || !QFileInfo::exists(pointer)) {
        for (const auto* flag : {"no_dj", "no_online", "no_discord"})
            if (!CreateInitialFile(dir.filePath(flag)))
                return false;
    }
    if (test)
        return CreateInitialFile(dir.filePath("no_animations"));
    // An empty folder list gives users control over which music the first scan reads.
    if (!CreateInitialFile(dir.filePath("music_dirs.txt")))
        return false;
    if (QFileInfo::exists(pointer)) {
        QFile existingFile(pointer);
        if (existingFile.open(QIODevice::ReadOnly)) {
            const QString existing = QString::fromUtf8(existingFile.readLine()).trimmed();
            if (!existing.isEmpty() && QFileInfo(existing + "/sync.py").isFile())
                return true;
        }
    }
    const QDir executable(QCoreApplication::applicationDirPath());
    const QString candidates[] = {
        QDir::cleanPath(executable.absoluteFilePath("../../engine")),
        QDir::cleanPath(executable.absoluteFilePath("../share/midnight")),
        QStringLiteral("/usr/share/midnight"),
    };
    QString engine;
    for (const QString& candidate : candidates) {
        if (QFileInfo(candidate + "/sync.py").isFile()) {
            engine = candidate;
            break;
        }
    }
    if (engine.isEmpty()) {
        qWarning("Engine not found. Set engine_path.txt to the engine directory.");
        return true;
    }
    return AtomicWriteBytes(pointer.toStdWString(), (engine.toUtf8() + '\n').toStdString());
}

bool ClickControl(HWND hwnd, const RECT& rect, bool doubleClick = false)
{
    if (IsRectEmpty(&rect))
        return false;
    const QPointF p((rect.left + rect.right) / 2, (rect.top + rect.bottom) / 2);
    const auto send = [&](QEvent::Type type, Qt::MouseButtons buttons) {
        QMouseEvent event(type, p, hwnd->mapToGlobal(p), Qt::LeftButton, buttons, Qt::NoModifier);
        QApplication::sendEvent(hwnd, &event);
    };
    send(QEvent::MouseButtonPress, Qt::LeftButton);
    send(QEvent::MouseButtonRelease, Qt::NoButton);
    if (doubleClick) {
        send(QEvent::MouseButtonDblClick, Qt::LeftButton);
        send(QEvent::MouseButtonRelease, Qt::NoButton);
    }
    hwnd->grab();
    return true;
}

bool WaitForSong(Player& player, const std::wstring& path)
{
    QEventLoop loop;
    QTimer poll;
    poll.setInterval(25);
    const double start = player.Position();
    bool playing = false;
    QObject::connect(&poll, &QTimer::timeout, &loop, [&] {
        const double position = player.Position();
        playing = player.current() && player.current()->path == path &&
                  player.State() == midnight::PlayerState::Playing && position > start + 0.05;
        if (playing)
            loop.quit();
    });
    QTimer::singleShot(3000, &loop, &QEventLoop::quit);
    poll.start();
    loop.exec();
    return playing;
}

int CheckHost(HWND hwnd, const QDir& data, Player& player)
{
    const auto* home = dynamic_cast<const HomeWindow*>(g_window.events);
    const auto* view = home ? &home->ViewForTest() : nullptr;
    const auto report = [](bool pass, const char* what) {
        std::printf("%s %s\n", pass ? "PASS" : "FAIL", what);
        return pass;
    };
    hwnd->grab();
    const auto violet = data.filePath("music/violet.wav").toStdWString();
    const auto green = data.filePath("music/green.wav").toStdWString();
    int mix = -1;
    if (view)
        for (int i = 0; i < int(view->library.lists.size()); ++i)
            if (view->library.lists[i].name == L"Evening Tones")
                mix = i;
    const bool loaded = report(view && mix >= 0 && view->LibraryListIndex() >= 0 &&
                               view->library.lists[mix].tracks.size() == 2 &&
                               view->library.lists[mix].tracks.front().path == violet, "library loaded");
    const bool opened = report(loaded && ClickControl(hwnd, view->PlaylistRowForTest(mix)) &&
                               view->page() == View::Page::Playlist, "playlist opens");
    bool found = false;
    if (loaded && ClickControl(hwnd, view->search_rect())) {
        const QString query = "Violet Water";
        QKeyEvent input(QEvent::KeyPress, 0, Qt::NoModifier, query);
        QApplication::sendEvent(hwnd, &input);
        hwnd->grab();
        const auto row = view->SongRowForTest(violet);
        found = view->page() == View::Page::Search && view->query() == L"Violet Water" && !IsRectEmpty(&row);
    }
    report(found, "search returns Violet Water");
    const bool played = report(found && ClickControl(hwnd, view->SongRowForTest(violet), true) &&
                               WaitForSong(player, violet), "song click starts Audio");
    // listen for a moment, as a person would, before skipping
    QEventLoop listen;
    QTimer::singleShot(1200, &listen, &QEventLoop::quit);
    listen.exec();
    const bool next = report(played && ClickControl(hwnd, view->next_rect()) &&
                             WaitForSong(player, green), "Next plays Glass Garden");
    const bool previous = report(next && ClickControl(hwnd, view->prev_rect()) &&
                                 WaitForSong(player, violet), "Previous plays Violet Water");
    // the two skips above each log a play; without the song's length nothing can be learned from it
    QFile log(data.filePath("plays.jsonl"));
    const QByteArray plays = log.open(QIODevice::ReadOnly) ? log.readAll() : QByteArray();
    const bool timed = report(previous && plays.count('\n') >= 2 && !plays.contains("\"duration\":0,"),
                              "plays are logged with the song's length");
    return loaded && opened && found && played && next && previous && timed ? 0 : 1;
}
}

int RunHost(bool test, bool silent)
{
    std::optional<QTemporaryDir> sample;
    QString path;
    if (test) {
        sample.emplace(QDir::temp().filePath("midnight-host-XXXXXX"));
        if (!sample->isValid()) {
            qCritical("Could not create a sample data directory");
            return 1;
        }
        path = sample->path();
    } else {
        path = qEnvironmentVariable("MIDNIGHT_DATA");
        if (path.isEmpty()) {
            const QString xdg = qEnvironmentVariable("XDG_DATA_HOME");
            path = xdg.isEmpty() ? QDir::home().filePath(".local/share/Midnight") : QDir(xdg).filePath("Midnight");
        }
    }
    const QDir dir(path);
    if (test ? !MakeSampleLibrary(dir) : !QDir().mkpath(dir.absolutePath())) {
        qCritical("Could not prepare Midnight's data directory");
        return 1;
    }
    qputenv("MIDNIGHT_DIR", dir.absolutePath().toUtf8());
    QLockFile lock(dir.filePath("midnight.lock"));
    lock.setStaleLockTime(0);
    if (!lock.tryLock(0)) {
        qCritical("Midnight's data directory is in use or could not be locked");
        return 1;
    }
    if (!PrepareData(dir, test)) {
        qCritical("Could not initialize Midnight's data files");
        return 1;
    }

    QApplication::setQuitOnLastWindowClosed(false);
    const WNDCLASSW windowClass{WindowProc, nullptr, nullptr, kWindowClass};
    RegisterClassW(&windowClass);
    Player player(dir.absolutePath().toStdWString());
    g_player = &player;
    HWND hwnd = CreateWindowExW(0, kWindowClass, L"Midnight", WS_OVERLAPPEDWINDOW,
                                CW_USEDEFAULT, CW_USEDEFAULT, 1180, 780, nullptr, nullptr, nullptr, nullptr);
    if (!hwnd)
        return 1;
    g_window.handle = hwnd;
    player.onEvent = [](midnight::PlayerEvent event, int param) { g_host.DispatchEvent(event, param); };
    if (!player.Open(hwnd, test || silent) || !StartMidnight(&g_host)) {
        qCritical("Could not initialize the Midnight host");
        DestroyWindow(hwnd);
        return 1;
    }
    g_started = true;
    OpenMidnight();
    if (!IsWindowVisible(hwnd)) {
        qCritical("Midnight's home window did not open");
        DestroyWindow(hwnd);
        return 1;
    }

    const int result = test ? CheckHost(hwnd, dir, player) : QApplication::exec();
    if (g_window.handle)
        DestroyWindow(g_window.handle);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    return result;
}
