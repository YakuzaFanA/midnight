// ReplayGain tags and the saved results of measured songs. No BASS calls here, so every platform can share it.
#pragma once
#include <charconv>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <string>

namespace loudness {

// What a file's tags say: the gain in dB towards -18 LUFS and the loudest sample (1.0 is full scale).
struct Tags {
    bool hasTrack = false, hasAlbum = false;
    double trackGain = 0, albumGain = 0, trackPeak = 0, albumPeak = 0;  // peak 0 when not given
    bool Any() const { return hasTrack || hasAlbum; }
    // The song's own values, or the album's when that is all the file has
    double Gain() const { return hasTrack ? trackGain : albumGain; }
    double Peak() const { return hasTrack ? trackPeak : albumPeak; }
};

inline std::string Lower(std::string text)
{
    for (char& c : text)
        if (c >= 'A' && c <= 'Z')
            c += 'a' - 'A';
    return text;
}

// "name=value", "name: value" or name and value run together; anything that is not a sane number is ignored.
inline void ReadEntry(Tags& tags, const std::string& entry)
{
    const std::string low = Lower(entry);
    auto number = [&low](const char* name, double& out, double least, double most) {
        size_t at = low.find(name);
        if (at == std::string::npos)
            return false;
        at = low.find_first_not_of("=: ", at + std::strlen(name));
        if (at == std::string::npos)
            return false;
        if (low[at] == '+')
            ++at;
        double value = 0;
        if (std::from_chars(low.data() + at, low.data() + low.size(), value).ec != std::errc() ||
            !(value >= least && value <= most))
            return false;
        out = value;
        return true;
    };
    double r128 = 0;
    if (number("replaygain_track_gain", tags.trackGain, -60, 30))
        tags.hasTrack = true;
    else if (number("replaygain_album_gain", tags.albumGain, -60, 30))
        tags.hasAlbum = true;
    else if (number("replaygain_track_peak", tags.trackPeak, 0, 16) || number("replaygain_album_peak", tags.albumPeak, 0, 16))
        return;
    // Opus: 1/256 dB towards -23 LUFS
    else if (number("r128_track_gain", r128, -32768, 32767)) {
        tags.trackGain = r128 / 256 + 5;
        tags.hasTrack = true;
    } else if (number("r128_album_gain", r128, -32768, 32767)) {
        tags.albumGain = r128 / 256 + 5;
        tags.hasAlbum = true;
    }
}

// Vorbis, APE and MP4 tags as BASS hands them over: strings one after another, ended by an empty one.
inline void ReadList(Tags& tags, const char* list)
{
    for (; list && *list; list += std::strlen(list) + 1)
        ReadEntry(tags, list);
}

// The TXXX frames of an ID3v2.3 or 2.4 tag (MP3).
inline void ReadId3v2(Tags& tags, const void* data)
{
    const auto* p = static_cast<const unsigned char*>(data);
    if (!p || std::memcmp(p, "ID3", 3) != 0 || (p[3] != 3 && p[3] != 4))
        return;
    auto syncsafe = [](const unsigned char* b) {
        return (uint32_t(b[0] & 127) << 21) | (uint32_t(b[1] & 127) << 14) | (uint32_t(b[2] & 127) << 7) | (b[3] & 127);
    };
    const uint32_t end = 10 + syncsafe(p + 6);
    for (uint32_t at = 10; at + 10 <= end && p[at];) {
        const unsigned char* b = p + at + 4;
        const uint32_t size = p[3] == 4 ? syncsafe(b)
                                        : (uint32_t(b[0]) << 24) | (uint32_t(b[1]) << 16) | (uint32_t(b[2]) << 8) | b[3];
        if (size > end - at - 10)
            return;  // damaged
        if (std::memcmp(p + at, "TXXX", 4) == 0 && size > 1) {
            std::string text;  // ASCII only, which also drops the zero bytes and marks of the UTF-16 forms
            for (uint32_t i = 1; i < size; ++i)
                if (const unsigned char c = p[at + 10 + i]; c > 0 && c < 128)
                    text += static_cast<char>(c);
            ReadEntry(tags, text);
        }
        at += 10 + size;
    }
}

// Songs already measured, one line each: path, size, time written, loudness, peak. A changed file is measured again.
class Cache {
public:
    void Open(const std::filesystem::path& file)
    {
        std::lock_guard lock(mutex_);
        file_ = file;
        entries_.clear();
        std::ifstream in(file_, std::ios::binary);
        for (std::string line; std::getline(in, line);) {
            const size_t second = line.rfind('\t'), first = second == std::string::npos || !second
                                                               ? std::string::npos : line.rfind('\t', second - 1);
            if (first == std::string::npos)
                continue;
            Entry e;
            const char* last = line.data() + line.size();
            if (std::from_chars(line.data() + first + 1, line.data() + second, e.loudness).ec == std::errc() &&
                std::from_chars(line.data() + second + 1, last, e.peak).ec == std::errc())
                entries_[line.substr(0, first)] = e;
        }
    }
    bool Find(const std::filesystem::path& song, double& loudness, double& peak) const
    {
        const std::string key = Key(song);
        std::lock_guard lock(mutex_);
        const auto found = entries_.find(key);
        if (key.empty() || found == entries_.end())
            return false;
        loudness = found->second.loudness;
        peak = found->second.peak;
        return true;
    }
    void Add(const std::filesystem::path& song, double loudness, double peak)
    {
        const std::string key = Key(song);
        std::lock_guard lock(mutex_);
        if (key.empty() || file_.empty())
            return;
        entries_[key] = {loudness, peak};
        char numbers[64];
        char* end = std::to_chars(numbers, numbers + 30, loudness).ptr;
        *end++ = '\t';
        end = std::to_chars(end, numbers + sizeof numbers, peak).ptr;
        std::ofstream(file_, std::ios::binary | std::ios::app) << key << '\t' << std::string(numbers, end) << '\n';
    }

private:
    struct Entry {
        double loudness = 0, peak = 0;
    };
    static std::string Key(const std::filesystem::path& song)
    {
        std::error_code error;
        const auto size = std::filesystem::file_size(song, error);
        if (error)
            return {};
        const auto written = std::filesystem::last_write_time(song, error);
        if (error)
            return {};
        return song.u8string() + '\t' + std::to_string(size) + '\t' + std::to_string(written.time_since_epoch().count());
    }
    mutable std::mutex mutex_;
    std::filesystem::path file_;
    std::map<std::string, Entry> entries_;
};

}  // namespace loudness
