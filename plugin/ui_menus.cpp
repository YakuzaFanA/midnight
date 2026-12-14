#include "ui_painter.h"

using namespace ui_detail;
using namespace Gdiplus;

void View::CloseMenu()
{
    menu_.open = false;
    menu_.submenuOpen = false;
    menu_.mainItems.clear();
    menu_.subItems.clear();
}

void View::LayoutMenu()
{
    menu_.mainItems.clear();
    menu_.subItems.clear();
    if (!menu_.open)
        return;

    if (menu_.kind == MenuKind::Profile) {
        menu_.mainItems.push_back({{}, MenuCmd::ChangeProfilePicture, -1, true, false, false, false, L"Change profile picture"});
        menu_.mainItems.push_back({{}, MenuCmd::OpenSettings, -1, true, false, false, false, L"Settings"});
        if (settings_.ownPlayer)
            menu_.mainItems.push_back({{}, MenuCmd::OpenVisualizer, -1, true, false, false, false, L"Visualizer"});
    } else if (menu_.kind == MenuKind::App) {
        menu_.mainItems.push_back({{}, MenuCmd::NewPlaylist, -1, true, false, false, false, L"Create playlist"});
        menu_.mainItems.push_back({{}, MenuCmd::AddSongs, -1, true, false, false, false, L"Add songs..."});
        menu_.mainItems.push_back({{}, MenuCmd::AddSongsFolder, -1, true, false, false, false, L"Add folder..."});
        if (settings_.dj)
            menu_.mainItems.push_back({{}, MenuCmd::ToggleDj, -1, dj_.ready, true, dj_.enabled, false,
                                       dj_.enabled ? L"Turn off DJ" : L"DJ"});
        menu_.mainItems.push_back({{}, MenuCmd::OpenSettings, -1, true, true, false, false, L"Settings"});
        menu_.mainItems.push_back({{}, MenuCmd::OpenStats, -1, true, false, false, false, L"Your music stats"});
        if (settings_.ownPlayer)
            menu_.mainItems.push_back({{}, MenuCmd::OpenVisualizer, -1, true, false, false, false, L"Visualizer"});
    } else if (menu_.kind == MenuKind::ListOptions) {
        menu_.mainItems.push_back({{}, MenuCmd::ListPlay, menu_.list, true, false, false, false, L"Play"});
        if (menu_.list >= 0 && menu_.list < (int)library.lists.size()) {
            const PlaylistItem& pl = library.lists[menu_.list];
            if (pl.kind == L"user") {
                bool hasCover = !pl.cover.empty();
                menu_.mainItems.push_back({{}, MenuCmd::RenamePlaylist, menu_.list, true, true, false, false, L"Rename"});
                menu_.mainItems.push_back({{}, MenuCmd::ChoosePlaylistCover, menu_.list, true, false, false, false, L"Choose cover..."});
                menu_.mainItems.push_back({{}, MenuCmd::RemovePlaylistCover, menu_.list, hasCover, false, false, false, L"Remove cover"});
                menu_.mainItems.push_back({{}, MenuCmd::DeletePlaylist, menu_.list, true, true, false, false, L"Delete"});
            } else if (pl.kind == L"library") {
                menu_.mainItems.push_back({{}, MenuCmd::AddSongs, menu_.list, true, true, false, false, L"Add songs..."});
                menu_.mainItems.push_back({{}, MenuCmd::AddSongsFolder, menu_.list, true, false, false, false, L"Add folder..."});
            } else if (pl.kind == L"daily" || pl.kind == L"mood") {
                menu_.mainItems.push_back({{}, MenuCmd::ListToggleSave, menu_.list, true, true, false, false,
                                           IsListSaved(menu_.list) ? L"Remove from Your Library" : L"Save to Your Library"});
            }
        }
    } else if (menu_.kind == MenuKind::HomeAdd) {
        menu_.mainItems.push_back({{}, MenuCmd::AddSongs, -1, true, false, false, false, L"Add songs..."});
        menu_.mainItems.push_back({{}, MenuCmd::AddSongsFolder, -1, true, false, false, false, L"Add folder..."});
        menu_.mainItems.push_back({{}, MenuCmd::Rescan, -1, !scanning, false, false, false, L"Rescan"});
    } else if (menu_.kind == MenuKind::QueueRow) {
        menu_.mainItems.push_back({{}, MenuCmd::QueuePlay, -1, true, false, false, false, L"Play"});
        menu_.mainItems.push_back({{}, MenuCmd::QueueRemove, -1, true, true, false, false, L"Remove from queue"});
    } else if (menu_.kind == MenuKind::UserPlaylist) {
        bool hasCover = (menu_.list >= 0 && menu_.list < (int)library.lists.size() && !library.lists[menu_.list].cover.empty());
        menu_.mainItems.push_back({{}, MenuCmd::RenamePlaylist, menu_.list, true, false, false, false, L"Rename"});
        menu_.mainItems.push_back({{}, MenuCmd::ChoosePlaylistCover, menu_.list, true, true, false, false, L"Choose cover..."});
        menu_.mainItems.push_back({{}, MenuCmd::RemovePlaylistCover, menu_.list, hasCover, false, false, false, L"Remove cover"});
        menu_.mainItems.push_back({{}, MenuCmd::DeletePlaylist, menu_.list, true, true, false, false, L"Delete"});
    } else {
        menu_.mainItems.push_back({{}, MenuCmd::Play, -1, true, false, false, false, L"Play"});
        menu_.mainItems.push_back({{}, MenuCmd::AddToQueue, -1, true, false, false, false, L"Add to queue"});
        menu_.mainItems.push_back({{}, MenuCmd::PlayNext, -1, true, false, false, false, L"Play next"});
        menu_.mainItems.push_back({{}, MenuCmd::ToggleLike, -1, true, true, false, false,
                                   IsLiked(menu_.item.path) ? L"Remove from Liked Songs" : L"Save to Liked Songs"});
        menu_.mainItems.push_back({{}, MenuCmd::AddToPlaylistSubmenu, -1, true, false, false, true, L"Add to playlist"});
        menu_.mainItems.push_back({{}, MenuCmd::GoToArtist, -1, !menu_.item.artist.empty(), false, false, false, L"Go to artist"});
        if (page_ == Page::Playlist && list_ >= 0 && list_ < (int)library.lists.size() && library.lists[list_].kind == L"user" &&
            menu_.list == list_ && menu_.track >= 0)
            menu_.mainItems.push_back({{}, MenuCmd::RemoveFromPlaylist, list_, true, true, false, false, L"Remove from this playlist"});

        bool hasUserLists = false;
        for (int i = 0; i < (int)library.lists.size(); ++i) {
            if (library.lists[i].kind != L"user")
                continue;
            hasUserLists = true;
            menu_.subItems.push_back({{}, MenuCmd::AddToPlaylist, i, true, false, HasTrack(i, menu_.item.path), false,
                                      library.lists[i].name});
        }
        menu_.subItems.push_back({{}, MenuCmd::NewPlaylistWithTrack, -1, true, hasUserLists, false, false, L"New playlist"});
    }

    auto measureHeight = [](const std::vector<MenuHit>& items) {
        int h = kMenuPad * 2;
        for (const MenuHit& item : items)
            h += (item.separatorBefore ? kMenuSepH : 0) + kMenuItemH;
        return h;
    };

    int w = last_width_ > 0 ? last_width_ : 1100;
    int h = last_height_ > 0 ? last_height_ : 720;
    int mainH = std::min(measureHeight(menu_.mainItems), std::max(kMenuPad * 2 + kMenuItemH, h - 2 * kMenuMargin));
    int mx = menu_.x;
    if (mx + kMenuMainW > w - kMenuMargin)
        mx = (menu_.x - kMenuMainW >= kMenuMargin) ? (menu_.x - kMenuMainW) : (w - kMenuMargin - kMenuMainW);
    mx = std::max(kMenuMargin, std::min(mx, std::max(kMenuMargin, w - kMenuMargin - kMenuMainW)));
    int my = menu_.y;
    if (my + mainH > h - kMenuMargin)
        my = (menu_.y - mainH >= kMenuMargin) ? (menu_.y - mainH) : (h - kMenuMargin - mainH);
    my = std::max(kMenuMargin, std::min(my, std::max(kMenuMargin, h - kMenuMargin - mainH)));
    menu_.mainRect = RECT{mx, my, mx + kMenuMainW, my + mainH};

    int iy = my + kMenuPad;
    int addRowTop = my + kMenuPad;
    for (MenuHit& item : menu_.mainItems) {
        if (item.separatorBefore)
            iy += kMenuSepH;
        if (item.cmd == MenuCmd::AddToPlaylistSubmenu)
            addRowTop = iy;
        RECT r{mx + kMenuPad, iy, mx + kMenuMainW - kMenuPad, iy + kMenuItemH};
        if (r.bottom <= menu_.mainRect.bottom - kMenuPad)
            item.rect = r;
        iy += kMenuItemH;
    }

    if (menu_.kind != MenuKind::Track) {
        menu_.subRect = RECT{};
        return;
    }

    int subH = std::min(measureHeight(menu_.subItems), std::max(kMenuPad * 2 + kMenuItemH, h - 2 * kMenuMargin));
    int sx = (mx + kMenuMainW - 2 + kMenuSubW <= w - kMenuMargin)
                 ? (mx + kMenuMainW - 2)
                 : ((mx - kMenuSubW + 2 >= kMenuMargin) ? (mx - kMenuSubW + 2) : std::max(kMenuMargin, w - kMenuMargin - kMenuSubW));
    int sy = std::max(kMenuMargin, std::min(addRowTop - kMenuPad, h - kMenuMargin - subH));
    menu_.subRect = RECT{sx, sy, sx + kMenuSubW, sy + subH};

    iy = sy + kMenuPad;
    for (MenuHit& item : menu_.subItems) {
        if (item.separatorBefore)
            iy += kMenuSepH;
        RECT r{sx + kMenuPad, iy, sx + kMenuSubW - kMenuPad, iy + kMenuItemH};
        if (r.bottom <= menu_.subRect.bottom - kMenuPad)
            item.rect = r;
        iy += kMenuItemH;
    }
}

void View::CloseSleepMenu()
{
    sleep_menu_open_ = false;
    sleep_options_.clear();
    sleep_item_rects_.clear();
    sleep_menu_rect_ = RECT{};
}

void View::LayoutSleepMenu()
{
    sleep_options_.clear();
    sleep_item_rects_.clear();
    if (!sleep_menu_open_) {
        sleep_menu_rect_ = RECT{};
        return;
    }
    struct Preset {
        int minutes;
        const wchar_t* label;
    };
    static const Preset kPresets[] = {
        {5, L"5 min"}, {10, L"10 min"}, {15, L"15 min"}, {30, L"30 min"},
        {45, L"45 min"}, {60, L"1 hour"}, {-1, L"End of track"}, {-2, L"Turn off"},
    };
    int w = last_width_ > 0 ? last_width_ : 1280;
    int h = last_height_ > 0 ? last_height_ : 800;
    LayoutRects layout = ComputeLayout(w, h, right_panel_ != RightPanel::None, ShowOutputStrip(), library_collapsed_);
    int barTop = layout.nowBar.top;
    int anchorCx = !IsRectEmpty(&sleep_btn_rect_) ? (sleep_btn_rect_.left + sleep_btn_rect_.right) / 2 : (w - 320);
    int n = (int)(sizeof(kPresets) / sizeof(kPresets[0]));
    int menuH = kSleepMenuPad * 2 + n * kSleepItemH + kMenuSepH;
    int mx = anchorCx - kSleepMenuW / 2;
    mx = std::max(kGap, std::min(mx, std::max(kGap, w - kGap - kSleepMenuW)));
    int my = std::max(kGap, barTop - kGap - menuH);
    sleep_menu_rect_ = RECT{mx, my, mx + kSleepMenuW, my + menuH};

    int iy = my + kSleepMenuPad;
    for (int i = 0; i < n; ++i) {
        if (kPresets[i].minutes == -2)
            iy += kMenuSepH;
        RECT r{mx + kSleepMenuPad, iy, mx + kSleepMenuW - kSleepMenuPad, iy + kSleepItemH};
        bool enabled = (kPresets[i].minutes != -2) || (sleep_.mode != SleepTimerState::Mode::Off);
        bool active = (kPresets[i].minutes > 0 && sleep_.mode == SleepTimerState::Mode::Countdown &&
                       sleep_.minutes == kPresets[i].minutes) ||
                      (kPresets[i].minutes == -1 && sleep_.mode == SleepTimerState::Mode::EndOfTrack);
        sleep_options_.push_back({r, kPresets[i].minutes, kPresets[i].label, enabled, active});
        sleep_item_rects_.push_back(r);
        iy += kSleepItemH;
    }
}

void View::StepSleepTimer(ULONGLONG now)
{
    if (sleep_.mode != SleepTimerState::Mode::Countdown) {
        sleep_last_second_ = -1;
        return;
    }
    if (now >= sleep_.endMs) {
        sleep_.mode = SleepTimerState::Mode::Off;
        sleep_.endMs = 0;
        sleep_.minutes = 0;
        sleep_fired_ = true;
        sleep_last_second_ = -1;
        return;
    }
    sleep_last_second_ = (int)((sleep_.endMs - now + 999ULL) / 1000ULL);
}

std::wstring View::sleep_remaining_text() const
{
    return FormatSleepRemaining(sleep_, clock());
}

bool View::ConsumeSleepFired()
{
    bool fired = sleep_fired_;
    sleep_fired_ = false;
    return fired;
}

void View::ClearSleepTimer()
{
    sleep_ = {};
    sleep_fired_ = false;
    sleep_last_second_ = -1;
    CloseSleepMenu();
}

bool View::ClickMenu(POINT p, Action* action)
{
    if (menu_.submenuOpen && PtInRect(&menu_.subRect, p)) {
        for (const MenuHit& item : menu_.subItems) {
            if (!PtInRect(&item.rect, p))
                continue;
            if (item.cmd == MenuCmd::AddToPlaylist) {
                if (!HasTrack(item.list, menu_.item.path)) {
                    library.lists[item.list].tracks.push_back(menu_.item);
                    LibraryChanged();
                    *action = {Action::AddTrack, item.list, menu_.track, menu_.list, menu_.item.path};
                }
                CloseMenu();
                return true;
            }
            if (item.cmd == MenuCmd::NewPlaylistWithTrack) {
                int created = CreateUserPlaylist();
                library.lists[created].tracks.push_back(menu_.item);
                LibraryChanged();
                *action = {Action::AddTrack, created, menu_.track, menu_.list, menu_.item.path};
                CloseMenu();
                return true;
            }
        }
        return false;
    }
    if (PtInRect(&menu_.mainRect, p)) {
        for (const MenuHit& item : menu_.mainItems) {
            if (!PtInRect(&item.rect, p))
                continue;
            if (!item.enabled)
                return false;
            switch (item.cmd) {
            case MenuCmd::Play:
                *action = {Action::PlayTrack, menu_.list, menu_.track, -1, menu_.item.path};
                CloseMenu();
                return true;
            case MenuCmd::AddToQueue:
                queue_next_.push_back({menu_.item, false});
                *action = {Action::AddToQueue, menu_.list, menu_.track, -1, menu_.item.path};
                CloseMenu();
                return true;
            case MenuCmd::PlayNext:
                queue_next_.insert(queue_next_.begin(), {menu_.item, false});
                *action = {Action::PlayNext, menu_.list, menu_.track, -1, menu_.item.path};
                CloseMenu();
                return true;
            case MenuCmd::ToggleLike:
                ToggleLikePath(menu_.item.path, menu_.list, menu_.track, action);
                CloseMenu();
                return true;
            case MenuCmd::AddToPlaylistSubmenu:
                menu_.submenuOpen = true;
                return true;
            case MenuCmd::GoToArtist: {
                std::wstring artist = menu_.item.artist;
                CloseMenu();
                OpenArtistPage(artist);
                return true;
            }
            case MenuCmd::RemoveFromPlaylist: {
                int listIdx = item.list;
                int trackIdx = menu_.track;
                if (listIdx >= 0 && listIdx < (int)library.lists.size() &&
                    library.lists[listIdx].kind == L"user" &&
                    trackIdx >= 0 && trackIdx < (int)library.lists[listIdx].tracks.size()) {
                    library.lists[listIdx].tracks.erase(library.lists[listIdx].tracks.begin() + trackIdx);
                    ClearBrowseTileCache();
                    LibraryChanged();
                    if (selected_list_ == listIdx) {
                        if (selected_track_ == trackIdx)
                            ClearSelection();
                        else if (selected_track_ > trackIdx)
                            --selected_track_;
                    }
                    *action = {Action::RemoveTrack, listIdx, trackIdx, -1, menu_.item.path};
                }
                CloseMenu();
                return true;
            }
            case MenuCmd::ChangeProfilePicture:
                *action = {Action::ChangeProfilePicture};
                CloseMenu();
                return true;
            case MenuCmd::OpenSettings:
                CloseMenu();
                Go(Page::Settings, -1);
                *action = {Action::OpenSettings};
                return true;
            case MenuCmd::OpenVisualizer:
                CloseMenu();
                Go(Page::Visualizer, -1);
                return true;
            case MenuCmd::OpenStats:
                CloseMenu();
                Go(Page::Stats, -1);
                stats = {};
                *action = {Action::LoadStats};
                return true;
            case MenuCmd::NewPlaylist: {
                CloseMenu();
                int created = CreateUserPlaylist();
                Go(Page::Playlist, created);
                *action = {Action::NewPlaylist, created, -1, -1};
                return true;
            }
            case MenuCmd::AddSongs: {
                int target = item.list >= 0 ? item.list : EnsureLibraryList();
                CloseMenu();
                *action = {Action::AddSongs, target};
                return true;
            }
            case MenuCmd::AddSongsFolder: {
                int target = item.list >= 0 ? item.list : EnsureLibraryList();
                CloseMenu();
                *action = {Action::AddSongsFolder, target};
                return true;
            }
            case MenuCmd::Rescan:
                CloseMenu();
                *action = {Action::RescanMusic};
                return true;
            case MenuCmd::ToggleDj:
                CloseMenu();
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
                return true;
            case MenuCmd::QueuePlay:
                *action = {Action::QueuePlay, menu_.list, menu_.track, -1, menu_.item.path};
                CloseMenu();
                return true;
            case MenuCmd::QueueRemove: {
                int sec = menu_.list;
                int idx = menu_.track;
                std::vector<QueueItem>& vec = (sec == 0) ? queue_next_ : queue_upcoming_;
                if (idx >= 0 && idx < (int)vec.size())
                    vec.erase(vec.begin() + idx);
                *action = {Action::QueueRemove, sec, idx, -1, menu_.item.path};
                CloseMenu();
                return true;
            }
            case MenuCmd::RenamePlaylist: {
                int targetList = item.list;
                CloseMenu();
                StartRename(targetList);
                return true;
            }
            case MenuCmd::ChoosePlaylistCover: {
                int targetList = item.list;
                CloseMenu();
                *action = {Action::ChoosePlaylistCover, targetList, -1, -1};
                return true;
            }
            case MenuCmd::RemovePlaylistCover: {
                int targetList = item.list;
                CloseMenu();
                SetPlaylistCover(targetList, L"");
                *action = {Action::RemovePlaylistCover, targetList, -1, -1};
                return true;
            }
            case MenuCmd::DeletePlaylist: {
                // the host asks first, then calls DeletePlaylist
                int targetList = item.list;
                CloseMenu();
                *action = {Action::DeletePlaylist, targetList, -1, -1};
                return true;
            }
            case MenuCmd::ListPlay: {
                int targetList = item.list;
                CloseMenu();
                if (targetList >= 0) {
                    playing_list_index_ = targetList;
                    if (now_.shuffleMode == ShuffleMode::Smart && !dj_.enabled)
                        RefreshSmartPicks(targetList);
                    *action = {Action::PlayList, targetList, 0, -1};
                }
                return true;
            }
            case MenuCmd::ListToggleSave: {
                int targetList = item.list;
                CloseMenu();
                ToggleSaveList(targetList);
                return true;
            }
            default:
                break;
            }
        }
        return false;
    }
    CloseMenu();
    return true;
}

bool View::ClickSleepMenu(POINT p, Action* action)
{
    if (PtInRect(&sleep_menu_rect_, p)) {
        for (const SleepOption& opt : sleep_options_) {
            if (!PtInRect(&opt.rect, p))
                continue;
            if (!opt.enabled)
                return false;
            if (opt.minutes == -2) {
                ClearSleepTimer();
                *action = {Action::CancelSleepTimer, -1, -1, -1};
                return true;
            }
            if (opt.minutes == -1) {
                sleep_.mode = SleepTimerState::Mode::EndOfTrack;
                sleep_.endMs = 0;
                sleep_.minutes = 0;
                sleep_fired_ = false;
                sleep_last_second_ = -1;
                CloseSleepMenu();
                *action = {Action::SetSleepEndOfTrack, -1, -1, -1};
                return true;
            }
            ULONGLONG now = clock();
            sleep_.mode = SleepTimerState::Mode::Countdown;
            sleep_.minutes = opt.minutes;
            sleep_.endMs = now + (ULONGLONG)opt.minutes * 60000ULL;
            sleep_fired_ = false;
            sleep_last_second_ = opt.minutes * 60;
            CloseSleepMenu();
            *action = {Action::SetSleepTimer, opt.minutes, -1, -1};
            return true;
        }
        return false;
    }
    CloseSleepMenu();
    return true;
}

void Painter::DrawMenuPanel(const RECT& panelRect, const std::vector<View::MenuHit>& items, bool isSub)
{
    if (panelRect.right <= panelRect.left || panelRect.bottom <= panelRect.top)
        return;
    RectF panelF = F(panelRect);
    Fill(panelF, Mix(t.surface2, t.text, 0.06), 8.0f);
    Pen borderPen(Col(Mix(t.surface2, t.text, 0.14)), 1.0f);
    GraphicsPath clipPath;
    RoundPath(clipPath, panelF, 8.0f);
    g.DrawPath(&borderPen, &clipPath);

    GraphicsState state = g.Save();
    g.SetClip(&clipPath, CombineModeIntersect);

    for (const View::MenuHit& item : items) {
        if (IsRectEmpty(&item.rect))
            continue;
        if (item.separatorBefore) {
            Pen sep(Col(Mix(t.surface2, t.text, 0.10)), 1.0f);
            float sy = (float)item.rect.top - kMenuSepH * 0.5f;
            g.DrawLine(&sep, (REAL)panelRect.left + 10.0f, sy, (REAL)panelRect.right - 10.0f, sy);
        }
        bool hover = item.enabled && PtInRect(&item.rect, v.mouse_) != 0;
        bool subOpenHere = (!isSub && item.hasSubmenu && v.menu_.submenuOpen);
        if (hover || subOpenHere)
            Fill(F(item.rect), Mix(t.surface2, t.text, hover ? 0.14 : 0.10), 6.0f);

        Rgb textColor = item.enabled ? t.text : Mix(t.surface2, t.subtext, 0.55);
        float cy = (item.rect.top + item.rect.bottom) * 0.5f;
        float textLeft = (float)item.rect.left + (isSub ? 32.0f : 12.0f);
        float textRight = (float)item.rect.right -
                          (item.hasSubmenu || item.cmd == View::MenuCmd::ToggleLike || (!isSub && item.checked) ? 30.0f : 12.0f);

        if (isSub) {
            float ix = (float)item.rect.left + 16.0f;
            if (item.checked)
                CheckIcon(ix, cy, t.accent);
            else if (item.cmd == View::MenuCmd::NewPlaylistWithTrack)
                PlusIcon(ix, cy, 4.0f, textColor);
        } else {
            float rx = (float)item.rect.right - 16.0f;
            if (item.cmd == View::MenuCmd::ToggleLike) {
                bool liked = v.IsLiked(v.menu_.item.path);
                Heart(rx, cy, 12.0f, liked ? t.accent : textColor, liked);
            } else if (item.hasSubmenu) {
                ChevronIcon(rx, cy, true, t.subtext, 9.0f);
            } else if (item.checked) {
                CheckIcon(rx, cy, t.accent);
            }
        }

        Text(item.label, 13.0f, false, textColor,
             RectF(textLeft, (REAL)item.rect.top, std::max(10.0f, textRight - textLeft), (REAL)(item.rect.bottom - item.rect.top)),
             StringAlignmentNear, StringAlignmentCenter);
    }

    g.Restore(state);
}

void Painter::ContextMenu()
{
    if (!v.menu_.open)
        return;
    DrawMenuPanel(v.menu_.mainRect, v.menu_.mainItems, false);
    if (v.menu_.submenuOpen)
        DrawMenuPanel(v.menu_.subRect, v.menu_.subItems, true);
}

void Painter::SleepMenu()
{
    if (!v.sleep_menu_open_ || IsRectEmpty(&v.sleep_menu_rect_))
        return;
    RectF panelF = F(v.sleep_menu_rect_);
    Fill(panelF, Mix(t.surface2, t.text, 0.06), 8.0f);
    Pen borderPen(Col(Mix(t.surface2, t.text, 0.14)), 1.0f);
    GraphicsPath borderPath;
    RoundPath(borderPath, panelF, 8.0f);
    g.DrawPath(&borderPen, &borderPath);

    Pen sepPen(Col(Mix(t.surface2, t.text, 0.12)), 1.0f);
    float px = panelF.X + kSleepMenuPad;
    float pw = panelF.Width - 2.0f * kSleepMenuPad;
    for (const View::SleepOption& opt : v.sleep_options_) {
        if (opt.minutes == -2) {
            float sepY = (float)opt.rect.top - kMenuSepH * 0.5f;
            g.DrawLine(&sepPen, px + 4.0f, sepY, px + pw - 4.0f, sepY);
        }
        if (IsRectEmpty(&opt.rect))
            continue;
        RectF rf = F(opt.rect);
        bool hover = opt.enabled && Hover(opt.rect);
        if (hover)
            Fill(rf, Mix(t.surface2, t.text, 0.14), 6.0f);
        else if (opt.active)
            Fill(rf, Mix(t.surface2, t.accent, 0.14), 6.0f);
        if (opt.active) {
            SolidBrush mark(Col(t.accent));
            g.FillRectangle(&mark, rf.X + 4.0f, rf.Y + 7.0f, 3.0f, rf.Height - 14.0f);
        }
        Rgb col = !opt.enabled ? Mix(t.surface2, t.subtext, 0.45)
                               : (opt.active ? t.accent : (hover ? t.text : Mix(t.text, t.subtext, 0.08)));
        Text(opt.label, 13.0f, opt.active, col, RectF(rf.X + 14.0f, rf.Y, rf.Width - 20.0f, rf.Height),
             StringAlignmentNear, StringAlignmentCenter);
    }
}
