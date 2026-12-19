#include "ui_painter.h"

using namespace ui_detail;
using namespace Gdiplus;

namespace ui_detail {

Color Col(Rgb c, int alpha) { return Color(alpha, c.r, c.g, c.b); }

Rgb Mix(Rgb a, Rgb b, double amount)
{
    return {(int)(a.r + (b.r - a.r) * amount), (int)(a.g + (b.g - a.g) * amount), (int)(a.b + (b.b - a.b) * amount)};
}

Rgb Desaturate(Rgb c, double amount)
{
    int lum = (int)(0.299 * c.r + 0.587 * c.g + 0.114 * c.b);
    return Mix(c, Rgb{lum, lum, lum}, amount);
}

bool SameRgb(Rgb a, Rgb b) { return a.r == b.r && a.g == b.g && a.b == b.b; }

void RoundPath(GraphicsPath& path, RectF r, float radius)
{
    float d = std::min(radius * 2, std::min(r.Width, r.Height));
    if (d <= 0) {
        path.AddRectangle(r);
        return;
    }
    path.AddArc(r.X, r.Y, d, d, 180, 90);
    path.AddArc(r.GetRight() - d, r.Y, d, d, 270, 90);
    path.AddArc(r.GetRight() - d, r.GetBottom() - d, d, d, 0, 90);
    path.AddArc(r.X, r.GetBottom() - d, d, d, 90, 90);
    path.CloseFigure();
}

RectF F(const RECT& r) { return RectF((REAL)r.left, (REAL)r.top, (REAL)(r.right - r.left), (REAL)(r.bottom - r.top)); }

// Figtree sits in fonts\ next to the exe; Segoe UI is the fallback if the files are missing.
const FontFamily& AppFont()
{
    // Never freed on purpose: statics would be destroyed after GDI+ has shut down, which crashes at exit.
    static PrivateFontCollection& fonts = *new PrivateFontCollection;
    static FontFamily& fallback = *new FontFamily(L"Segoe UI");
    static FontFamily& figtree = *new FontFamily;
    static const bool loaded = [] {
        wchar_t exe[MAX_PATH];
        DWORD n = GetModuleFileNameW(nullptr, exe, MAX_PATH);
        std::wstring dir(exe, n);
        size_t slash = dir.find_last_of(L'\\');
        if (!n || slash == std::wstring::npos)
            return false;
        dir.resize(slash + 1);
        INT count = 0;
        return fonts.AddFontFile((dir + L"fonts\\Figtree-Regular.ttf").c_str()) == Ok &&
               fonts.AddFontFile((dir + L"fonts\\Figtree-Bold.ttf").c_str()) == Ok &&
               fonts.GetFamilies(1, &figtree, &count) == Ok && count == 1;
    }();
    return loaded ? figtree : fallback;
}

}  // namespace ui_detail

RECT Painter::ActionPill(const wchar_t* label, float bx, float by, float bw, float bh, View::Nav nav, Action action,
                bool selected)
{
    RECT rc = Rc(bx, by, bw, bh);
    RectF rf = F(rc);
    bool hover = Hover(rc);
    Fill(rf, selected ? t.accent : hover ? Mix(t.surface2, t.text, 0.10) : t.surface2, v.page_ == View::Page::Settings ? 6.0f : bh * 0.5f);
    Text(label, 13.0f, true, selected ? t.accentText : hover ? t.text : Mix(t.text, t.subtext, 0.15),
         rf, StringAlignmentCenter, StringAlignmentCenter);
    AddHit(rc, true, nav, action, true);
    RECT clipped{};
    return IntersectRect(&clipped, &rc, &v.main_) ? clipped : RECT{};
}

void Painter::Fill(RectF r, Rgb color, float radius)
{
    GraphicsPath path;
    RoundPath(path, r, radius);
    SolidBrush brush(Col(color));
    g.FillPath(&brush, &path);
}

// Thin overlay thumb on the right edge of a scrolling area; it widens and brightens when the pointer is near it.
void Painter::ScrollThumb(const RECT& area, int scroll, int content, int view, int* target)
{
    if (view <= 0 || content <= view)
        return;
    if (target) {  // the strip can be clicked and dragged
        RECT strip = Rc((float)area.right - 14.0f, (float)area.top, 14.0f, (float)(area.bottom - area.top));
        v.scrollbars_.push_back({strip, area, target, content, view});
        if (target == &v.scroll_)
            v.scrollbar_main_rect_ = strip;
    }
    float trackH = (float)(area.bottom - area.top) - 8.0f;
    float thumbH = std::max(32.0f, trackH * view / content);
    float top = (float)area.top + 4.0f + (trackH - thumbH) * scroll / (content - view);
    bool hover = Hover(Rc((float)area.right - 14.0f, (float)area.top, 14.0f, (float)(area.bottom - area.top)));
    float w = hover ? 6.0f : 4.0f;
    GraphicsPath path;
    RoundPath(path, RectF((float)area.right - 3.0f - w, top, w, thumbH), w * 0.5f);
    SolidBrush brush(Col(t.text, hover ? 150 : 60));
    g.FillPath(&brush, &path);
}

void Painter::Text(const std::wstring& text, float size, bool bold, Rgb color, RectF box, StringAlignment align,
          StringAlignment line)
{
    Font font(&family, size, bold ? FontStyleBold : FontStyleRegular, UnitPixel);
    if (align == StringAlignmentNear && size >= 20.0f) {
        StringFormat format(StringFormat::GenericTypographic());
        format.SetFormatFlags(format.GetFormatFlags() | StringFormatFlagsNoWrap);
        format.SetTrimming(StringTrimmingEllipsisCharacter);
        format.SetAlignment(align);
        format.SetLineAlignment(line);
        SolidBrush brush(Col(color));
        g.DrawString(text.c_str(), -1, &font, box, &format, &brush);
        return;
    }
    StringFormat format(StringFormatFlagsNoWrap);
    format.SetTrimming(StringTrimmingEllipsisCharacter);
    format.SetAlignment(align);
    format.SetLineAlignment(line);
    SolidBrush brush(Col(color));
    g.DrawString(text.c_str(), -1, &font, box, &format, &brush);
}

// "About the artist": the facts line, the intro, and where the intro is from
float Painter::AboutHeight(const View::ArtistAbout& about, float width)
{
    float height = about.facts.empty() ? 0.0f : 22.0f;
    if (!about.intro.empty()) {
        Font font(&family, 13.0f, FontStyleRegular, UnitPixel);
        StringFormat format(StringFormatFlagsLineLimit);
        RectF box;
        g.MeasureString(about.intro.c_str(), -1, &font, RectF(0, 0, width, 1000.0f), &format, &box);
        height += std::ceil(box.Height) + 26.0f;
    }
    return height;
}

void Painter::AboutText(const View::ArtistAbout& about, float x, float top, float width)
{
    if (!about.facts.empty()) {
        Text(about.facts, 13.0f, false, t.text, RectF(x, top, width, 18.0f));
        top += 22.0f;
    }
    if (about.intro.empty())
        return;
    const float height = AboutHeight({L"", about.intro, L""}, width) - 26.0f;
    TextWrap(about.intro, 13.0f, false, t.subtext, RectF(x, top, width, height + 2.0f));
    Text(L"From " + about.source, 11.5f, false, t.subtext, RectF(x, top + height + 6.0f, width, 16.0f));
}

void Painter::TextWrap(const std::wstring& text, float size, bool bold, Rgb color, RectF box,
              StringAlignment align, StringAlignment line)
{
    Font font(&family, size, bold ? FontStyleBold : FontStyleRegular, UnitPixel);
    StringFormat format(StringFormatFlagsLineLimit);
    format.SetTrimming(StringTrimmingEllipsisWord);
    format.SetAlignment(align);
    format.SetLineAlignment(line);
    SolidBrush brush(Col(color));
    g.DrawString(text.c_str(), -1, &font, box, &format, &brush);
}

float Painter::Measure(const std::wstring& text, float size, bool bold, bool trailingSpaces)
{
    Font font(&family, size, bold ? FontStyleBold : FontStyleRegular, UnitPixel);
    RectF box;
    if (trailingSpaces) {
        // caret placement: measure the way Text draws it (typographic from 20 px up), spaces at the end included
        std::unique_ptr<StringFormat> format(size >= 20.0f ? StringFormat::GenericTypographic()->Clone() : new StringFormat());
        format->SetFormatFlags(format->GetFormatFlags() | StringFormatFlagsNoWrap | StringFormatFlagsMeasureTrailingSpaces);
        g.MeasureString(text.c_str(), -1, &font, PointF(0, 0), format.get(), &box);
    } else {
        g.MeasureString(text.c_str(), -1, &font, PointF(0, 0), &box);
    }
    return box.Width;
}

// Where the typing cursor goes after `text`. Below 20 px GDI+ adds a sixth of the size behind the last letter.
float Painter::CaretOffset(const std::wstring& text, float size, bool bold)
{
    return text.empty() ? 0.0f : Measure(text, size, bold, true) - (size < 20.0f ? size / 6.0f : 0.0f) + 1.0f;
}

// Soft glossy duotone from the cover family, one broad sheen from the top-left, a lit edge. No pattern, no letters.
Image* Painter::Art(const std::wstring& path)
{
    if (path.empty())
        return nullptr;
    if (!v.art_)
        v.art_ = std::make_shared<ArtCache>();
    auto found = v.art_->images.find(path);
    if (found != v.art_->images.end())
        return found->second.get();
    std::unique_ptr<Image> image(Image::FromFile(path.c_str()));
    if (!image || image->GetLastStatus() != Ok)
        image.reset();
    Image* raw = image.get();
    v.art_->images[path] = std::move(image);
    return raw;
}

// The part src of a cover, scaled once with the high-quality filter to width x height and kept; later paints only
// copy it. soften first shrinks it to a tiny copy, for a blurred background.
Bitmap* Painter::Scaled(const std::wstring& path, const wchar_t* use, RectF src, int width, int height, int soften)
{
    Image* image = Art(path);
    if (!image || width <= 0 || height <= 0 || width > 8000 || height > 8000)
        return nullptr;
    std::wstring key = path + L"|" + use + L"|" + std::to_wstring(width) + L"x" + std::to_wstring(height);
    auto found = v.art_->scaled.find(key);
    if (found != v.art_->scaled.end())
        return found->second.get();
    if (v.art_->scaled.size() > 6000)  // resizing the window leaves old sizes behind (a full Home holds ~1000)
        v.art_->scaled.clear();
    auto out = std::make_unique<Bitmap>(width, height, PixelFormat32bppPARGB);
    if (out->GetLastStatus() != Ok)
        return nullptr;
    Graphics og(out.get());
    og.SetInterpolationMode(InterpolationModeHighQualityBicubic);
    og.SetPixelOffsetMode(PixelOffsetModeHighQuality);
    if (soften > 0) {
        int sw = std::max(8, width / soften), sh = std::max(8, height / soften);
        Bitmap tiny(sw, sh, PixelFormat32bppPARGB);
        {
            Graphics tg(&tiny);
            tg.SetInterpolationMode(InterpolationModeHighQualityBicubic);
            tg.DrawImage(image, RectF(0, 0, (REAL)sw, (REAL)sh), src.X, src.Y, src.Width, src.Height, UnitPixel);
        }
        og.DrawImage(&tiny, RectF(0, 0, (REAL)width, (REAL)height));
    } else {
        og.DrawImage(image, RectF(0, 0, (REAL)width, (REAL)height), src.X, src.Y, src.Width, src.Height, UnitPixel);
    }
    Bitmap* raw = out.get();
    v.art_->scaled[key] = std::move(out);
    return raw;
}

// Copies a ready-made bitmap at its own size onto whole pixels: no filtering, just the blend.
void Painter::Blit(Bitmap* bitmap, int x, int y)
{
    InterpolationMode mode = g.GetInterpolationMode();
    PixelOffsetMode offset = g.GetPixelOffsetMode();
    g.SetInterpolationMode(InterpolationModeNearestNeighbor);
    g.SetPixelOffsetMode(PixelOffsetModeHalf);
    g.DrawImage(bitmap, Rect(x, y, (INT)bitmap->GetWidth(), (INT)bitmap->GetHeight()), 0, 0, (INT)bitmap->GetWidth(),
                (INT)bitmap->GetHeight(), UnitPixel);
    g.SetInterpolationMode(mode);
    g.SetPixelOffsetMode(offset);
}

// Custom cover if present and loadable; otherwise up to four different covers from a playlist's songs, in order.
std::vector<std::wstring> Painter::ArtsOf(const PlaylistItem& list)
{
    if (!list.cover.empty() && Art(list.cover))
        return {list.cover};
    std::vector<std::wstring> out;
    for (const TrackItem& track : list.tracks) {
        if (!track.art.empty() && std::find(out.begin(), out.end(), track.art) == out.end())
            out.push_back(track.art);
        if (out.size() == 4)
            break;
    }
    return out;
}

// One cover fills the square, two split it, three or four make a 2x2 collage.
bool Painter::DrawArts(const std::vector<std::wstring>& arts, RectF r)
{
    std::vector<std::pair<std::wstring, Image*>> images;
    for (const std::wstring& path : arts)
        if (Image* image = Art(path))
            images.push_back({path, image});
    if (images.empty())
        return false;
    auto draw = [&](size_t i, RectF cell, bool halfWidth) {
        const std::wstring& path = images[i % images.size()].first;
        Image* image = images[i % images.size()].second;
        float side = (float)image->GetHeight();
        float srcWidth = halfWidth ? side / 2 : side;
        int w = (int)std::ceil(cell.Width), h = (int)std::ceil(cell.Height);
        if (Bitmap* scaled = Scaled(path, halfWidth ? L"half" : L"cover", RectF((side - srcWidth) / 2, 0.0f, srcWidth, side), w, h))
            Blit(scaled, (int)std::floor(cell.X), (int)std::floor(cell.Y));
    };
    if (images.size() == 1) {
        draw(0, r, false);
    } else if (images.size() == 2) {
        draw(0, RectF(r.X, r.Y, r.Width / 2, r.Height), true);
        draw(1, RectF(r.X + r.Width / 2, r.Y, r.Width / 2, r.Height), true);
    } else {
        for (int i = 0; i < 4; ++i)
            draw(i, RectF(r.X + (i % 2) * r.Width / 2, r.Y + (i / 2) * r.Height / 2, r.Width / 2, r.Height / 2), false);
    }
    return true;
}

void Painter::Cover(const std::wstring& name, RectF r, float radius, const std::vector<std::wstring>& arts)
{
    CoverPair pair = CoverFor(name);
    GraphicsPath path;
    RoundPath(path, r, radius);
    LinearGradientBrush brush(PointF(r.X, r.Y), PointF(r.GetRight(), r.GetBottom()), Col(pair.light), Col(pair.dark));
    g.FillPath(&brush, &path);

    GraphicsState state = g.Save();
    g.SetClip(&path, CombineModeIntersect);
    if (DrawArts(arts, r)) {
        LinearGradientBrush tint(r, Col(pair.light, 28), Col(pair.dark, 82), LinearGradientModeForwardDiagonal);
        g.FillRectangle(&tint, r);
    }
    g.Restore(state);
}

void Painter::LikedCover(RectF r, float radius, float heartSize)
{
    Cover(L"Liked Songs", r, radius);
    Heart(r.X + r.Width * 0.5f, r.Y + r.Height * 0.5f, heartSize, t.text, true);
}

void Painter::DjCover(RectF r, float radius, float iconSize)
{
    std::vector<std::wstring> arts;
    for (const PlaylistItem& list : v.library.lists)
        if (list.kind == L"dj") {
            arts = ArtsOf(list);
            break;
        }
    Cover(L"DJ", r, radius, arts);
    if (!arts.empty()) {
        GraphicsPath path;
        RoundPath(path, r, radius);
        SolidBrush veil(Color(135, 8, 12, 20));
        g.FillPath(&veil, &path);
    }
    HeadphonesGlyph(r.X + r.Width * 0.5f, r.Y + r.Height * 0.5f, iconSize, t.text, true);
}

void Painter::PlayButton(RectF r, bool hover, bool playing, bool boneStyle)
{
    Rgb bgCol = boneStyle
                    ? (hover ? Mix(t.text, Rgb{255, 255, 255}, 0.22) : t.text)
                    : (hover ? Mix(t.accent, t.text, 0.14) : t.accent);
    Rgb fgCol = boneStyle ? t.bg : t.accentText;
    SolidBrush brush(Col(bgCol));
    g.FillEllipse(&brush, r.X, r.Y, r.Width, r.Height);
    SolidBrush ink(Col(fgCol));
    if (playing) {
        float cx = r.X + r.Width * 0.5f, cy = r.Y + r.Height * 0.5f;
        float barW = std::max(2.6f, r.Width * 0.105f), barH = r.Height * 0.36f, gap = std::max(2.4f, r.Width * 0.085f);
        g.FillRectangle(&ink, cx - gap * 0.5f - barW, cy - barH * 0.5f, barW, barH);
        g.FillRectangle(&ink, cx + gap * 0.5f, cy - barH * 0.5f, barW, barH);
        return;
    }
    float cx = r.X + r.Width * 0.5f + r.Width * 0.035f, cy = r.Y + r.Height * 0.5f, s = r.Width * 0.19f;
    PointF triangle[3] = {PointF(cx - s, cy - s * 1.28f), PointF(cx - s, cy + s * 1.28f), PointF(cx + s * 1.48f, cy)};
    g.FillPolygon(&ink, triangle, 3);
}

void Painter::Heart(float cx, float cy, float size, Rgb color, bool filled, float penWidth)
{
    float s = size * 0.5f;
    GraphicsPath path;
    path.AddBezier(cx, cy - s * 0.25f, cx - s * 0.45f, cy - s * 0.95f, cx - s * 1.15f, cy - s * 0.45f, cx - s * 1.0f, cy + s * 0.15f);
    path.AddBezier(cx - s * 1.0f, cy + s * 0.15f, cx - s * 0.85f, cy + s * 0.48f, cx - s * 0.35f, cy + s * 0.68f, cx, cy + s * 0.85f);
    path.AddBezier(cx, cy + s * 0.85f, cx + s * 0.35f, cy + s * 0.68f, cx + s * 0.85f, cy + s * 0.48f, cx + s * 1.0f, cy + s * 0.15f);
    path.AddBezier(cx + s * 1.0f, cy + s * 0.15f, cx + s * 1.15f, cy - s * 0.45f, cx + s * 0.45f, cy - s * 0.95f, cx, cy - s * 0.25f);
    path.CloseFigure();
    if (filled) {
        SolidBrush brush(Col(color));
        g.FillPath(&brush, &path);
    } else {
        Pen pen(Col(color), penWidth);
        pen.SetLineJoin(LineJoinRound);
        g.DrawPath(&pen, &path);
    }
}

// Unified 24px-grid icons with consistent 1.75px stroke and round caps/joins.
void Painter::PlayGlyph(float cx, float cy, float size, Rgb color)
{
    float s = size * 0.38f;
    SolidBrush brush(Col(color));
    PointF tri[3] = {PointF(cx - s * 0.7f, cy - s * 1.0f), PointF(cx - s * 0.7f, cy + s * 1.0f), PointF(cx + s * 1.05f, cy)};
    g.FillPolygon(&brush, tri, 3);
}

void Painter::MoreDotsIcon(float cx, float cy, Rgb color, float spacing)
{
    SolidBrush b(Col(color));
    for (int i = -1; i <= 1; ++i)
        g.FillEllipse(&b, cx + i * spacing - 1.5f, cy - 1.5f, 3.0f, 3.0f);
}

void Painter::ChevronIcon(float cx, float cy, bool right, Rgb color, float size)
{
    RoundPen pen(color);
    float dx = right ? size * 0.28f : -size * 0.28f;
    PointF pts[3] = {PointF(cx - dx, cy - size * 0.48f), PointF(cx + dx, cy), PointF(cx - dx, cy + size * 0.48f)};
    g.DrawLines(&pen, pts, 3);
}

void Painter::CloseIcon(float cx, float cy, float radius, Rgb color)
{
    RoundPen pen(color);
    g.DrawLine(&pen, cx - radius, cy - radius, cx + radius, cy + radius);
    g.DrawLine(&pen, cx + radius, cy - radius, cx - radius, cy + radius);
}

void Painter::PlusIcon(float cx, float cy, float radius, Rgb color)
{
    RoundPen pen(color);
    g.DrawLine(&pen, cx - radius, cy, cx + radius, cy);
    g.DrawLine(&pen, cx, cy - radius, cx, cy + radius);
}

void Painter::CheckIcon(float cx, float cy, Rgb color)
{
    RoundPen pen(color);
    PointF pts[3] = {PointF(cx - 5.0f, cy), PointF(cx - 1.5f, cy + 3.8f), PointF(cx + 5.2f, cy - 3.8f)};
    g.DrawLines(&pen, pts, 3);
}

void Painter::HomeIcon(float cx, float cy, Rgb color, bool filled)
{
    GraphicsPath p;
    p.AddLine(cx, cy - 8.5f, cx + 8.5f, cy - 1.5f);
    p.AddLine(cx + 8.5f, cy - 1.5f, cx + 8.5f, cy + 8.0f);
    p.AddLine(cx + 8.5f, cy + 8.0f, cx + 2.5f, cy + 8.0f);
    p.AddLine(cx + 2.5f, cy + 8.0f, cx + 2.5f, cy + 2.5f);
    p.AddLine(cx + 2.5f, cy + 2.5f, cx - 2.5f, cy + 2.5f);
    p.AddLine(cx - 2.5f, cy + 2.5f, cx - 2.5f, cy + 8.0f);
    p.AddLine(cx - 2.5f, cy + 8.0f, cx - 8.5f, cy + 8.0f);
    p.AddLine(cx - 8.5f, cy + 8.0f, cx - 8.5f, cy - 1.5f);
    p.CloseFigure();
    if (filled) {
        SolidBrush brush(Col(color));
        g.FillPath(&brush, &p);
    } else {
        RoundPen pen(color);
        g.DrawPath(&pen, &p);
    }
}

void Painter::SearchIcon(float cx, float cy, Rgb color)
{
    RoundPen pen(color);
    g.DrawEllipse(&pen, cx - 7.0f, cy - 7.0f, 11.5f, 11.5f);
    g.DrawLine(&pen, cx + 2.8f, cy + 2.8f, cx + 7.5f, cy + 7.5f);
}

void Painter::BrowseIcon(float cx, float cy, Rgb color, bool filled)
{
    RoundPen pen(color);
    GraphicsPath box;
    RoundPath(box, RectF(cx - 7.5f, cy - 5.5f, 15.0f, 12.5f), 2.5f);
    if (filled) {
        SolidBrush b(Col(color));
        g.FillPath(&b, &box);
        RoundPen cut(t.surface);
        g.DrawLine(&cut, cx - 4.5f, cy - 2.0f, cx + 4.5f, cy - 2.0f);
        g.DrawArc(&cut, cx - 3.0f, cy + 0.5f, 6.0f, 3.0f, 0.0f, 180.0f);
    } else {
        g.DrawPath(&pen, &box);
        g.DrawLine(&pen, cx - 4.5f, cy - 8.2f, cx + 4.5f, cy - 8.2f);
        g.DrawArc(&pen, cx - 3.0f, cy - 1.0f, 6.0f, 4.0f, 0.0f, 180.0f);
    }
}

void Painter::LibraryCollapseIcon(float cx, float cy, Rgb color)
{
    RoundPen pen(color);
    g.DrawLine(&pen, cx - 7.0f, cy - 7.0f, cx - 7.0f, cy + 7.0f);
    g.DrawLine(&pen, cx - 2.0f, cy - 7.0f, cx - 2.0f, cy + 7.0f);
    g.DrawLine(&pen, cx + 2.5f, cy - 6.8f, cx + 7.2f, cy + 7.0f);
}

void Painter::SortListIcon(float cx, float cy, Rgb color)
{
    RoundPen pen(color);
    for (int row = -1; row <= 1; ++row) {
        float ry = cy + row * 4.5f;
        SolidBrush dot(Col(color));
        g.FillEllipse(&dot, cx - 6.8f, ry - 1.0f, 2.0f, 2.0f);
        g.DrawLine(&pen, cx - 2.5f, ry, cx + 6.5f, ry);
    }
}

void Painter::ClockIcon(float cx, float cy, Rgb color)
{
    RoundPen pen(color, 18.0f);
    g.DrawEllipse(&pen, cx - 6.5f, cy - 6.5f, 13.0f, 13.0f);
    g.DrawLine(&pen, cx, cy - 3.5f, cx, cy + 0.3f);
    g.DrawLine(&pen, cx, cy + 0.3f, cx + 2.8f, cy + 1.8f);
}

void Painter::HeadphonesGlyph(float cx, float cy, float size, Rgb color, bool filled)
{
    float s = size / 24.0f;
    float ix = cx - 12.0f * s;
    float iy = cy - 12.0f * s;
    RoundPen pen(color, size);
    g.DrawArc(&pen, ix + 3.5f * s, iy + 3.5f * s, 17.0f * s, 17.0f * s, 180.0f, 180.0f);
    GraphicsPath leftCup, rightCup;
    RoundPath(leftCup, RectF(ix + 3.5f * s, iy + 12.0f * s, 4.2f * s, 8.0f * s), 1.8f * s);
    RoundPath(rightCup, RectF(ix + 16.3f * s, iy + 12.0f * s, 4.2f * s, 8.0f * s), 1.8f * s);
    if (filled) {
        SolidBrush brush(Col(color));
        g.FillPath(&brush, &leftCup);
        g.FillPath(&brush, &rightCup);
    } else {
        g.DrawPath(&pen, &leftCup);
        g.DrawPath(&pen, &rightCup);
    }
}

void Painter::SpeakerDeviceGlyph(float cx, float cy, float size, Rgb color)
{
    float s = size / 24.0f;
    RoundPen pen(color, size);
    GraphicsPath cabinet;
    RoundPath(cabinet, RectF(cx - 5.5f * s, cy - 8.5f * s, 11.0f * s, 17.0f * s), 2.0f * s);
    g.DrawPath(&pen, &cabinet);
    SolidBrush brush(Col(color));
    g.FillEllipse(&brush, cx - 1.4f * s, cy - 5.5f * s, 2.8f * s, 2.8f * s);
    g.DrawEllipse(&pen, cx - 3.0f * s, cy + 0.2f * s, 6.0f * s, 6.0f * s);
}

void Painter::DeviceTypeIcon(float cx, float cy, float size, bool headphones, Rgb color, bool filled)
{
    if (headphones)
        HeadphonesGlyph(cx, cy, size, color, filled);
    else
        SpeakerDeviceGlyph(cx, cy, size, color);
}

bool Painter::Hover(const RECT& r) const
{
    return !v.menu_.open && !v.sleep_menu_open_ && v.drag_ == View::Drag::None && PtInRect(&r, v.mouse_) != 0;
}

void Painter::AddHit(RECT r, bool navigates, View::Nav nav, Action action, bool scrolls)
{
    if (scrolls) {
        RECT clipped;
        if (!IntersectRect(&clipped, &r, &v.main_))
            return;
        r = clipped;
    }
    v.hits_.push_back({r, navigates, nav, action, scrolls});
}

RECT Painter::Rc(float x, float y, float w, float h) const
{
    return RECT{(LONG)x, (LONG)y, (LONG)(x + w), (LONG)(y + h)};
}
