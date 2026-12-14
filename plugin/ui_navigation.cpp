#include "ui_internal.h"

using namespace ui_detail;

void View::GoBack()
{
    CloseMenu();
    CloseSleepMenu();
    CancelRename();
    CancelRowDrag();
    if (back_.empty())
        return;
    forward_.push_back({page_, list_, current_artist_, current_album_});
    NavState prev = std::move(back_.back());
    back_.pop_back();
    page_ = prev.page;
    list_ = prev.list;
    current_artist_ = std::move(prev.artist);
    current_album_ = std::move(prev.album);
    expanded_shelf_ = -1;
    ClearSelection();
    if (page_ == Page::Playlist && list_ >= 0 && list_ < (int)library.lists.size() &&
        library.lists[list_].kind == L"user")
        active_user_list_ = list_;
    scroll_ = 0;
    if (page_ != Page::Dj) {
        dj_bg_init_ = false;
        dj_bg_anim_ = false;
    }
    lyrics_scroll_anim_ = false;
    lyrics_manual_until_ = 0;
}

void View::GoForward()
{
    CloseMenu();
    CloseSleepMenu();
    CancelRename();
    CancelRowDrag();
    if (forward_.empty())
        return;
    back_.push_back({page_, list_, current_artist_, current_album_});
    NavState next = std::move(forward_.back());
    forward_.pop_back();
    page_ = next.page;
    list_ = next.list;
    current_artist_ = std::move(next.artist);
    current_album_ = std::move(next.album);
    expanded_shelf_ = -1;
    ClearSelection();
    if (page_ == Page::Playlist && list_ >= 0 && list_ < (int)library.lists.size() &&
        library.lists[list_].kind == L"user")
        active_user_list_ = list_;
    scroll_ = 0;
    if (page_ != Page::Dj) {
        dj_bg_init_ = false;
        dj_bg_anim_ = false;
    }
    lyrics_scroll_anim_ = false;
    lyrics_manual_until_ = 0;
}

void View::OpenRightPanel(RightPanel panel)
{
    CloseMenu();
    CloseSleepMenu();
    CancelRowDrag();
    if (right_panel_ == panel)
        return;
    right_panel_ = panel;
    if (panel == RightPanel::NowPlaying) {
        now_view_scroll_ = 0;
    } else if (panel == RightPanel::Queue) {
        queue_scroll_ = 0;
    } else if (panel == RightPanel::Connect) {
        device_scroll_ = 0;
        LayoutConnectItems();
    }
}

void View::ToggleRightPanel(RightPanel panel)
{
    if (lyrics_open())
        ToggleLyricsPage();
    if (right_panel_ == panel)
        CloseRightPanel();
    else
        OpenRightPanel(panel);
}

void View::CloseRightPanel()
{
    CloseMenu();
    CloseSleepMenu();
    CancelRowDrag();
    right_panel_ = RightPanel::None;
}

void View::ToggleLyricsPage()
{
    CloseMenu();
    CloseSleepMenu();
    CancelRowDrag();
    lyrics_open_ = !lyrics_open_;
    lyrics_scroll_anim_ = false;
    lyrics_fade_anim_ = false;
    lyrics_open_anim_ = lyrics_open_ && animations_enabled;
    lyrics_open_anim_start_ = clock();
    if (!lyrics_open())
        return;
    lyrics_scroll_ = 0;
    lyrics_scroll_f_ = 0.0f;
    lyrics_scroll_target_ = 0;
    lyrics_manual_until_ = 0;
    lyrics_snap_follow_ = true;
    lyrics_fade_init_ = false;
    lyrics_fade_active_ = -2;
    EnsureLyricsLoaded(false);
}

void View::Go(Page page, int list, const std::wstring& artist, const std::wstring& album)
{
    CloseMenu();
    CloseSleepMenu();
    CancelRename();
    CancelRowDrag();
    if (page_ != page || list_ != list || current_artist_ != artist || current_album_ != album) {
        back_.push_back({page_, list_, current_artist_, current_album_});
        forward_.clear();
        ClearSelection();
    }
    page_ = page;
    list_ = list;
    current_artist_ = artist;
    current_album_ = album;
    if (page != Page::Visualizer)
        side_view_ = SideView::None;
    if (page != Page::Home)
        expanded_shelf_ = -1;
    if (page_ != Page::Dj) {
        dj_bg_init_ = false;
        dj_bg_anim_ = false;
    }
    if (page == Page::Playlist && list >= 0 && list < (int)library.lists.size() && library.lists[list].kind == L"user")
        active_user_list_ = list;
    scroll_ = 0;
    lyrics_scroll_anim_ = false;
    lyrics_manual_until_ = 0;
    if (now_.shuffleMode == ShuffleMode::Smart && !dj_.enabled && page == Page::Playlist && list >= 0 &&
        list < (int)library.lists.size() && library.lists[list].kind != L"dj") {
        RefreshSmartPicks(list);
    }
}

void View::OpenArtistPage(const std::wstring& artist)
{
    std::wstring trimmed = TrimWideWs(artist);
    if (!trimmed.empty())
        Go(Page::Artist, kArtistList, trimmed, L"");
}

void View::OpenAlbumPage(const std::wstring& album, const std::wstring& artist)
{
    std::wstring trimmedAlbum = TrimWideWs(album);
    if (!trimmedAlbum.empty())
        Go(Page::Album, kAlbumList, TrimWideWs(artist), trimmedAlbum);
}

void View::TrackTransitions()
{
    ULONGLONG now = clock();
    bool rpWant = (right_panel_ != RightPanel::None);
    if (!animations_enabled) {
        anim_page_ = page_;
        anim_list_ = list_;
        anim_artist_ = current_artist_;
        anim_album_ = current_album_;
        page_anim_ = false;
        lyrics_open_anim_ = false;
        now_target_ = rpWant;
        now_amount_ = rpWant ? 1.0f : 0.0f;
        now_anim_ = false;
        StepLyricsScroll(now);
        StepLyricsFade(now);
        StepDjBg(now);
        return;
    }
    if (page_ != anim_page_ || list_ != anim_list_ || current_artist_ != anim_artist_ || current_album_ != anim_album_) {
        anim_page_ = page_;
        anim_list_ = list_;
        anim_artist_ = current_artist_;
        anim_album_ = current_album_;
        page_anim_ = true;
        page_anim_start_ = now;
    }
    if (page_anim_ && now - page_anim_start_ >= kPageAnimMs)
        page_anim_ = false;
    if (lyrics_open_anim_ && now - lyrics_open_anim_start_ >= kPageAnimMs)
        lyrics_open_anim_ = false;
    if (rpWant != now_target_) {
        now_from_ = now_amount_;
        now_target_ = rpWant;
        now_anim_start_ = now;
        now_anim_ = true;
    }
    if (now_anim_) {
        float goal = now_target_ ? 1.0f : 0.0f;
        float p = AnimProgress(now_anim_start_, now, kNowAnimMs);
        now_amount_ = now_from_ + (goal - now_from_) * EaseOutCubic(p);
        if (p >= 1.0f) {
            now_anim_ = false;
            now_amount_ = goal;
        }
    }
    StepLyricsScroll(now);
    StepLyricsFade(now);
    StepDjBg(now);
}

float View::PageEase() const
{
    return page_anim_ ? EaseOutCubic(AnimProgress(page_anim_start_, clock(), kPageAnimMs)) : 1.0f;
}

bool View::Advance()
{
    bool was = Animating();
    TrackTransitions();
    int prevSec = sleep_last_second_;
    StepSleepTimer(clock());
    bool sleepTicked = (prevSec != sleep_last_second_) || sleep_fired_;
    bool jumped = lyrics_scroll_jumped_ || lyrics_fade_jumped_;
    lyrics_scroll_jumped_ = false;
    lyrics_fade_jumped_ = false;
    return was || Animating() || jumped || sleepTicked;  // the frame that finishes a transition still needs one repaint
}
