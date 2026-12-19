#include "ui_internal.h"

using namespace ui_detail;

void View::CancelRowDrag()
{
    row_drag_armed_ = false;
    row_drag_list_ = -1;
    row_drag_from_ = -1;
    row_drag_to_ = -1;
    queue_drag_armed_ = false;
    queue_drag_section_ = 0;
    queue_drag_from_ = -1;
    queue_drag_to_ = -1;
    if (drag_ == Drag::PlaylistRow || drag_ == Drag::QueueRow)
        drag_ = Drag::None;
}

bool View::Wheel(int delta)
{
    CancelRowDrag();
    if (menu_.open) {
        CloseMenu();
        return true;
    }
    if (sleep_menu_open_) {
        CloseSleepMenu();
        return true;
    }
    if (PtInRect(&now_bar_rect_, mouse_))
        return false;
    if (lyrics_open()) {
        if (!PtInRect(&lyrics_panel_rect_, mouse_) || !lyrics_has_ || lyrics_.lines.empty())
            return false;
        int limit = std::max(0, lyrics_content_height_ - lyrics_view_height_);
        int next = std::max(0, std::min(limit, lyrics_scroll_ - delta / 2));
        bool changed = next != lyrics_scroll_;
        lyrics_scroll_ = next;
        lyrics_scroll_f_ = (float)next;
        lyrics_scroll_target_ = next;
        lyrics_scroll_anim_ = false;
        if (!lyrics_.plain)
            lyrics_manual_until_ = clock() + kLyricsManualPauseMs;
        return changed;
    }
    if (right_panel_ != RightPanel::None && !IsRectEmpty(&right_panel_rect_) && PtInRect(&right_panel_rect_, mouse_)) {
        if (right_panel_ == RightPanel::Connect) {
            int limit = std::max(0, device_content_height_ - device_view_height_);
            int next = std::max(0, std::min(limit, device_scroll_ - delta / 2));
            bool changed = next != device_scroll_;
            device_scroll_ = next;
            if (changed)
                LayoutConnectItems();
            return changed;
        }
        if (right_panel_ == RightPanel::Queue) {
            int limit = std::max(0, queue_content_height_ - queue_view_height_);
            int next = std::max(0, std::min(limit, queue_scroll_ - delta / 2));
            bool changed = next != queue_scroll_;
            queue_scroll_ = next;
            return changed;
        }
        if (right_panel_ == RightPanel::NowPlaying) {
            int limit = std::max(0, now_view_content_height_ - now_view_view_height_);
            int next = std::max(0, std::min(limit, now_view_scroll_ - delta / 2));
            bool changed = next != now_view_scroll_;
            now_view_scroll_ = next;
            return changed;
        }
    }
    if (side_view_open() && PtInRect(&sidebar_, mouse_)) {
        int limit = std::max(0, side_content_height_ - sidebar_view_height_);
        int next = std::max(0, std::min(limit, side_scroll_ - delta / 2));
        bool changed = next != side_scroll_;
        side_scroll_ = next;
        return changed;
    }
    if (PtInRect(&sidebar_, mouse_)) {
        int limit = std::max(0, sidebar_content_height_ - sidebar_view_height_);
        int next = std::max(0, std::min(limit, sidebar_scroll_ - delta / 2));
        bool changed = next != sidebar_scroll_;
        sidebar_scroll_ = next;
        return changed;
    }
    int limit = std::max(0, content_height_ - view_height_);
    int next = std::max(0, std::min(limit, scroll_ - delta / 2));
    bool changed = next != scroll_;
    scroll_ = next;
    return changed;
}

bool View::DragScrollbar(int y)
{
    for (const ScrollBar& bar : scrollbars_) {
        if (bar.scroll != drag_scroll_)
            continue;
        const float trackH = (float)(bar.area.bottom - bar.area.top) - 8.0f;
        const float thumbH = std::max(32.0f, trackH * bar.view / bar.content);
        const float room = trackH - thumbH;
        const float at = room > 0 ? ((float)(y - drag_grab_) - ((float)bar.area.top + 4.0f)) / room : 0.0f;
        const int next = (int)std::lround(std::clamp(at, 0.0f, 1.0f) * (bar.content - bar.view));
        const bool changed = next != *bar.scroll;
        *bar.scroll = next;
        return changed;
    }
    return false;
}

bool View::MouseMove(int x, int y, Action* action)
{
    if (action)
        *action = {};
    POINT before = mouse_;
    mouse_ = {x, y};
    if (drag_ == Drag::Scrollbar)
        return DragScrollbar(y);
    if (drag_ == Drag::Seek) {
        if (now_.duration > 0.0) {
            double nextPos = SliderFraction(x, seek_rect_) * now_.duration;
            bool changed = std::fabs(nextPos - now_.position) > 1e-4;
            now_.position = nextPos;
            lyrics_pos_tick_ = clock();
            if (action && changed)
                *action = {Action::Seek, -1, -1, -1, {}, now_.position, 0.0f};
            return changed;
        }
        return false;
    }
    if (drag_ == Drag::Volume) {
        float nextVol = (float)SliderFraction(x, volume_rect_);
        bool changed = std::fabs(nextVol - now_.volume) > 1e-4f;
        now_.volume = nextVol;
        if (action && changed)
            *action = {Action::SetVolume, -1, -1, -1, {}, 0.0, now_.volume};
        return changed;
    }
    if (drag_ == Drag::Setting) {
        bool changed = SetDraggedSetting(x, y);
        if (action && changed)
            *action = {drag_setting_ >= kDragColor ? Action::ChangeTheme : Action::ChangeSound};
        return changed;
    }
    bool startedRowDrag = false;
    if (row_drag_armed_ && drag_ == Drag::None && std::abs(y - row_drag_start_y_) >= 4) {
        drag_ = Drag::PlaylistRow;
        row_drag_y_ = y;
        startedRowDrag = true;
    }
    bool startedQueueDrag = false;
    if (queue_drag_armed_ && drag_ == Drag::None && std::abs(y - queue_drag_start_y_) >= 4) {
        drag_ = Drag::QueueRow;
        queue_drag_y_ = y;
        startedQueueDrag = true;
    }
    auto nearestRowIndex = [](const std::vector<RECT>& rects, int py, int fallback) -> int {
        if (rects.empty())
            return fallback;
        int bestIdx = fallback;
        int bestDist = INT_MAX;
        for (int i = 0; i < (int)rects.size(); ++i) {
            if (IsRectEmpty(&rects[i]))
                continue;
            int mid = (rects[i].top + rects[i].bottom) / 2;
            int dist = std::abs(py - mid);
            if (dist < bestDist) {
                bestDist = dist;
                bestIdx = i;
            }
        }
        return bestIdx;
    };
    if (drag_ == Drag::PlaylistRow) {
        int beforeTo = row_drag_to_;
        int beforeY = row_drag_y_;
        row_drag_y_ = y;
        row_drag_to_ = nearestRowIndex(track_row_rects_, y, row_drag_to_);
        return startedRowDrag || row_drag_to_ != beforeTo || row_drag_y_ != beforeY;
    }
    if (drag_ == Drag::QueueRow) {
        int beforeTo = queue_drag_to_;
        int beforeY = queue_drag_y_;
        queue_drag_y_ = y;
        const std::vector<RECT>& rects = (queue_drag_section_ == 0) ? queue_next_rects_ : queue_upcoming_rects_;
        queue_drag_to_ = nearestRowIndex(rects, y, queue_drag_to_);
        return startedQueueDrag || queue_drag_to_ != beforeTo || queue_drag_y_ != beforeY;
    }
    if (menu_.open) {
        auto menuHover = [&](POINT p, int* outSub) -> int {
            if (menu_.submenuOpen) {
                for (int i = 0; i < (int)menu_.subItems.size(); ++i) {
                    if (PtInRect(&menu_.subItems[i].rect, p)) {
                        *outSub = i;
                        return -1;
                    }
                }
            }
            *outSub = -1;
            for (int i = 0; i < (int)menu_.mainItems.size(); ++i) {
                if (PtInRect(&menu_.mainItems[i].rect, p))
                    return i;
            }
            return -1;
        };
        int subBefore = -1, subAfter = -1;
        int mainBefore = menuHover(before, &subBefore);
        int mainAfter = menuHover(mouse_, &subAfter);
        bool openSubBefore = menu_.submenuOpen;
        if (mainAfter >= 0 && menu_.mainItems[mainAfter].cmd == MenuCmd::AddToPlaylistSubmenu)
            menu_.submenuOpen = true;
        else if (menu_.submenuOpen && PtInRect(&menu_.subRect, mouse_))
            menu_.submenuOpen = true;
        else if (PtInRect(&menu_.mainRect, mouse_))
            menu_.submenuOpen = false;
        return openSubBefore != menu_.submenuOpen || mainBefore != mainAfter || subBefore != subAfter;
    }
    if (sleep_menu_open_) {
        auto sleepHover = [&](POINT p) -> int {
            for (int i = 0; i < (int)sleep_options_.size(); ++i)
                if (!IsRectEmpty(&sleep_options_[i].rect) && PtInRect(&sleep_options_[i].rect, p))
                    return i;
            return -1;
        };
        return sleepHover(before) != sleepHover(mouse_);
    }
    auto hover = [&](POINT p) -> int {
        for (int i = (int)hits_.size() - 1; i >= 0; --i)
            if (PtInRect(&hits_[i].rect, p))
                return i;
        return -1;
    };
    return hover(before) != hover(mouse_);
}

bool View::MouseUp(int x, int y, Action* action)
{
    *action = {};
    mouse_ = {x, y};
    if (drag_ == Drag::Scrollbar) {
        drag_ = Drag::None;
        drag_scroll_ = nullptr;
        return true;
    }
    if (drag_ == Drag::Seek) {
        drag_ = Drag::None;
        if (now_.duration > 0.0) {
            now_.position = SliderFraction(x, seek_rect_) * now_.duration;
            lyrics_pos_tick_ = clock();
            *action = {Action::Seek, -1, -1, -1, {}, now_.position, 0.0f};
        }
        return true;
    }
    if (drag_ == Drag::Volume) {
        drag_ = Drag::None;
        now_.volume = (float)SliderFraction(x, volume_rect_);
        *action = {Action::SetVolume, -1, -1, -1, {}, 0.0, now_.volume};
        return true;
    }
    if (drag_ == Drag::Setting) {
        drag_ = Drag::None;
        drag_setting_ = -1;
        return true;
    }
    if (drag_ == Drag::PlaylistRow) {
        int listIdx = row_drag_list_;
        int from = row_drag_from_;
        int to = row_drag_to_;
        drag_ = Drag::None;
        row_drag_armed_ = false;
        row_drag_list_ = -1;
        row_drag_from_ = -1;
        row_drag_to_ = -1;
        if (listIdx >= 0 && listIdx < (int)library.lists.size() && library.lists[listIdx].kind == L"user" &&
            from >= 0 && to >= 0 && from < (int)library.lists[listIdx].tracks.size() &&
            to < (int)library.lists[listIdx].tracks.size() && from != to) {
            auto& trs = library.lists[listIdx].tracks;
            TrackItem moved = std::move(trs[from]);
            trs.erase(trs.begin() + from);
            trs.insert(trs.begin() + to, std::move(moved));
            selected_list_ = listIdx;
            selected_track_ = to;
            selected_path_ = trs[to].path;
            ClearBrowseTileCache();
            LibraryChanged();
            if (now_.shuffleMode == ShuffleMode::Smart && !dj_.enabled && smart_list_index_ == listIdx)
                RefreshSmartPicks(listIdx);
            *action = {Action::ReorderTrack, listIdx, from, to, selected_path_};
        }
        return true;
    }
    if (drag_ == Drag::QueueRow) {
        int sec = queue_drag_section_;
        int from = queue_drag_from_;
        int to = queue_drag_to_;
        drag_ = Drag::None;
        queue_drag_armed_ = false;
        queue_drag_section_ = 0;
        queue_drag_from_ = -1;
        queue_drag_to_ = -1;
        std::vector<QueueItem>& vec = (sec == 0) ? queue_next_ : queue_upcoming_;
        if (from >= 0 && to >= 0 && from < (int)vec.size() && to < (int)vec.size() && from != to) {
            QueueItem moved = std::move(vec[from]);
            vec.erase(vec.begin() + from);
            vec.insert(vec.begin() + to, std::move(moved));
            *action = {Action::QueueReorder, sec, from, to, vec[to].track.path};
        }
        return true;
    }
    row_drag_armed_ = false;
    queue_drag_armed_ = false;
    return false;
}

bool View::QueueSong(Action* action)
{
    *action = {};
    PlaylistItem scratch;
    const TrackItem* song = nullptr;
    int list = selected_list_, track = selected_track_;
    for (const RowHit& row : row_hits_)
        if (PtInRect(&row.rect, mouse_)) {
            song = &row.item;
            list = row.list;
            track = row.track;
        }
    if (!song && track >= 0) {
        const PlaylistItem* from = ResolvePlaylist(list, &scratch);
        if (from && list == kAlbumList) {
            auto it = std::find_if(from->tracks.begin(), from->tracks.end(), [&](const TrackItem& item) {
                return EqualsPathIgnoreCase(item.path, selected_path_);
            });
            if (it != from->tracks.end())
                song = &*it;
        } else if (from && track < (int)from->tracks.size()) {
            song = &from->tracks[track];
        }
    }
    if (!song || song->path.empty())
        return false;
    queue_next_.push_back({*song, false});
    *action = {Action::AddToQueue, list, track, -1, song->path};
    return true;
}

bool View::Click(int x, int y, Action* action)
{
    *action = {};
    search_focused_ = false;
    scrobble_focus_ = 0;
    CancelRowDrag();
    POINT p{x, y};
    if (renaming_list_ >= 0) {
        if (!IsRectEmpty(&playlist_title_rect_) && PtInRect(&playlist_title_rect_, p))
            return false;
        CommitRename(action);
        return true;
    }
    if (menu_.open)
        return ClickMenu(p, action);
    if (sleep_menu_open_)
        return ClickSleepMenu(p, action);

    for (int i = (int)scrollbars_.size() - 1; i >= 0; --i) {
        const ScrollBar& bar = scrollbars_[i];
        if (!PtInRect(&bar.strip, p))
            continue;
        const float trackH = (float)(bar.area.bottom - bar.area.top) - 8.0f;
        const float thumbH = std::max(32.0f, trackH * bar.view / bar.content);
        const float thumbTop = (float)bar.area.top + 4.0f + (trackH - thumbH) * *bar.scroll / (bar.content - bar.view);
        drag_ = Drag::Scrollbar;
        drag_scroll_ = bar.scroll;
        // on the thumb it moves with the pointer from where it was taken; on the track the thumb's middle goes to the pointer
        drag_grab_ = (y >= thumbTop && y <= thumbTop + thumbH) ? (int)(y - thumbTop) : (int)(thumbH / 2);
        DragScrollbar(y);
        return true;
    }

    for (int i = (int)hits_.size() - 1; i >= 0; --i) {
        const Hit& hit = hits_[i];
        if (!PtInRect(&hit.rect, p))
            continue;
        return ClickHit(hit, x, y, action);
    }
    return false;
}

bool View::ClickHit(const Hit& hit, int x, int y, Action* action)
{
    if (hit.nav == Nav::SelectRow) {
        selected_list_ = hit.action.list;
        selected_track_ = hit.action.track;
        selected_path_ = hit.action.path;
        if (page_ == Page::Playlist && list_ >= 0 && list_ < (int)library.lists.size() &&
            library.lists[list_].kind == L"user" && hit.action.list == list_ && hit.action.track >= 0) {
            row_drag_armed_ = true;
            row_drag_list_ = list_;
            row_drag_from_ = hit.action.track;
            row_drag_to_ = hit.action.track;
            row_drag_start_y_ = y;
            row_drag_y_ = y;
        }
        return true;
    }
    if (hit.nav == Nav::QueueSelect) {
        queue_drag_armed_ = true;
        queue_drag_section_ = hit.action.list;
        queue_drag_from_ = hit.action.track;
        queue_drag_to_ = hit.action.track;
        queue_drag_start_y_ = y;
        queue_drag_y_ = y;
        return true;
    }
    if (!hit.navigates) {
        *action = hit.action;
        if (hit.action.type == Action::PlayList && hit.action.list >= 0) {
            playing_list_index_ = hit.action.list;
            if (now_.shuffleMode == ShuffleMode::Smart && !dj_.enabled)
                RefreshSmartPicks(playing_list_index_);
        }
        return false;
    }
    if (page_ == Page::Visualizer && settings_.visualizer) {
        bool listOk = hit.action.list >= 0 && hit.action.list < (int)library.lists.size();
        if (hit.nav == Nav::OpenList && listOk) {
            side_view_ = SideView::List;
            side_list_ = hit.action.list;
            side_scroll_ = 0;
            *action = {Action::OpenList, hit.action.list, -1, -1, library.lists[hit.action.list].name};
            return true;
        }
        if (hit.nav == Nav::OpenLibrary || hit.nav == Nav::Liked) {
            side_view_ = SideView::List;
            side_list_ = hit.nav == Nav::Liked ? kLikedList : EnsureLibraryList();
            side_scroll_ = 0;
            return true;
        }
        if (hit.nav == Nav::Search || hit.nav == Nav::Browse) {
            side_view_ = SideView::Search;
            side_scroll_ = 0;
            search_focused_ = true;
            return true;
        }
    }
    switch (hit.nav) {
    case Nav::CloseSideView:
        side_view_ = SideView::None;
        return true;
    case Nav::Home:
        query_.clear();
        Go(Page::Home, -1);
        break;
    case Nav::Search:
        Go(Page::Search, -1);
        search_focused_ = true;
        break;
    case Nav::ClearSearch:
        search_focused_ = true;
        query_.clear();
        scroll_ = 0;
        break;
    case Nav::Browse:
        query_.clear();
        Go(Page::Search, -1);
        break;
    case Nav::OpenList:
        Go(Page::Playlist, hit.action.list);
        if (hit.action.list >= 0 && hit.action.list < (int)library.lists.size())
            *action = {Action::OpenList, hit.action.list, -1, -1, library.lists[hit.action.list].name};
        break;
    case Nav::Liked:
        Go(Page::Liked, kLikedList);
        break;
    case Nav::Back:
        GoBack();
        break;
    case Nav::Forward:
        GoForward();
        break;
    case Nav::AppMenu:
        CloseSleepMenu();
        menu_.open = true;
        menu_.submenuOpen = false;
        menu_.kind = MenuKind::App;
        menu_.list = -1;
        menu_.track = -1;
        menu_.item = {};
        menu_.x = menu_btn_rect_.left;
        menu_.y = menu_btn_rect_.bottom + 6;
        LayoutMenu();
        return true;
    case Nav::OpenPlaylistMenu:
        CloseSleepMenu();
        menu_.open = true;
        menu_.submenuOpen = false;
        menu_.kind = MenuKind::ListOptions;
        menu_.list = hit.action.list;
        menu_.track = -1;
        menu_.item = {};
        menu_.x = playlist_more_rect_.left;
        menu_.y = playlist_more_rect_.bottom + 6;
        LayoutMenu();
        return true;
    case Nav::NewPlaylist: {
        int created = CreateUserPlaylist();
        Go(Page::Playlist, created);
        *action = {Action::NewPlaylist, created, -1, -1};
        break;
    }
    case Nav::AddTrack: {
        int srcList = hit.action.sourceList;
        int srcTrack = hit.action.track;
        PlaylistItem scratch;
        const PlaylistItem* srcPlaylist = ResolvePlaylist(srcList, &scratch);
        if (srcPlaylist && srcTrack >= 0 && srcTrack < (int)srcPlaylist->tracks.size()) {
            TrackItem src = srcPlaylist->tracks[srcTrack];
            int dest = ActiveUserList();
            if (dest < 0)
                dest = CreateUserPlaylist();
            if (!HasTrack(dest, src.path)) {
                library.lists[dest].tracks.push_back(src);
                ClearBrowseTileCache();
                LibraryChanged();
                if (now_.shuffleMode == ShuffleMode::Smart && !dj_.enabled && smart_list_index_ == dest)
                    RefreshSmartPicks(dest);
                *action = {Action::AddTrack, dest, srcTrack, srcList, src.path};
            }
        }
        break;
    }
    case Nav::RemoveTrack: {
        int listIdx = hit.action.list;
        int trackIdx = hit.action.track;
        if (listIdx >= 0 && listIdx < (int)library.lists.size() &&
            library.lists[listIdx].kind == L"user" &&
            trackIdx >= 0 && trackIdx < (int)library.lists[listIdx].tracks.size()) {
            library.lists[listIdx].tracks.erase(library.lists[listIdx].tracks.begin() + trackIdx);
            ClearBrowseTileCache();
            LibraryChanged();
            if (now_.shuffleMode == ShuffleMode::Smart && !dj_.enabled && smart_list_index_ == listIdx)
                RefreshSmartPicks(listIdx);
            if (selected_list_ == listIdx) {
                if (selected_track_ == trackIdx)
                    ClearSelection();
                else if (selected_track_ > trackIdx)
                    --selected_track_;
            }
            *action = {Action::RemoveTrack, listIdx, trackIdx, -1};
        }
        break;
    }
    case Nav::ToggleTrackLike:
        ToggleLikePath(hit.action.path, hit.action.list, hit.action.track, action);
        return true;
    case Nav::OpenDj:
        if (!dj_.ready)
            break;
        Go(Page::Dj, -1);
        if (!dj_.enabled) {
            dj_.enabled = true;
            dj_.speaking = false;
            dj_.level = 0.0;
            dj_.caption.clear();
            dj_.captionAge = 0.0;
            dj_.setActive = (DjListIndex() >= 0);
            now_.shuffle = false;
            now_.shuffleMode = ShuffleMode::Off;
            ClearSmartPicks();
            *action = {Action::ActivateDj, DjListIndex(), 0, -1};
        }
        break;
    case Nav::ActivateDj:
        if (!dj_.ready)
            break;
        Go(Page::Dj, -1);
        dj_.enabled = true;
        dj_.speaking = false;
        dj_.level = 0.0;
        dj_.caption.clear();
        dj_.captionAge = 0.0;
        dj_.setActive = (DjListIndex() >= 0);
        now_.shuffle = false;
        now_.shuffleMode = ShuffleMode::Off;
        ClearSmartPicks();
        *action = hit.action;
        break;
    case Nav::DeactivateDj:
        dj_.enabled = false;
        dj_.speaking = false;
        dj_.level = 0.0;
        dj_.caption.clear();
        dj_.captionAge = 0.0;
        dj_.setActive = false;
        *action = {Action::ToggleDj, -1, -1, -1};
        break;
    case Nav::ToggleDj:
        if (!dj_.ready)
            return false;
        dj_.enabled = !dj_.enabled;
        dj_.speaking = false;
        dj_.level = 0.0;
        dj_.caption.clear();
        dj_.captionAge = 0.0;
        dj_.setActive = dj_.enabled && (DjListIndex() >= 0);
        if (dj_.enabled) {
            now_.shuffle = false;
            now_.shuffleMode = ShuffleMode::Off;
            ClearSmartPicks();
        }
        *action = {Action::ToggleDj, -1, -1, -1};
        break;
    case Nav::OpenPhoneSync:
        Go(Page::PhoneSync, -1);
        *action = {Action::StartPhoneSync};
        break;
    case Nav::SelectStatsPeriod:
        if (stats_period_ != hit.action.list || stats.step == ListeningStats::Failed) {
            stats_period_ = hit.action.list;
            scroll_ = 0;
            stats = {};
            *action = {Action::LoadStats};
        }
        break;
    case Nav::ToggleCrossfade:
        settings_.crossfade = !settings_.crossfade;
        *action = {Action::ToggleCrossfade};
        break;
    case Nav::ToggleEqualizer:
        settings_.equalizer = !settings_.equalizer;
        *action = {Action::ToggleEqualizer};
        break;
    case Nav::ToggleExclusive:
        settings_.exclusive = !settings_.exclusive;
        *action = {Action::ChangeSound};
        return true;
    case Nav::ToggleAnimations:
        settings_.animations = !settings_.animations;
        animations_enabled = settings_.animations;
        *action = {Action::ToggleAnimations};
        break;
    case Nav::FocusScrobbleToken:
        scrobble_focus_ = 1;
        return true;
    case Nav::ScrobbleConnect:
        scrobble.step = ScrobbleState::Working;
        scrobble.error.clear();
        *action = hit.action;
        return true;
    case Nav::ScrobbleSetOn:
        scrobble.on = !scrobble.on;
        *action = {Action::ScrobbleSetOn, -1, scrobble.on ? 1 : 0};
        return true;
    case Nav::ScrobbleDisconnect:
        scrobble = {};
        *action = {Action::ScrobbleDisconnect};
        return true;
    case Nav::OpenScrobbleTokenPage:
        *action = {Action::OpenLink, -1, -1, -1, L"https://listenbrainz.org/settings/"};
        return true;
    case Nav::ToggleDiscord:
        settings_.discord = !settings_.discord;
        *action = {Action::ToggleDiscord};
        break;
    case Nav::ToggleVisualizer:
        settings_.visualizer = !settings_.visualizer;
        *action = {Action::ToggleVisualizer};
        break;
    case Nav::ToggleOnline:
        settings_.online = !settings_.online;
        *action = {Action::ToggleOnline};
        break;
    case Nav::AddMusicFolder:
        *action = {Action::AddMusicFolder};
        break;
    case Nav::RemoveMusicFolder:
        if (hit.action.track >= 0 && hit.action.track < (int)settings_.musicDirs.size()) {
            settings_.musicDirs.erase(settings_.musicDirs.begin() + hit.action.track);
            *action = {Action::RemoveMusicFolder, -1, hit.action.track, -1};
        }
        break;
    case Nav::DragSetting:
        drag_ = Drag::Setting;
        drag_setting_ = hit.action.track;
        if (drag_setting_ >= 0 && drag_setting_ < 20) {
            eq_selected_ = drag_setting_;
            eq_press_x_ = x;
        }
        SetDraggedSetting(x, y);
        *action = {drag_setting_ >= kDragColor ? Action::ChangeTheme : Action::ChangeSound};
        return true;
    case Nav::EqualizerPreset:
        settings_.bands = kEqualizerPresets[hit.action.track].bands;
        settings_.eqHz = SettingsState{}.eqHz;
        settings_.eqQ = SettingsState{}.eqQ;
        settings_.eqType = SettingsState{}.eqType;
        settings_.eqCount = SettingsState{}.eqCount;
        eq_selected_ = 0;
        settings_.equalizer = true;
        *action = {Action::ChangeSound};
        return true;
    case Nav::SettingsTab:
        if (settings_tab_ != hit.action.track) {
            settings_tab_ = hit.action.track;
            Wheel(100000);  // the other tab starts at its top
        }
        return true;
    case Nav::CycleEqShape: {
        const int i = std::max(0, std::min(settings_.eqCount - 1, eq_selected_));
        settings_.eqType[i] = (settings_.eqType[i] + 1) % 3;
        settings_.eqQ[i] = settings_.eqType[i] ? 0.70710678f : 1.41421356f;
        *action = {Action::ChangeSound};
        return true;
    }
    case Nav::AddEqPoint: {
        const RECT& graph = setting_eq_graph_rect_;
        if (settings_.eqCount >= 20 || graph.right <= graph.left)
            return false;
        const int i = settings_.eqCount++;
        const double across = std::max(0.0, std::min(1.0, (double)(x - graph.left) / (graph.right - graph.left)));
        settings_.eqHz[i] = (float)std::round(20.0 * std::pow(1000.0, across));
        settings_.eqQ[i] = midnight_audio::kPeakQ;
        settings_.eqType[i] = midnight_audio::kPeak;
        settings_.bands[i] = 0;
        settings_.bands[i] = EqGainFor(i, EqDb(y));
        settings_.equalizer = true;
        eq_selected_ = drag_setting_ = i;  // and it can be dragged straight away
        eq_press_x_ = x;
        drag_ = Drag::Setting;
        *action = {Action::ChangeSound};
        return true;
    }
    case Nav::RemoveEqPoint: {
        const int gone = eq_selected_;
        if (gone < 10 || gone >= settings_.eqCount)
            return false;
        for (int i = gone; i + 1 < settings_.eqCount; ++i) {
            settings_.eqHz[i] = settings_.eqHz[i + 1];
            settings_.eqQ[i] = settings_.eqQ[i + 1];
            settings_.eqType[i] = settings_.eqType[i + 1];
            settings_.bands[i] = settings_.bands[i + 1];
        }
        const int last = --settings_.eqCount;
        settings_.eqHz[last] = SettingsState{}.eqHz[last];
        settings_.eqQ[last] = midnight_audio::kPeakQ;
        settings_.eqType[last] = midnight_audio::kPeak;
        settings_.bands[last] = 0;
        eq_selected_ = gone - 1;
        *action = {Action::ChangeSound};
        return true;
    }
    case Nav::ColorTarget:
        color_target_ = hit.action.track;
        return true;
    case Nav::ResetColors:
        theme = Theme{};
        *action = {Action::ChangeTheme};
        return true;
    case Nav::ToggleDither:
        settings_.dither = !settings_.dither;
        *action = {Action::ChangeSound};
        return true;
    case Nav::ToggleAutoPreamp:
        settings_.autoPreamp = !settings_.autoPreamp;
        *action = {Action::ChangeSound};
        return true;
    case Nav::ToggleLevelling:
        settings_.levelling = !settings_.levelling;
        *action = {Action::ChangeSound};
        return true;
    case Nav::ToggleStartWithWindows:
        settings_.startWithWindows = !settings_.startWithWindows;
        *action = {Action::ChangeSound};
        return true;
    case Nav::OpenLibrary:
        Go(Page::Playlist, EnsureLibraryList());
        break;
    case Nav::AddSongs:
        *action = {Action::AddSongs, hit.action.list};
        break;
    case Nav::HomeAddMenu:
        CloseSleepMenu();
        menu_.open = true;
        menu_.submenuOpen = false;
        menu_.kind = MenuKind::HomeAdd;
        menu_.list = -1;
        menu_.track = -1;
        menu_.item = {};
        menu_.x = home_add_rect_.right - kMenuMainW;
        menu_.y = home_add_rect_.bottom + 6;
        return true;
    case Nav::AddSongsFolder:
        *action = {Action::AddSongsFolder, hit.action.list};
        break;
    case Nav::ToggleShuffle: {
        if (dj_.enabled)
            return false;
        if (now_.shuffleMode == ShuffleMode::Off) {
            now_.shuffleMode = ShuffleMode::On;
            now_.shuffle = true;
            ClearSmartPicks();
        } else if (now_.shuffleMode == ShuffleMode::On) {
            now_.shuffleMode = ShuffleMode::Smart;
            now_.shuffle = true;
            int target = playing_list_index_ >= 0 ? playing_list_index_
                                                   : (page_ == Page::Playlist ? list_ : LibraryListIndex());
            RefreshSmartPicks(target);
        } else {
            now_.shuffleMode = ShuffleMode::Off;
            now_.shuffle = false;
            ClearSmartPicks();
        }
        *action = {Action::ToggleShuffle, (int)now_.shuffleMode, -1, -1};
        break;
    }
    case Nav::ToggleRepeat:
        now_.repeat = !now_.repeat;
        *action = {Action::ToggleRepeat, -1, -1, -1};
        break;
    case Nav::ToggleNowView:
        ToggleRightPanel(RightPanel::NowPlaying);
        *action = {Action::ToggleNowView, -1, -1, -1};
        break;
    case Nav::ToggleQueue:
        ToggleRightPanel(RightPanel::Queue);
        *action = {Action::ToggleQueue, -1, -1, -1};
        break;
    case Nav::OpenQueueFromNowView:
        OpenRightPanel(RightPanel::Queue);
        *action = {Action::ToggleQueue, -1, -1, -1};
        break;
    case Nav::OpenMiniPlayer:
        if (!mini_player_open_)
            *action = {Action::OpenMiniPlayer};
        break;
    case Nav::CloseRightPanel: {
        RightPanel was = right_panel_;
        CloseRightPanel();
        if (was == RightPanel::NowPlaying)
            *action = {Action::ToggleNowView, -1, -1, -1};
        else if (was == RightPanel::Queue)
            *action = {Action::ToggleQueue, -1, -1, -1};
        break;
    }
    case Nav::QueueRemove: {
        int sec = hit.action.list;
        int idx = hit.action.track;
        std::vector<QueueItem>& vec = (sec == 0) ? queue_next_ : queue_upcoming_;
        if (idx >= 0 && idx < (int)vec.size())
            vec.erase(vec.begin() + idx);
        *action = {Action::QueueRemove, sec, idx, -1, hit.action.path};
        break;
    }
    case Nav::QueueClear:
        queue_next_.clear();
        *action = {Action::QueueClear, -1, -1, -1};
        break;
    case Nav::ToggleSleepMenu:
        CloseMenu();
        sleep_menu_open_ = !sleep_menu_open_;
        LayoutSleepMenu();
        return true;
    case Nav::ToggleLyrics:
        ToggleLyricsPage();
        *action = {Action::ToggleLyrics, -1, -1, -1};
        break;
    case Nav::LyricsEarlier:
        return NudgeLyricOffset(kLyricsOffsetStepSeconds, action);
    case Nav::LyricsLater:
        return NudgeLyricOffset(-kLyricsOffsetStepSeconds, action);
    case Nav::LyricsResetOffset:
        return ResetLyricOffset(action);
    case Nav::SeekLyric:
        SeekToLyric(hit.action.position, action);
        return true;
    case Nav::Seek:
        if (now_.duration > 0.0) {
            drag_ = Drag::Seek;
            now_.position = SliderFraction(x, seek_rect_) * now_.duration;
            lyrics_pos_tick_ = clock();
            *action = {Action::Seek, -1, -1, -1, {}, now_.position, 0.0f};
            return true;
        }
        return false;
    case Nav::SetVolume:
        drag_ = Drag::Volume;
        now_.volume = (float)SliderFraction(x, volume_rect_);
        *action = {Action::SetVolume, -1, -1, -1, {}, 0.0, now_.volume};
        return true;
    case Nav::ProfileMenu:
        CloseSleepMenu();
        menu_.open = true;
        menu_.submenuOpen = false;
        menu_.kind = MenuKind::Profile;
        menu_.list = -1;
        menu_.track = -1;
        menu_.item = {};
        menu_.x = avatar_rect_.right - kMenuMainW;
        menu_.y = avatar_rect_.bottom + 6;
        LayoutMenu();
        return true;
    case Nav::ToggleConnectPanel:
        ToggleRightPanel(RightPanel::Connect);
        return true;
    case Nav::SelectConnectDevice: {
        std::wstring chosen = hit.action.path;
        current_output_ = chosen;
        LayoutConnectItems();
        *action = {Action::SelectOutput, -1, -1, -1, std::move(chosen)};
        return true;
    }
    case Nav::ToggleBarLike:
        return ToggleBarLike(action);
    case Nav::RenamePlaylistTitle:
        StartRename(hit.action.list);
        return true;
    case Nav::ChoosePlaylistCover:
        *action = {Action::ChoosePlaylistCover, hit.action.list, -1, -1};
        return true;
    case Nav::ToggleLibraryCollapse:
        library_collapsed_ = !library_collapsed_;
        sidebar_scroll_ = 0;
        return true;
    case Nav::FilterLibrary:
        library_filter_ = (LibraryFilter)hit.action.list;
        sidebar_scroll_ = 0;
        return true;
    case Nav::CycleLibrarySort:
        library_sort_ = (library_sort_ == LibrarySort::Recents) ? LibrarySort::Alphabetical : LibrarySort::Recents;
        sidebar_scroll_ = 0;
        return true;
    case Nav::ToggleLibrarySearch:
        if (library_search_open_)
            ClearLibrarySearch();
        else {
            library_search_open_ = true;
            sidebar_scroll_ = 0;
        }
        return true;
    case Nav::OpenArtist:
        OpenArtistPage(hit.action.path);
        return true;
    case Nav::OpenAlbum:
        OpenAlbumPage(hit.action.path);
        return true;
    case Nav::ToggleShowAllShelf:
        expanded_shelf_ = (expanded_shelf_ == hit.action.list) ? -1 : hit.action.list;
        return true;
    case Nav::ToggleSaveList:
        ToggleSaveList(hit.action.list);
        return true;
    case Nav::AddSuggestion: {
        int dest = hit.action.list;
        if (dest >= 0 && dest < (int)library.lists.size() && library.lists[dest].kind == L"user" &&
            !hit.action.path.empty() && !HasTrack(dest, hit.action.path)) {
            for (const TrackItem& tr : suggestions_) {
                if (tr.path != hit.action.path)
                    continue;
                library.lists[dest].tracks.push_back(tr);
                ClearBrowseTileCache();
                LibraryChanged();
                if (now_.shuffleMode == ShuffleMode::Smart && !dj_.enabled && smart_list_index_ == dest)
                    RefreshSmartPicks(dest);
                *action = {Action::AddTrack, dest, -1, -1, tr.path};
                break;
            }
        }
        return true;
    }
    case Nav::RefreshSuggestions:
        ++suggest_page_;
        suggest_version_ = 0;
        return true;
    default:
        break;
    }
    return true;
}

bool View::DoubleClick(int x, int y, Action* action)
{
    *action = {};
    CancelRowDrag();
    if (menu_.open) {
        CloseMenu();
        return true;
    }
    if (sleep_menu_open_) {
        CloseSleepMenu();
        return true;
    }
    POINT p{x, y};
    for (int i = (int)hits_.size() - 1; i >= 0; --i) {
        const Hit& hit = hits_[i];
        if (!PtInRect(&hit.rect, p))
            continue;
        if (hit.nav == Nav::SelectRow) {
            selected_list_ = hit.action.list;
            selected_track_ = hit.action.track;
            selected_path_ = hit.action.path;
            if (hit.action.list >= 0) {
                playing_list_index_ = hit.action.list;
                if (now_.shuffleMode == ShuffleMode::Smart && !dj_.enabled)
                    RefreshSmartPicks(playing_list_index_);
            } else if (hit.action.list == kLikedList) {
                playing_list_index_ = kLikedList;
            }
            *action = hit.action;
            return true;
        }
        if (hit.nav == Nav::QueueSelect) {
            *action = {Action::QueuePlay, hit.action.list, hit.action.track, -1, hit.action.path};
            return true;
        }
        if (hit.nav == Nav::ToggleShuffle) {
            if (dj_.enabled)
                return false;
            if (now_.shuffleMode == ShuffleMode::Off) {
                now_.shuffleMode = ShuffleMode::On;
                now_.shuffle = true;
                ClearSmartPicks();
            } else if (now_.shuffleMode == ShuffleMode::On) {
                now_.shuffleMode = ShuffleMode::Smart;
                now_.shuffle = true;
                int target = playing_list_index_ >= 0 ? playing_list_index_
                                                       : (page_ == Page::Playlist ? list_ : LibraryListIndex());
                RefreshSmartPicks(target);
            } else {
                now_.shuffleMode = ShuffleMode::Off;
                now_.shuffle = false;
                ClearSmartPicks();
            }
            *action = {Action::ToggleShuffle, (int)now_.shuffleMode, -1, -1};
            return true;
        }
        if (hit.nav == Nav::ToggleRepeat) {
            now_.repeat = !now_.repeat;
            *action = {Action::ToggleRepeat, -1, -1, -1};
            return true;
        }
        if (hit.nav == Nav::ToggleNowView) {
            ToggleRightPanel(RightPanel::NowPlaying);
            *action = {Action::ToggleNowView, -1, -1, -1};
            return true;
        }
        if (hit.nav == Nav::ToggleQueue) {
            ToggleRightPanel(RightPanel::Queue);
            *action = {Action::ToggleQueue, -1, -1, -1};
            return true;
        }
        if (hit.nav == Nav::ToggleConnectPanel) {
            ToggleRightPanel(RightPanel::Connect);
            return true;
        }
        if (hit.nav == Nav::ToggleSleepMenu) {
            CloseMenu();
            sleep_menu_open_ = !sleep_menu_open_;
            LayoutSleepMenu();
            return true;
        }
        if (hit.nav == Nav::ToggleLyrics) {
            ToggleLyricsPage();
            *action = {Action::ToggleLyrics, -1, -1, -1};
            return true;
        }
        if (hit.nav == Nav::LyricsEarlier)
            return NudgeLyricOffset(kLyricsOffsetStepSeconds, action);
        if (hit.nav == Nav::LyricsLater)
            return NudgeLyricOffset(-kLyricsOffsetStepSeconds, action);
        if (hit.nav == Nav::LyricsResetOffset)
            return ResetLyricOffset(action);
        if (hit.nav == Nav::SeekLyric) {
            SeekToLyric(hit.action.position, action);
            return true;
        }
        if (hit.nav == Nav::ToggleBarLike)
            return ToggleBarLike(action);
        if (hit.nav == Nav::ToggleTrackLike) {
            ToggleLikePath(hit.action.path, hit.action.list, hit.action.track, action);
            return true;
        }
        if (!hit.navigates &&
            (hit.action.type == Action::Previous || hit.action.type == Action::Next || hit.action.type == Action::TogglePlay)) {
            *action = hit.action;
            return false;
        }
        break;
    }
    return false;
}

bool View::RightClick(int x, int y)
{
    if (drag_ != Drag::None)
        return false;
    CancelRowDrag();
    CancelRename();
    bool closedPop = sleep_menu_open_;
    if (sleep_menu_open_)
        CloseSleepMenu();
    POINT p{x, y};
    mouse_ = p;
    if (queue_open() && !IsRectEmpty(&queue_panel_rect_) && PtInRect(&queue_panel_rect_, p)) {
        for (int i = (int)queue_row_hits_.size() - 1; i >= 0; --i) {
            const QueueRowHit& qr = queue_row_hits_[i];
            if (!PtInRect(&qr.rect, p))
                continue;
            menu_.open = true;
            menu_.submenuOpen = false;
            menu_.kind = MenuKind::QueueRow;
            menu_.list = qr.section;
            menu_.track = qr.index;
            menu_.item = qr.item.track;
            menu_.x = x;
            menu_.y = y;
            LayoutMenu();
            return true;
        }
    }
    for (int i = (int)row_hits_.size() - 1; i >= 0; --i) {
        const RowHit& row = row_hits_[i];
        if (!PtInRect(&row.rect, p))
            continue;
        selected_list_ = row.list;
        selected_track_ = row.track;
        selected_path_ = row.item.path;
        menu_.open = true;
        menu_.submenuOpen = false;
        menu_.kind = MenuKind::Track;
        menu_.list = row.list;
        menu_.track = row.track;
        menu_.item = row.item;
        menu_.x = x;
        menu_.y = y;
        LayoutMenu();
        return true;
    }
    for (int i = (int)sidebar_list_hits_.size() - 1; i >= 0; --i) {
        const SidebarListHit& sl = sidebar_list_hits_[i];
        if (!PtInRect(&sl.rect, p))
            continue;
        menu_.open = true;
        menu_.submenuOpen = false;
        menu_.kind = MenuKind::UserPlaylist;
        menu_.list = sl.list;
        menu_.track = -1;
        menu_.item = {};
        menu_.x = x;
        menu_.y = y;
        LayoutMenu();
        return true;
    }
    if (page_ == Page::Playlist && list_ >= 0 && list_ < (int)library.lists.size() &&
        library.lists[list_].kind == L"user" && PtInRect(&playlist_header_rect_, p)) {
        menu_.open = true;
        menu_.submenuOpen = false;
        menu_.kind = MenuKind::UserPlaylist;
        menu_.list = list_;
        menu_.track = -1;
        menu_.item = {};
        menu_.x = x;
        menu_.y = y;
        LayoutMenu();
        return true;
    }
    if (menu_.open) {
        CloseMenu();
        return true;
    }
    return closedPop;
}

bool View::KeyDown(WORD key, Action* action)
{
    *action = {};
    if (lyrics_open()) {
        if (key != VK_ESCAPE)
            return false;
        ToggleLyricsPage();
        *action = {Action::ToggleLyrics, -1, -1, -1};
        return true;
    }
    if (scrobble_focus_ && key == VK_ESCAPE) {
        scrobble_focus_ = 0;
        return true;
    }
    if (renaming_list_ >= 0) {
        if (key == VK_ESCAPE) {
            CancelRename();
            return true;
        }
        if (key == VK_RETURN)
            return CommitRename(action);
        return false;
    }
    if (key == VK_ESCAPE && library_search_open_)
        return ClearLibrarySearch();
    if (key == VK_ESCAPE && menu_.open) {
        CloseMenu();
        return true;
    }
    if (key == VK_ESCAPE && sleep_menu_open_) {
        CloseSleepMenu();
        return true;
    }
    if (key == VK_ESCAPE && search_focused_) {
        search_focused_ = false;
        return true;
    }
    if (key == VK_ESCAPE && right_panel_ != RightPanel::None) {
        RightPanel was = right_panel_;
        CloseRightPanel();
        if (was == RightPanel::NowPlaying)
            *action = {Action::ToggleNowView, -1, -1, -1};
        else if (was == RightPanel::Queue)
            *action = {Action::ToggleQueue, -1, -1, -1};
        return true;
    }
    if (key == VK_RETURN && !menu_.open && !sleep_menu_open_ && selected_track_ >= 0) {
        PlaylistItem scratch;
        const PlaylistItem* list = ResolvePlaylist(selected_list_, &scratch);
        if (!list || selected_track_ >= (int)list->tracks.size())
            return false;
        if (page_ == Page::Playlist && selected_list_ != list_)
            return false;
        if (page_ == Page::Liked && selected_list_ != kLikedList)
            return false;
        if (page_ == Page::Album && selected_list_ != kAlbumList)
            return false;
        if (page_ == Page::Artist && selected_list_ != kArtistList)
            return false;
        if (page_ == Page::Home || page_ == Page::Dj || page_ == Page::Settings || page_ == Page::Visualizer ||
            page_ == Page::PhoneSync || page_ == Page::Stats)
            return false;
        const auto& path = selected_list_ == kAlbumList ? selected_path_ : list->tracks[selected_track_].path;
        *action = {Action::PlayTrack, selected_list_, selected_track_, -1, path};
        return false;
    }
    return false;
}
