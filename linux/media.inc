#include <QDBusAbstractAdaptor>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QUrl>

namespace media_controls {
constexpr auto path = "/org/mpris/MediaPlayer2";
constexpr auto service = "org.mpris.MediaPlayer2.midnight";

class Root : public QDBusAbstractAdaptor {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.mpris.MediaPlayer2")
    Q_PROPERTY(QString Identity READ identity CONSTANT)
    Q_PROPERTY(QString DesktopEntry READ desktop CONSTANT)
    Q_PROPERTY(bool CanRaise READ yes CONSTANT)
    Q_PROPERTY(bool CanQuit READ yes CONSTANT)
    Q_PROPERTY(bool HasTrackList READ no CONSTANT)
    Q_PROPERTY(QStringList SupportedUriSchemes READ empty CONSTANT)
    Q_PROPERTY(QStringList SupportedMimeTypes READ empty CONSTANT)
public:
    explicit Root(QObject* parent) : QDBusAbstractAdaptor(parent) {}
    QString identity() const { return "Midnight"; }
    QString desktop() const { return "midnight"; }
    bool yes() const { return true; }
    bool no() const { return false; }
    QStringList empty() const { return {}; }
public Q_SLOTS:
    void Raise() { OpenMidnight(); }
    void Quit() { PostMessageW(g_window.handle, WM_CLOSE, 0, 0); }
};

class Controls : public QDBusAbstractAdaptor {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.mpris.MediaPlayer2.Player")
    Q_PROPERTY(QString PlaybackStatus READ status)
    Q_PROPERTY(QVariantMap Metadata READ metadata)
    Q_PROPERTY(qlonglong Position READ position)
    Q_PROPERTY(bool CanControl READ yes CONSTANT)
    Q_PROPERTY(bool CanPlay READ yes CONSTANT)
    Q_PROPERTY(bool CanPause READ yes CONSTANT)
    Q_PROPERTY(bool CanGoNext READ yes CONSTANT)
    Q_PROPERTY(bool CanGoPrevious READ yes CONSTANT)
    Q_PROPERTY(bool CanSeek READ no CONSTANT)
    Q_PROPERTY(double Rate READ rate CONSTANT)
    Q_PROPERTY(double MinimumRate READ rate CONSTANT)
    Q_PROPERTY(double MaximumRate READ rate CONSTANT)
    Q_PROPERTY(double Volume READ volume WRITE setVolume)
public:
    explicit Controls(QObject* parent) : QDBusAbstractAdaptor(parent) {}
    bool yes() const { return true; }
    bool no() const { return false; }
    double rate() const { return 1; }
    double volume() const { return g_player->Volume(); }
    void setVolume(double v) { g_player->SetVolume(std::clamp(v, 0., 1.)); }
    qlonglong position() const { return qlonglong(g_player->Position() * 1000000); }
    QString status() const { return state; }
    QVariantMap metadata() const { return tags; }

    QString state = "Stopped";
    QVariantMap tags;
    std::wstring song;
    int number = 0;
public Q_SLOTS:
    void Play() { PostMessageW(g_window.handle, kMediaMessage, kPlay, 0); }
    void Pause() { PostMessageW(g_window.handle, kMediaMessage, kPause, 0); }
    void PlayPause() { PostMessageW(g_window.handle, kMediaMessage, 0, 0); }
    void Next() { PostMessageW(g_window.handle, kMediaMessage, kNext, 0); }
    void Previous() { PostMessageW(g_window.handle, kMediaMessage, kPrevious, 0); }
    void Stop() { g_player->Stop(); }
};

Controls* controls = nullptr;

void Update(const TrackItem& track, int playerState)
{
    if (!controls)
        return;
    auto& card = *controls;
    card.state = playerState == 2 ? "Playing" : playerState == 1 ? "Paused" : "Stopped";
    if (card.song != track.path) {
        card.song = track.path;
        ++card.number;
    }
    card.tags.clear();
    if (!track.path.empty()) {
        const QDBusObjectPath id(QString("/org/mpris/MediaPlayer2/track/%1").arg(card.number));
        card.tags["mpris:trackid"] = QVariant::fromValue(id);
        card.tags["mpris:length"] = qlonglong(track.duration) * 1000000;
        card.tags["xesam:title"] = QString::fromStdWString(track.title);
        card.tags["xesam:album"] = QString::fromStdWString(track.album);
        card.tags["xesam:artist"] = QStringList{QString::fromStdWString(track.artist)};
        if (!track.art.empty())
            card.tags["mpris:artUrl"] = QUrl::fromLocalFile(QString::fromStdWString(track.art)).toString();
    }
    auto changed = QDBusMessage::createSignal(path, "org.freedesktop.DBus.Properties", "PropertiesChanged");
    changed << QString("org.mpris.MediaPlayer2.Player")
            << QVariantMap{{"PlaybackStatus", card.state}, {"Metadata", card.tags}} << QStringList{};
    QDBusConnection::sessionBus().send(changed);
}
}

#include "media.moc"
