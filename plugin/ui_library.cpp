#include "ui_painter.h"
#include "album_names.h"

#include <filesystem>
#include <random>
#include <set>
#include <tuple>

using namespace ui_detail;
using namespace Gdiplus;

void View::SetQuery(const std::wstring& query)
{
    if (query_ != query)
        ClearSelection();
    CloseMenu();
    CloseSleepMenu();
    query_ = query;
    scroll_ = 0;
    if (!query_.empty() && page_ == Page::Visualizer && settings_.visualizer) {
        side_view_ = SideView::Search;
        side_scroll_ = 0;
    } else if (!query_.empty() && page_ != Page::Search)
        Go(Page::Search, -1);
}

void View::SetLibrary(Library next)
{
    // The number of mixes changes from day to day: every remembered list is found again by kind and name
    std::vector<int> moved(library.lists.size(), -1);
    std::vector<bool> taken(next.lists.size());
    for (size_t i = 0; i < moved.size(); ++i)
        for (size_t j = 0; j < taken.size(); ++j)
            if (!taken[j] && next.lists[j].kind == library.lists[i].kind && next.lists[j].name == library.lists[i].name) {
                moved[i] = (int)j;
                taken[j] = true;
                break;
            }
    library = std::move(next);
    LibraryChanged();
    CloseMenu();
    MoveLists(moved);
    if (now_.shuffleMode == ShuffleMode::Smart && !dj_.enabled) {
        int target = smart_list_index_ >= 0 ? smart_list_index_ : playing_list_index_;
        if (target >= 0 && target < (int)library.lists.size())
            RefreshSmartPicks(target);
        else
            ClearSmartPicks();
    }
}

void View::LibraryChanged()
{
    ++library_version_;
    album_tags_.clear();
    library_entries_valid_ = false;
}

void View::RefreshAlbumTags()
{
    if (album_playlist_.list.albumTagsPending)
        album_playlist_.version = 0;
}

void View::SetPlayingListIndex(int listIndex)
{
    playing_list_index_ = listIndex;
    if (now_.shuffleMode == ShuffleMode::Smart && !dj_.enabled) {
        int target = listIndex >= 0 ? listIndex : smart_list_index_;
        if (target >= 0 && target < (int)library.lists.size())
            RefreshSmartPicks(target);
    }
}

void View::RefreshSmartPicks(int listIndex)
{
    if (listIndex < 0 || listIndex >= (int)library.lists.size() || library.lists[listIndex].kind == L"dj") {
        ClearSmartPicks();
        return;
    }
    const PlaylistItem& src = library.lists[listIndex];
    int count = std::max(3, std::min(30, (int)(src.tracks.size() / 3 + 2)));
    smart_picks_ = ComputeSmartShufflePicks(library, likes_, src, count);
    smart_list_index_ = listIndex;
    smart_version_ = library_version_;
}

const std::vector<TrackItem>& View::PlaylistSuggestions(int listIndex)
{
    const int kCount = 10;
    if (listIndex < 0 || listIndex >= (int)library.lists.size() || library.lists[listIndex].kind != L"user") {
        suggestions_.clear();
        return suggestions_;
    }
    if (suggest_list_ != listIndex) {
        suggest_list_ = listIndex;
        suggest_page_ = 0;
        suggest_version_ = 0;
    }
    if (suggest_version_ == library_version_)
        return suggestions_;
    const PlaylistItem& list = library.lists[listIndex];
    // Smart Shuffle's fitting songs, best first; Refresh steps through them 10 at a time, then starts over
    const size_t wanted = kCount * (suggest_page_ + 1);
    std::vector<TrackItem> fitting = ComputeSmartShufflePicks(library, likes_, list, (int)wanted);
    // A short or empty list has few fitting songs: fill up from the whole library, liked songs first
    if (fitting.size() < wanted) {
        std::set<std::wstring> taken;
        for (const TrackItem& tr : list.tracks)
            taken.insert(Lower(tr.path));
        for (const TrackItem& tr : fitting)
            taken.insert(Lower(tr.path));
        int libIdx = LibraryListIndex();
        std::vector<const TrackItem*> liked, rest;
        if (libIdx >= 0) {
            std::set<std::wstring> likedSet;
            for (const std::wstring& lp : likes_)
                likedSet.insert(Lower(lp));
            for (const TrackItem& tr : library.lists[libIdx].tracks) {
                std::wstring key = Lower(tr.path);
                if (tr.path.empty() || taken.count(key) || IsExcludedFromSmartShuffle(tr))
                    continue;
                (likedSet.count(key) ? liked : rest).push_back(&tr);
            }
        }
        std::mt19937 rng((unsigned)std::hash<std::wstring>{}(list.name));
        std::shuffle(rest.begin(), rest.end(), rng);
        liked.insert(liked.end(), rest.begin(), rest.end());
        for (size_t i = 0; i < liked.size() && fitting.size() < wanted; ++i)
            fitting.push_back(*liked[i]);
    }
    if (fitting.size() <= wanted - kCount)
        suggest_page_ = 0;
    size_t first = kCount * suggest_page_;
    suggestions_.assign(fitting.begin() + first, fitting.begin() + std::min(fitting.size(), first + kCount));
    suggest_version_ = library_version_;
    return suggestions_;
}

void View::DeletePlaylist(int listIndex)
{
    if (listIndex < 0 || listIndex >= (int)library.lists.size() || library.lists[listIndex].kind != L"user")
        return;
    CloseMenu();
    std::vector<int> moved(library.lists.size());
    for (int i = 0; i < (int)moved.size(); ++i)
        moved[i] = i == listIndex ? -1 : i - (i > listIndex);
    library.lists.erase(library.lists.begin() + listIndex);
    LibraryChanged();
    MoveLists(moved);
}

// moved[old position] is the list's new position, -1 when it is gone
void View::MoveLists(const std::vector<int>& moved)
{
    auto move = [&](int& i) {
        if (i >= 0)
            i = i < (int)moved.size() ? moved[i] : -1;
    };
    bool renaming = renaming_list_ >= 0;
    for (int* i : {&active_user_list_, &selected_list_, &anim_list_, &smart_list_index_, &playing_list_index_,
                   &row_drag_list_, &suggest_list_, &renaming_list_})
        move(*i);
    if (renaming && renaming_list_ < 0)
        CancelRename();
    for (std::vector<NavState>* stack : {&back_, &forward_}) {
        for (NavState& n : *stack)
            if (n.page == Page::Playlist)
                move(n.list);
        stack->erase(std::remove_if(stack->begin(), stack->end(),
                                    [](const NavState& n) { return n.page == Page::Playlist && n.list == -1; }),
                     stack->end());
    }
    bool wasOpen = page_ == Page::Playlist && list_ >= 0;
    move(list_);
    if (wasOpen && list_ < 0) {
        page_ = Page::Home;
        scroll_ = 0;
    }
    ClearBrowseTileCache();
}

void View::ClearSmartPicks()
{
    smart_picks_.clear();
    smart_list_index_ = -1;
    smart_version_ = 0;
}

std::vector<QueueItem> View::PlaylistDisplayTracks(int listIndex) const
{
    PlaylistItem scratch;
    const PlaylistItem* pl = ResolvePlaylist(listIndex, &scratch);
    if (!pl)
        return {};
    std::vector<QueueItem> out;
    bool useSmart = (now_.shuffleMode == ShuffleMode::Smart && !dj_.enabled && listIndex >= 0 &&
                     listIndex < (int)library.lists.size() && pl->kind != L"dj");
    const std::vector<TrackItem>* picks = nullptr;
    if (useSmart) {
        if (smart_list_index_ == listIndex && smart_version_ == library_version_) {
            picks = &smart_picks_;
        } else {
            if (smart_preview_list_ != listIndex || smart_preview_version_ != library_version_) {
                smart_preview_picks_ = ComputeSmartShufflePicks(
                    library, likes_, *pl, std::max(3, std::min(30, (int)(pl->tracks.size() / 3 + 2))));
                smart_preview_list_ = listIndex;
                smart_preview_version_ = library_version_;
                ++playlist_builds_.smartPreview;
            }
            picks = &smart_preview_picks_;
        }
    }
    out.reserve(pl->tracks.size() + (picks ? picks->size() : 0));
    size_t pickIdx = 0;
    const size_t kEvery = 3;
    for (size_t i = 0; i < pl->tracks.size(); ++i) {
        out.push_back({pl->tracks[i], false});
        if (picks && pickIdx < picks->size() && ((i + 1) % kEvery == 0))
            out.push_back({(*picks)[pickIdx++], true});
    }
    if (picks && pl->tracks.size() < kEvery) {
        while (pickIdx < picks->size() && pickIdx < 3)
            out.push_back({(*picks)[pickIdx++], true});
    }
    return out;
}

void View::ClearBrowseTileCache()
{
    if (art_)
        art_->browseTiles.clear();
}

int View::FindLikeIndex(const std::wstring& path) const
{
    if (path.empty())
        return -1;
    for (int i = 0; i < (int)likes_.size(); ++i)
        if (likes_[i] == path)
            return i;
    for (int i = 0; i < (int)likes_.size(); ++i)
        if (EqualsPathIgnoreCase(likes_[i], path))
            return i;
    return -1;
}

void View::SetLikes(std::vector<std::wstring> likes)
{
    likes_.clear();
    for (auto& path : likes) {
        if (!path.empty() && FindLikeIndex(path) < 0)
            likes_.push_back(std::move(path));
    }
    LibraryChanged();
    if (now_.shuffleMode == ShuffleMode::Smart && !dj_.enabled && smart_list_index_ >= 0 &&
        smart_list_index_ < (int)library.lists.size()) {
        RefreshSmartPicks(smart_list_index_);
    }
}

void View::ToggleLikePath(const std::wstring& path, int list, int track, Action* action)
{
    if (path.empty())
        return;
    int idx = FindLikeIndex(path);
    if (idx < 0) {
        likes_.push_back(path);
        *action = {Action::LikeTrack, list, track, -1, path};
    } else {
        likes_.erase(likes_.begin() + idx);
        if (page_ == Page::Liked && selected_list_ == kLikedList) {
            if (EqualsPathIgnoreCase(selected_path_, path))
                ClearSelection();
            else if (selected_track_ > idx)
                --selected_track_;
        }
        *action = {Action::UnlikeTrack, list, track, -1, path};
    }
    LibraryChanged();
    if (now_.shuffleMode == ShuffleMode::Smart && !dj_.enabled && smart_list_index_ >= 0 &&
        smart_list_index_ < (int)library.lists.size()) {
        RefreshSmartPicks(smart_list_index_);
    }
}

bool View::ToggleBarLike(Action* action)
{
    if (now_.path.empty())
        return false;
    ToggleLikePath(now_.path, -1, -1, action);
    return true;
}

void View::InvalidateArt(const std::wstring& path)
{
    if (!art_ || path.empty())
        return;
    art_->images.erase(path);
    std::wstring prefix = path + L"|";
    for (auto it = art_->scaled.lower_bound(prefix); it != art_->scaled.end() && it->first.compare(0, prefix.size(), prefix) == 0;)
        it = art_->scaled.erase(it);
    art_->browseTiles.clear();
}

void View::SetProfileImage(const std::wstring& path)
{
    InvalidateArt(profile_image_);
    InvalidateArt(path);
    profile_image_ = path;
}

void View::SetUserName(const std::wstring& name)
{
    user_name_ = name;
}

std::wstring View::DefaultAvatarLetter() const
{
    for (wchar_t ch : user_name_) {
        if (!iswspace(ch))
            return std::wstring(1, (wchar_t)towupper(ch));
    }
    return L"U";
}

bool View::IsLiked(const std::wstring& path) const
{
    return FindLikeIndex(path) >= 0;
}

namespace {

std::wstring FormatSongCount(size_t n)
{
    return n == 1 ? L"1 song" : std::to_wstring(n) + L" songs";
}

std::wstring ListSaveKey(const PlaylistItem& list)
{
    return Lower(list.kind + L":" + list.name);
}

bool PreferArtistName(const std::wstring& candidate, const std::wstring& name)
{
    const auto rank = [](const std::wstring& text) {
        return std::make_pair(text.find_first_of(L"([") != std::wstring::npos, text.size());
    };
    return rank(candidate) < rank(name);
}

bool ContainsFolded(const std::wstring& haystack, const std::wstring& needle)
{
    if (needle.empty())
        return true;
    return Lower(haystack).find(Lower(needle)) != std::wstring::npos;
}

template <class Fn>
void ForEachLibraryTrack(const Library& lib, Fn&& fn)
{
    std::set<std::wstring> seen;
    auto scan = [&](const PlaylistItem& pl) {
        for (const TrackItem& tr : pl.tracks) {
            std::wstring key = Lower(tr.path);
            if (!key.empty() && !seen.insert(key).second)
                continue;
            fn(tr);
        }
    };
    for (const PlaylistItem& pl : lib.lists)
        if (pl.kind == L"library")
            scan(pl);
    for (const PlaylistItem& pl : lib.lists)
        if (pl.kind == L"user")
            scan(pl);
    for (const PlaylistItem& pl : lib.lists)
        if (pl.kind != L"library" && pl.kind != L"user" && pl.kind != L"browse" && pl.kind != L"dj" && pl.kind != L"frequent")
            scan(pl);
    for (const PlaylistItem& pl : lib.lists)
        if (pl.kind == L"browse")
            scan(pl);
}

}  // namespace

const PlaylistItem& View::LikedPlaylist() const
{
    if (liked_playlist_.version == library_version_)
        return liked_playlist_.list;
    ++playlist_builds_.liked;
    PlaylistItem out{L"Liked Songs", L"liked", {}};
    int libIdx = LibraryListIndex();
    auto findTrack = [&](const std::wstring& path, TrackItem& found) -> bool {
        auto scanList = [&](const PlaylistItem& list, bool exact) -> bool {
            for (const TrackItem& tr : list.tracks) {
                if (exact ? (tr.path == path) : EqualsPathIgnoreCase(tr.path, path)) {
                    found = tr;
                    return true;
                }
            }
            return false;
        };
        for (int pass = 0; pass < 2; ++pass) {
            bool exact = (pass == 0);
            if (libIdx >= 0 && scanList(library.lists[libIdx], exact))
                return true;
            for (int i = 0; i < (int)library.lists.size(); ++i) {
                if (i == libIdx || library.lists[i].kind == L"browse")
                    continue;
                if (scanList(library.lists[i], exact))
                    return true;
            }
            for (const PlaylistItem& list : library.lists) {
                if (list.kind == L"browse" && scanList(list, exact))
                    return true;
            }
        }
        return false;
    };
    for (const std::wstring& path : likes_) {
        TrackItem tr;
        if (!findTrack(path, tr)) {
            tr.path = path;
            size_t slash = path.find_last_of(L"\\/");
            tr.title = slash == std::wstring::npos ? path : path.substr(slash + 1);
        }
        out.tracks.push_back(std::move(tr));
    }
    liked_playlist_.version = library_version_;
    liked_playlist_.list = std::move(out);
    return liked_playlist_.list;
}

const View::ArtistAbout* View::AboutArtist(const std::wstring& artist)
{
    std::error_code missing;
    const auto written = std::filesystem::last_write_time(std::filesystem::path(artist_info_path_), missing);
    const long long stamp = missing ? 0 : (long long)written.time_since_epoch().count();
    if (stamp != artist_about_stamp_) {
        artist_about_stamp_ = stamp;
        artist_about_.clear();
        std::string bytes = ReadFileBytes(artist_info_path_);
        std::istringstream stream(bytes);
        for (std::string line; std::getline(stream, line);) {
            if (!line.empty() && line.back() == '\r')
                line.pop_back();
            auto fields = Split(FromUtf8(line), L'\t');
            if (fields.size() >= 3)  // Split drops an empty last field
                artist_about_[fields[0]] = {fields[1], fields[2], fields.size() > 3 ? fields[3] : L""};
        }
    }
    const auto found = artist_about_.find(artist);
    return found == artist_about_.end() ? nullptr : &found->second;
}

void View::SetArtistMerges(std::map<std::wstring, std::wstring> merges)
{
    if (artist_merges_ != merges) {
        artist_merges_ = std::move(merges);
        LibraryChanged();
    }
}

std::wstring View::ArtistKey(const std::wstring& artist) const
{
    std::wstring key = NormArtistKey(artist);
    const auto merge = artist_merges_.find(key);
    return merge == artist_merges_.end() ? key : merge->second;
}

const PlaylistItem& View::ArtistPlaylist(const std::wstring& artist, CachedPlaylist& cache) const
{
    if (cache.version == library_version_ && cache.artist == artist)
        return cache.list;
    ++playlist_builds_.artist;
    const std::wstring key = ArtistKey(artist);
    PlaylistItem out{TrimWideWs(artist), L"artist", {}, L"Artist", L""};
    ForEachLibraryTrack(library, [&](const TrackItem& tr) {
        if (ArtistKey(tr.artist) != key)
            return;
        std::wstring name = TrimWideWs(tr.artist);
        if (out.tracks.empty() || PreferArtistName(name, out.name))
            out.name = std::move(name);
        if (out.cover.empty() && !tr.art.empty())
            out.cover = tr.art;
        out.tracks.push_back(tr);
    });
    cache.artist = artist;
    cache.version = library_version_;
    cache.list = std::move(out);
    return cache.list;
}

const PlaylistItem& View::AlbumPlaylist() const
{
    if (album_playlist_.version == library_version_ && album_playlist_name_ == current_album_ &&
        album_playlist_.artist == current_artist_)
        return album_playlist_.list;
    ++playlist_builds_.album;
    std::wstring trimmedAlbum = TrimWideWs(current_album_);
    const std::wstring key = AlbumKey(trimmedAlbum);
    std::wstring trimmedArtist = TrimWideWs(current_artist_);
    const std::wstring artistKey = ArtistKey(trimmedArtist);
    PlaylistItem out{trimmedAlbum, L"album", {}, trimmedArtist.empty() ? L"Album" : trimmedArtist, L""};
    std::wstring firstArtist, firstArtistKey;
    bool mixedArtists = false;
    ForEachLibraryTrack(library, [&](const TrackItem& tr) {
        std::wstring name = TrimWideWs(tr.album);
        if (name.empty() || AlbumKey(name) != key)
            return;
        std::wstring ta = TrimWideWs(tr.artist);
        const std::wstring trackArtistKey = ArtistKey(ta);
        if (!trimmedArtist.empty() && trackArtistKey != artistKey)
            return;
        if (out.tracks.empty() || name.size() < out.name.size())
            out.name = std::move(name);
        if (out.cover.empty() && !tr.art.empty())
            out.cover = tr.art;
        if (!ta.empty()) {
            if (firstArtist.empty()) {
                firstArtist = ta;
                firstArtistKey = trackArtistKey;
            } else if (firstArtistKey != trackArtistKey) {
                mixedArtists = true;
            } else if (PreferArtistName(ta, firstArtist)) {
                firstArtist = ta;
            }
        }
        out.tracks.push_back(tr);
    });
    if (!firstArtist.empty())
        out.subtitle = mixedArtists ? L"Various artists" : firstArtist;
    if (readAlbumTags) {
        for (TrackItem& track : out.tracks) {
            auto tags = album_tags_.find(track.path);
            if (tags != album_tags_.end()) {
                track.trackNumber = tags->second.first;
                track.discNumber = tags->second.second;
            } else if (readAlbumTags(track)) {
                album_tags_.emplace(track.path, std::make_pair(track.trackNumber, track.discNumber));
            } else {
                out.albumTagsPending = true;
            }
        }
    }
    if (!out.albumTagsPending) {
        std::set<std::tuple<unsigned, unsigned, std::wstring>> seen;
        out.tracks.erase(std::remove_if(out.tracks.begin(), out.tracks.end(), [&](const TrackItem& track) {
            if (!track.trackNumber)
                return false;
            std::wstring title = TrackTitleKey(track.title);
            return !title.empty() &&
                   !seen.emplace(std::max(1u, track.discNumber), track.trackNumber, std::move(title)).second;
        }), out.tracks.end());
        std::stable_sort(out.tracks.begin(), out.tracks.end(), [](const TrackItem& a, const TrackItem& b) {
            if (!a.trackNumber || !b.trackNumber)
                return a.trackNumber && !b.trackNumber;
            return std::make_pair(std::max(1u, a.discNumber), a.trackNumber) <
                   std::make_pair(std::max(1u, b.discNumber), b.trackNumber);
        });
    }
    album_playlist_name_ = current_album_;
    album_playlist_.artist = current_artist_;
    album_playlist_.version = library_version_;
    album_playlist_.list = std::move(out);
    return album_playlist_.list;
}

std::vector<View::AlbumEntry> View::CollectAlbums(
    const std::function<bool(const std::wstring&, const std::wstring&)>& matches) const
{
    std::vector<AlbumEntry> out;
    std::map<std::wstring, size_t> indexByAlbum;
    ForEachLibraryTrack(library, [&](const TrackItem& tr) {
        std::wstring al = TrimWideWs(tr.album);
        if (al.empty())
            return;
        std::wstring ar = TrimWideWs(tr.artist);
        auto spot = indexByAlbum.emplace(AlbumKey(al), out.size());
        if (spot.second) {
            const bool matched = matches(al, ar);
            out.push_back({std::move(al), std::move(ar), tr.art, matched});
        } else {
            AlbumEntry& entry = out[spot.first->second];
            entry.matches = entry.matches || matches(al, ar);
            if (al.size() < entry.name.size())
                entry.name = std::move(al);
            if (entry.artist.empty())
                entry.artist = std::move(ar);
            if (entry.cover.empty())
                entry.cover = tr.art;
        }
    });
    out.erase(std::remove_if(out.begin(), out.end(), [](const AlbumEntry& album) { return !album.matches; }), out.end());
    return out;
}

std::vector<View::ArtistEntry> View::CollectArtists(
    const std::function<bool(const std::wstring&)>& matches) const
{
    std::vector<ArtistEntry> out;
    std::map<std::wstring, size_t> indexByArtist;
    ForEachLibraryTrack(library, [&](const TrackItem& tr) {
        std::wstring name = TrimWideWs(tr.artist);
        std::wstring key = ArtistKey(name);
        if (key.empty())
            return;
        auto spot = indexByArtist.emplace(std::move(key), out.size());
        if (spot.second) {
            const bool matched = matches(name);
            out.push_back({std::move(name), tr.art, matched});
        } else {
            ArtistEntry& entry = out[spot.first->second];
            entry.matches = entry.matches || matches(name);
            if (PreferArtistName(name, entry.name))
                entry.name = std::move(name);
            if (entry.cover.empty())
                entry.cover = tr.art;
        }
    });
    out.erase(std::remove_if(out.begin(), out.end(), [](const ArtistEntry& artist) { return !artist.matches; }), out.end());
    return out;
}

bool View::TypeLibraryChar(wchar_t ch)
{
    if (!library_search_open_)
        return false;
    if (ch == 27)
        return ClearLibrarySearch();
    if (ch == L'\r' || ch == L'\n')
        return true;
    if (ch == L'\b') {
        if (library_query_.empty())
            return false;
        library_query_.pop_back();
        sidebar_scroll_ = 0;
        return true;
    }
    if (ch < 32)
        return false;
    if (library_query_.size() >= 80)
        return false;
    library_query_.push_back(ch);
    sidebar_scroll_ = 0;
    return true;
}

bool View::ClearLibrarySearch()
{
    bool changed = library_search_open_ || !library_query_.empty();
    library_search_open_ = false;
    library_query_.clear();
    sidebar_scroll_ = 0;
    return changed;
}

bool View::IsListSaved(int listIndex) const
{
    if (listIndex < 0 || listIndex >= (int)library.lists.size())
        return false;
    const PlaylistItem& list = library.lists[listIndex];
    if (list.kind == L"library" || list.kind == L"user" || list.kind == L"dj")
        return true;
    std::wstring key = ListSaveKey(list);
    return std::find(unsaved_lists_.begin(), unsaved_lists_.end(), key) == unsaved_lists_.end();
}

void View::ToggleSaveList(int listIndex)
{
    if (listIndex < 0 || listIndex >= (int)library.lists.size())
        return;
    const PlaylistItem& list = library.lists[listIndex];
    if (list.kind == L"library" || list.kind == L"user" || list.kind == L"dj")
        return;
    std::wstring key = ListSaveKey(list);
    auto it = std::find(unsaved_lists_.begin(), unsaved_lists_.end(), key);
    if (it == unsaved_lists_.end())
        unsaved_lists_.push_back(key);
    else
        unsaved_lists_.erase(it);
}

std::vector<View::LibraryEntry> View::BuildLibraryEntries() const
{
    // Albums and artists come from every song in the library: building them on each frame made the window crawl
    // with a real library (1000+ songs). Rebuild only when something the list shows has changed.
    size_t sig = 1469598103934665603ull;
    auto mix = [&](size_t v) { sig = (sig ^ v) * 1099511628211ull; };
    std::hash<std::wstring> h;
    mix(library.lists.size());
    for (const PlaylistItem& pl : library.lists) {
        mix(h(pl.name));
        mix(h(pl.kind));
        mix(h(pl.cover));
        mix(pl.tracks.size());
        if (!pl.tracks.empty()) {
            mix(h(pl.tracks.front().path));
            mix(h(pl.tracks.back().path));
        }
    }
    mix(likes_.size());
    mix((size_t)library_filter_);
    mix((size_t)library_sort_);
    mix(h(library_query_));
    mix((size_t)(playing_list_index_ + 3));
    mix(dj_.enabled ? 7 : 11);
    if (!library_entries_valid_ || sig != library_entries_sig_) {
        library_entries_cache_ = BuildLibraryEntriesFresh();
        library_entries_sig_ = sig;
        library_entries_valid_ = true;
    }
    return library_entries_cache_;
}

std::vector<View::LibraryEntry> View::BuildLibraryEntriesFresh() const
{
    std::vector<LibraryEntry> out;
    auto collectArts = [&](const PlaylistItem& pl, int maxCount) {
        std::vector<std::wstring> arts;
        if (!pl.cover.empty()) {
            arts.push_back(pl.cover);
            return arts;
        }
        for (const TrackItem& tr : pl.tracks) {
            if (tr.art.empty())
                continue;
            if (std::find(arts.begin(), arts.end(), tr.art) == arts.end()) {
                arts.push_back(tr.art);
                if ((int)arts.size() >= maxCount)
                    break;
            }
        }
        return arts;
    };

    bool wantPlaylists = (library_filter_ == LibraryFilter::All || library_filter_ == LibraryFilter::Playlists);
    bool wantMixes = (library_filter_ == LibraryFilter::All || library_filter_ == LibraryFilter::Mixes);
    bool wantAlbums = (library_filter_ == LibraryFilter::All || library_filter_ == LibraryFilter::Albums);
    bool wantArtists = (library_filter_ == LibraryFilter::All || library_filter_ == LibraryFilter::Artists);

    auto pushIfMatch = [&](LibraryEntry entry) {
        if (!ContainsFolded(entry.name, library_query_) && !ContainsFolded(entry.subtitle, library_query_))
            return;
        out.push_back(std::move(entry));
    };

    if (wantPlaylists) {
        LibraryEntry liked;
        liked.kind = LibraryEntry::Kind::Liked;
        liked.listIndex = kLikedList;
        liked.name = L"Liked Songs";
        liked.subtitle = L"Playlist \x2022 " + FormatSongCount(likes_.size());
        liked.isPlaying = (!dj_.enabled && playing_list_index_ == kLikedList);
        pushIfMatch(std::move(liked));
    }

    if (settings_.dj && (library_filter_ == LibraryFilter::All || library_filter_ == LibraryFilter::Mixes)) {
        LibraryEntry djRow;
        djRow.kind = LibraryEntry::Kind::Dj;
        djRow.listIndex = DjListIndex();
        djRow.name = L"DJ";
        djRow.subtitle = L"DJ";
        djRow.isPlaying = dj_.enabled;
        pushIfMatch(std::move(djRow));
    }

    int libIdx = LibraryListIndex();
    if (wantPlaylists) {
        LibraryEntry e;
        e.kind = LibraryEntry::Kind::LibrarySongs;
        e.listIndex = libIdx;
        if (libIdx >= 0) {
            const PlaylistItem& libList = library.lists[libIdx];
            e.name = libList.name.empty() ? L"Your songs" : libList.name;
            e.subtitle = L"Playlist \x2022 " + FormatSongCount(libList.tracks.size());
            e.arts = collectArts(libList, 4);
            e.isPlaying = (!dj_.enabled && playing_list_index_ == libIdx);
        } else {
            e.name = L"Your songs";
            e.subtitle = L"Playlist \x2022 " + FormatSongCount(0);
        }
        pushIfMatch(std::move(e));
    }

    if (wantPlaylists) {
        for (int i = 0; i < (int)library.lists.size(); ++i) {
            if (library.lists[i].kind != L"user")
                continue;
            LibraryEntry e;
            e.kind = LibraryEntry::Kind::UserPlaylist;
            e.listIndex = i;
            e.name = library.lists[i].name;
            e.subtitle = L"Playlist \x2022 " + FormatSongCount(library.lists[i].tracks.size());
            e.arts = collectArts(library.lists[i], 4);
            e.isPlaying = (!dj_.enabled && playing_list_index_ == i);
            pushIfMatch(std::move(e));
        }
    }

    if (wantMixes) {
        for (int i = 0; i < (int)library.lists.size(); ++i) {
            const std::wstring& k = library.lists[i].kind;
            if ((k != L"daily" && k != L"mood") || !IsListSaved(i))
                continue;
            LibraryEntry e;
            e.kind = LibraryEntry::Kind::Mix;
            e.listIndex = i;
            e.name = library.lists[i].name;
            e.subtitle = L"Mix";
            e.arts = collectArts(library.lists[i], 4);
            e.isPlaying = (!dj_.enabled && playing_list_index_ == i);
            pushIfMatch(std::move(e));
        }
    }

    if (wantAlbums) {
        auto matches = [&](const std::wstring& name, const std::wstring& artist) {
            return ContainsFolded(name, library_query_) ||
                   ContainsFolded(artist.empty() ? L"Album" : L"Album \x2022 " + artist, library_query_);
        };
        for (const AlbumEntry& album : CollectAlbums(matches)) {
            LibraryEntry e;
            e.kind = LibraryEntry::Kind::Album;
            e.listIndex = kAlbumList;
            e.name = album.name;
            e.artist = album.artist;
            e.album = album.name;
            e.subtitle = album.artist.empty() ? L"Album" : (L"Album \x2022 " + album.artist);
            if (!album.cover.empty())
                e.arts.push_back(album.cover);
            e.isPlaying = false;
            out.push_back(std::move(e));
        }
    }

    if (wantArtists) {
        auto matches = [&](const std::wstring& name) {
            return ContainsFolded(name, library_query_) || ContainsFolded(L"Artist", library_query_);
        };
        for (const ArtistEntry& artist : CollectArtists(matches)) {
            LibraryEntry e;
            e.kind = LibraryEntry::Kind::Artist;
            e.listIndex = kArtistList;
            e.name = artist.name;
            e.artist = artist.name;
            e.subtitle = L"Artist";
            e.roundCover = true;
            if (!artist.cover.empty())
                e.arts.push_back(artist.cover);
            e.isPlaying = false;
            out.push_back(std::move(e));
        }
    }

    if (library_sort_ == LibrarySort::Alphabetical && out.size() > 1) {
        size_t pinned = 0;
        while (pinned < out.size() && out[pinned].kind == LibraryEntry::Kind::Liked)
            ++pinned;
        std::stable_sort(out.begin() + pinned, out.end(), [](const LibraryEntry& a, const LibraryEntry& b) {
            return Lower(a.name) < Lower(b.name);
        });
    }
    return out;
}

const PlaylistItem* View::ResolvePlaylist(int listIndex, PlaylistItem* scratch) const
{
    if (listIndex >= 0 && listIndex < (int)library.lists.size())
        return &library.lists[listIndex];
    if (listIndex == kLikedList && scratch) {
        *scratch = LikedPlaylist();
        return scratch;
    }
    if (listIndex == kAlbumList && scratch) {
        *scratch = AlbumPlaylist();
        return scratch;
    }
    if (listIndex == kArtistList && scratch) {
        *scratch = ArtistPlaylist(current_artist_, artist_playlist_);
        return scratch;
    }
    return nullptr;
}

std::wstring View::FindTrackArt(const std::wstring& path) const
{
    if (path.empty())
        return {};
    auto scan = [&](const PlaylistItem& list, bool exact) -> std::wstring {
        for (const TrackItem& tr : list.tracks) {
            if (tr.art.empty())
                continue;
            if (exact ? (tr.path == path) : EqualsIgnoreCase(tr.path, path))
                return tr.art;
        }
        return {};
    };
    int libIdx = LibraryListIndex();
    for (int pass = 0; pass < 2; ++pass) {
        bool exact = (pass == 0);
        if (libIdx >= 0) {
            std::wstring art = scan(library.lists[libIdx], exact);
            if (!art.empty())
                return art;
        }
        for (int i = 0; i < (int)library.lists.size(); ++i) {
            if (i == libIdx)
                continue;
            std::wstring art = scan(library.lists[i], exact);
            if (!art.empty())
                return art;
        }
    }
    return {};
}

void View::StartRename(int listIndex)
{
    if (listIndex < 0 || listIndex >= (int)library.lists.size() || library.lists[listIndex].kind != L"user")
        return;
    CloseMenu();
    CloseSleepMenu();
    CancelRowDrag();
    renaming_list_ = listIndex;
    rename_draft_ = library.lists[listIndex].name;
}

bool View::TypeRenameChar(wchar_t ch, Action* action)
{
    if (action)
        *action = {};
    if (renaming_list_ < 0)
        return false;
    if (ch == L'\r' || ch == L'\n')
        return CommitRename(action);
    if (ch == 27) {
        CancelRename();
        return true;
    }
    if (ch == L'\b') {
        if (rename_draft_.empty())
            return false;
        rename_draft_.pop_back();
        return true;
    }
    if (ch == 1 || ch == L'\t' || ch < 32)
        return false;
    if (rename_draft_.size() >= 120)
        return false;
    rename_draft_.push_back(ch);
    return true;
}

// A token has no spaces, so spaces and control keys are not typed into it.

bool View::RenameClear(Action* action)
{
    if (action)
        *action = {};
    if (renaming_list_ < 0 || rename_draft_.empty())
        return false;
    rename_draft_.clear();
    return true;
}

bool View::RenamePaste(const std::wstring& text)
{
    if (renaming_list_ < 0)
        return false;
    std::wstring before = rename_draft_;
    for (wchar_t ch : text) {
        if (ch == L'\r' || ch == L'\n' || ch == L'\t' || ch < 32)
            continue;
        if (rename_draft_.size() >= 120)
            break;
        rename_draft_.push_back(ch);
    }
    return rename_draft_ != before;
}

bool View::CommitRename(Action* action)
{
    if (action)
        *action = {};
    if (renaming_list_ < 0)
        return false;
    int idx = renaming_list_;
    std::wstring trimmed = TrimWideWs(rename_draft_);
    renaming_list_ = -1;
    rename_draft_.clear();
    bool taken = false;  // lists are told apart by name
    for (int i = 0; i < (int)library.lists.size(); ++i)
        taken = taken || (i != idx && EqualsIgnoreCase(library.lists[i].name, trimmed));
    if (!trimmed.empty() && idx < (int)library.lists.size() && library.lists[idx].kind == L"user" &&
        library.lists[idx].name != trimmed && !taken) {
        library.lists[idx].name = trimmed;
        LibraryChanged();
        ClearBrowseTileCache();
        if (action)
            *action = {Action::RenamePlaylist, idx, -1, -1, trimmed};
    }
    return true;
}

void View::CancelRename()
{
    renaming_list_ = -1;
    rename_draft_.clear();
}

void View::SetPlaylistCover(int listIndex, const std::wstring& coverPath)
{
    if (listIndex < 0 || listIndex >= (int)library.lists.size() || library.lists[listIndex].kind != L"user")
        return;
    InvalidateArt(library.lists[listIndex].cover);
    InvalidateArt(coverPath);
    library.lists[listIndex].cover = coverPath;
    LibraryChanged();
    ClearBrowseTileCache();
}

int View::LibraryListIndex() const
{
    for (int i = 0; i < (int)library.lists.size(); ++i)
        if (library.lists[i].kind == L"library")
            return i;
    return -1;
}

int View::EnsureLibraryList()
{
    int idx = LibraryListIndex();
    if (idx >= 0)
        return idx;
    auto it = std::find_if(library.lists.begin(), library.lists.end(),
                           [](const PlaylistItem& p) { return p.kind == L"browse"; });
    int insertIdx = (int)std::distance(library.lists.begin(), it);
    std::vector<int> moved(library.lists.size());
    for (int i = 0; i < (int)moved.size(); ++i)
        moved[i] = i + (i >= insertIdx);
    library.lists.insert(it, PlaylistItem{L"Your songs", L"library", {}, L"Library"});
    LibraryChanged();
    MoveLists(moved);
    return insertIdx;
}

int View::AddTracksToPlaylist(int listIndex, const std::vector<TrackItem>& tracks)
{
    if (listIndex < 0 || listIndex >= (int)library.lists.size())
        return 0;
    PlaylistItem& dst = library.lists[listIndex];
    std::set<std::wstring> paths;
    for (const auto& existing : dst.tracks)
        paths.insert(MusicPathKey(existing.path));
    int added = 0;
    for (const TrackItem& tr : tracks) {
        if (!tr.path.empty() && paths.insert(MusicPathKey(tr.path)).second) {
            dst.tracks.push_back(tr);
            ++added;
        }
    }
    if (added > 0) {
        LibraryChanged();
        if (now_.shuffleMode == ShuffleMode::Smart && !dj_.enabled && smart_list_index_ == listIndex)
            RefreshSmartPicks(listIndex);
    }
    return added;
}

void View::OpenPlaylistPage(int listIndex)
{
    if (listIndex >= 0 && listIndex < (int)library.lists.size())
        Go(Page::Playlist, listIndex);
}

int View::DjListIndex() const
{
    for (int i = 0; i < (int)library.lists.size(); ++i)
        if (library.lists[i].kind == L"dj" && !library.lists[i].tracks.empty())
            return i;
    return -1;
}

int View::ActiveUserList() const
{
    if (active_user_list_ >= 0 && active_user_list_ < (int)library.lists.size() &&
        library.lists[active_user_list_].kind == L"user")
        return active_user_list_;
    return -1;
}

std::wstring View::NextUserPlaylistName() const
{
    for (int n = 1;; ++n) {
        std::wstring candidate = L"My Playlist " + std::to_wstring(n);
        bool taken = false;
        for (const PlaylistItem& list : library.lists) {
            if (list.name == candidate) {
                taken = true;
                break;
            }
        }
        if (!taken)
            return candidate;
    }
}

int View::CreateUserPlaylist()
{
    library.lists.push_back({NextUserPlaylistName(), L"user", {}});
    LibraryChanged();
    int index = (int)library.lists.size() - 1;
    active_user_list_ = index;
    return index;
}

bool View::HasTrack(int listIndex, const std::wstring& path) const
{
    if (listIndex < 0 || listIndex >= (int)library.lists.size())
        return false;
    for (const TrackItem& tr : library.lists[listIndex].tracks)
        if (tr.path == path)
            return true;
    return false;
}
