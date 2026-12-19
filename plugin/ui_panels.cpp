#include "ui_painter.h"

using namespace ui_detail;
using namespace Gdiplus;

RECT Painter::RightPanelHeader(RECT panel, const std::wstring& title, int closeOffset)
{
    int pw = panel.right - panel.left;
    Text(title, 15.5f, true, t.text,
         RectF((REAL)panel.left + 16.0f, (REAL)panel.top + 8.0f, std::max(40.0f, (REAL)pw - 64.0f - closeOffset), 36.0f),
         StringAlignmentNear, StringAlignmentCenter);
    RECT closeRc{panel.right - 40 - closeOffset, panel.top + 12, panel.right - 12 - closeOffset, panel.top + 40};
    bool hover = Hover(closeRc);
    if (hover)
        Fill(F(closeRc), Mix(t.surface2, t.text, 0.10), 14.0f);
    CloseIcon((closeRc.left + closeRc.right) * 0.5f, (closeRc.top + closeRc.bottom) * 0.5f, 4.5f,
              hover ? t.text : t.subtext);
    AddHit(closeRc, true, View::Nav::CloseRightPanel, {}, false);
    Pen sep(Col(Mix(t.surface2, t.text, 0.08)), 1.0f);
    g.DrawLine(&sep, (REAL)panel.left + 12.0f, (REAL)(panel.top + kRightPanelHeaderH - 1),
               (REAL)panel.right - 12.0f, (REAL)(panel.top + kRightPanelHeaderH - 1));
    return closeRc;
}

void Painter::NowPlayingPanel()
{
    RECT panel = v.right_panel_rect_;
    if (IsRectEmpty(&panel))
        return;
    RectF panelF = F(panel);
    Fill(panelF, t.surface, 8.0f);
    GraphicsPath panelClip;
    RoundPath(panelClip, panelF, 8.0f);
    GraphicsState pState = g.Save();
    g.SetClip(&panelClip, CombineModeIntersect);

    std::wstring headerTitle = !v.queue_list_name_.empty() ? v.queue_list_name_ : L"Now Playing";
    v.now_view_close_rect_ = RightPanelHeader(panel, headerTitle, 32);

    RECT bodyArea{panel.left, panel.top + kRightPanelHeaderH, panel.right, std::max(panel.top + kRightPanelHeaderH, panel.bottom - 8)};
    v.now_view_view_height_ = std::max(0, (int)(bodyArea.bottom - bodyArea.top));
    GraphicsState bState = g.Save();
    g.SetClip(F(bodyArea), CombineModeIntersect);

    int pw = panel.right - panel.left;
    float pad = 16.0f;
    float innerW = std::max(60.0f, (float)pw - pad * 2.0f);
    int ny = bodyArea.top + 12 - v.now_view_scroll_;
    int startY = ny;

    bool hasTrack = !v.now_.path.empty() || !v.now_.title.empty();
    std::wstring title = !v.now_.title.empty() ? v.now_.title : FileNameOf(v.now_.path);
    std::wstring art = hasTrack ? v.FindTrackArt(v.now_.path) : std::wstring();
    std::vector<std::wstring> arts;
    if (!art.empty())
        arts.push_back(art);

    if (!hasTrack) {
        Text(L"Nothing playing", 16.0f, true, t.text,
             RectF((REAL)panel.left + pad, (REAL)bodyArea.top + 64.0f, innerW, 24.0f),
             StringAlignmentCenter, StringAlignmentCenter);
        Text(L"Play a song to view track details.", 13.0f, false, t.subtext,
             RectF((REAL)panel.left + pad, (REAL)bodyArea.top + 92.0f, innerW, 34.0f),
             StringAlignmentCenter, StringAlignmentCenter);
        v.now_view_content_height_ = v.now_view_view_height_;
        g.Restore(bState);
        g.Restore(pState);
        return;
    }

    RectF cov((REAL)panel.left + pad, (REAL)ny, innerW, innerW);
    Cover(title, cov, 8.0f, arts);
    ny += (int)innerW + 14;

    // Track title + artist + Heart button
    float heartSize = 30.0f;
    float textW = std::max(40.0f, innerW - heartSize - 8.0f);
    Text(title, 18.0f, true, t.text, RectF((REAL)panel.left + pad, (REAL)ny, textW, 24.0f),
         StringAlignmentNear, StringAlignmentCenter);
    if (!v.now_.artist.empty()) {
        RECT artistHitRc = Rc((float)panel.left + pad, (float)ny + 24.0f, textW, 20.0f);
        bool arHover = Hover(artistHitRc);
        Text(v.now_.artist, 14.0f, false, arHover ? t.text : t.subtext, F(artistHitRc),
             StringAlignmentNear, StringAlignmentCenter);
        RECT arClipped{};
        if (IntersectRect(&arClipped, &artistHitRc, &bodyArea))
            AddHit(arClipped, true, View::Nav::OpenArtist, {Action::None, -1, -1, -1, v.now_.artist}, false);
    }
    if (!v.now_.path.empty()) {
        RECT heartRc = Rc((float)panel.right - pad - heartSize, (float)ny + 6.0f, heartSize, heartSize);
        RECT hClipped{};
        if (IntersectRect(&hClipped, &heartRc, &bodyArea)) {
            v.now_view_heart_rect_ = hClipped;
            bool liked = v.IsLiked(v.now_.path);
            bool hHover = Hover(hClipped);
            Heart((heartRc.left + heartRc.right) * 0.5f, (heartRc.top + heartRc.bottom) * 0.5f, 18.0f,
                  liked ? t.accent : (hHover ? t.text : t.subtext), liked);
            AddHit(hClipped, true, View::Nav::ToggleBarLike, {}, false);
        }
    }
    ny += 56;

    // DJ caption if speaking
    if (v.dj_.enabled && v.dj_.speaking && !v.dj_.caption.empty()) {
        size_t count = DjRevealCount(v.dj_.caption, v.dj_.captionAge);
        if (count > 0) {
            std::wstring shown = v.dj_.caption.substr(0, count);
            Font capFont(&family, 13.0f, FontStyleRegular, UnitPixel);
            StringFormat capFmt(StringFormatFlagsLineLimit);
            RectF capBox;
            g.MeasureString(shown.c_str(), -1, &capFont, RectF(0, 0, innerW - 24.0f, 300.0f), &capFmt, &capBox);
            float cardH = std::max(44.0f, std::ceil(capBox.Height) + 24.0f);
            RectF card((REAL)panel.left + pad, (REAL)ny, innerW, cardH);
            Fill(card, t.surface2, 8.0f);
            TextWrap(shown, 13.0f, false, t.text, RectF(card.X + 12.0f, card.Y + 10.0f, innerW - 24.0f, cardH - 20.0f));
            ny += (int)cardH + 12;
        }
    }

    // "About the artist" card
    if (!v.now_.artist.empty()) {
        const View::ArtistAbout* about = v.AboutArtist(v.now_.artist);
        const float introH = about ? AboutHeight(*about, innerW - 28.0f) : 0.0f;
        RECT aboutRc = Rc((float)panel.left + pad, (REAL)ny, innerW, 88.0f + introH);
        RectF aboutF = F(aboutRc);
        bool abHover = Hover(aboutRc);
        Fill(aboutF, abHover ? Mix(t.surface2, t.text, 0.06) : t.surface2, 8.0f);
        Text(L"About the artist", 13.0f, true, t.subtext,
             RectF(aboutF.X + 14.0f, aboutF.Y + 12.0f, innerW - 28.0f, 18.0f));
        Text(v.now_.artist, 16.0f, true, t.text,
             RectF(aboutF.X + 14.0f, aboutF.Y + 34.0f, innerW - 28.0f, 22.0f));
        size_t artistTracks = v.ArtistPlaylist(v.now_.artist, v.now_artist_playlist_).tracks.size();
        std::wstring countLine = (artistTracks == 1)
                                     ? L"1 song in your library"
                                     : std::to_wstring(artistTracks) + L" songs in your library";
        Text(countLine, 13.0f, false, t.subtext,
             RectF(aboutF.X + 14.0f, aboutF.Y + 58.0f, innerW - 28.0f, 18.0f));
        if (about)
            AboutText(*about, aboutF.X + 14.0f, aboutF.Y + 84.0f, innerW - 28.0f);
        RECT abClipped{};
        if (IntersectRect(&abClipped, &aboutRc, &bodyArea)) {
            v.now_view_about_rect_ = abClipped;
            AddHit(abClipped, true, View::Nav::OpenArtist, {Action::None, -1, -1, -1, v.now_.artist}, false);
        }
        ny += 100 + (int)introH;
    }

    // "Next in queue" card
    {
        const QueueItem* nextItem = !v.queue_next_.empty() ? &v.queue_next_[0]
                                    : (!v.queue_upcoming_.empty() ? &v.queue_upcoming_[0] : nullptr);
        float cardH = nextItem ? 98.0f : 72.0f;
        RECT nqRc = Rc((float)panel.left + pad, (REAL)ny, innerW, cardH);
        RectF nqF = F(nqRc);
        Fill(nqF, t.surface2, 8.0f);
        Text(L"Next in queue", 13.0f, true, t.text,
             RectF(nqF.X + 14.0f, nqF.Y + 12.0f, innerW - 110.0f, 20.0f));

        RECT openQRc = Rc(nqF.GetRight() - 94.0f, nqF.Y + 10.0f, 82.0f, 24.0f);
        RECT oqClipped{};
        if (IntersectRect(&oqClipped, &openQRc, &bodyArea)) {
            v.now_view_open_queue_rect_ = oqClipped;
            bool oqHover = Hover(oqClipped);
            Text(L"Open queue", 12.5f, true, oqHover ? t.text : t.subtext, F(openQRc),
                 StringAlignmentFar, StringAlignmentCenter);
            AddHit(oqClipped, true, View::Nav::OpenQueueFromNowView, {Action::ToggleQueue}, false);
        }
        if (nextItem) {
            const TrackItem& ntr = nextItem->track;
            std::wstring nArt = !ntr.art.empty() ? ntr.art : v.FindTrackArt(ntr.path);
            std::wstring nTitle = !ntr.title.empty() ? ntr.title : FileNameOf(ntr.path);
            Cover(nTitle, RectF(nqF.X + 14.0f, nqF.Y + 42.0f, 40.0f, 40.0f), 4.0f,
                  nArt.empty() ? std::vector<std::wstring>{} : std::vector<std::wstring>{nArt});
            Text(nTitle, 13.5f, true, t.text, RectF(nqF.X + 64.0f, nqF.Y + 43.0f, innerW - 78.0f, 18.0f));
            Text(ntr.artist, 12.5f, false, t.subtext, RectF(nqF.X + 64.0f, nqF.Y + 62.0f, innerW - 78.0f, 18.0f));
        } else {
            Text(L"Queue is empty", 13.0f, false, t.subtext,
                 RectF(nqF.X + 14.0f, nqF.Y + 40.0f, innerW - 28.0f, 20.0f));
        }
        RECT nqClipped{};
        if (IntersectRect(&nqClipped, &nqRc, &bodyArea))
            v.now_view_next_queue_rect_ = nqClipped;
        ny += (int)cardH + 12;
    }

    v.now_view_content_height_ = std::max(0, ny - startY + 8);
    int limit = std::max(0, v.now_view_content_height_ - v.now_view_view_height_);
    if (v.now_view_scroll_ > limit)
        v.now_view_scroll_ = limit;

    g.Restore(bState);
    g.Restore(pState);
}

void Painter::ConnectPanel()
{
    RECT panel = v.right_panel_rect_;
    if (IsRectEmpty(&panel))
        return;
    RectF panelF = F(panel);
    Fill(panelF, t.surface, 8.0f);
    GraphicsPath clipPath;
    RoundPath(clipPath, panelF, 8.0f);
    GraphicsState state = g.Save();
    g.SetClip(&clipPath, CombineModeIntersect);

    v.connect_close_rect_ = RightPanelHeader(panel, L"Connect");

    float x = (float)panel.left + 12.0f;
    float innerW = std::max(60.0f, (float)(panel.right - panel.left) - 24.0f);
    float yPos = (float)panel.top + kRightPanelHeaderH + 6.0f;

    bool hasCurrent = !v.device_current_item_.friendly.empty();
    if (hasCurrent) {
        RectF curBox(x, yPos, innerW, 64.0f);
        Fill(curBox, Mix(t.surface2, t.accent, 0.14), 8.0f);
        DeviceTypeIcon(curBox.X + 24.0f, curBox.Y + 32.0f, 20.0f,
                       v.device_current_item_.headphones, t.accent, true);
        float tx = curBox.X + 46.0f;
        float driverW = 0.0f;
        if (!v.device_current_item_.driver.empty()) {
            driverW = std::min(90.0f, Measure(v.device_current_item_.driver, 11.5f, false) + 8.0f);
            Text(v.device_current_item_.driver, 11.5f, false, t.subtext,
                 RectF(curBox.GetRight() - driverW - 10.0f, curBox.Y + 12.0f, driverW, 40.0f),
                 StringAlignmentFar, StringAlignmentCenter);
        }
        float tw = std::max(20.0f, curBox.GetRight() - tx - 10.0f - driverW);
        Text(L"Current device", 12.0f, true, t.accent, RectF(tx, curBox.Y + 12.0f, tw, 18.0f));
        Text(v.device_current_item_.friendly, 14.0f, true, t.text, RectF(tx, curBox.Y + 31.0f, tw, 22.0f));
        yPos += 70.0f;
    }

    Text(L"Select another device", 13.0f, true, t.text, RectF(x + 4.0f, yPos, innerW - 8.0f, 26.0f),
         StringAlignmentNear, StringAlignmentCenter);

    GraphicsState listState = g.Save();
    g.SetClip(F(v.device_list_rect_), CombineModeIntersect);
    if (v.device_items_.empty()) {
        Text(L"No other audio outputs found", 13.0f, false, t.subtext,
             RectF(x + 4.0f, (REAL)v.device_list_rect_.top + 4.0f, innerW - 8.0f, 28.0f),
             StringAlignmentNear, StringAlignmentCenter);
    } else {
        for (size_t i = 0; i < v.device_items_.size(); ++i) {
            const View::DeviceItem& item = v.device_items_[i];
            if (IsRectEmpty(&item.rect))
                continue;
            int iy = v.device_list_rect_.top - v.device_scroll_ + (int)i * kDeviceItemH;
            RectF rowF(x, (REAL)iy, innerW, (REAL)kDeviceItemH);
            bool hover = Hover(item.rect) && PtInRect(&v.device_list_rect_, v.mouse_) != 0;
            if (hover)
                Fill(rowF, Mix(t.surface2, t.text, 0.08), 6.0f);
            DeviceTypeIcon(rowF.X + 22.0f, rowF.Y + rowF.Height * 0.5f, 18.0f,
                           item.headphones, hover ? t.text : t.subtext, false);
            float driverW = 0.0f;
            if (!item.driver.empty()) {
                driverW = std::min(90.0f, Measure(item.driver, 11.5f, false) + 8.0f);
                Text(item.driver, 11.5f, false, t.subtext,
                     RectF(rowF.GetRight() - driverW - 10.0f, rowF.Y, driverW, rowF.Height),
                     StringAlignmentFar, StringAlignmentCenter);
            }
            float textLeft = rowF.X + 42.0f;
            Text(item.friendly, 13.5f, false, hover ? t.text : Mix(t.text, t.subtext, 0.08),
                 RectF(textLeft, rowF.Y, std::max(10.0f, rowF.GetRight() - textLeft - 10.0f - driverW), rowF.Height),
                 StringAlignmentNear, StringAlignmentCenter);
            AddHit(item.rect, true, View::Nav::SelectConnectDevice,
                   {Action::SelectOutput, -1, -1, -1, item.full}, false);
        }
    }
    g.Restore(listState);
    g.Restore(state);
}

void View::SetQueue(const std::wstring& listName, std::vector<QueueItem> nextInQueue, std::vector<QueueItem> nextFromList)
{
    queue_list_name_ = listName;
    queue_next_ = std::move(nextInQueue);
    queue_upcoming_ = std::move(nextFromList);
    if (!menu_.open || menu_.kind != MenuKind::QueueRow)
        return;
    // An open row menu follows its song to the row it has now, and closes when the song has left
    const std::vector<QueueItem>& rows = menu_.list == 0 ? queue_next_ : queue_upcoming_;
    int found = -1;
    for (int i = 0; i < (int)rows.size(); ++i)
        if (rows[i].track.path == menu_.item.path && (found < 0 || std::abs(i - menu_.track) < std::abs(found - menu_.track)))
            found = i;
    if (found < 0)
        CloseMenu();
    else
        menu_.track = found;
}

void Painter::QueuePanel()
{
    RECT panel = v.right_panel_rect_;
    if (IsRectEmpty(&panel))
        return;
    RectF panelF = F(panel);
    Fill(panelF, t.surface, 8.0f);

    GraphicsPath panelClip;
    RoundPath(panelClip, panelF, 8.0f);
    GraphicsState pState = g.Save();
    g.SetClip(&panelClip, CombineModeIntersect);

    int pw = panel.right - panel.left;
    RightPanelHeader(panel, L"Queue");

    RECT listArea{panel.left, panel.top + kRightPanelHeaderH, panel.right, panel.bottom};
    v.queue_view_height_ = std::max(0, (int)(listArea.bottom - listArea.top));
    GraphicsState lState = g.Save();
    g.SetClip(F(listArea), CombineModeIntersect);

    int qy = listArea.top + 10 - v.queue_scroll_;
    int startY = qy;
    int rx = panel.left + 12;
    int rw = std::max(60, pw - 24);

    Text(L"Now playing", 13.0f, true, t.subtext, RectF((REAL)rx + 4.0f, (REAL)qy, (REAL)(rw - 8), (REAL)kQueueSectionH),
         StringAlignmentNear, StringAlignmentCenter);
    qy += kQueueSectionH;
    bool hasNow = !v.now_.path.empty() || !v.now_.title.empty();
    if (hasNow) {
        RectF curF((REAL)rx, (REAL)qy, (REAL)rw, (REAL)kQueueRowH);
        Fill(curF, t.surface2, 6.0f);
        std::wstring art = v.FindTrackArt(v.now_.path);
        std::wstring curTitle = !v.now_.title.empty() ? v.now_.title : FileNameOf(v.now_.path);
        Cover(curTitle, RectF(curF.X + 8.0f, curF.Y + 8.0f, 40.0f, 40.0f), 4.0f,
              art.empty() ? std::vector<std::wstring>{} : std::vector<std::wstring>{art});
        float tx = curF.X + 56.0f;
        float tw = std::max(30.0f, curF.Width - 66.0f);
        Text(curTitle, 13.5f, true, t.accent, RectF(tx, curF.Y + 9.0f, tw, 18.0f), StringAlignmentNear, StringAlignmentCenter);
        if (!v.now_.artist.empty())
            Text(v.now_.artist, 12.0f, false, t.subtext, RectF(tx, curF.Y + 28.0f, tw, 16.0f),
                 StringAlignmentNear, StringAlignmentCenter);
        qy += kQueueRowH + 10;
    } else {
        Text(L"Nothing playing", 13.0f, false, t.subtext, RectF((REAL)rx + 4.0f, (REAL)qy, (REAL)(rw - 8), 28.0f),
             StringAlignmentNear, StringAlignmentCenter);
        qy += 34;
    }

    auto drawQueueSection = [&](const std::vector<QueueItem>& items, int section,
                                std::vector<RECT>& outRowRects) {
        outRowRects.assign(items.size(), RECT{});
        if (section == 0)
            v.queue_next_remove_rects_.assign(items.size(), RECT{});
        for (int idx = 0; idx < (int)items.size(); ++idx) {
            int rowTop = qy;
            qy += kQueueRowH;
            if (rowTop + kQueueRowH <= listArea.top || rowTop >= listArea.bottom)
                continue;
            const QueueItem& qi = items[idx];
            const TrackItem& tr = qi.track;
            RECT r{rx, rowTop, rx + rw, rowTop + kQueueRowH};
            RECT clipped{};
            if (!IntersectRect(&clipped, &r, &listArea))
                continue;
            bool draggingThis = (v.drag_ == View::Drag::QueueRow && v.queue_drag_section_ == section &&
                                 v.queue_drag_from_ == idx);
            bool hover = Hover(clipped);
            if (draggingThis)
                Fill(F(r), Mix(t.surface2, kHarbor, 0.16), 6.0f);
            else if (hover)
                Fill(F(r), t.surface2, 6.0f);

            if (v.drag_ == View::Drag::QueueRow && v.queue_drag_section_ == section &&
                idx == v.queue_drag_to_ && v.queue_drag_to_ != v.queue_drag_from_) {
                float dropY = (v.queue_drag_to_ < v.queue_drag_from_) ? (float)rowTop : (float)(rowTop + kQueueRowH - 2);
                SolidBrush dropBrush(Col(kHarbor));
                g.FillRectangle(&dropBrush, (REAL)rx + 6.0f, dropY, (REAL)std::max(20, rw - 12), 2.0f);
            }

            std::wstring art = !tr.art.empty() ? tr.art : v.FindTrackArt(tr.path);
            std::wstring title = !tr.title.empty() ? tr.title : FileNameOf(tr.path);
            Cover(title, RectF((REAL)rx + 8.0f, (REAL)rowTop + 8.0f, 40.0f, 40.0f), 4.0f,
                  art.empty() ? std::vector<std::wstring>{} : std::vector<std::wstring>{art});

            float tx = (float)rx + 56.0f;
            float textMaxW = std::max(30.0f, (float)rw - 92.0f);
            Text(title, 13.5f, false, t.text, RectF(tx, (REAL)rowTop + 9.0f, textMaxW, 18.0f),
                 StringAlignmentNear, StringAlignmentCenter);
            if (qi.recommended) {
                float tagW = 92.0f;
                float artW = std::max(0.0f, textMaxW - tagW - 6.0f);
                if (!tr.artist.empty() && artW > 24.0f) {
                    Text(tr.artist, 12.0f, false, t.subtext, RectF(tx, (REAL)rowTop + 28.0f, artW, 16.0f),
                         StringAlignmentNear, StringAlignmentCenter);
                }
                float tagX = (!tr.artist.empty() && artW > 24.0f) ? (tx + artW + 6.0f) : tx;
                RectF tagRc(tagX, (REAL)rowTop + 28.0f, tagW, 16.0f);
                Fill(tagRc, Mix(t.surface2, kHarbor, 0.16), 4.0f);
                Text(L"Recommended", 10.5f, true, kHarbor, tagRc, StringAlignmentCenter, StringAlignmentCenter);
            } else if (!tr.artist.empty()) {
                Text(tr.artist, 12.0f, false, t.subtext, RectF(tx, (REAL)rowTop + 28.0f, textMaxW, 16.0f),
                     StringAlignmentNear, StringAlignmentCenter);
            }

            outRowRects[idx] = clipped;
            v.queue_row_hits_.push_back({clipped, section, idx, qi});
            AddHit(clipped, true, View::Nav::QueueSelect, {Action::QueuePlay, section, idx, -1, tr.path}, false);

            RECT xRc{rx + rw - 30, rowTop + (kQueueRowH - 24) / 2, rx + rw - 6, rowTop + (kQueueRowH - 24) / 2 + 24};
            RECT xClipped{};
            if (IntersectRect(&xClipped, &xRc, &listArea)) {
                if (section == 0)
                    v.queue_next_remove_rects_[idx] = xClipped;
                bool xHover = Hover(xClipped);
                if (xHover)
                    Fill(F(xRc), Mix(t.surface2, t.text, 0.12), 5.0f);
                CloseIcon((xRc.left + xRc.right) * 0.5f, (xRc.top + xRc.bottom) * 0.5f, 4.0f,
                          xHover ? t.text : Mix(t.surface2, t.subtext, 0.65));
                AddHit(xClipped, true, View::Nav::QueueRemove, {Action::QueueRemove, section, idx, -1, tr.path}, false);
            }
        }
    };

    {
        Text(L"Next in queue", 13.0f, true, t.subtext,
             RectF((REAL)rx + 4.0f, (REAL)qy, (REAL)std::max(60, rw - 92), (REAL)kQueueSectionH),
             StringAlignmentNear, StringAlignmentCenter);
        if (!v.queue_next_.empty()) {
            RECT clrRc{rx + rw - 82, qy + 3, rx + rw - 4, qy + kQueueSectionH - 3};
            RECT clrClipped{};
            if (IntersectRect(&clrClipped, &clrRc, &listArea)) {
                v.queue_clear_rect_ = clrClipped;
                bool clrHover = Hover(clrClipped);
                if (clrHover)
                    Fill(F(clrRc), Mix(t.surface2, t.text, 0.08), 5.0f);
                Text(L"Clear queue", 12.0f, true, clrHover ? t.text : t.subtext, F(clrRc),
                     StringAlignmentCenter, StringAlignmentCenter);
                AddHit(clrClipped, true, View::Nav::QueueClear, {Action::QueueClear}, false);
            }
        }
        qy += kQueueSectionH;
        if (v.queue_next_.empty()) {
            v.queue_next_rects_.clear();
            v.queue_next_remove_rects_.clear();
            Text(L"Queue is empty", 13.0f, false, t.subtext,
                 RectF((REAL)rx + 4.0f, (REAL)qy, (REAL)(rw - 8), 28.0f),
                 StringAlignmentNear, StringAlignmentCenter);
            qy += 34;
        } else {
            drawQueueSection(v.queue_next_, 0, v.queue_next_rects_);
            qy += 10;
        }
    }

    if (!v.queue_upcoming_.empty()) {
        std::wstring upTitle = L"Next from " + (v.queue_list_name_.empty() ? L"playlist" : v.queue_list_name_);
        Text(upTitle, 13.0f, true, t.subtext, RectF((REAL)rx + 4.0f, (REAL)qy, (REAL)(rw - 8), (REAL)kQueueSectionH),
             StringAlignmentNear, StringAlignmentCenter);
        qy += kQueueSectionH;
        drawQueueSection(v.queue_upcoming_, 1, v.queue_upcoming_rects_);
    } else {
        v.queue_upcoming_rects_.clear();
    }

    v.queue_content_height_ = std::max(0, qy - startY + 12);
    int qlimit = std::max(0, v.queue_content_height_ - v.queue_view_height_);
    if (v.queue_scroll_ > qlimit)
        v.queue_scroll_ = qlimit;

    g.Restore(lState);
    g.Restore(pState);
}
