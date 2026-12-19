#include "library.h"
#include "ui_text.h"
#include "ui_view.h"

#include <QColor>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QtEndian>
#include <iterator>
#include <numbers>
#include <unordered_map>

static std::wstring DataPath(const QDir& data, const std::wstring& path)
{
    if (path.empty())
        return {};
    return QDir::cleanPath(data.absoluteFilePath(QString::fromStdWString(path))).toStdWString();
}

static void ResolvePaths(TrackItem& track, const QDir& data)
{
    track.path = DataPath(data, track.path);
    track.art = DataPath(data, track.art);
}

void LoadLibrary(View& view, const QDir& data)
{
    Library home, user;
    LoadHomeFile(DataPath(data, L"home.tsv"), home);
    LoadHomeFile(DataPath(data, L"user_playlists.tsv"), user);
    std::erase_if(home.lists, [](const PlaylistItem& list) { return list.kind == L"dj"; });
    std::unordered_map<std::wstring, const TrackItem*> known;
    for (auto& list : home.lists) {
        list.cover = DataPath(data, list.cover);
        for (auto& track : list.tracks) {
            ResolvePaths(track, data);
            if (!track.path.empty())
                known.emplace(track.path, &track);
        }
    }
    const auto enrich = [&](TrackItem& track) {
        ResolvePaths(track, data);
        auto found = known.find(track.path);
        if (found != known.end())
            track = *found->second;
    };
    for (auto& list : user.lists) {
        list.kind = L"user";
        list.cover = DataPath(data, list.cover);
        for (auto& track : list.tracks)
            enrich(track);
    }

    std::vector<TrackItem> local;
    LoadAddedSongsFile(DataPath(data, L"added_songs.tsv"), local);
    for (auto& track : local)
        enrich(track);
    for (const auto& list : user.lists)
        for (const auto& track : list.tracks)
            if (!track.path.empty())
                known.emplace(track.path, &track);
    SettingsState settings = view.settings();
    settings.dj = false;
    settings.animations = false;
    LoadMusicDirsFile(DataPath(data, L"music_dirs.txt"), settings.musicDirs);
    for (auto& folder : settings.musicDirs)
        folder = DataPath(data, folder);
    for (const auto& path : CollectAudioFilesFromPaths(settings.musicDirs)) {
        auto found = known.find(path);
        local.push_back(found != known.end() ? *found->second : TrackFromPath(path));
    }

    auto browse = std::find_if(home.lists.begin(), home.lists.end(),
                               [](const PlaylistItem& list) { return list.kind == L"browse"; });
    home.lists.insert(browse, std::make_move_iterator(user.lists.begin()), std::make_move_iterator(user.lists.end()));
    view.SetLibrary(std::move(home));
    if (!local.empty())
        view.AddTracksToPlaylist(view.EnsureLibraryList(), local);
    std::vector<std::wstring> likes;
    LoadLikesFile(DataPath(data, L"likes.txt"), likes);
    for (auto& path : likes)
        path = DataPath(data, path);
    view.SetArtistInfoPath(DataPath(data, L"artists.tsv"));
    view.SetLikes(std::move(likes));
    view.SetSettings(settings);
}

bool WriteTone(const QString& path, int seconds, double frequency)
{
    const int rate = 44100, n = rate * seconds;
    QByteArray pcm(n * 2, 0);
    for (int i = 0; i < n; ++i) {
        const qint16 sample = qint16(8000 * std::sin(2 * std::numbers::pi * frequency * i / rate));
        qToLittleEndian(sample, pcm.data() + 2 * i);
    }
    const auto le = [](quint32 v, int bytes) {
        QByteArray b;
        for (int i = 0; i < bytes; ++i)
            b.append(char((v >> (8 * i)) & 0xff));
        return b;
    };
    const QByteArray wav = "RIFF" + le(36 + pcm.size(), 4) + "WAVEfmt " + le(16, 4) + le(1, 2) + le(1, 2) +
                           le(rate, 4) + le(rate * 2, 4) + le(2, 2) + le(16, 2) + "data" + le(pcm.size(), 4) + pcm;
    QFile file(path);
    return file.open(QIODevice::WriteOnly | QIODevice::NewOnly) && file.write(wav) == wav.size() && file.flush();
}

bool MakeSampleLibrary(const QDir& data)
{
    if (!QDir().mkpath(data.absolutePath()) ||
        !data.entryList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot).isEmpty() ||
        !data.mkdir("music") || !data.mkdir("art"))
        return false;

    QImage cover(128, 128, QImage::Format_RGB32);
    cover.fill(QColor(90, 67, 142));
    if (!cover.save(data.filePath("art/violet.png")) || !WriteTone(data.filePath("music/violet.wav"), 8, 330))
        return false;
    cover.fill(QColor(45, 119, 108));
    if (!cover.save(data.filePath("art/green.png")) || !WriteTone(data.filePath("music/green.wav"), 10, 440) ||
        !WriteTone(data.filePath("music/Tiny Signal.wav"), 6, 550))
        return false;

    const std::string violet = "T\tmusic/violet.wav\tViolet Water\tPaper Observatory\tAmbient\t0\t8\tart/violet.png\tGlass Harbor\n";
    const std::string green = "T\tmusic/green.wav\tGlass Garden\tPaper Observatory\tAmbient\t0\t10\tart/green.png\tGlass Harbor\n";
    const std::string home = "P\tGlass Harbor Mix\tdaily\n" + violet + green +
                             "P\tRecently played\trecent\n" + violet + "P\tYour songs\tlibrary\n" + violet + green;
    Library user;
    user.lists.push_back({L"Evening Tones", L"user", {TrackFromPath(L"music/violet.wav"), TrackFromPath(L"music/green.wav")},
                          L"", L"art/green.png"});
    return AtomicWriteBytes(DataPath(data, L"home.tsv"), home) &&
           SaveUserPlaylistsFile(DataPath(data, L"user_playlists.tsv"), user) &&
           SaveMusicDirsFile(DataPath(data, L"music_dirs.txt"), {DataPath(data, L"music")}) &&
           SaveLikesFile(DataPath(data, L"likes.txt"), {L"music/violet.wav"});
}
