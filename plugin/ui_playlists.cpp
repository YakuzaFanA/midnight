#include "ui_painter.h"

using namespace ui_detail;
using namespace Gdiplus;

namespace {

std::wstring Time(int seconds)
{
    if (seconds <= 0)
        return L"";
    wchar_t buffer[16];
    swprintf(buffer, 16, L"%d:%02d", seconds / 60, seconds % 60);
    return buffer;
}

std::wstring FirstGenre(const std::wstring& genre)
{
    return genre.substr(0, genre.find(L';'));
}

}  // namespace

void Painter::TrackRows(const std::vector<std::pair<int, int>>& refs, const PlaylistItem* overrideList,
               const std::vector<QueueItem>* overrideTracks)
{
    bool showAlbum = (cw >= 640);
    bool showGenre = (cw >= 520);
    float rightReserved = 148.0f;  // heart + duration + action
    float flexStart = (float)x0 + 98.0f;
    float flexEnd = (float)(x0 + cw) - rightReserved;
    float flexW = std::max(140.0f, flexEnd - flexStart);

    float titleColW = flexW;
    float albumColX = flexEnd, albumColW = 0.0f;
    float genreColX = flexEnd, genreColW = 0.0f;
    if (showAlbum && showGenre) {
        titleColW = flexW * 0.44f;
        albumColX = flexStart + titleColW + 12.0f;
        albumColW = flexW * 0.30f - 12.0f;
        genreColX = albumColX + albumColW + 12.0f;
        genreColW = std::max(40.0f, flexEnd - genreColX - 8.0f);
    } else if (showGenre) {
        titleColW = flexW * 0.64f;
        genreColX = flexStart + titleColW + 12.0f;
        genreColW = std::max(40.0f, flexEnd - genreColX - 8.0f);
    }

    Text(L"#", 13.0f, false, t.subtext, RectF((REAL)x0 + 12.0f, (REAL)y, 28.0f, 30.0f),
         StringAlignmentNear, StringAlignmentCenter);
    Text(L"Title", 13.0f, false, t.subtext, RectF(flexStart, (REAL)y, titleColW, 30.0f),
         StringAlignmentNear, StringAlignmentCenter);
    if (showAlbum && albumColW > 20.0f)
        Text(L"Album", 13.0f, false, t.subtext, RectF(albumColX, (REAL)y, albumColW, 30.0f),
             StringAlignmentNear, StringAlignmentCenter);
    if (showGenre && genreColW > 20.0f)
        Text(L"Genre", 13.0f, false, t.subtext, RectF(genreColX, (REAL)y, genreColW, 30.0f),
             StringAlignmentNear, StringAlignmentCenter);
    ClockIcon((float)(x0 + cw - 52), (float)y + 15.0f, t.subtext);
    Pen line(Col(t.surface2), 1.0f);
    g.DrawLine(&line, (REAL)x0, (REAL)y + 31.0f, (REAL)(x0 + cw), (REAL)y + 31.0f);
    y += 38;

    bool isUserList = (v.page_ == View::Page::Playlist && v.list_ >= 0 && v.list_ < (int)v.library.lists.size() &&
                       v.library.lists[v.list_].kind == L"user");
    int activeDest = isUserList ? -1 : v.ActiveUserList();

    int trackNum = 0;
    for (size_t idx = 0; idx < refs.size(); ++idx) {
        int rowTop = y;
        y += kRowHeight;
        const auto& ref = refs[idx];
        bool rec = (overrideTracks && idx < overrideTracks->size()) ? (*overrideTracks)[idx].recommended : false;
        if (!rec)
            ++trackNum;
        const TrackItem& tr = (overrideTracks && idx < overrideTracks->size())
                                  ? (*overrideTracks)[idx].track
                                  : (((ref.first == View::kLikedList || ref.first == View::kAlbumList ||
                                       ref.first == View::kArtistList) &&
                                      overrideList)
                                         ? overrideList->tracks[ref.second]
                                         : v.library.lists[ref.first].tracks[ref.second]);
        if (rowTop + kRowHeight <= v.main_.top || rowTop >= v.main_.bottom)
            continue;

        RECT r = Rc((float)x0, (float)rowTop, (float)cw, (float)kRowHeight);
        bool hover = Hover(r);
        bool playing = !v.now_.path.empty() && EqualsPathIgnoreCase(v.now_.path, tr.path);
        bool selectByPath = rec || ref.first == View::kAlbumList;
        bool selected = v.selected_list_ == ref.first &&
                        (selectByPath ? !tr.path.empty() && EqualsPathIgnoreCase(v.selected_path_, tr.path)
                                      : v.selected_track_ == ref.second);
        bool draggingThis = (isUserList && !rec && v.drag_ == View::Drag::PlaylistRow &&
                             v.row_drag_list_ == v.list_ && ref.second == v.row_drag_from_);
        if (draggingThis)
            Fill(F(r), Mix(t.surface2, kHarbor, 0.16), 6.0f);
        else if (selected && hover)
            Fill(F(r), Mix(t.surface2, t.text, 0.13), 6.0f);
        else if (selected)
            Fill(F(r), Mix(t.surface2, t.text, 0.08), 6.0f);
        else if (hover)
            Fill(F(r), t.surface2, 6.0f);

        if (isUserList && !rec && v.drag_ == View::Drag::PlaylistRow && v.row_drag_list_ == v.list_ &&
            ref.second == v.row_drag_to_ && v.row_drag_to_ != v.row_drag_from_) {
            float dropY = (v.row_drag_to_ < v.row_drag_from_) ? (float)rowTop : (float)(rowTop + kRowHeight - 2);
            SolidBrush dropBrush(Col(kHarbor));
            g.FillRectangle(&dropBrush, (REAL)x0 + 8.0f, dropY, (REAL)std::max(20, cw - 16), 2.0f);
        }

        float top = (float)rowTop;
        if (hover) {
            PlayGlyph((float)x0 + 21.0f, top + kRowHeight * 0.5f, 14.0f, t.text);
        } else if (rec) {
            PlusIcon((float)x0 + 21.0f, top + kRowHeight * 0.5f, 4.5f, kHarbor);
        } else {
            Text(std::to_wstring(trackNum), 13.0f, false, playing ? t.accent : (selected ? t.text : t.subtext),
                 RectF((REAL)x0 + 12.0f, top, 28.0f, (REAL)kRowHeight), StringAlignmentNear, StringAlignmentCenter);
        }
        Cover(tr.title, RectF((REAL)x0 + 46.0f, top + 8.0f, 40.0f, 40.0f), 4.0f,
              tr.art.empty() ? std::vector<std::wstring>{} : std::vector<std::wstring>{tr.art});

        std::wstring displayTitle = tr.title.empty() ? tr.path : tr.title;
        Rgb titleCol = playing ? t.accent : t.text;
        if (rec && titleColW > 140.0f) {
            float tagW = 88.0f;
            float textMaxW = titleColW - tagW - 6.0f;
            float measuredTitleW = std::min(textMaxW, Measure(displayTitle, 14.0f, false) + 2.0f);
            Text(displayTitle, 14.0f, false, titleCol, RectF(flexStart, top + 8.0f, textMaxW, 20.0f));
            RectF tagRc(flexStart + measuredTitleW + 6.0f, top + 9.0f, 84.0f, 18.0f);
            Fill(tagRc, Mix(t.surface2, kHarbor, 0.16), 4.0f);
            Text(L"Recommended", 11.0f, true, kHarbor, tagRc, StringAlignmentCenter, StringAlignmentCenter);
        } else {
            Text(displayTitle, 14.0f, false, titleCol, RectF(flexStart, top + 8.0f, titleColW - 6.0f, 20.0f));
        }
        // A song waiting in the queue has a Q just left of its album; before its artist when there is no album column
        const bool queued = std::any_of(v.queue_next_.begin(), v.queue_next_.end(), [&](const QueueItem& q) {
            return !tr.path.empty() && EqualsPathIgnoreCase(q.track.path, tr.path);
        });
        const bool albumShown = showAlbum && albumColW > 20.0f;
        if (queued) {
            const RectF mark(albumShown ? albumColX - 16.0f : flexStart, albumShown ? top + (kRowHeight - 18.0f) * 0.5f : top + 28.0f,
                             14.0f, 18.0f);
            Text(L"Q", 13.0f, true, t.accent, mark, StringAlignmentNear, StringAlignmentCenter);
            v.queued_mark_rects_.push_back(Rc(mark.X, mark.Y, mark.Width, mark.Height));
        }
        const float artistIn = queued && !albumShown ? 18.0f : 0.0f;  // the album name stays lined up in its column
        Text(tr.artist, 13.0f, false, t.subtext,
             RectF(flexStart + artistIn, top + 28.0f, titleColW - 6.0f - artistIn, 18.0f));
        if (albumShown)
            Text(tr.album, 13.0f, false, t.subtext, RectF(albumColX, top, albumColW, (REAL)kRowHeight),
                 StringAlignmentNear, StringAlignmentCenter);
        if (showGenre && genreColW > 20.0f)
            Text(FirstGenre(tr.genre), 13.0f, false, t.subtext, RectF(genreColX, top, genreColW, (REAL)kRowHeight),
                 StringAlignmentNear, StringAlignmentCenter);
        Text(Time(tr.duration), 13.0f, false, t.subtext, RectF((REAL)(x0 + cw - 86), top, 46.0f, (REAL)kRowHeight),
             StringAlignmentFar, StringAlignmentCenter);

        RECT rowClipped{};
        if (IntersectRect(&rowClipped, &r, &v.main_)) {
            v.row_hits_.push_back({rowClipped, ref.first, ref.second, tr});
            if (isUserList && !rec && ref.first == v.list_ && ref.second >= 0 &&
                ref.second < (int)v.track_row_rects_.size()) {
                v.track_row_rects_[ref.second] = rowClipped;
            }
        }
        AddHit(r, false, View::Nav::SelectRow, {Action::PlayTrack, ref.first, ref.second, -1, tr.path}, true);

        RECT hBtn = Rc((float)(x0 + cw - 122), top + (kRowHeight - 28.0f) * 0.5f, 28.0f, 28.0f);
        bool liked = v.IsLiked(tr.path);
        bool hHover = Hover(hBtn);
        if (liked || hover) {
            if (hHover)
                Fill(F(hBtn), Mix(t.surface2, t.text, 0.10), 6.0f);
            Heart((hBtn.left + hBtn.right) * 0.5f, (hBtn.top + hBtn.bottom) * 0.5f, 13.0f,
                  liked ? t.accent : (hHover ? t.text : t.subtext), liked);
        }
        if (!tr.path.empty()) {
            AddHit(hBtn, true, View::Nav::ToggleTrackLike, {Action::LikeTrack, ref.first, ref.second, -1, tr.path}, true);
            RECT hClipped{};
            if (IntersectRect(&hClipped, &hBtn, &v.main_))
                v.track_heart_rects_.push_back(hClipped);
        }

        RECT btn = Rc((float)(x0 + cw - 36), top + (kRowHeight - 28.0f) * 0.5f, 28.0f, 28.0f);
        bool btnHover = Hover(btn);
        if (isUserList && !rec) {
            if (hover) {
                Fill(F(btn), Mix(t.surface2, t.text, btnHover ? 0.12 : 0.05), 6.0f);
                CloseIcon(btn.left + 14.0f, btn.top + 14.0f, 4.5f, btnHover ? t.text : t.subtext);
            }
            AddHit(btn, true, View::Nav::RemoveTrack, {Action::RemoveTrack, v.list_, ref.second, -1}, true);
        } else {
            bool added = (activeDest >= 0 && v.HasTrack(activeDest, tr.path));
            if (hover) {
                Fill(F(btn), Mix(t.surface2, t.text, (!added && btnHover) ? 0.12 : 0.05), 6.0f);
                if (added)
                    CheckIcon(btn.left + 14.0f, btn.top + 14.0f, t.subtext);
                else
                    PlusIcon(btn.left + 14.0f, btn.top + 14.0f, 5.0f, btnHover ? t.text : t.subtext);
            }
            if (!added && ref.first >= 0 && ref.second >= 0)
                AddHit(btn, true, View::Nav::AddTrack, {Action::AddTrack, -1, ref.second, ref.first}, true);
            else
                AddHit(btn, false, View::Nav::Home, {}, true);
        }
    }
}

void Painter::DrawPlaylist(const PlaylistItem& list, int listIndex)
{
    RECT headerRaw = Rc((float)x0, (float)y, (float)cw, 190.0f);
    IntersectRect(&v.playlist_header_rect_, &headerRaw, &v.main_);
    bool isUser = (list.kind == L"user" && listIndex >= 0);
    bool isArtist = (list.kind == L"artist");
    bool isAlbum = (list.kind == L"album");
    bool isMix = (list.kind == L"daily" || list.kind == L"mood" || list.kind == L"browse");
    bool isLiked = (listIndex == View::kLikedList);

    float covSide = (cw >= 520) ? 180.0f : 136.0f;
    RECT coverRc = Rc((float)x0, (float)y, covSide, covSide);
    IntersectRect(&v.playlist_cover_rect_, &coverRc, &v.main_);
    if (isLiked)
        LikedCover(F(coverRc), 6.0f, covSide * 0.35f);
    else if (list.kind == L"dj")
        DjCover(F(coverRc), 6.0f, covSide * 0.36f);
    else
        Cover(CoverKey(list), F(coverRc), isArtist ? covSide * 0.5f : 6.0f, ArtsOf(list));
    if (isUser) {
        if (Hover(coverRc)) {
            RectF scrim((REAL)coverRc.left + 10.0f, (REAL)coverRc.bottom - 34.0f, covSide - 20.0f, 24.0f);
            Fill(scrim, Mix(t.bg, t.surface2, 0.72), 6.0f);
            Text(L"Choose cover", 12.0f, true, t.text, scrim, StringAlignmentCenter, StringAlignmentCenter);
        }
        AddHit(coverRc, true, View::Nav::ChoosePlaylistCover, {Action::ChoosePlaylistCover, listIndex}, true);
    }

    float tx = (float)x0 + covSide + 24.0f;
    float titleMaxW = std::max(120.0f, (float)(cw - covSide - 24.0f));
    std::wstring kindLabel = isArtist ? L"Artist" : (isAlbum ? L"Album" : (isMix ? L"Mix" : L"Playlist"));
    float labelY = (float)y + std::max(10.0f, covSide - 122.0f);
    Text(kindLabel, 13.0f, true, t.text, RectF(tx, labelY, 300.0f, 18.0f));

    float titleSz = (cw >= 560) ? 44.0f : 32.0f;
    RECT titleRc = Rc(tx, labelY + 20.0f, titleMaxW, 62.0f);
    IntersectRect(&v.playlist_title_rect_, &titleRc, &v.main_);
    if (isUser && v.renaming_list_ == listIndex) {
        RectF box = F(titleRc);
        Fill(box, Mix(t.surface2, t.text, 0.08), 8.0f);
        Pen ring(Col(kHarbor), 1.6f);
        GraphicsPath ringPath;
        RoundPath(ringPath, box, 8.0f);
        g.DrawPath(&ring, &ringPath);
        float padX = 12.0f;
        std::wstring shown = v.rename_draft_.empty() ? L"Playlist name" : v.rename_draft_;
        Rgb draftCol = v.rename_draft_.empty() ? t.subtext : t.text;
        float fontSz = 30.0f;
        Text(shown, fontSz, true, draftCol, RectF(box.X + padX, box.Y, box.Width - padX * 2.0f, box.Height),
             StringAlignmentNear, StringAlignmentCenter);
        float caretX = box.X + padX +
                       std::min(box.Width - padX * 2.0f - 2.0f, CaretOffset(v.rename_draft_, fontSz, true));
        v.rename_caret_x_ = caretX;
        SolidBrush caretBrush(Col(t.text));
        g.FillRectangle(&caretBrush, caretX, box.Y + 14.0f, 2.0f, box.Height - 28.0f);
    } else {
        if (isUser && Hover(titleRc))
            Fill(F(titleRc), Mix(t.surface2, t.text, 0.05), 6.0f);
        Text(list.name, titleSz, true, t.text, RectF(tx, labelY + 22.0f, titleMaxW, 60.0f),
             StringAlignmentNear, StringAlignmentCenter);
        if (isUser)
            AddHit(titleRc, true, View::Nav::RenamePlaylistTitle, {Action::RenamePlaylist, listIndex}, true);
    }

    std::wstring meta = FormatPlaylistMeta(list);
    if ((isAlbum || isMix) && !list.subtitle.empty() && list.subtitle != L"Album" && list.subtitle != L"Mix")
        meta = list.subtitle + L" \x2022 " + meta;
    if (list.albumTagsPending)
        meta += L" \x2022 Reading track numbers\x2026";
    Text(meta, 13.0f, false, t.subtext, RectF(tx, labelY + 88.0f, titleMaxW, 20.0f));

    y += (int)covSide + 24;
    RECT play = Rc((float)x0, (float)y, 56.0f, 56.0f);
    v.playlist_play_rect_ = play;
    bool playingThis = (list.kind == L"dj" && v.dj_.enabled) ||
                       (listIndex >= 0 && v.playing_list_index_ == listIndex && v.now_.state == 2 && !v.dj_.enabled);
    PlayButton(F(play), Hover(play), playingThis);
    if (list.kind == L"dj") {
        if (v.dj_.ready)
            AddHit(play, true, View::Nav::ActivateDj, {Action::ActivateDj, listIndex, 0}, true);
    } else {
        AddHit(play, false, View::Nav::Home, {Action::PlayList, listIndex, 0}, true);
    }

    float ax = (float)play.right + 16.0f;
    float acy = (float)y + 28.0f;
    if (list.kind != L"dj") {
        RECT shufRc = Rc(ax, acy - 18.0f, 36.0f, 36.0f);
        v.playlist_shuffle_rect_ = shufRc;
        bool shufOn = !v.dj_.enabled && (v.now_.shuffleMode != ShuffleMode::Off);
        bool shufHover = !v.dj_.enabled && Hover(shufRc);
        if (shufHover)
            Fill(F(shufRc), Mix(t.surface2, t.text, 0.08), 18.0f);
        Rgb sCol = v.dj_.enabled ? Mix(t.surface2, t.subtext, 0.42)
                                 : (shufOn ? t.accent : (shufHover ? t.text : t.subtext));
        ShuffleIcon(ax + 18.0f, acy, sCol, !v.dj_.enabled && v.now_.shuffleMode == ShuffleMode::Smart);
        if (shufOn) {
            SolidBrush dot(Col(t.accent));
            g.FillEllipse(&dot, ax + 16.5f, acy + 10.0f, 3.0f, 3.0f);
        }
        if (!v.dj_.enabled)
            AddHit(shufRc, true, View::Nav::ToggleShuffle, {Action::ToggleShuffle, (int)v.now_.shuffleMode}, true);
        ax += 44.0f;
    }

    {
        RECT heartRc = Rc(ax, acy - 18.0f, 36.0f, 36.0f);
        v.playlist_save_rect_ = heartRc;
        bool saved = isMix ? v.IsListSaved(listIndex) : true;
        bool hHover = Hover(heartRc);
        if (hHover)
            Fill(F(heartRc), Mix(t.surface2, t.text, 0.08), 18.0f);
        Rgb hCol = saved ? t.accent : (hHover ? t.text : t.subtext);
        Heart(ax + 18.0f, acy, 18.0f, hCol, saved);
        if (isMix)
            AddHit(heartRc, true, View::Nav::ToggleSaveList, {Action::None, listIndex}, true);
        ax += 44.0f;
    }

    if (listIndex >= 0) {
        RECT moreRc = Rc(ax, acy - 18.0f, 36.0f, 36.0f);
        v.playlist_more_rect_ = moreRc;
        bool mHover = Hover(moreRc);
        if (mHover)
            Fill(F(moreRc), Mix(t.surface2, t.text, 0.08), 18.0f);
        MoreDotsIcon(ax + 18.0f, acy, mHover ? t.text : t.subtext);
        AddHit(moreRc, true, View::Nav::OpenPlaylistMenu, {Action::None, listIndex}, true);
        ax += 46.0f;
    }

    int afterActionY = y + 74;
    if ((list.kind == L"library" || isUser) && (x0 + cw - ax) >= 98.0f) {
        float bx = ax + 4.0f;
        float by = (float)y + 12.0f;
        float maxRight = (float)(x0 + cw);
        auto nextPill = [&](float pw) {
            if (bx > ax + 4.0f && bx + pw > maxRight) {
                bx = (float)x0;
                by += 42.0f;
            }
        };
        nextPill(96.0f);
        v.add_songs_rect_ = ActionPill(L"Add songs", bx, by, 96.0f, 32.0f, View::Nav::AddSongs, {Action::AddSongs, listIndex});
        bx += 104.0f;
        nextPill(96.0f);
        v.add_folder_rect_ = ActionPill(L"Add folder", bx, by, 96.0f, 32.0f, View::Nav::AddSongsFolder,
                                        {Action::AddSongsFolder, listIndex});
        afterActionY = std::max(afterActionY, (int)by + 50);
    }
    y = afterActionY;
    if (const View::ArtistAbout* about = isArtist ? v.AboutArtist(v.current_artist_) : nullptr) {
        const float textW = std::min(680.0f, (float)cw) - 32.0f;
        const float textH = AboutHeight(*about, textW);
        RectF card((REAL)x0, (REAL)y, textW + 32.0f, textH + 46.0f);
        Fill(card, t.surface2, 8.0f);
        Text(L"About the artist", 13.0f, true, t.subtext, RectF(card.X + 16.0f, card.Y + 12.0f, textW, 18.0f));
        AboutText(*about, card.X + 16.0f, card.Y + 36.0f, textW);
        y += (int)card.Height + 16;
    }
    if (isUser)
        v.track_row_rects_.assign(list.tracks.size(), RECT{});

    bool useSmart = (list.kind != L"dj" && listIndex >= 0 && v.now_.shuffleMode == ShuffleMode::Smart && !v.dj_.enabled);
    if (useSmart) {
        std::vector<QueueItem> display = v.PlaylistDisplayTracks(listIndex);
        if (display.empty()) {
            Text(L"No songs here yet.", 14.0f, false, t.subtext, RectF((REAL)x0, (REAL)y, (REAL)cw, 24.0f));
            y += 24;
            if (isUser)
                RecommendedSongs(listIndex);
            return;
        }
        std::vector<std::pair<int, int>> refs;
        refs.reserve(display.size());
        int origIdx = 0;
        auto findInLibrary = [&](const std::wstring& path) -> std::pair<int, int> {
            int libIdx = v.LibraryListIndex();
            if (libIdx >= 0) {
                const auto& libTrs = v.library.lists[libIdx].tracks;
                for (int j = 0; j < (int)libTrs.size(); ++j)
                    if (EqualsPathIgnoreCase(libTrs[j].path, path))
                        return {libIdx, j};
            }
            for (int li = 0; li < (int)v.library.lists.size(); ++li) {
                if (li == libIdx || li == listIndex || v.library.lists[li].kind == L"dj")
                    continue;
                const auto& trs = v.library.lists[li].tracks;
                for (int j = 0; j < (int)trs.size(); ++j)
                    if (EqualsPathIgnoreCase(trs[j].path, path))
                        return {li, j};
            }
            return {-1, -1};
        };
        for (const QueueItem& qi : display) {
            if (!qi.recommended)
                refs.push_back({listIndex, origIdx++});
            else
                refs.push_back(findInLibrary(qi.track.path));
        }
        TrackRows(refs, nullptr, &display);
        if (isUser)
            RecommendedSongs(listIndex);
        return;
    }

    std::vector<std::pair<int, int>> refs;
    for (int j = 0; j < (int)list.tracks.size(); ++j)
        refs.push_back({listIndex, j});
    if (refs.empty()) {
        Text(L"No songs here yet.", 14.0f, false, t.subtext, RectF((REAL)x0, (REAL)y, (REAL)cw, 24.0f));
        y += 24;
    } else {
        bool useOverride = (listIndex == View::kLikedList || listIndex == View::kAlbumList || listIndex == View::kArtistList);
        TrackRows(refs, useOverride ? &list : nullptr);
    }
    if (isUser)
        RecommendedSongs(listIndex);
}

// Spotify's "Recommended" under a playlist: songs that fit it, each with an Add button, and Refresh for others
void Painter::RecommendedSongs(int listIndex)
{
    const std::vector<TrackItem>& picks = v.PlaylistSuggestions(listIndex);
    if (picks.empty())
        return;
    y += 40;
    Text(L"Recommended", 22.0f, true, t.text, RectF((REAL)x0, (REAL)y, (REAL)cw, 30.0f));
    y += 32;
    Text(L"Based on what's in this playlist", 13.0f, false, t.subtext, RectF((REAL)x0, (REAL)y, (REAL)cw, 18.0f));
    y += 30;
    bool showAlbum = (cw >= 560);
    float textX = (float)x0 + 62.0f;
    float addW = 64.0f;
    float rightEdge = (float)(x0 + cw) - 12.0f - addW - 16.0f;
    float titleW = showAlbum ? (rightEdge - textX) * 0.55f : (rightEdge - textX);
    float albumX = textX + titleW + 12.0f;
    float albumW = rightEdge - albumX;
    for (const TrackItem& tr : picks) {
        int rowTop = y;
        y += kRowHeight;
        if (rowTop + kRowHeight <= v.main_.top || rowTop >= v.main_.bottom)
            continue;
        RECT r = Rc((float)x0, (float)rowTop, (float)cw, (float)kRowHeight);
        if (Hover(r))
            Fill(F(r), t.surface2, 6.0f);
        float top = (float)rowTop;
        Cover(tr.title, RectF((REAL)x0 + 10.0f, top + 8.0f, 40.0f, 40.0f), 4.0f,
              tr.art.empty() ? std::vector<std::wstring>{} : std::vector<std::wstring>{tr.art});
        Text(tr.title.empty() ? tr.path : tr.title, 14.0f, false, t.text, RectF(textX, top + 8.0f, titleW, 20.0f));
        Text(tr.artist, 13.0f, false, t.subtext, RectF(textX, top + 28.0f, titleW, 18.0f));
        if (showAlbum && albumW > 20.0f)
            Text(tr.album, 13.0f, false, t.subtext, RectF(albumX, top, albumW, (REAL)kRowHeight), StringAlignmentNear,
                 StringAlignmentCenter);
        ActionPill(L"Add", (float)(x0 + cw) - 12.0f - addW, top + (kRowHeight - 32.0f) * 0.5f, addW, 32.0f,
                   View::Nav::AddSuggestion, {Action::AddTrack, listIndex, -1, -1, tr.path});
    }
    y += 12;
    ActionPill(L"Refresh", (float)(x0 + cw) - 12.0f - 84.0f, (float)y, 84.0f, 32.0f, View::Nav::RefreshSuggestions,
               {Action::None, listIndex});
    y += 48;
}

void Painter::PlaylistPage()
{
    if (v.list_ < 0 || v.list_ >= (int)v.library.lists.size()) {
        Heading(L"Playlist not found", 24);
        return;
    }
    DrawPlaylist(v.library.lists[v.list_], v.list_);
}

void Painter::LikedPage()
{
    DrawPlaylist(v.LikedPlaylist(), View::kLikedList);
}

void Painter::AlbumPage()
{
    DrawPlaylist(v.AlbumPlaylist(), View::kAlbumList);
}

void Painter::ArtistPage()
{
    DrawPlaylist(v.ArtistPlaylist(v.current_artist_, v.artist_playlist_), View::kArtistList);
}
