#pragma once

#include "ui_internal.h"

#include <algorithm>
#include <iterator>
#include <initializer_list>
#include <set>
using std::min;
using std::max;
#include <gdiplus.h>

struct ArtCache {
    std::map<std::wstring, std::unique_ptr<Gdiplus::Image>> images;
    // Covers already scaled to the size they are drawn at, keyed by "path|use|width|height": scaling a full-size cover
    // with the high-quality filter on every hover or scroll step made the whole interface lag.
    std::map<std::wstring, std::unique_ptr<Gdiplus::Bitmap>> scaled;
    // Composed browse tiles keyed by list, cover sources, and size so hover and scroll only blit.
    std::map<std::wstring, std::unique_ptr<Gdiplus::Bitmap>> browseTiles;
    std::unique_ptr<Gdiplus::Bitmap> djBg;
    int djBgW = 0, djBgH = 0;
    Rgb djBgTop{}, djBgMid{}, djBgSurf{};
};

using IconOutline = std::initializer_list<std::initializer_list<Gdiplus::Point>>;

namespace ui_detail {

Gdiplus::Color Col(Rgb c, int alpha = 255);
Rgb Mix(Rgb a, Rgb b, double amount);
Rgb Desaturate(Rgb c, double amount);
bool SameRgb(Rgb a, Rgb b);
void RoundPath(Gdiplus::GraphicsPath& path, Gdiplus::RectF r, float radius);
Gdiplus::RectF F(const RECT& r);
const Gdiplus::FontFamily& AppFont();

}  // namespace ui_detail

struct Painter {
    View& v;
    Gdiplus::Graphics& g;
    const Theme& t;
    int width, height;
    int y = 0;
    int x0 = 0, cw = 0;

    const Gdiplus::FontFamily& family{ui_detail::AppFont()};

    void Fill(Gdiplus::RectF r, Rgb color, float radius);
    void ScrollThumb(const RECT& area, int scroll, int content, int view, int* target = nullptr);
    void Text(const std::wstring& text, float size, bool bold, Rgb color, Gdiplus::RectF box, Gdiplus::StringAlignment align = Gdiplus::StringAlignmentNear,
              Gdiplus::StringAlignment line = Gdiplus::StringAlignmentNear);
    void TextWrap(const std::wstring& text, float size, bool bold, Rgb color, Gdiplus::RectF box,
                  Gdiplus::StringAlignment align = Gdiplus::StringAlignmentNear, Gdiplus::StringAlignment line = Gdiplus::StringAlignmentNear);
    float Measure(const std::wstring& text, float size, bool bold, bool trailingSpaces = false);
    float AboutHeight(const View::ArtistAbout& about, float width);
    void AboutText(const View::ArtistAbout& about, float x, float top, float width);
    float CaretOffset(const std::wstring& text, float size, bool bold);
    Gdiplus::Image* Art(const std::wstring& path);
    Gdiplus::Bitmap* Scaled(const std::wstring& path, const wchar_t* use, Gdiplus::RectF src, int width, int height, int soften = 0);
    void Blit(Gdiplus::Bitmap* bitmap, int x, int y);
    std::vector<std::wstring> ArtsOf(const PlaylistItem& list);
    bool DrawArts(const std::vector<std::wstring>& arts, Gdiplus::RectF r);
    void Cover(const std::wstring& name, Gdiplus::RectF r, float radius, const std::vector<std::wstring>& arts = {});
    void LikedCover(Gdiplus::RectF r, float radius, float heartSize);
    void DjCover(Gdiplus::RectF r, float radius, float iconSize);
    void PlayButton(Gdiplus::RectF r, bool hover, bool playing = false, bool boneStyle = false);
    struct RoundPen : Gdiplus::Pen {
        RoundPen(Rgb color, float box = 24.0f)
            : Gdiplus::Pen(Gdiplus::Color(255, color.r, color.g, color.b), 1.75f * (box / 24.0f))
        {
            SetStartCap(Gdiplus::LineCapRound);
            SetEndCap(Gdiplus::LineCapRound);
            SetLineJoin(Gdiplus::LineJoinRound);
        }
    };
    void Heart(float cx, float cy, float size, Rgb color, bool filled, float penWidth = 1.75f);
    void PlayGlyph(float cx, float cy, float size, Rgb color);
    void MoreDotsIcon(float cx, float cy, Rgb color, float spacing = 5.0f);
    void ChevronIcon(float cx, float cy, bool right, Rgb color, float size = 12.0f);
    void CloseIcon(float cx, float cy, float radius, Rgb color);
    void PlusIcon(float cx, float cy, float radius, Rgb color);
    void CheckIcon(float cx, float cy, Rgb color);
    void HomeIcon(float cx, float cy, Rgb color, bool filled);
    void SearchIcon(float cx, float cy, Rgb color);
    void BrowseIcon(float cx, float cy, Rgb color, bool filled);
    void LibraryCollapseIcon(float cx, float cy, Rgb color);
    void SortListIcon(float cx, float cy, Rgb color);
    void ClockIcon(float cx, float cy, Rgb color);
    void HeadphonesGlyph(float cx, float cy, float size, Rgb color, bool filled);
    void SpeakerDeviceGlyph(float cx, float cy, float size, Rgb color);
    void DeviceTypeIcon(float cx, float cy, float size, bool headphones, Rgb color, bool filled);
    bool Hover(const RECT& r) const;
    void AddHit(RECT r, bool navigates, View::Nav nav, Action action, bool scrolls);
    RECT Rc(float x, float y, float w, float h) const;

    void TopBar();
    void SidePanel(const RECT& r);
    void Sidebar();

    void FillDuotone(Gdiplus::Bitmap& dst, int w, int h, const CoverPair& pair);
    void BlendTileCovers(Gdiplus::Bitmap& raw, Gdiplus::Bitmap* bmpL, Gdiplus::Bitmap* bmpR, int w, int h, int sideW, const CoverPair& pair);
    std::vector<std::wstring> TileArts(const PlaylistItem& list, std::set<std::wstring>& used);
    Gdiplus::Bitmap* BrowseTile(int index, const PlaylistItem& list, const std::wstring& coverKey, const std::vector<std::wstring>& arts,
                       int w, int h, float radius);
    void Chips(const std::vector<int>& lists, int maxVisible = -1);
    void ShelfHeading(const std::wstring& text, int shelfIndex = -1, bool showAllToggle = false);
    void Heading(const std::wstring& text, int size = 24);
    std::wstring CoverKey(const PlaylistItem& list) const;
    std::wstring MixArtistSummary(const PlaylistItem& list) const;
    std::wstring FormatPlaylistMeta(const PlaylistItem& list) const;
    void SongTile(int listIndex, int trackIndex, Gdiplus::RectF r);
    void Card(const std::wstring& name, const std::wstring& sub, Gdiplus::RectF r, bool navigates, Action action, int openList,
              const std::vector<std::wstring>& arts, const std::wstring& coverName = {}, bool roundCover = false,
              View::Nav customNav = View::Nav::OpenList, const std::wstring& customArg = L"");
    int Columns(int minWidth, int maxColumns, int gap) const;
    void Cards(const std::vector<int>& lists, bool expanded);
    void TrackCards(int listIndex, int maxItems);

    void TrackRows(const std::vector<std::pair<int, int>>& refs, const PlaylistItem* overrideList = nullptr,
                   const std::vector<QueueItem>* overrideTracks = nullptr);

    std::vector<int> ListsOfKind(const std::vector<std::wstring>& kinds) const;
    void Home();
    void Search();

    void DrawPlaylist(const PlaylistItem& list, int listIndex);
    void RecommendedSongs(int listIndex);
    void PlaylistPage();
    void LikedPage();
    void AlbumPage();
    void ArtistPage();

    RECT ActionPill(const wchar_t* label, float bx, float by, float bw, float bh, View::Nav nav, Action action,
                    bool selected = false);
    RECT SettingToggleRow(const wchar_t* title, const wchar_t* subtitle, bool on, bool enabled, View::Nav nav, Action action,
                          float panelW, bool warning = false);
    void SettingsSectionLabel(const wchar_t* label);
    void Slider(const Gdiplus::RectF& bar, float at, bool on);
    void EqualizerCard(float panelW, bool enabled);
    RECT ScrobbleBox(const wchar_t* hint, const std::wstring& text, bool secret, bool focused, float panelW, View::Nav nav);
    void ScrobbleSection(float panelW);
    void SettingsPage();
    void ColorCard(float panelW);

    void VisualizerPage();

    void StatsPage();

    void PhoneSyncPage();

    void DjPage(int risePx);

    void DrawMenuPanel(const RECT& panelRect, const std::vector<View::MenuHit>& items, bool isSub);
    void ContextMenu();

    void DrawSlider(float left, float width, float cy, double fraction, Rgb fillColor, bool active, bool showThumb);
    void SpeakerIcon(float cx, float cy, float volume, Rgb color);
    void ShuffleIcon(float cx, float cy, Rgb color, bool smart = false);
    void RepeatIcon(float cx, float cy, Rgb color);
    void ConnectDevicesIcon(float cx, float cy, Rgb color, bool filled);
    void QueueIcon(float cx, float cy, Rgb color, bool filled);
    void MicIcon(float cx, float cy, Rgb color, bool filled);
    void NowPlayingViewIcon(float cx, float cy, Rgb color, bool active);
    void MoonIcon(float cx, float cy, Rgb color, bool filled);
    void NowPlayingBar();
    void PhosphorIcon(RECT button, float size, Rgb color, const IconOutline& outline);
    void PanelIcon(RECT button, bool hover, const IconOutline& outline);
    void MiniPlayer(POINT mouse);

    RECT RightPanelHeader(RECT panel, const std::wstring& title, int closeOffset = 0);
    void NowPlayingPanel();

    void LyricsPanel();

    void ConnectPanel();

    void SleepMenu();

    void QueuePanel();
};
