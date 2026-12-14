#include "ui_painter.h"

#include <set>

using namespace ui_detail;
using namespace Gdiplus;

void Painter::FillDuotone(Bitmap& dst, int w, int h, const CoverPair& pair)
{
    Graphics dg(&dst);
    LinearGradientBrush grad(PointF(0.0f, 0.0f), PointF((REAL)w, (REAL)h), Col(pair.light), Col(pair.dark));
    grad.SetWrapMode(WrapModeTileFlipXY);
    dg.FillRectangle(&grad, 0, 0, w, h);
}

void Painter::BlendTileCovers(Bitmap& raw, Bitmap* bmpL, Bitmap* bmpR, int w, int h, int sideW, const CoverPair& pair)
{
    std::unique_ptr<Bitmap> fallback;
    if (!bmpL || !bmpR) {
        fallback = std::make_unique<Bitmap>(sideW, h, PixelFormat32bppPARGB);
        if (fallback->GetLastStatus() != Ok)
            return;
        FillDuotone(*fallback, sideW, h, pair);
        if (!bmpL)
            bmpL = fallback.get();
        if (!bmpR)
            bmpR = fallback.get();
    }
    Rect lockL(0, 0, sideW, h), lockR(0, 0, sideW, h), lockRaw(0, 0, w, h);
    BitmapData dL{}, dR{}, dOut{};
    if (bmpL->LockBits(&lockL, ImageLockModeRead, PixelFormat32bppPARGB, &dL) != Ok)
        return;
    if (bmpR->LockBits(&lockR, ImageLockModeRead, PixelFormat32bppPARGB, &dR) != Ok) {
        bmpL->UnlockBits(&dL);
        return;
    }
    if (raw.LockBits(&lockRaw, ImageLockModeWrite, PixelFormat32bppPARGB, &dOut) != Ok) {
        bmpR->UnlockBits(&dR);
        bmpL->UnlockBits(&dL);
        return;
    }
    const int xStartR = w - sideW;
    const int xEndL = sideW;
    const float tilt = 0.25f;
    const float halfShift = std::min(0.5f * h * tilt, std::max(0.0f, (xEndL - xStartR) * 0.25f));
    const float b0 = (float)xStartR + halfShift;
    const float span = std::max(1.0f, ((float)xEndL - halfShift) - b0);
    for (int py = 0; py < h; ++py) {
        const uint32_t* rowL = reinterpret_cast<const uint32_t*>(
            static_cast<const BYTE*>(dL.Scan0) + (ptrdiff_t)py * dL.Stride);
        const uint32_t* rowR = reinterpret_cast<const uint32_t*>(
            static_cast<const BYTE*>(dR.Scan0) + (ptrdiff_t)py * dR.Stride);
        uint32_t* rowOut = reinterpret_cast<uint32_t*>(
            static_cast<BYTE*>(dOut.Scan0) + (ptrdiff_t)py * dOut.Stride);
        float yShift = ((float)py - (float)h * 0.5f) * tilt;
        for (int px = 0; px < w; ++px) {
            uint32_t p;
            if (px < xStartR) {
                p = rowL[px];
            } else if (px >= xEndL) {
                p = rowR[px - xStartR];
            } else {
                float u = ((float)px + yShift - b0) / span;
                u = u < 0.0f ? 0.0f : (u > 1.0f ? 1.0f : u);
                float tBlend = u * u * (3.0f - 2.0f * u);
                uint32_t wR = (uint32_t)std::lround(tBlend * 255.0f);
                uint32_t wL = 255u - wR;
                uint32_t pL = rowL[px], pR = rowR[px - xStartR];
                uint32_t a = (((pL >> 24) & 0xFFu) * wL + ((pR >> 24) & 0xFFu) * wR + 127u) / 255u;
                uint32_t r = (((pL >> 16) & 0xFFu) * wL + ((pR >> 16) & 0xFFu) * wR + 127u) / 255u;
                uint32_t gr = (((pL >> 8) & 0xFFu) * wL + ((pR >> 8) & 0xFFu) * wR + 127u) / 255u;
                uint32_t b = ((pL & 0xFFu) * wL + (pR & 0xFFu) * wR + 127u) / 255u;
                p = (a << 24) | (r << 16) | (gr << 8) | b;
            }
            uint32_t a = (p >> 24) & 0xFFu;
            if (a < 255u) {
                uint32_t inv = 255u - a;
                uint32_t r = ((p >> 16) & 0xFFu) + (pair.dark.r * inv + 127u) / 255u;
                uint32_t gr = ((p >> 8) & 0xFFu) + (pair.dark.g * inv + 127u) / 255u;
                uint32_t b = (p & 0xFFu) + (pair.dark.b * inv + 127u) / 255u;
                p = 0xFF000000u | (r << 16) | (gr << 8) | b;
            }
            rowOut[px] = p;
        }
    }
    raw.UnlockBits(&dOut);
    bmpR->UnlockBits(&dR);
    bmpL->UnlockBits(&dL);
}

// Two covers for a tile, taking ones no earlier tile used first, so moods sharing songs still look different
std::vector<std::wstring> Painter::TileArts(const PlaylistItem& list, std::set<std::wstring>& used)
{
    std::vector<std::wstring> out;
    for (bool fresh : {true, false}) {
        for (const TrackItem& track : list.tracks) {
            if (out.size() == 2)
                break;
            if (track.art.empty() || (fresh && used.count(Lower(track.art))) ||
                (!out.empty() && EqualsIgnoreCase(track.art, out[0])))
                continue;
            Image* img = Art(track.art);
            if (img && img->GetWidth() != 0 && img->GetHeight() != 0)
                out.push_back(track.art);
        }
    }
    for (const std::wstring& art : out)
        used.insert(Lower(art));
    return out;
}

// The two covers blended diagonally into a rounded tile with a dark bottom scrim for the label. Cached per list +
// covers + size so hover and scroll only blit.
Bitmap* Painter::BrowseTile(int index, const PlaylistItem& list, const std::wstring& coverKey, const std::vector<std::wstring>& arts,
                   int w, int h, float radius)
{
    if (w <= 0 || h <= 0 || w > 8000 || h > 8000)
        return nullptr;
    std::wstring artPaths[2];
    int foundArts = (int)std::min<size_t>(arts.size(), 2);
    for (int i = 0; i < foundArts; ++i)
        artPaths[i] = arts[i];
    std::wstring key = std::to_wstring(index) + L"|" + list.name + L"|" + coverKey + L"|" + artPaths[0] + L"|" +
                       artPaths[1] + L"|" + std::to_wstring(w) + L"x" + std::to_wstring(h) + L"|" +
                       std::to_wstring((int)std::lround(radius * 4));
    if (!v.art_)
        v.art_ = std::make_shared<ArtCache>();
    auto cached = v.art_->browseTiles.find(key);
    if (cached != v.art_->browseTiles.end())
        return cached->second.get();
    if (v.art_->browseTiles.size() > 128)
        v.art_->browseTiles.clear();

    CoverPair pair = CoverFor(coverKey);
    Bitmap raw(w, h, PixelFormat32bppPARGB);
    if (raw.GetLastStatus() != Ok)
        return nullptr;

    int sideW = std::min(w, std::max(1, (int)std::ceil(w * 0.72f)));
    auto scaledHalf = [&](const std::wstring& path) -> Bitmap* {
        if (path.empty())
            return nullptr;
        Image* img = Art(path);
        if (!img || img->GetWidth() == 0 || img->GetHeight() == 0)
            return nullptr;
        float iw = (float)img->GetWidth(), ih = (float)img->GetHeight();
        float aspect = (float)sideW / (float)h;
        float srcW = std::min(iw, ih * aspect);
        float srcH = srcW / aspect;
        RectF src((iw - srcW) * 0.5f, (ih - srcH) * 0.5f, srcW, srcH);
        return Scaled(path, L"tile", src, sideW, h);
    };
    Bitmap* bmpL = foundArts > 0 ? scaledHalf(artPaths[0]) : nullptr;
    Bitmap* bmpR = foundArts > 1 ? scaledHalf(artPaths[1]) : nullptr;

    if (!bmpL && !bmpR)
        FillDuotone(raw, w, h, pair);
    else
        BlendTileCovers(raw, bmpL, bmpR, w, h, sideW, pair);

    {
        Graphics rg(&raw);
        LinearGradientBrush scrim(PointF(0.0f, 0.0f), PointF(0.0f, (REAL)h), Color(0, 6, 10, 18),
                                  Color(228, 6, 10, 18));
        Color stops[4] = {Color(0, 6, 10, 18), Color(12, 6, 10, 18), Color(148, 6, 10, 18), Color(228, 6, 10, 18)};
        REAL pos[4] = {0.0f, 0.25f, 0.65f, 1.0f};
        scrim.SetInterpolationColors(stops, pos, 4);
        scrim.SetWrapMode(WrapModeTileFlipXY);
        rg.FillRectangle(&scrim, 0, 0, w, h);
    }

    auto out = std::make_unique<Bitmap>(w, h, PixelFormat32bppPARGB);
    if (out->GetLastStatus() != Ok)
        return nullptr;
    {
        Graphics og(out.get());
        og.SetSmoothingMode(SmoothingModeAntiAlias);
        GraphicsPath round;
        RoundPath(round, RectF(0.0f, 0.0f, (REAL)w, (REAL)h), radius);
        TextureBrush tb(&raw, WrapModeClamp);
        og.FillPath(&tb, &round);
    }
    Bitmap* ptr = out.get();
    v.art_->browseTiles[key] = std::move(out);
    ++v.browse_tile_builds_;
    return ptr;
}

void Painter::Chips(const std::vector<int>& lists, int maxVisible)
{
    if (lists.empty())
        return;
    const int gap = 10;
    const int bh = 72;
    int columns = Columns(140, 8, gap);
    float tileW = (float)(cw - (columns - 1) * gap) / columns;
    const float radius = 6.0f;
    int limit = (maxVisible > 0) ? std::min<int>(maxVisible, (int)lists.size()) : (int)lists.size();
    int n = 0;
    std::set<std::wstring> usedArts;
    for (int idx = 0; idx < limit; ++idx) {
        int index = lists[idx];
        const PlaylistItem& list = v.library.lists[index];
        const std::vector<std::wstring> arts = TileArts(list, usedArts);
        std::wstring label = list.name;
        if (label.size() > 4 && label.compare(label.size() - 4, 4, L" Mix") == 0)
            label = label.substr(0, label.size() - 4);
        int col = n % columns;
        int row = n / columns;
        float fx = (float)x0 + col * (tileW + gap);
        int left = (int)std::lround(fx);
        int right = (int)std::lround(fx + tileW);
        int bw = std::max(1, right - left);
        int top = y + row * (bh + gap);
        RECT rc{left, top, left + bw, top + bh};
        bool hover = Hover(rc);
        RectF r = F(rc);
        if (r.GetBottom() >= v.main_.top && r.Y <= v.main_.bottom) {
            if (Bitmap* tile = BrowseTile(index, list, CoverKey(list), arts, bw, bh, radius))
                Blit(tile, left, top);
            if (hover) {
                GraphicsPath path;
                RoundPath(path, r, radius);
                SolidBrush lift(Color(22, 255, 255, 255));
                g.FillPath(&lift, &path);
            }
            Text(label, 14.0f, true, t.text,
                 RectF(r.X + 12.0f, r.GetBottom() - 28.0f, r.Width - 24.0f, 20.0f),
                 StringAlignmentNear, StringAlignmentCenter);
        }
        AddHit(rc, true, View::Nav::OpenList, {Action::None, index, -1}, true);
        ++n;
    }
    y += ((n - 1) / columns + 1) * (bh + gap) - gap;
}

void Painter::ShelfHeading(const std::wstring& text, int shelfIndex, bool showAllToggle)
{
    bool expanded = (shelfIndex >= 0 && v.expanded_shelf_ == shelfIndex);
    float linkW = showAllToggle ? 76.0f : 0.0f;
    Text(text, 24.0f, true, t.text, RectF((REAL)x0, (REAL)y, std::max(40.0f, (REAL)cw - linkW), 32.0f),
         StringAlignmentNear, StringAlignmentCenter);
    if (showAllToggle) {
        const wchar_t* label = expanded ? L"Show less" : L"Show all";
        RECT linkRc = Rc((float)(x0 + cw) - linkW, (float)y + 4.0f, linkW, 24.0f);
        bool hover = Hover(linkRc);
        Text(label, 13.0f, true, hover ? t.text : t.subtext, F(linkRc), StringAlignmentFar, StringAlignmentCenter);
        AddHit(linkRc, true, View::Nav::ToggleShowAllShelf, {Action::None, shelfIndex}, true);
        RECT clipped{};
        if (IntersectRect(&clipped, &linkRc, &v.main_))
            v.home_show_all_rects_.push_back(clipped);
    }
    y += 38;
}

void Painter::Heading(const std::wstring& text, int size)
{
    Text(text, (float)size, true, t.text, RectF((REAL)x0, (REAL)y, (REAL)cw, (REAL)size + 10));
    y += size + 16;
}

std::wstring Painter::CoverKey(const PlaylistItem& list) const
{
    return !list.subtitle.empty() ? list.subtitle : list.name;
}

std::wstring Painter::MixArtistSummary(const PlaylistItem& list) const
{
    std::vector<std::wstring> artists;
    std::set<std::wstring> seen;
    bool more = false;
    for (const TrackItem& tr : list.tracks) {
        std::wstring a = TrimWideWs(tr.artist);
        if (a.empty())
            continue;
        if (seen.insert(Lower(a)).second) {
            if (artists.size() < 2)
                artists.push_back(a);
            else {
                more = true;
                break;
            }
        }
    }
    if (artists.empty())
        return list.tracks.size() == 1 ? L"1 song" : std::to_wstring(list.tracks.size()) + L" songs";
    if (artists.size() == 1)
        return artists[0];
    if (more)
        return artists[0] + L", " + artists[1] + L" and more";
    return artists[0] + L", " + artists[1];
}

std::wstring Painter::FormatPlaylistMeta(const PlaylistItem& list) const
{
    std::wstring count = (list.tracks.size() == 1) ? L"1 song" : (std::to_wstring(list.tracks.size()) + L" songs");
    long long totalSec = 0;
    for (const TrackItem& tr : list.tracks) {
        if (tr.duration > 0)
            totalSec += tr.duration;
    }
    if (totalSec <= 0)
        return count;
    long long mins = (totalSec + 30) / 60;
    if (mins < 1)
        mins = 1;
    long long hrs = mins / 60;
    long long remMins = mins % 60;
    if (hrs > 0) {
        if (remMins > 0)
            return count + L", " + std::to_wstring(hrs) + L" hr " + std::to_wstring(remMins) + L" min";
        return count + L", " + std::to_wstring(hrs) + L" hr";
    }
    return count + L", " + std::to_wstring(mins) + L" min";
}

void Painter::SongTile(int listIndex, int trackIndex, RectF r)
{
    const TrackItem& tr = v.library.lists[listIndex].tracks[trackIndex];
    RECT rc = Rc(r.X, r.Y, r.Width, r.Height);
    bool hover = Hover(rc);
    Fill(r, hover ? Mix(t.surface2, t.text, 0.08) : t.surface2, 6.0f);
    std::wstring title = tr.title.empty() ? tr.path : tr.title;
    RectF cov(r.X, r.Y, r.Height, r.Height);
    Cover(title, cov, 6.0f, tr.art.empty() ? std::vector<std::wstring>{} : std::vector<std::wstring>{tr.art});
    float textX = r.X + r.Height + 12.0f;
    float textW = std::max(20.0f, r.Width - r.Height - 52.0f);
    Text(title, 14.0f, true, t.text, RectF(textX, r.Y, textW, r.Height), StringAlignmentNear, StringAlignmentCenter);
    RectF playRect(r.GetRight() - 40.0f, r.Y + (r.Height - 32.0f) * 0.5f, 32.0f, 32.0f);
    RECT playRc = Rc(playRect.X, playRect.Y, playRect.Width, playRect.Height);
    if (hover)
        PlayButton(playRect, Hover(playRc));
    RECT clipped{};
    if (IntersectRect(&clipped, &rc, &v.main_))
        v.shortcut_tile_rects_.push_back(clipped);
    // PlayList always starts at the top of the list, so a tile plays its own song with PlayTrack
    AddHit(rc, false, View::Nav::Home, {Action::PlayTrack, listIndex, trackIndex, -1, tr.path}, true);
    AddHit(playRc, false, View::Nav::Home, {Action::PlayTrack, listIndex, trackIndex, -1, tr.path}, true);
}

void Painter::Card(const std::wstring& name, const std::wstring& sub, RectF r, bool navigates, Action action, int openList,
          const std::vector<std::wstring>& arts, const std::wstring& coverName, bool roundCover,
          View::Nav customNav, const std::wstring& customArg)
{
    RECT rc = Rc(r.X, r.Y, r.Width, r.Height);
    bool hover = Hover(rc);
    if (hover)
        Fill(r, Mix(t.surface2, t.text, 0.04), 8.0f);
    float size = std::max(40.0f, r.Width - 16.0f);
    RectF cov(r.X + 8.0f, r.Y + 8.0f, size, size);
    float rad = roundCover ? size * 0.5f : 6.0f;
    if (openList >= 0 && openList < (int)v.library.lists.size() && v.library.lists[openList].kind == L"dj")
        DjCover(cov, rad, size * 0.34f);
    else
        Cover(coverName.empty() ? name : coverName, cov, rad, arts);
    RectF playRect(cov.GetRight() - 46.0f, cov.GetBottom() - 46.0f, 38.0f, 38.0f);
    RECT playRc = Rc(playRect.X, playRect.Y, playRect.Width, playRect.Height);
    if (hover)
        PlayButton(playRect, Hover(playRc));
    Text(name, 14.0f, true, t.text, RectF(r.X + 8.0f, cov.GetBottom() + 10.0f, size, 20.0f));
    TextWrap(sub, 13.0f, false, t.subtext, RectF(r.X + 8.0f, cov.GetBottom() + 31.0f, size, 36.0f));
    if (navigates) {
        if (openList >= 0) {
            bool isDjCard = (openList < (int)v.library.lists.size() && v.library.lists[openList].kind == L"dj");
            AddHit(rc, true, View::Nav::OpenList, {Action::None, openList, -1}, true);
            if (isDjCard) {
                if (v.dj_.ready)
                    AddHit(playRc, true, View::Nav::ActivateDj, {Action::ActivateDj, openList, 0}, true);
            } else {
                AddHit(playRc, false, View::Nav::Home, {Action::PlayList, openList, 0}, true);
            }
        } else {
            AddHit(rc, true, customNav, {Action::None, -1, -1, -1, customArg}, true);
        }
    } else {
        AddHit(rc, false, View::Nav::Home, action, true);
    }
}

int Painter::Columns(int minWidth, int maxColumns, int gap) const
{
    return std::max(1, std::min(maxColumns, (cw + gap) / (minWidth + gap)));
}

void Painter::Cards(const std::vector<int>& lists, bool expanded)
{
    int columns = Columns(kCardWidth, 8, 12);
    float w = (float)(cw - (columns - 1) * 12) / columns;
    float h = (w - 16.0f) + 8.0f + 10.0f + 20.0f + 2.0f + 36.0f + 8.0f;
    int limit = expanded ? (int)lists.size() : std::min<int>(columns, (int)lists.size());
    for (int n = 0; n < limit; ++n) {
        int index = lists[n];
        const PlaylistItem& list = v.library.lists[index];
        float x = (float)x0 + (n % columns) * (w + 12.0f);
        float top = (float)y + (n / columns) * (h + 12.0f);
        std::wstring sub = (list.kind == L"dj") ? L"Midnight" : MixArtistSummary(list);
        Card(list.name, sub, RectF(x, top, w, h), true, {}, index, ArtsOf(list), CoverKey(list));
    }
    y += limit ? ((limit - 1) / columns + 1) * (int)(h + 12.0f) : 0;
}

void Painter::TrackCards(int listIndex, int maxItems)
{
    const PlaylistItem& list = v.library.lists[listIndex];
    int columns = Columns(kCardWidth, 8, 12);
    float w = (float)(cw - (columns - 1) * 12) / columns;
    float h = (w - 16.0f) + 8.0f + 10.0f + 20.0f + 2.0f + 36.0f + 8.0f;
    int count = std::min<int>(maxItems, (int)list.tracks.size());
    for (int n = 0; n < count; ++n) {
        const TrackItem& tr = list.tracks[n];
        float x = (float)x0 + (n % columns) * (w + 12.0f);
        float top = (float)y + (n / columns) * (h + 12.0f);
        Card(tr.title.empty() ? tr.path : tr.title, tr.artist, RectF(x, top, w, h), false, {Action::PlayTrack, listIndex, n}, -1,
             tr.art.empty() ? std::vector<std::wstring>{} : std::vector<std::wstring>{tr.art});
    }
    y += count ? ((count - 1) / columns + 1) * (int)(h + 12.0f) : 0;
}
