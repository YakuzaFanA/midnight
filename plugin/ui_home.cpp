#include "ui_painter.h"

#include <ctime>
#include <sstream>

using namespace ui_detail;
using namespace Gdiplus;

std::wstring HomeRowTitle(int day)
{
    static const wchar_t* const kTitles[10] = {
        L"Jump back in",
        L"Get your groove back on",
        L"Let's jump in",
        L"Where were we?",
        L"Run it back",
        L"Pick up where you left off",
        L"Back for more",
        L"Your usual",
        L"Press play on these",
        L"Right where you left it",
    };
    return kTitles[((day % 10) + 10) % 10];
}

namespace {

int LocalDayNow()
{
    time_t now = time(nullptr);
    tm local{};
    if (localtime_s(&local, &now) != 0)
        return 0;
    int y = local.tm_year + 1900;
    int m = local.tm_mon + 1;
    int d = local.tm_mday;
    y -= m <= 2 ? 1 : 0;
    int era = (y >= 0 ? y : y - 399) / 400;
    int yoe = y - era * 400;
    int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

}  // namespace

std::vector<int> Painter::ListsOfKind(const std::vector<std::wstring>& kinds) const
{
    std::vector<int> out;
    for (int i = 0; i < (int)v.library.lists.size(); ++i)
        for (auto& kind : kinds)
            if (v.library.lists[i].kind == kind && !v.library.lists[i].tracks.empty())
                out.push_back(i);
    return out;
}

void Painter::Home()
{
    if (cw >= 480) {
        const float addW = 104.0f;
        v.home_add_rect_ = ActionPill(v.scanning ? L"Scanning..." : L"Add music", (float)(x0 + cw) - addW, (float)y + 1.0f, addW,
                                      30.0f, View::Nav::HomeAddMenu, {});
        v.phone_sync_btn_rect_ = ActionPill(L"Sync phone", (float)(x0 + cw) - addW - 108.0f, (float)y + 1.0f, 100.0f, 30.0f,
                                            View::Nav::OpenPhoneSync, {});
        y += 48;
    }

    std::vector<int> frequent = ListsOfKind({L"frequent"});
    std::vector<int> djLists = ListsOfKind({L"dj"});
    std::vector<int> dailyMixes = ListsOfKind({L"daily", L"discover"});
    std::vector<int> moodMixes = ListsOfKind({L"mood"});
    std::vector<int> browse = ListsOfKind({L"browse"});
    std::vector<int> recent = ListsOfKind({L"recent"});
    std::vector<int> userAndLib = ListsOfKind({L"user", L"library", L"repeat"});

    std::vector<int> madeForYou;
    madeForYou.insert(madeForYou.end(), djLists.begin(), djLists.end());
    madeForYou.insert(madeForYou.end(), dailyMixes.begin(), dailyMixes.end());
    if (madeForYou.empty())
        madeForYou = moodMixes;

    if (frequent.empty() && madeForYou.empty() && moodMixes.empty() && userAndLib.empty() && browse.empty() && recent.empty()) {
        Text(L"Add songs or a music folder to start building your library.", 14.0f, false, t.subtext,
             RectF((REAL)x0, (REAL)y, (REAL)cw, 24.0f));
        y += 40;
        return;
    }

    if (!frequent.empty()) {
        const int listIndex = frequent[0];
        const int trackCount = (int)v.library.lists[listIndex].tracks.size();
        ShelfHeading(HomeRowTitle(LocalDayNow()));
        int columns = Columns(220, 4, 8);
        float w = (float)(cw - (columns - 1) * 8) / columns;
        int count = std::min(columns, trackCount);
        for (int n = 0; n < count; ++n)
            SongTile(listIndex, n, RectF((float)x0 + n * (w + 8), (float)y, w, (REAL)kTileHeight));
        y += kTileHeight + 26;
    }

    if (!madeForYou.empty()) {
        ShelfHeading(L"Made for you", 0, (int)madeForYou.size() > Columns(kCardWidth, 8, 12));
        Cards(madeForYou, v.expanded_shelf_ == 0);
        y += 18;
    }

    const std::vector<int>& moodsList = !browse.empty() ? browse : moodMixes;
    if (!moodsList.empty()) {
        int browseCols = Columns(140, 8, 10);
        ShelfHeading(L"Moods", 1, (int)moodsList.size() > browseCols);
        Chips(moodsList, v.expanded_shelf_ == 1 ? -1 : browseCols);
        y += 24;
    }

    if (!recent.empty()) {
        ShelfHeading(L"Recently played", 2, (int)v.library.lists[recent[0]].tracks.size() > Columns(kCardWidth, 8, 12));
        TrackCards(recent[0], v.expanded_shelf_ == 2 ? kRecentCards : Columns(kCardWidth, 8, 12));
        y += 18;
    }

    std::vector<int> jumpBack = userAndLib;
    for (int idx : moodMixes)
        if (std::find(jumpBack.begin(), jumpBack.end(), idx) == jumpBack.end())
            jumpBack.push_back(idx);
    if (!jumpBack.empty()) {
        ShelfHeading(L"Your playlists", 3, (int)jumpBack.size() > Columns(kCardWidth, 8, 12));
        Cards(jumpBack, v.expanded_shelf_ == 3);
    }
}

void Painter::Search()
{
    const std::wstring query = Lower(v.query_);
    if (query.empty()) {
        Heading(L"Browse all", 24);
        std::vector<int> browse = ListsOfKind({L"browse"});
        if (browse.empty())
            browse = ListsOfKind({L"mood"});
        if (browse.empty()) {
            Text(L"Mood mixes will appear once your library has songs.", 14.0f, false, t.subtext,
                 RectF((REAL)x0, (REAL)y, (REAL)cw, 24.0f));
            y += 36;
            return;
        }
        Chips(browse);
        return;
    }
    std::vector<std::wstring> words;
    std::wstringstream parts(query);
    for (std::wstring word; parts >> word;)
        words.push_back(word);
    auto matchesWords = [&](const std::wstring& hay) {
        std::wstring low = Lower(hay);
        for (const auto& w : words)
            if (low.find(w) == std::wstring::npos)
                return false;
        return true;
    };

    std::vector<std::pair<int, int>> refs;
    std::vector<std::wstring> seen;
    int libIdx = v.LibraryListIndex();
    int firstList = libIdx >= 0 ? libIdx : 0;
    int endList = libIdx >= 0 ? libIdx + 1 : (int)v.library.lists.size();
    for (int i = firstList; i < endList; ++i) {
        if (libIdx < 0 && (v.library.lists[i].kind == L"browse" || v.library.lists[i].kind == L"frequent"))
            continue;
        for (int j = 0; j < (int)v.library.lists[i].tracks.size(); ++j) {
            const TrackItem& tr = v.library.lists[i].tracks[j];
            if (std::find(seen.begin(), seen.end(), tr.path) != seen.end())
                continue;
            if (matchesWords(tr.title + L" " + tr.artist + L" " + tr.album + L" " + tr.genre)) {
                seen.push_back(tr.path);
                refs.push_back({i, j});
            }
        }
    }

    const auto matchedArtists = v.CollectArtists(matchesWords);
    const auto matchedAlbums = v.CollectAlbums([&](const std::wstring& name, const std::wstring& artist) {
        return matchesWords(name + L" " + artist);
    });

    Heading(L"Songs", 24);
    if (refs.empty()) {
        Text(L"No songs found.", 14.0f, false, t.subtext, RectF((REAL)x0, (REAL)y, (REAL)cw, 24.0f));
        y += 32;
    } else {
        TrackRows(refs);
        y += 18;
    }

    if (!matchedArtists.empty()) {
        Heading(L"Artists", 24);
        int cols = Columns(kCardWidth, 8, 12);
        float w = (float)(cw - (cols - 1) * 12) / cols;
        float h = (w - 16.0f) + 8.0f + 10.0f + 20.0f + 2.0f + 36.0f + 8.0f;
        int count = std::min<int>(cols, (int)matchedArtists.size());
        for (int n = 0; n < count; ++n) {
            const View::ArtistEntry& found = matchedArtists[n];
            Card(found.name, L"Artist", RectF((float)x0 + n * (w + 12.0f), (float)y, w, h), true, {}, -1,
                 found.cover.empty() ? std::vector<std::wstring>{} : std::vector<std::wstring>{found.cover}, found.name,
                 true, View::Nav::OpenArtist, found.name);
        }
        y += (int)h + 18;
    }

    if (!matchedAlbums.empty()) {
        Heading(L"Albums", 24);
        int cols = Columns(kCardWidth, 8, 12);
        float w = (float)(cw - (cols - 1) * 12) / cols;
        float h = (w - 16.0f) + 8.0f + 10.0f + 20.0f + 2.0f + 36.0f + 8.0f;
        int count = std::min<int>(cols, (int)matchedAlbums.size());
        for (int n = 0; n < count; ++n) {
            const View::AlbumEntry& found = matchedAlbums[n];
            Card(found.name, found.artist.empty() ? L"Album" : found.artist,
                 RectF((float)x0 + n * (w + 12.0f), (float)y, w, h), true, {}, -1,
                 found.cover.empty() ? std::vector<std::wstring>{} : std::vector<std::wstring>{found.cover}, found.name,
                 false, View::Nav::OpenAlbum, found.name);
        }
        y += (int)h + 18;
    }
}
