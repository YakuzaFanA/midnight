// Reading and saving Midnight's own files: playlists, likes, music folders and lyric timing
#include "ui_text.h"
#include "ui_view.h"

#include <cmath>
#include <fstream>
#include <iomanip>
#include <locale>
#include <set>
#include <sstream>

// The new file is on the disk before it takes the old one's place, so a power cut leaves one of the two whole.
bool AtomicWriteBytes(const std::wstring& path, const std::string& data)
{
    std::wstring tmp = path + L".tmp";
    HANDLE file = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return false;
    DWORD written = 0;
    bool ok = WriteFile(file, data.data(), (DWORD)data.size(), &written, nullptr) && written == data.size() && FlushFileBuffers(file);
    CloseHandle(file);
    if (!ok)
        return false;
    for (int retries = 0; !MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING); ++retries) {
        const DWORD error = GetLastError();
        if (retries == 20 || (error != ERROR_ACCESS_DENIED && error != ERROR_SHARING_VIOLATION))
            return false;
        Sleep(50);
    }
    return true;
}

bool AppendPlayLine(HANDLE file, const std::string& text, decltype(&WriteFile) write)
{
    DWORD written = 0;
    const BOOL ok = write(file, text.data(), (DWORD)text.size(), &written, nullptr);
    if (written != text.size()) {
        write(file, "\n", 1, &written, nullptr);
        return false;
    }
    return ok != FALSE;
}

namespace {

void AppendSerializedTracks(std::ostringstream& out, const std::vector<TrackItem>& tracks)
{
    for (const TrackItem& tr : tracks) {
        out << "T\t" << CleanField(tr.path) << "\t" << CleanField(tr.title) << "\t" << CleanField(tr.artist) << "\t"
            << CleanField(tr.genre) << "\t" << tr.bpm << "\t" << tr.duration << "\t" << CleanField(tr.art);
        if (!tr.album.empty())
            out << "\t" << CleanField(tr.album);
        out << "\n";
    }
}

void CollectAudioRecursive(const std::wstring& dir, std::vector<std::wstring>& out)
{
    std::wstring pattern = dir;
    if (!pattern.empty() && pattern.back() != L'\\' && pattern.back() != L'/')
        pattern += L'\\';
    std::wstring base = pattern;
    pattern += L'*';

    WIN32_FIND_DATAW fd{};
    HANDLE find = FindFirstFileW(pattern.c_str(), &fd);
    if (find == INVALID_HANDLE_VALUE)
        return;

    std::vector<std::wstring> files;
    std::vector<std::wstring> subdirs;
    do {
        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0)
            continue;
        std::wstring full = base + fd.cFileName;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
            subdirs.push_back(std::move(full));
        else if (IsSupportedAudioFile(full))
            files.push_back(std::move(full));
    } while (FindNextFileW(find, &fd));
    FindClose(find);

    auto ciLess = [](const std::wstring& a, const std::wstring& b) {
        return CompareStringOrdinal(a.c_str(), (int)a.size(), b.c_str(), (int)b.size(), TRUE) == CSTR_LESS_THAN;
    };
    std::sort(files.begin(), files.end(), ciLess);
    std::sort(subdirs.begin(), subdirs.end(), ciLess);
    for (auto& f : files)
        out.push_back(std::move(f));
    for (const auto& sub : subdirs)
        CollectAudioRecursive(sub, out);
}

}  // namespace

bool ParseHome(const std::string& utf8, Library& out)
{
    Library parsed;
    std::istringstream stream(utf8);
    std::string line;
    while (std::getline(stream, line)) {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        std::vector<std::wstring> f = Split(FromUtf8(line), L'\t');
        if (f[0] == L"P" && f.size() >= 3) {
            parsed.lists.push_back({f[1], f[2], {}, f.size() > 3 ? f[3] : L"", f.size() > 4 ? f[4] : L""});
        } else if (f[0] == L"T" && f.size() >= 7 && !parsed.lists.empty()) {
            parsed.lists.back().tracks.push_back(
                {f[1], f[2], f[3], f[4], f.size() > 7 ? f[7] : L"", ToInt(f[5]), ToInt(f[6]), f.size() > 8 ? f[8] : L""});
        }
    }
    out = std::move(parsed);
    return true;
}

bool LoadHomeFile(const std::wstring& path, Library& out)
{
    std::ifstream file(path, std::ios::binary);
    if (!file)
        return false;
    std::stringstream buffer;
    buffer << file.rdbuf();
    return ParseHome(buffer.str(), out);
}

std::map<std::wstring, std::wstring> LoadArtistMerges(const std::wstring& path)
{
    std::string bytes = ReadFileBytes(path);
    size_t start = 0;
    SkipUtf8Bom(bytes, start);
    std::istringstream stream(bytes.substr(start));
    std::map<std::wstring, std::wstring> merges;
    for (std::string line; std::getline(stream, line);) {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        if (line.find('\0') != std::string::npos)
            continue;
        std::wstring wide = FromUtf8(line);
        if (Utf8(wide) != line)
            continue;
        auto fields = Split(wide, L'\t');
        if (fields.size() == 2 && fields[0].find_first_not_of(L' ') != std::wstring::npos &&
            fields[1].find_first_not_of(L' ') != std::wstring::npos)
            merges.emplace(std::move(fields[0]), std::move(fields[1]));
    }
    return merges;
}

std::string SerializeUserPlaylists(const Library& library)
{
    std::ostringstream out;
    for (const PlaylistItem& list : library.lists) {
        if (list.kind != L"user")
            continue;
        out << "P\t" << CleanField(list.name) << "\tuser";
        if (!list.subtitle.empty() || !list.cover.empty()) {
            out << "\t" << CleanField(list.subtitle);
            if (!list.cover.empty())
                out << "\t" << CleanField(list.cover);
        }
        out << "\n";
        AppendSerializedTracks(out, list.tracks);
    }
    return out.str();
}

bool SaveUserPlaylistsFile(const std::wstring& path, const Library& library)
{
    return AtomicWriteBytes(path, SerializeUserPlaylists(library));
}

bool SaveAddedSongsFile(const std::wstring& path, const std::vector<TrackItem>& tracks)
{
    std::ostringstream out;
    out << "P\tYour songs\tlibrary\n";
    AppendSerializedTracks(out, tracks);
    return AtomicWriteBytes(path, out.str());
}

bool LoadAddedSongsFile(const std::wstring& path, std::vector<TrackItem>& out)
{
    out.clear();
    Library lib;
    if (!LoadHomeFile(path, lib))
        return false;
    for (auto& list : lib.lists) {
        for (auto& tr : list.tracks)
            out.push_back(std::move(tr));
    }
    return true;
}

bool IsSupportedAudioFile(const std::wstring& path)
{
    size_t slash = path.find_last_of(L"\\/");
    size_t dot = path.find_last_of(L'.');
    if (dot == std::wstring::npos || (slash != std::wstring::npos && dot < slash))
        return false;
    std::wstring ext = Lower(path.substr(dot));
    static const wchar_t* const kAudioExts[] = {
        L".mp3", L".flac", L".m4a", L".wav", L".ogg", L".opus", L".aac", L".wma", L".alac", L".aiff", L".ape", L".wv",
    };
    for (const wchar_t* ok : kAudioExts)
        if (ext == ok)
            return true;
    return false;
}

std::wstring MusicPathKey(const std::wstring& path)
{
    if (path.empty())
        return {};
    std::wstring full = path;
    std::replace(full.begin(), full.end(), L'/', L'\\');
    DWORD length = GetFullPathNameW(full.c_str(), 0, nullptr, nullptr);
    if (length) {
        std::wstring absolute(length, L'\0');
        DWORD written = GetFullPathNameW(full.c_str(), length, absolute.data(), nullptr);
        if (written && written < length) {
            absolute.resize(written);
            full = std::move(absolute);
        }
    }
    while (full.size() > 3 && full.back() == L'\\')
        full.pop_back();
    return Lower(full);
}

std::vector<std::wstring> CollectAudioFilesFromPaths(const std::vector<std::wstring>& paths)
{
    std::vector<std::wstring> raw;
    std::set<std::wstring> inputs;
    for (const std::wstring& p : paths) {
        if (p.empty() || !inputs.insert(MusicPathKey(p)).second)
            continue;
        DWORD attr = GetFileAttributesW(p.c_str());
        if (attr == INVALID_FILE_ATTRIBUTES)
            continue;
        if (attr & FILE_ATTRIBUTE_DIRECTORY)
            CollectAudioRecursive(p, raw);
        else if (IsSupportedAudioFile(p))
            raw.push_back(p);
    }
    std::vector<std::wstring> unique;
    std::set<std::wstring> seen;
    for (auto& p : raw)
        if (seen.insert(MusicPathKey(p)).second)
            unique.push_back(std::move(p));
    return unique;
}

TrackItem TrackFromPath(const std::wstring& path)
{
    TrackItem tr;
    tr.path = path;
    std::wstring name = FileNameOf(path);
    size_t dot = name.find_last_of(L'.');
    tr.title = (dot != std::wstring::npos && dot > 0) ? name.substr(0, dot) : name;
    return tr;
}

bool ParseLikes(const std::string& utf8, std::vector<std::wstring>& out)
{
    std::vector<std::wstring> parsed;
    std::istringstream stream(utf8);
    std::string line;
    while (std::getline(stream, line)) {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        if (line.empty())
            continue;
        std::wstring path = FromUtf8(line);
        if (!path.empty() && std::find(parsed.begin(), parsed.end(), path) == parsed.end())
            parsed.push_back(std::move(path));
    }
    out = std::move(parsed);
    return true;
}

bool LoadLikesFile(const std::wstring& path, std::vector<std::wstring>& out)
{
    std::ifstream file(path, std::ios::binary);
    if (!file)
        return false;
    std::stringstream buffer;
    buffer << file.rdbuf();
    return ParseLikes(buffer.str(), out);
}

std::string SerializeLikes(const std::vector<std::wstring>& likes)
{
    std::ostringstream out;
    for (const std::wstring& path : likes) {
        std::wstring clean = path;
        clean.erase(std::remove_if(clean.begin(), clean.end(), [](wchar_t c) { return c == L'\r' || c == L'\n'; }), clean.end());
        if (!clean.empty())
            out << Utf8(clean) << "\n";
    }
    return out.str();
}

bool SaveLikesFile(const std::wstring& path, const std::vector<std::wstring>& likes)
{
    return AtomicWriteBytes(path, SerializeLikes(likes));
}

std::string FormatLikeEvent(const std::wstring& songPath, int rating, long long at)
{
    std::ostringstream line;
    line << "{\"path\":" << JsonString(songPath) << ",\"rating\":" << rating << ",\"at\":" << at << "}\n";
    return line.str();
}

bool AppendLikeEventFile(const std::wstring& jsonlPath, const std::wstring& songPath, int rating, long long at)
{
    std::string line = FormatLikeEvent(songPath, rating, at);
    std::ofstream file(jsonlPath, std::ios::app | std::ios::binary);
    if (!file)
        return false;
    file.write(line.data(), (std::streamsize)line.size());
    file.flush();
    return (bool)file;
}

std::string FormatOpenedEvent(const std::wstring& day, const std::wstring& name, const std::wstring& subtitle)
{
    std::ostringstream line;
    line << "{\"day\":" << JsonString(day) << ",\"name\":" << JsonString(name) << ",\"subtitle\":" << JsonString(subtitle) << "}\n";
    return line.str();
}

bool AppendOpenedEventFile(const std::wstring& jsonlPath, const std::wstring& day, const std::wstring& name, const std::wstring& subtitle)
{
    std::string line = FormatOpenedEvent(day, name, subtitle);
    std::ofstream file(jsonlPath, std::ios::app | std::ios::binary);
    if (!file)
        return false;
    file.write(line.data(), (std::streamsize)line.size());
    file.flush();
    return (bool)file;
}

bool ParseMusicDirs(const std::string& utf8, std::vector<std::wstring>& out)
{
    std::vector<std::wstring> parsed;
    std::set<std::wstring> seen;
    std::istringstream stream(utf8);
    std::string line;
    while (std::getline(stream, line)) {
        std::wstring wide = FromUtf8(line);
        size_t start = wide.find_first_not_of(L" \t\r\n");
        if (start == std::wstring::npos)
            continue;
        size_t end = wide.find_last_not_of(L" \t\r\n");
        wide = wide.substr(start, end - start + 1);
        if (wide.empty() || wide[0] == L'#')
            continue;
        if (seen.insert(MusicPathKey(wide)).second)
            parsed.push_back(std::move(wide));
    }
    out = std::move(parsed);
    return true;
}

bool LoadMusicDirsFile(const std::wstring& path, std::vector<std::wstring>& out)
{
    std::ifstream file(path, std::ios::binary);
    if (!file)
        return false;
    std::stringstream buffer;
    buffer << file.rdbuf();
    return ParseMusicDirs(buffer.str(), out);
}

std::string SerializeMusicDirs(const std::vector<std::wstring>& dirs)
{
    std::ostringstream out;
    out << "# One music folder per line. The engine adds every song it finds in them.\n";
    for (const std::wstring& dir : dirs) {
        std::string utf8 = Utf8(dir);
        utf8.erase(std::remove_if(utf8.begin(), utf8.end(), [](char c) { return c == '\r' || c == '\n'; }), utf8.end());
        if (!utf8.empty())
            out << utf8 << "\n";
    }
    return out.str();
}

bool SaveMusicDirsFile(const std::wstring& path, const std::vector<std::wstring>& dirs)
{
    return AtomicWriteBytes(path, SerializeMusicDirs(dirs));
}

std::wstring FormatLyricOffset(double seconds)
{
    if (!std::isfinite(seconds) || std::fabs(seconds) < 1e-4)
        return {};
    long long tenths = std::llround(seconds * 10.0);
    if (tenths == 0)
        return {};
    wchar_t sign = tenths > 0 ? L'+' : L'-';
    long long absT = tenths > 0 ? tenths : -tenths;
    return std::wstring(1, sign) + std::to_wstring(absT / 10) + L"." + std::to_wstring(absT % 10) + L" s";
}

bool ParseLyricsOffsets(const std::string& utf8, std::vector<std::pair<std::wstring, double>>& out)
{
    std::vector<std::pair<std::wstring, double>> parsed;
    size_t startPos = 0;
    SkipUtf8Bom(utf8, startPos);
    std::istringstream stream(startPos ? utf8.substr(startPos) : utf8);
    std::string line;
    while (std::getline(stream, line)) {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        size_t tab = line.find('\t');
        if (tab == std::string::npos)
            continue;
        std::wstring songPath = FromUtf8(line.substr(0, tab));
        if (songPath.empty())
            continue;
        std::string valStr = line.substr(tab + 1);
        size_t vs = valStr.find_first_not_of(" \t");
        if (vs == std::string::npos)
            continue;
        size_t ve = valStr.find_last_not_of(" \t");
        valStr = valStr.substr(vs, ve - vs + 1);
        std::istringstream numStream(valStr);
        numStream.imbue(std::locale::classic());
        double seconds = 0.0;
        char trailing = '\0';
        if (!(numStream >> seconds) || (numStream >> trailing) || !std::isfinite(seconds))
            continue;
        double rounded = RoundLyricOffset(seconds);
        auto it = std::find_if(parsed.begin(), parsed.end(), [&](const auto& entry) {
            return EqualsPathIgnoreCase(entry.first, songPath);
        });
        if (rounded == 0.0) {
            if (it != parsed.end())
                parsed.erase(it);
        } else if (it != parsed.end()) {
            it->first = std::move(songPath);
            it->second = rounded;
        } else {
            parsed.emplace_back(std::move(songPath), rounded);
        }
    }
    out = std::move(parsed);
    return true;
}

bool LoadLyricsOffsetsFile(const std::wstring& path, std::vector<std::pair<std::wstring, double>>& out)
{
    std::ifstream file(path, std::ios::binary);
    if (!file)
        return false;
    std::stringstream buffer;
    buffer << file.rdbuf();
    return ParseLyricsOffsets(buffer.str(), out);
}

std::string SerializeLyricsOffsets(const std::vector<std::pair<std::wstring, double>>& offsets)
{
    std::ostringstream out;
    for (const auto& entry : offsets) {
        std::string pathUtf8 = CleanField(entry.first);
        double rounded = RoundLyricOffset(entry.second);
        if (pathUtf8.empty() || rounded == 0.0)
            continue;
        std::ostringstream num;
        num.imbue(std::locale::classic());
        num << std::fixed << std::setprecision(3) << rounded;
        std::string val = num.str();
        while (val.size() > 2 && val.back() == '0' && val[val.size() - 2] != '.')
            val.pop_back();
        out << pathUtf8 << "\t" << val << "\n";
    }
    return out.str();
}

bool SaveLyricsOffsetsFile(const std::wstring& path, const std::vector<std::pair<std::wstring, double>>& offsets)
{
    return AtomicWriteBytes(path, SerializeLyricsOffsets(offsets));
}


// The value after "key": in a flat one-line JSON reply, or npos
static size_t JsonValueAt(const std::string& json, const char* key)
{
    const std::string needle = std::string("\"") + key + "\"";
    size_t at = 0;
    while ((at = json.find(needle, at)) != std::string::npos) {
        size_t i = at + needle.size();
        at = i;
        while (i < json.size() && json[i] == ' ')
            ++i;
        if (i < json.size() && json[i] == ':') {
            ++i;
            while (i < json.size() && json[i] == ' ')
                ++i;
            return i;
        }
    }
    return std::string::npos;
}

std::wstring JsonStringField(const std::string& json, const char* key)
{
    size_t i = JsonValueAt(json, key);
    if (i == std::string::npos || i >= json.size() || json[i] != '"')
        return {};
    std::wstring out;
    std::string raw;  // plain bytes wait here until an escape needs them converted first
    auto flush = [&] {
        out += FromUtf8(raw);
        raw.clear();
    };
    for (++i; i < json.size(); ++i) {
        char c = json[i];
        if (c == '"') {
            flush();
            return out;
        }
        if (c != '\\') {
            raw.push_back(c);
            continue;
        }
        if (++i >= json.size())
            break;
        const char e = json[i];
        if (e == 'u') {
            if (i + 4 >= json.size())
                break;
            unsigned code = 0;
            for (int k = 1; k <= 4; ++k) {
                const char h = json[i + k];
                code = code * 16 + (h >= '0' && h <= '9' ? h - '0' : (h | 32) >= 'a' && (h | 32) <= 'f' ? (h | 32) - 'a' + 10 : 0);
            }
            flush();
            out.push_back((wchar_t)code);
            i += 4;
        } else {
            raw.push_back(e == 'n' ? '\n' : e == 't' ? '\t' : e == 'r' ? '\r' : e);
        }
    }
    return {};  // the string never ended
}

bool JsonBoolField(const std::string& json, const char* key, bool& out)
{
    const size_t i = JsonValueAt(json, key);
    if (i == std::string::npos)
        return false;
    if (json.compare(i, 4, "true") == 0)
        out = true;
    else if (json.compare(i, 5, "false") == 0)
        out = false;
    else
        return false;
    return true;
}

bool ParseScrobbleStatus(const std::string& json, ScrobbleState& out)
{
    bool connected = false, on = false;
    if (!JsonBoolField(json, "connected", connected) || !JsonBoolField(json, "enabled", on))
        return false;
    out.connected = connected;
    out.on = on;
    out.user = JsonStringField(json, "user");
    out.error = JsonStringField(json, "last_error");
    return true;
}

bool SetFlagFile(const std::wstring& path, bool present)
{
    if (path.empty())
        return false;
    if (present) {
        HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE)
            return false;
        CloseHandle(file);
        return true;
    }
    return DeleteFileW(path.c_str()) || GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES;  // gone either way
}

std::wstring SecondsText(double seconds)
{
    // Whole milliseconds, written without the locale: 90.8 s must not become 90, or "90,800" on a comma locale
    const long long ms = std::isfinite(seconds) && seconds > 0 ? std::llround(seconds * 1000.0) : 0;
    wchar_t fraction[4] = {wchar_t(L'0' + ms % 1000 / 100), wchar_t(L'0' + ms % 100 / 10), wchar_t(L'0' + ms % 10), 0};
    return std::to_wstring(ms / 1000) + L"." + fraction;
}
