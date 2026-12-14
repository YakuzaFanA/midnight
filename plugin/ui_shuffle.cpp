#include "ui_internal.h"
#include "album_names.h"

#include <set>

using namespace ui_detail;

namespace {

bool ContainsTokenCI(const std::wstring& lowerHay, const wchar_t* needle)
{
    return lowerHay.find(needle) != std::wstring::npos;
}

bool EndsWithStr(const std::wstring& s, const wchar_t* suffix)
{
    size_t len = wcslen(suffix);
    return s.size() >= len && s.compare(s.size() - len, len, suffix) == 0;
}

std::vector<std::wstring> SplitGenresLower(const std::wstring& raw)
{
    std::vector<std::wstring> out;
    std::wstring cur;
    auto flush = [&]() {
        std::wstring t = TrimWideWs(Lower(cur));
        if (!t.empty() && std::find(out.begin(), out.end(), t) == out.end())
            out.push_back(std::move(t));
        cur.clear();
    };
    for (wchar_t c : raw) {
        if (c == L',' || c == L';' || c == L'/' || c == L'|')
            flush();
        else
            cur.push_back(c);
    }
    flush();
    return out;
}

struct MoodProfile {
    const wchar_t* label;
    const wchar_t* genres[22];
    const wchar_t* exclude[5];
};

const MoodProfile kMoodProfiles[] = {
    {L"calm",
     {L"ambient", L"acoustic", L"classical", L"jazz", L"lofi", L"lo-fi", L"chill", L"folk", L"piano", L"instrumental",
      L"soundtrack", L"new age", nullptr},
     {nullptr}},
    {L"energetic",
     {L"rock", L"metal", L"punk", L"edm", L"dance", L"electronic", L"house", L"techno", L"hip-hop", L"hip hop",
      L"rap", L"trance", L"j-rock", L"k-pop", L"anime", nullptr},
     {L"post-rock", L"soft rock", nullptr}},
    {L"focus",
     {L"ambient", L"instrumental", L"classical", L"lofi", L"lo-fi", L"electronic", L"post-rock", L"video game music",
      L"soundtrack", L"jazz fusion", nullptr},
     {nullptr}},
    {L"late night",
     {L"r&b", L"rnb", L"soul", L"synthwave", L"trip-hop", L"downtempo", L"jazz", L"city pop", L"jazz fusion",
      L"boogie", L"smooth jazz", L"neo soul", nullptr},
     {nullptr}},
    {L"romance",
     {L"romance", L"romantic", L"r&b", L"rnb", L"soul", L"neo-soul", L"neo soul", L"bossa nova", L"bolero",
      L"slow jam", L"quiet storm", L"smooth jazz", L"city pop", nullptr},
     {L"rap", L"hip hop", L"hip-hop", L"funk", nullptr}},
    {L"love songs",
     {L"love", L"love song", L"love songs", L"ballad", L"soft rock", L"r&b", L"rnb", L"soul", L"motown", L"doo-wop",
      L"adult contemporary", L"acoustic", L"city pop", L"j-pop", nullptr},
     {L"rap", L"hip hop", L"hip-hop", L"funk", nullptr}},
    {L"bedroom pop",
     {L"bedroom pop", L"dream pop", L"indie pop", L"lo-fi", L"lofi", L"chillwave", L"shoegaze", L"synth-pop",
      L"synth pop", L"indie", L"alternative", nullptr},
     {nullptr}},
    {L"heartbreak",
     {L"heartbreak", L"sad", L"emo", L"blues", L"ballad", L"slowcore", nullptr},
     {nullptr}},
    {L"chill pop",
     {L"chill pop", L"chill", L"soft pop", L"indie pop", L"synth-pop", L"synth pop", L"alt-pop", L"alt pop",
      L"electropop", L"pop", L"city pop", L"j-pop", L"k-pop", L"anime", L"asian music", nullptr},
     {L"dance pop", L"hyperpop", L"pop punk", L"power pop", nullptr}},
    {L"feel good",
     {L"feel good", L"funk", L"disco", L"nu-disco", L"nu disco", L"motown", L"reggae", L"ska", L"afrobeat",
      L"dance pop", L"indie pop", L"pop", L"soul", L"city pop", L"boogie", L"j-pop", L"k-pop", L"jazz fusion",
      nullptr},
     {nullptr}},
    {L"workout",
     {L"workout", L"gym", L"fitness", L"edm", L"dance", L"electronic", L"house", L"techno", L"trance", L"trap",
      L"dubstep", L"drum and bass", L"dnb", L"hip-hop", L"hip hop", L"rap", L"hard rock", L"metal", L"punk",
      L"j-rock", L"k-pop", nullptr},
     {L"post-rock", L"soft rock", nullptr}},
    {L"rainy day",
     {L"rainy", L"rainy day", L"ambient", L"acoustic", L"folk", L"indie folk", L"jazz", L"piano", L"chamber pop",
      L"singer-songwriter", L"trip-hop", L"downtempo", L"slowcore", L"city pop", nullptr},
     {nullptr}},
    {L"road trip",
     {L"road trip", L"classic rock", L"heartland rock", L"southern rock", L"folk rock", L"indie rock", L"alt-rock",
      L"alternative", L"americana", L"country rock", L"pop rock", L"synthwave", L"rock", L"city pop", L"jazz fusion",
      L"boogie", L"alternative rock", L"album rock", L"country", nullptr},
     {L"post-rock", L"death metal", L"black metal", nullptr}},
};

bool WordContained(const std::wstring& hay, const wchar_t* word)
{
    size_t wlen = wcslen(word);
    size_t pos = 0;
    auto isAlnumW = [](wchar_t c) { return iswalnum(c) != 0; };
    while ((pos = hay.find(word, pos)) != std::wstring::npos) {
        bool leftOk = (pos == 0 || !isAlnumW(hay[pos - 1]));
        bool rightOk = (pos + wlen >= hay.size() || !isAlnumW(hay[pos + wlen]));
        if (leftOk && rightOk)
            return true;
        pos += 1;
    }
    return false;
}

void CollectMoodsForGenre(const std::wstring& genreLower, std::set<int>& outMoods)
{
    if (genreLower.empty())
        return;
    for (int i = 0; i < (int)(sizeof(kMoodProfiles) / sizeof(kMoodProfiles[0])); ++i) {
        bool excluded = false;
        for (int e = 0; kMoodProfiles[i].exclude[e] != nullptr; ++e) {
            if (WordContained(genreLower, kMoodProfiles[i].exclude[e])) {
                excluded = true;
                break;
            }
        }
        if (excluded)
            continue;
        for (int g = 0; kMoodProfiles[i].genres[g] != nullptr; ++g) {
            if (WordContained(genreLower, kMoodProfiles[i].genres[g])) {
                outMoods.insert(i);
                break;
            }
        }
    }
}

bool IsWellPlayedPlaylist(const PlaylistItem& pl)
{
    std::wstring n = Lower(pl.name);
    std::wstring s = Lower(pl.subtitle);
    auto hasCue = [](const std::wstring& txt) {
        return ContainsTokenCI(txt, L"on repeat") || ContainsTokenCI(txt, L"most played") ||
               ContainsTokenCI(txt, L"heavy rotation") || ContainsTokenCI(txt, L"top songs") ||
               ContainsTokenCI(txt, L"favorites");
    };
    return hasCue(n) || hasCue(s);
}

}  // namespace

bool IsExcludedFromSmartShuffle(const TrackItem& track)
{
    static const wchar_t* kGameGenres[] = {
        L"areas & towns", L"dungeons", L"cutscenes", L"bosses", L"jingles & fanfares",
    };
    for (const std::wstring& g : SplitGenresLower(track.genre)) {
        for (const wchar_t* gg : kGameGenres) {
            if (g == gg)
                return true;
        }
    }
    size_t slash = track.path.find_last_of(L"\\/");
    if (slash != std::wstring::npos) {
        std::wstring dir = Lower(track.path.substr(0, slash));
        if (ContainsTokenCI(dir, L"ocarina of time") || ContainsTokenCI(dir, L"in-game sequences") ||
            ContainsTokenCI(dir, L"(game rips)") || ContainsTokenCI(dir, L"(game rip)") ||
            ContainsTokenCI(dir, L"(rips)") || ContainsTokenCI(dir, L"(rip)"))
            return true;
    }
    auto checkStemString = [](std::wstring s) {
        s = TrimWideWs(Lower(s));
        if (s.empty())
            return false;
        if (ContainsTokenCI(s, L"_model_"))
            return true;
        static const wchar_t* kStemSuffixes[] = {
            L"_(vocals)", L"_(instrumental)", L"_(no vocals)", L"(drums)", L"(bass)", L"(other)", L"(no vocals)",
        };
        for (const wchar_t* suf : kStemSuffixes) {
            if (EndsWithStr(s, suf))
                return true;
        }
        return false;
    };
    std::wstring fname = FileNameOf(track.path);
    size_t dot = fname.find_last_of(L'.');
    std::wstring stem = (dot != std::wstring::npos) ? fname.substr(0, dot) : fname;
    return checkStemString(stem) || checkStemString(track.title);
}

std::vector<TrackItem> ComputeSmartShufflePicks(const Library& library, const std::vector<std::wstring>& likes,
                                                const PlaylistItem& sourceList, int maxPicks)
{
    if (maxPicks <= 0 || sourceList.kind == L"dj")
        return {};

    std::set<std::wstring> inList;
    std::set<std::wstring> sourceArtists;
    std::set<std::wstring> sourceGenres;
    std::set<int> sourceMoods;

    auto absorbLabelMoods = [&](const std::wstring& txt) {
        std::wstring low = Lower(txt);
        for (int i = 0; i < (int)(sizeof(kMoodProfiles) / sizeof(kMoodProfiles[0])); ++i) {
            if (ContainsTokenCI(low, kMoodProfiles[i].label))
                sourceMoods.insert(i);
        }
        CollectMoodsForGenre(low, sourceMoods);
    };
    absorbLabelMoods(sourceList.subtitle);
    if (sourceList.kind != L"user")
        absorbLabelMoods(sourceList.name);

    for (const TrackItem& tr : sourceList.tracks) {
        if (!tr.path.empty())
            inList.insert(Lower(tr.path));
        std::wstring a = NormArtistKey(tr.artist);
        if (!a.empty())
            sourceArtists.insert(std::move(a));
        for (const std::wstring& g : SplitGenresLower(tr.genre)) {
            sourceGenres.insert(g);
            CollectMoodsForGenre(g, sourceMoods);
        }
    }

    std::set<std::wstring> likedSet;
    for (const std::wstring& lp : likes) {
        if (!lp.empty())
            likedSet.insert(Lower(lp));
    }

    std::set<std::wstring> wellPlayedSet;
    std::map<std::wstring, int> listAppearances;
    std::map<std::wstring, TrackItem> pool;

    auto collectFromPlaylist = [&](const PlaylistItem& pl) {
        bool wellPlayed = IsWellPlayedPlaylist(pl);
        for (const TrackItem& tr : pl.tracks) {
            if (tr.path.empty())
                continue;
            std::wstring key = Lower(tr.path);
            if (wellPlayed)
                wellPlayedSet.insert(key);
            if (pl.kind != L"library" && pl.kind != L"dj" && pl.kind != L"frequent")
                ++listAppearances[key];
            if (inList.count(key) || IsExcludedFromSmartShuffle(tr))
                continue;
            auto it = pool.find(key);
            if (it == pool.end()) {
                pool.emplace(key, tr);
            } else {
                if (it->second.genre.empty() && !tr.genre.empty())
                    it->second.genre = tr.genre;
                if (it->second.artist.empty() && !tr.artist.empty())
                    it->second.artist = tr.artist;
                if (it->second.art.empty() && !tr.art.empty())
                    it->second.art = tr.art;
            }
        }
    };

    for (const PlaylistItem& pl : library.lists) {
        if (pl.kind == L"library")
            collectFromPlaylist(pl);
    }
    for (const PlaylistItem& pl : library.lists) {
        if (pl.kind != L"library" && pl.kind != L"dj" && pl.kind != L"frequent")
            collectFromPlaylist(pl);
    }

    struct ScoredCandidate {
        TrackItem track;
        std::wstring artistKey;
        double score = 0.0;
    };
    std::vector<ScoredCandidate> scored;
    scored.reserve(pool.size());

    for (const auto& kv : pool) {
        const std::wstring& key = kv.first;
        const TrackItem& tr = kv.second;
        std::wstring aKey = NormArtistKey(tr.artist);
        bool artistMatch = !aKey.empty() && sourceArtists.count(aKey) > 0;

        std::set<int> trackMoods;
        int genreOverlap = 0;
        for (const std::wstring& g : SplitGenresLower(tr.genre)) {
            if (sourceGenres.count(g) > 0)
                ++genreOverlap;
            CollectMoodsForGenre(g, trackMoods);
        }
        bool moodMatch = false;
        for (int m : trackMoods) {
            if (sourceMoods.count(m) > 0) {
                moodMatch = true;
                break;
            }
        }
        if (!artistMatch && genreOverlap == 0 && !moodMatch)
            continue;

        bool liked = likedSet.count(key) > 0;
        bool wellPlayed = wellPlayedSet.count(key) > 0;
        int apps = listAppearances.count(key) ? listAppearances[key] : 0;

        double sc = (liked ? 100.0 : 0.0) + (wellPlayed ? 40.0 : 0.0) + (artistMatch ? 12.0 : 0.0) +
                    genreOverlap * 8.0 + (moodMatch ? 4.0 : 0.0) + std::min(5, apps) * 0.5;
        scored.push_back({tr, std::move(aKey), sc});
    }

    std::sort(scored.begin(), scored.end(), [](const ScoredCandidate& a, const ScoredCandidate& b) {
        if (a.score != b.score)
            return a.score > b.score;
        std::wstring aa = Lower(a.track.artist);
        std::wstring ba = Lower(b.track.artist);
        if (aa != ba)
            return aa < ba;
        return Lower(a.track.title) < Lower(b.track.title);
    });

    std::vector<TrackItem> out;
    std::vector<bool> used(scored.size(), false);
    std::vector<std::wstring> recentArtists;
    const size_t kArtistWindow = 3;

    while ((int)out.size() < maxPicks && out.size() < scored.size()) {
        int chosen = -1;
        for (size_t i = 0; i < scored.size(); ++i) {
            if (used[i])
                continue;
            const std::wstring& ak = scored[i].artistKey;
            bool recent = !ak.empty() && std::find(recentArtists.begin(), recentArtists.end(), ak) != recentArtists.end();
            if (!recent) {
                chosen = (int)i;
                break;
            }
        }
        if (chosen < 0) {
            for (size_t i = 0; i < scored.size(); ++i) {
                if (!used[i]) {
                    chosen = (int)i;
                    break;
                }
            }
        }
        if (chosen < 0)
            break;
        used[chosen] = true;
        if (!scored[chosen].artistKey.empty()) {
            recentArtists.push_back(scored[chosen].artistKey);
            if (recentArtists.size() > kArtistWindow)
                recentArtists.erase(recentArtists.begin());
        }
        out.push_back(std::move(scored[chosen].track));
    }
    return out;
}
