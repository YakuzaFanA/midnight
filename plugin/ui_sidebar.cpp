#include "ui_painter.h"
#include "album_names.h"

#include <set>
#include <sstream>

using namespace ui_detail;
using namespace Gdiplus;

void Painter::TopBar()
{
    RECT tb = v.top_bar_;
    int bw = tb.right - tb.left;
    int bh = tb.bottom - tb.top;
    if (bw <= 80 || bh <= 20)
        return;
    float cy = tb.top + bh * 0.5f;

    // Left: "..." menu button, Back, Forward directly on Ink window ground.
    RECT menuRc = Rc((float)tb.left + 8.0f, cy - 16.0f, 32.0f, 32.0f);
    v.menu_btn_rect_ = menuRc;
    bool menuActive = v.menu_.open && v.menu_.kind == View::MenuKind::App;
    if (Hover(menuRc) || menuActive)
        Fill(F(menuRc), Mix(t.surface, t.text, menuActive ? 0.12 : 0.07), 16.0f);
    MoreDotsIcon((menuRc.left + menuRc.right) * 0.5f, cy, (Hover(menuRc) || menuActive) ? t.text : t.subtext);
    AddHit(menuRc, true, View::Nav::AppMenu, {}, false);

    RECT backRc = Rc((float)menuRc.right + 6.0f, cy - 16.0f, 32.0f, 32.0f);
    v.back_btn_rect_ = backRc;
    bool canBack = v.can_go_back();
    if (canBack && Hover(backRc))
        Fill(F(backRc), Mix(t.surface, t.text, 0.08), 16.0f);
    ChevronIcon((backRc.left + backRc.right) * 0.5f, cy, false,
                canBack ? t.text : Mix(t.bg, t.subtext, 0.45));
    if (canBack)
        AddHit(backRc, true, View::Nav::Back, {}, false);

    RECT fwdRc = Rc((float)backRc.right + 4.0f, cy - 16.0f, 32.0f, 32.0f);
    v.forward_btn_rect_ = fwdRc;
    bool canFwd = v.can_go_forward();
    if (canFwd && Hover(fwdRc))
        Fill(F(fwdRc), Mix(t.surface, t.text, 0.08), 16.0f);
    ChevronIcon((fwdRc.left + fwdRc.right) * 0.5f, cy, true,
                canFwd ? t.text : Mix(t.bg, t.subtext, 0.45));
    if (canFwd)
        AddHit(fwdRc, true, View::Nav::Forward, {}, false);

    // Right: Profile avatar button (neutral Harbor/Dusk circle, never Ember).
    const float avatarSize = 32.0f;
    RECT avatarRc = Rc((float)tb.right - 8.0f - avatarSize, cy - avatarSize * 0.5f, avatarSize, avatarSize);
    v.avatar_rect_ = avatarRc;
    bool avHover = Hover(avatarRc) || (v.menu_.open && v.menu_.kind == View::MenuKind::Profile);
    RectF avF = F(avatarRc);
    {
        SolidBrush ringBg(Col(t.surface2));
        g.FillEllipse(&ringBg, avF.X - 3.0f, avF.Y - 3.0f, avatarSize + 6.0f, avatarSize + 6.0f);
    }
    Image* avImg = v.profile_image_.empty() ? nullptr : Art(v.profile_image_);
    const int samp = 64;
    Bitmap* sq = nullptr;
    if (avImg && avImg->GetWidth() > 0 && avImg->GetHeight() > 0) {
        UINT iw = avImg->GetWidth(), ih = avImg->GetHeight();
        UINT side = std::min(iw, ih);
        UINT sx = (iw - side) / 2, sy = (ih - side) / 2;
        sq = Scaled(v.profile_image_, L"avatar", RectF((REAL)sx, (REAL)sy, (REAL)side, (REAL)side), samp, samp);
    }
    if (sq) {
        TextureBrush tbBrush(sq, WrapModeClamp);
        tbBrush.ScaleTransform(avatarSize / (REAL)samp, avatarSize / (REAL)samp, MatrixOrderAppend);
        tbBrush.TranslateTransform(avF.X, avF.Y, MatrixOrderAppend);
        g.FillEllipse(&tbBrush, avF);
    } else {
        SolidBrush fill(Col(Mix(t.surface2, kHarbor, avHover ? 0.42 : 0.28)));
        g.FillEllipse(&fill, avF);
        Text(v.DefaultAvatarLetter(), 13.5f, true, t.text, avF, StringAlignmentCenter, StringAlignmentCenter);
    }
    AddHit(avatarRc, true, View::Nav::ProfileMenu, {}, false);

    // Center: Home and search with Browse.
    float minLeft = (float)fwdRc.right + 12.0f;
    float maxRight = (float)avatarRc.left - 12.0f;
    float availCenter = maxRight - minLeft;
    const float homeSize = 40.0f;
    const float homeGap = 8.0f;
    float pillW = std::min(440.0f, std::max(80.0f, availCenter - homeSize - homeGap));
    float groupW = homeSize + homeGap + pillW;
    float groupLeft = tb.left + (bw - groupW) * 0.5f;
    groupLeft = std::max(minLeft, std::min(groupLeft, maxRight - groupW));

    RECT homeRc = Rc(groupLeft, cy - homeSize * 0.5f, homeSize, homeSize);
    v.home_btn_rect_ = homeRc;
    bool homeActive = (v.page_ == View::Page::Home);
    bool homeHover = Hover(homeRc);
    Fill(F(homeRc), homeHover ? Mix(t.surface2, t.text, 0.08) : t.surface, homeSize * 0.5f);
    HomeIcon((homeRc.left + homeRc.right) * 0.5f, cy, homeActive || homeHover ? t.text : t.subtext, homeActive);
    AddHit(homeRc, true, View::Nav::Home, {}, false);

    const float pillH = 40.0f;
    RECT searchRc = Rc(groupLeft + homeSize + homeGap, cy - pillH * 0.5f, pillW, pillH);
    v.search_rect_ = searchRc;
    bool searchActive = (v.page_ == View::Page::Search);
    bool searchHover = Hover(searchRc);
    Rgb pillBg = searchActive ? t.surface2 : (searchHover ? Mix(t.surface, t.surface2, 0.7) : t.surface);
    Fill(F(searchRc), pillBg, pillH * 0.5f);
    if (searchActive) {
        GraphicsPath ring;
        RoundPath(ring, RectF((REAL)searchRc.left + 0.5f, (REAL)searchRc.top + 0.5f, pillW - 1.0f, pillH - 1.0f),
                  (pillH - 1.0f) * 0.5f);
        Pen pen(Col(t.text, 175), 1.4f);
        g.DrawPath(&pen, &ring);
    }

    SearchIcon((float)searchRc.left + 21.0f, cy, searchActive || searchHover ? t.text : t.subtext);

    RECT browseRc = Rc((float)searchRc.right - 38.0f, cy - 16.0f, 30.0f, 32.0f);
    v.browse_btn_rect_ = browseRc;
    {
        Pen divPen(Col(Mix(t.surface2, t.text, 0.18)), 1.0f);
        float divX = (float)browseRc.left - 4.0f;
        g.DrawLine(&divPen, divX, cy - 10.0f, divX, cy + 10.0f);
    }
    bool browseActive = (v.page_ == View::Page::Search && v.query_.empty());
    bool browseHover = Hover(browseRc);
    BrowseIcon((browseRc.left + browseRc.right) * 0.5f, cy, browseActive || browseHover ? t.text : t.subtext, browseActive);

    float rightBound = (float)browseRc.left - 8.0f;
    if (!v.query_.empty() && pillW >= 180.0f) {
        RECT clearRc = Rc(rightBound - 24.0f, cy - 12.0f, 22.0f, 24.0f);
        v.search_clear_rect_ = clearRc;
        CloseIcon((clearRc.left + clearRc.right) * 0.5f, cy, 4.0f, Hover(clearRc) ? t.text : t.subtext);
        rightBound = (float)clearRc.left - 4.0f;
    }

    float tx = (float)searchRc.left + 40.0f;
    float textW = std::max(20.0f, rightBound - tx);
    RectF textBox(tx, (REAL)searchRc.top, textW, pillH);
    if (v.query_.empty())
        Text(L"What do you want to play?", 14.0f, false, t.subtext, textBox, StringAlignmentNear, StringAlignmentCenter);
    else
        Text(v.query_, 14.0f, false, t.text, textBox, StringAlignmentNear, StringAlignmentCenter);

    if (v.search_focused_) {
        float caretX = tx + std::min(CaretOffset(v.query_, 14.0f, false), textW - 1.0f);
        float caretH = 18.0f;
        float caretY = cy - caretH * 0.5f;
        SolidBrush caret(Col(t.text));
        g.FillRectangle(&caret, caretX, caretY, 1.5f, caretH);
        v.search_caret_rect_ = RECT{(LONG)std::floor(caretX), (LONG)std::floor(caretY),
                                    (LONG)std::ceil(caretX + 1.5f), (LONG)std::ceil(caretY + caretH)};
    }

    AddHit(searchRc, true, View::Nav::Search, {}, false);
    if (!IsRectEmpty(&v.search_clear_rect_))
        AddHit(v.search_clear_rect_, true, View::Nav::ClearSearch, {}, false);
    AddHit(browseRc, true, View::Nav::Browse, {}, false);
}

// The playlist or search the user opened from the Visualizer page: it takes the place of the library list
void Painter::SidePanel(const RECT& r)
{
    const int sw = r.right - r.left;
    int ry = r.top + 12;
    RECT closeRc = Rc((float)r.right - 44.0f, (float)ry, 32.0f, 32.0f);
    if (Hover(closeRc))
        Fill(F(closeRc), Mix(t.surface2, t.text, 0.08), 8.0f);
    CloseIcon((closeRc.left + closeRc.right) * 0.5f, (closeRc.top + closeRc.bottom) * 0.5f, 5.0f,
              Hover(closeRc) ? t.text : t.subtext);
    AddHit(closeRc, true, View::Nav::CloseSideView, {}, false);

    const PlaylistItem* list = nullptr;
    std::wstring title = L"Search";
    std::vector<std::pair<int, int>> refs;
    if (v.side_view_ == View::SideView::List) {
        if (v.side_list_ == View::kLikedList) {
            list = &v.LikedPlaylist();
        } else if (v.side_list_ >= 0 && v.side_list_ < (int)v.library.lists.size()) {
            list = &v.library.lists[v.side_list_];
        }
        if (list) {
            title = v.side_list_ == View::kLikedList ? L"Liked Songs" : list->name;
            for (int j = 0; j < (int)list->tracks.size(); ++j)
                refs.push_back({v.side_list_, j});
        }
    } else if (!v.query_.empty()) {
        std::wstringstream parts(Lower(v.query_));
        std::vector<std::wstring> words;
        for (std::wstring word; parts >> word;)
            words.push_back(word);
        int libIdx = v.LibraryListIndex();
        int firstList = libIdx >= 0 ? libIdx : 0;
        int endList = libIdx >= 0 ? libIdx + 1 : (int)v.library.lists.size();
        std::set<std::wstring> seen;
        for (int i = firstList; i < endList; ++i) {
            if (libIdx < 0 && (v.library.lists[i].kind == L"browse" || v.library.lists[i].kind == L"frequent"))
                continue;
            for (int j = 0; j < (int)v.library.lists[i].tracks.size(); ++j) {
                const TrackItem& tr = v.library.lists[i].tracks[j];
                std::wstring hay = Lower(tr.title + L" " + tr.artist + L" " + tr.album + L" " + tr.genre);
                bool all = std::all_of(words.begin(), words.end(),
                                       [&](const std::wstring& w) { return hay.find(w) != std::wstring::npos; });
                if (all && seen.insert(tr.path).second)
                    refs.push_back({i, j});
            }
        }
    }
    Text(title, 15.0f, true, t.text, RectF((REAL)r.left + 16.0f, (REAL)ry, (REAL)sw - 72.0f, 32.0f), StringAlignmentNear,
         StringAlignmentCenter);
    ry += 44;

    RECT listArea{r.left, ry, r.right, std::max<int>(ry, r.bottom - 6)};
    v.sidebar_view_height_ = (int)(listArea.bottom - listArea.top);
    if (refs.empty()) {
        const wchar_t* none = (v.side_view_ == View::SideView::Search && v.query_.empty()) ? L"Type in the search box."
                                                                                          : L"No songs found.";
        Text(none, 13.0f, false, t.subtext, RectF((REAL)r.left + 16.0f, (REAL)ry, (REAL)sw - 32.0f, 24.0f));
        v.side_content_height_ = 0;
        return;
    }
    const int rowH = 56;
    v.side_content_height_ = (int)refs.size() * rowH;
    v.side_scroll_ = std::min(v.side_scroll_, std::max(0, v.side_content_height_ - v.sidebar_view_height_));
    GraphicsState listState = g.Save();
    g.SetClip(F(listArea), CombineModeIntersect);
    int first = std::max(0, v.side_scroll_ / rowH);
    for (int idx = first; idx < (int)refs.size(); ++idx) {
        int top = listArea.top - v.side_scroll_ + idx * rowH;
        if (top >= listArea.bottom)
            break;
        const auto& ref = refs[idx];
        const TrackItem& tr = (v.side_view_ == View::SideView::List && list) ? list->tracks[ref.second]
                                                                             : v.library.lists[ref.first].tracks[ref.second];
        RECT rowRc = Rc((float)r.left + 6.0f, (float)top + 2.0f, (float)sw - 12.0f, (float)rowH - 4.0f);
        bool hover = Hover(rowRc) && PtInRect(&listArea, v.mouse_);
        bool selected = v.selected_list_ == ref.first && v.selected_track_ == ref.second;
        bool playing = !v.now_.path.empty() && EqualsPathIgnoreCase(v.now_.path, tr.path);
        if (selected || hover)
            Fill(F(rowRc), Mix(t.surface, t.text, selected ? 0.10 : 0.06), 6.0f);
        Cover(tr.title, RectF((REAL)r.left + 12.0f, (REAL)top + 8.0f, 40.0f, 40.0f), 4.0f,
              tr.art.empty() ? std::vector<std::wstring>{} : std::vector<std::wstring>{tr.art});
        float tx = (float)r.left + 62.0f, tw = (float)sw - 62.0f - 14.0f;
        Text(tr.title.empty() ? tr.path : tr.title, 14.0f, false, playing ? t.accent : t.text,
             RectF(tx, (REAL)top + 8.0f, tw, 20.0f));
        Text(tr.artist, 13.0f, false, t.subtext, RectF(tx, (REAL)top + 28.0f, tw, 18.0f));
        RECT clipped{};
        if (IntersectRect(&clipped, &rowRc, &listArea)) {
            v.row_hits_.push_back({clipped, ref.first, ref.second, tr});
            AddHit(clipped, false, View::Nav::SelectRow, {Action::PlayTrack, ref.first, ref.second, -1, tr.path}, false);
        }
    }
    ScrollThumb(listArea, v.side_scroll_, v.side_content_height_, v.sidebar_view_height_, &v.side_scroll_);
    g.Restore(listState);
}

void Painter::Sidebar()
{
    RECT r = v.sidebar_;
    int sw = r.right - r.left;
    int sh = r.bottom - r.top;
    if (sw <= 20 || sh <= 20)
        return;
    Fill(F(r), t.surface, 8.0f);
    GraphicsPath sidebarPath;
    RoundPath(sidebarPath, F(r), 8.0f);
    GraphicsState sidebarState = g.Save();
    g.SetClip(&sidebarPath, CombineModeIntersect);
    if (v.side_view_open()) {
        SidePanel(r);
        g.Restore(sidebarState);
        return;
    }

    std::vector<View::LibraryEntry> entries = v.BuildLibraryEntries();
    bool collapsed = v.effective_library_collapsed_;

    if (collapsed) {
        RECT colRc = Rc((float)r.left + (sw - 36.0f) * 0.5f, (float)r.top + 12.0f, 36.0f, 36.0f);
        if (Hover(colRc))
            Fill(F(colRc), Mix(t.surface2, t.text, 0.08), 8.0f);
        LibraryCollapseIcon((colRc.left + colRc.right) * 0.5f, (colRc.top + colRc.bottom) * 0.5f,
                            Hover(colRc) ? t.text : t.subtext);
        AddHit(colRc, true, View::Nav::ToggleLibraryCollapse, {}, false);

        RECT creRc = Rc((float)r.left + (sw - 36.0f) * 0.5f, (float)r.top + 56.0f, 36.0f, 36.0f);
        v.library_create_rect_ = creRc;
        Fill(F(creRc), Hover(creRc) ? Mix(t.surface2, t.text, 0.10) : t.surface2, 18.0f);
        PlusIcon((creRc.left + creRc.right) * 0.5f, (creRc.top + creRc.bottom) * 0.5f, 5.5f,
                 Hover(creRc) ? t.text : t.subtext);
        AddHit(creRc, true, View::Nav::NewPlaylist, {}, false);

        RECT listArea{r.left, r.top + 102, r.right, std::max(r.top + 102, r.bottom - 6)};
        v.sidebar_view_height_ = (int)(listArea.bottom - listArea.top);
        GraphicsState listState = g.Save();
        g.SetClip(F(listArea), CombineModeIntersect);
        int py = listArea.top - v.sidebar_scroll_;
        const int rowH = 60;
        for (const auto& e : entries) {
            if (py + rowH > listArea.top && py < listArea.bottom) {
                RECT rowRc = Rc((float)r.left + 6.0f, (float)py + 2.0f, (float)sw - 12.0f, (float)rowH - 4.0f);
                RECT tileRc = Rc((float)r.left + (sw - 48.0f) * 0.5f, (float)py + 6.0f, 48.0f, 48.0f);
                bool active = (e.kind == View::LibraryEntry::Kind::Liked && v.page_ == View::Page::Liked) ||
                              (e.kind == View::LibraryEntry::Kind::Dj && v.page_ == View::Page::Dj) ||
                              (e.kind == View::LibraryEntry::Kind::Album && v.page_ == View::Page::Album &&
                               AlbumKey(v.current_album_) == AlbumKey(e.album)) ||
                              (e.kind == View::LibraryEntry::Kind::Artist && v.page_ == View::Page::Artist &&
                               v.ArtistKey(v.current_artist_) == v.ArtistKey(e.artist)) ||
                              ((e.kind == View::LibraryEntry::Kind::UserPlaylist ||
                                e.kind == View::LibraryEntry::Kind::LibrarySongs ||
                                e.kind == View::LibraryEntry::Kind::Mix) &&
                               v.page_ == View::Page::Playlist && v.list_ == e.listIndex);
                bool djWait = (e.kind == View::LibraryEntry::Kind::Dj && !v.dj_.ready);
                bool hover = !djWait && Hover(rowRc) && PtInRect(&listArea, v.mouse_);
                if (active || hover)
                    Fill(F(rowRc), Mix(t.surface, t.text, active ? 0.10 : 0.06), 6.0f);
                RectF cov = F(tileRc);
                if (e.kind == View::LibraryEntry::Kind::Liked)
                    LikedCover(cov, 6.0f, 18.0f);
                else if (e.kind == View::LibraryEntry::Kind::Dj)
                    DjCover(cov, 6.0f, 20.0f);
                else
                    Cover(e.name, cov, e.roundCover ? 24.0f : 6.0f, e.arts);
                if (e.isPlaying) {
                    GraphicsPath ring;
                    RoundPath(ring, RectF(cov.X - 1.5f, cov.Y - 1.5f, cov.Width + 3.0f, cov.Height + 3.0f),
                              e.roundCover ? 25.5f : 7.5f);
                    Pen p(Col(t.accent), 1.6f);
                    g.DrawPath(&p, &ring);
                }
                RECT clipped{};
                if (IntersectRect(&clipped, &rowRc, &listArea)) {
                    v.library_row_rects_.push_back(clipped);
                    if (e.kind == View::LibraryEntry::Kind::Liked) {
                        v.library_liked_rect_ = clipped;
                        AddHit(clipped, true, View::Nav::Liked, {}, false);
                    } else if (e.kind == View::LibraryEntry::Kind::Dj) {
                        v.dj_btn_rect_ = clipped;
                        if (!djWait)
                            AddHit(clipped, true, View::Nav::OpenDj, {}, false);
                    } else if (e.kind == View::LibraryEntry::Kind::LibrarySongs) {
                        v.library_songs_rect_ = clipped;
                        AddHit(clipped, true, View::Nav::OpenLibrary, {}, false);
                    } else if (e.kind == View::LibraryEntry::Kind::Album) {
                        AddHit(clipped, true, View::Nav::OpenAlbum,
                               {Action::None, -1, -1, -1, e.album}, false);
                    } else if (e.kind == View::LibraryEntry::Kind::Artist) {
                        AddHit(clipped, true, View::Nav::OpenArtist, {Action::None, -1, -1, -1, e.artist}, false);
                    } else {
                        AddHit(clipped, true, View::Nav::OpenList, {Action::None, e.listIndex, -1}, false);
                        if (e.kind == View::LibraryEntry::Kind::UserPlaylist)
                            v.sidebar_list_hits_.push_back({clipped, e.listIndex});
                    }
                }
            }
            py += rowH;
        }
        v.sidebar_content_height_ = (int)entries.size() * rowH;
        int slimit = std::max(0, v.sidebar_content_height_ - v.sidebar_view_height_);
        if (v.sidebar_scroll_ > slimit)
            v.sidebar_scroll_ = slimit;
        ScrollThumb(listArea, v.sidebar_scroll_, v.sidebar_content_height_, v.sidebar_view_height_, &v.sidebar_scroll_);
        g.Restore(listState);
        g.Restore(sidebarState);
        return;
    }

    // Expanded "Your Library" panel
    int ry = r.top + 12;
    RECT colRc = Rc((float)r.left + 12.0f, (float)ry, 32.0f, 32.0f);
    if (Hover(colRc))
        Fill(F(colRc), Mix(t.surface2, t.text, 0.08), 8.0f);
    LibraryCollapseIcon((colRc.left + colRc.right) * 0.5f, (colRc.top + colRc.bottom) * 0.5f,
                        Hover(colRc) ? t.text : t.subtext);
    AddHit(colRc, true, View::Nav::ToggleLibraryCollapse, {}, false);

    float createW = 84.0f;
    RECT creRc = Rc((float)r.right - 12.0f - createW, (float)ry + 1.0f, createW, 30.0f);
    v.library_create_rect_ = creRc;
    bool creHover = Hover(creRc);
    Fill(F(creRc), creHover ? Mix(t.surface2, t.text, 0.10) : t.surface2, 15.0f);
    PlusIcon((float)creRc.left + 15.0f, (creRc.top + creRc.bottom) * 0.5f, 4.5f, creHover ? t.text : t.text);
    Text(L"Create", 13.0f, true, creHover ? t.text : t.text,
         RectF((REAL)creRc.left + 26.0f, (REAL)creRc.top, createW - 34.0f, 30.0f), StringAlignmentNear, StringAlignmentCenter);
    AddHit(creRc, true, View::Nav::NewPlaylist, {}, false);

    float titleLeft = (float)colRc.right + 6.0f;
    Text(L"Your Library", 15.0f, true, Hover(colRc) ? t.text : t.subtext,
         RectF(titleLeft, (REAL)ry, std::max(40.0f, (float)creRc.left - 8.0f - titleLeft), 32.0f),
         StringAlignmentNear, StringAlignmentCenter);
    ry += 42;

    // Filter chips: Playlists, Albums, Artists, Mixes
    struct LibChip {
        View::LibraryFilter filter;
        const wchar_t* label;
    };
    static const LibChip kLibChips[4] = {
        {View::LibraryFilter::Playlists, L"Playlists"},
        {View::LibraryFilter::Albums, L"Albums"},
        {View::LibraryFilter::Artists, L"Artists"},
        {View::LibraryFilter::Mixes, L"Mixes"},
    };
    float chipX = (float)r.left + 12.0f;
    float chipMaxRight = (float)r.right - 12.0f;
    float padX = (chipMaxRight - chipX >= 256.0f) ? 8.0f : 6.5f;
    for (int i = 0; i < 4; ++i) {
        bool active = (v.library_filter_ == kLibChips[i].filter);
        float cwText = Measure(kLibChips[i].label, 12.0f, true, true);
        float chipW = std::ceil(cwText) + padX * 2.0f;
        if (chipX + chipW > chipMaxRight && i > 0)
            break;
        RECT cRc = Rc(chipX, (float)ry, chipW, 28.0f);
        v.library_chip_rects_.push_back(cRc);
        bool chHover = Hover(cRc);
        Rgb bgCol = active ? t.text : (chHover ? Mix(t.surface2, t.text, 0.08) : t.surface2);
        Rgb fgCol = active ? t.bg : t.text;
        Fill(F(cRc), bgCol, 14.0f);
        Text(kLibChips[i].label, 12.0f, active, fgCol, F(cRc), StringAlignmentCenter, StringAlignmentCenter);
        View::LibraryFilter nextFilter = active ? View::LibraryFilter::All : kLibChips[i].filter;
        AddHit(cRc, true, View::Nav::FilterLibrary, {Action::None, (int)nextFilter}, false);
        chipX += chipW + 4.0f;
    }
    ry += 36;

    // Library search + Recents sort row
    if (v.library_search_open_) {
        RECT boxRc = Rc((float)r.left + 12.0f, (float)ry, (float)sw - 24.0f, 30.0f);
        Fill(F(boxRc), t.surface2, 6.0f);
        SearchIcon((float)boxRc.left + 14.0f, (boxRc.top + boxRc.bottom) * 0.5f, t.text);
        RECT closeRc = Rc((float)boxRc.right - 26.0f, (float)ry + 3.0f, 24.0f, 24.0f);
        v.library_search_btn_rect_ = closeRc;
        CloseIcon((closeRc.left + closeRc.right) * 0.5f, (closeRc.top + closeRc.bottom) * 0.5f, 3.8f,
                  Hover(closeRc) ? t.text : t.subtext);
        float qx = (float)boxRc.left + 28.0f;
        float qw = std::max(20.0f, (float)closeRc.left - qx - 4.0f);
        if (v.library_query_.empty())
            Text(L"Search in Your Library", 12.5f, false, t.subtext, RectF(qx, (REAL)ry, qw, 30.0f),
                 StringAlignmentNear, StringAlignmentCenter);
        else
            Text(v.library_query_, 12.5f, false, t.text, RectF(qx, (REAL)ry, qw, 30.0f),
                 StringAlignmentNear, StringAlignmentCenter);
        float caretX = qx + std::min(qw - 2.0f, CaretOffset(v.library_query_, 12.5f, false));
        SolidBrush caret(Col(t.text));
        g.FillRectangle(&caret, caretX, (REAL)ry + 7.0f, 1.5f, 16.0f);
        AddHit(closeRc, true, View::Nav::ToggleLibrarySearch, {}, false);
    } else {
        RECT lsRc = Rc((float)r.left + 12.0f, (float)ry + 1.0f, 28.0f, 28.0f);
        v.library_search_btn_rect_ = lsRc;
        if (Hover(lsRc))
            Fill(F(lsRc), Mix(t.surface2, t.text, 0.08), 14.0f);
        SearchIcon((lsRc.left + lsRc.right) * 0.5f, (lsRc.top + lsRc.bottom) * 0.5f, Hover(lsRc) ? t.text : t.subtext);
        AddHit(lsRc, true, View::Nav::ToggleLibrarySearch, {}, false);

        const wchar_t* sortLabel = (v.library_sort_ == View::LibrarySort::Recents) ? L"Recents" : L"Alphabetical";
        float sortLabelW = std::ceil(Measure(sortLabel, 13.0f, false)) + 4.0f;
        float sortW = sortLabelW + 24.0f;
        RECT sortRc = Rc((float)r.right - 12.0f - sortW, (float)ry + 1.0f, sortW, 28.0f);
        v.library_sort_rect_ = sortRc;
        bool sortHover = Hover(sortRc);
        Rgb sortCol = sortHover ? t.text : t.subtext;
        Text(sortLabel, 13.0f, false, sortCol, RectF((REAL)sortRc.left, (REAL)sortRc.top, sortLabelW, 28.0f),
             StringAlignmentFar, StringAlignmentCenter);
        SortListIcon((float)sortRc.right - 12.0f, (sortRc.top + sortRc.bottom) * 0.5f, sortCol);
        AddHit(sortRc, true, View::Nav::CycleLibrarySort, {}, false);
    }
    ry += 38;

    RECT listArea{r.left, ry, r.right, std::max<int>(ry, r.bottom - 6)};
    v.sidebar_view_height_ = (int)(listArea.bottom - listArea.top);
    GraphicsState listState = g.Save();
    g.SetClip(F(listArea), CombineModeIntersect);

    int py = ry - v.sidebar_scroll_;
    const int rowH = 64;
    if (entries.empty()) {
        std::wstring emptyMsg = !v.library_query_.empty()
                                    ? L"Nothing matches your search"
                                    : (v.library_filter_ == View::LibraryFilter::Albums ? L"No albums with album tags yet"
                                                                                        : L"Nothing here yet");
        Text(emptyMsg, 13.0f, false, t.subtext, RectF((REAL)r.left + 16.0f, (REAL)ry + 12.0f, (REAL)sw - 32.0f, 36.0f));
    }
    for (const auto& e : entries) {
        if (py + rowH > listArea.top && py < listArea.bottom) {
            RECT item = Rc((float)r.left + 8.0f, (float)py, (float)sw - 16.0f, (float)rowH);
            bool active = (e.kind == View::LibraryEntry::Kind::Liked && v.page_ == View::Page::Liked) ||
                          (e.kind == View::LibraryEntry::Kind::Dj && v.page_ == View::Page::Dj) ||
                          (e.kind == View::LibraryEntry::Kind::Album && v.page_ == View::Page::Album &&
                           AlbumKey(v.current_album_) == AlbumKey(e.album)) ||
                          (e.kind == View::LibraryEntry::Kind::Artist && v.page_ == View::Page::Artist &&
                           v.ArtistKey(v.current_artist_) == v.ArtistKey(e.artist)) ||
                          ((e.kind == View::LibraryEntry::Kind::UserPlaylist ||
                            e.kind == View::LibraryEntry::Kind::LibrarySongs ||
                            e.kind == View::LibraryEntry::Kind::Mix) &&
                           v.page_ == View::Page::Playlist && v.list_ == e.listIndex);
            bool djWait = (e.kind == View::LibraryEntry::Kind::Dj && !v.dj_.ready);
            bool hover = !djWait && Hover(item) && PtInRect(&listArea, v.mouse_);
            if (active || hover)
                Fill(F(item), Mix(t.surface, t.text, active ? 0.09 : 0.05), 6.0f);

            RectF cov((REAL)item.left + 8.0f, (REAL)item.top + 8.0f, 48.0f, 48.0f);
            if (e.kind == View::LibraryEntry::Kind::Liked)
                LikedCover(cov, 4.0f, 18.0f);
            else if (e.kind == View::LibraryEntry::Kind::Dj)
                DjCover(cov, 4.0f, 20.0f);
            else
                Cover(e.name, cov, e.roundCover ? 24.0f : 4.0f, e.arts);

            float tx = (float)item.left + 66.0f;
            float tw = std::max(24.0f, (float)item.right - tx - 8.0f);
            Rgb titleCol = djWait ? Mix(t.surface, t.subtext, 0.5)
                                  : (e.isPlaying ? t.accent : t.text);
            Text(djWait ? L"DJ loading" : e.name, 14.0f, true, titleCol,
                 RectF(tx, (REAL)item.top + 12.0f, tw, 20.0f), StringAlignmentNear, StringAlignmentCenter);
            Text(e.subtitle, 13.0f, false, t.subtext,
                 RectF(tx, (REAL)item.top + 34.0f, tw, 18.0f), StringAlignmentNear, StringAlignmentCenter);

            RECT clipped{};
            if (IntersectRect(&clipped, &item, &listArea)) {
                v.library_row_rects_.push_back(clipped);
                if (e.kind == View::LibraryEntry::Kind::Liked) {
                    v.library_liked_rect_ = clipped;
                    AddHit(clipped, true, View::Nav::Liked, {}, false);
                } else if (e.kind == View::LibraryEntry::Kind::Dj) {
                    v.dj_btn_rect_ = clipped;
                    if (!djWait)
                        AddHit(clipped, true, View::Nav::OpenDj, {}, false);
                } else if (e.kind == View::LibraryEntry::Kind::LibrarySongs) {
                    v.library_songs_rect_ = clipped;
                    AddHit(clipped, true, View::Nav::OpenLibrary, {}, false);
                } else if (e.kind == View::LibraryEntry::Kind::Album) {
                    AddHit(clipped, true, View::Nav::OpenAlbum,
                           {Action::None, -1, -1, -1, e.album}, false);
                } else if (e.kind == View::LibraryEntry::Kind::Artist) {
                    AddHit(clipped, true, View::Nav::OpenArtist, {Action::None, -1, -1, -1, e.artist}, false);
                } else {
                    AddHit(clipped, true, View::Nav::OpenList, {Action::None, e.listIndex, -1}, false);
                    if (e.kind == View::LibraryEntry::Kind::UserPlaylist)
                        v.sidebar_list_hits_.push_back({clipped, e.listIndex});
                }
            }
        }
        py += rowH;
    }
    v.sidebar_content_height_ = (int)entries.size() * rowH;
    int slimit = std::max(0, v.sidebar_content_height_ - v.sidebar_view_height_);
    if (v.sidebar_scroll_ > slimit)
        v.sidebar_scroll_ = slimit;
    ScrollThumb(listArea, v.sidebar_scroll_, v.sidebar_content_height_, v.sidebar_view_height_, &v.sidebar_scroll_);

    g.Restore(listState);
    g.Restore(sidebarState);
}
