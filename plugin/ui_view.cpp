#include "ui_painter.h"

#include <fstream>
#include <sstream>

using namespace ui_detail;
using namespace Gdiplus;

GdiplusScope::GdiplusScope()
{
    GdiplusStartupInput input;
    GdiplusStartup(&token, &input, nullptr);
}

GdiplusScope::~GdiplusScope() { GdiplusShutdown(token); }

namespace ui_detail {

std::wstring TrimWideWs(const std::wstring& s)
{
    size_t start = s.find_first_not_of(L" \t");
    if (start == std::wstring::npos)
        return {};
    size_t end = s.find_last_not_of(L" \t");
    return s.substr(start, end - start + 1);
}

bool EqualsIgnoreCase(const std::wstring& a, const std::wstring& b)
{
    if (a.size() != b.size())
        return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (towlower(a[i]) != towlower(b[i]))
            return false;
    return true;
}

}  // namespace ui_detail

namespace {

std::wstring OutputDriverPrefix(const std::wstring& fullName)
{
    std::wstring s = TrimWideWs(fullName);
    size_t sep = s.find(L": ");
    if (sep == std::wstring::npos || sep == 0)
        return {};
    if (TrimWideWs(s.substr(sep + 2)).empty())
        return {};
    return TrimWideWs(s.substr(0, sep));
}

bool HexColor(const std::string& json, const char* key, Rgb* out)
{
    size_t at = json.find(std::string("\"") + key + "\"");
    if (at == std::string::npos)
        return false;
    size_t hash = json.find('#', at);
    if (hash == std::string::npos || hash + 7 > json.size() || hash - at > 40)
        return false;
    int value[3];
    for (int i = 0; i < 3; ++i) {
        std::string pair = json.substr(hash + 1 + i * 2, 2);
        if (!isxdigit((unsigned char)pair[0]) || !isxdigit((unsigned char)pair[1]))
            return false;
        value[i] = (int)strtol(pair.c_str(), nullptr, 16);
    }
    *out = {value[0], value[1], value[2]};
    return true;
}

bool NumberValue(const std::string& json, const char* key, int* out)
{
    size_t at = json.find(std::string("\"") + key + "\"");
    if (at == std::string::npos)
        return false;
    size_t colon = json.find(':', at);
    if (colon == std::string::npos)
        return false;
    char* end = nullptr;
    long value = strtol(json.c_str() + colon + 1, &end, 10);
    if (end == json.c_str() + colon + 1)
        return false;
    *out = (int)value;
    return true;
}

double HueOf(const std::wstring& text)
{
    unsigned n = 0;
    for (wchar_t ch : text)
        n = n * 31 + ch;
    return n % 360;
}

std::wstring DefaultUserName()
{
    DWORD needed = GetEnvironmentVariableW(L"USERNAME", nullptr, 0);
    if (needed > 1) {
        std::wstring name(needed, L'\0');
        DWORD got = GetEnvironmentVariableW(L"USERNAME", &name[0], needed);
        if (got > 0 && got < needed) {
            name.resize(got);
            return name;
        }
    }
    return {};
}

bool FindPngEncoder(CLSID* clsid)
{
    UINT count = 0, size = 0;
    if (GetImageEncodersSize(&count, &size) != Ok || size == 0)
        return false;
    std::string buffer(size, '\0');
    auto* encoders = reinterpret_cast<ImageCodecInfo*>(&buffer[0]);
    if (GetImageEncoders(count, size, encoders) != Ok)
        return false;
    for (UINT i = 0; i < count; ++i) {
        if (encoders[i].MimeType && wcscmp(encoders[i].MimeType, L"image/png") == 0) {
            *clsid = encoders[i].Clsid;
            return true;
        }
    }
    return false;
}

}  // namespace

// The cover family from DESIGN.md. Moods always get the same pair, everything else is picked by the name.
CoverPair CoverFor(const std::wstring& name)
{
    static const CoverPair pairs[8] = {
        {{0x4C, 0x8F, 0x9A}, {0x16, 0x30, 0x3A}},  // Harbor
        {{0x6A, 0x68, 0xA8}, {0x1E, 0x1C, 0x3E}},  // Dusk violet
        {{0xC8, 0x66, 0x4F}, {0x3A, 0x1A, 0x1A}},  // Ember
        {{0x5F, 0x8F, 0x72}, {0x14, 0x28, 0x1F}},  // Moss
        {{0x8A, 0x5B, 0x86}, {0x2A, 0x17, 0x30}},  // Plum
        {{0x6F, 0x86, 0xA6}, {0x1C, 0x28, 0x3C}},  // Steel
        {{0xB4, 0x98, 0x66}, {0x3A, 0x2E, 0x1A}},  // Sand
        {{0xB8, 0x72, 0x7E}, {0x33, 0x18, 0x1F}},  // Rose clay
    };
    std::wstring lower = name;
    std::transform(lower.begin(), lower.end(), lower.begin(), [](wchar_t c) { return (wchar_t)towlower(c); });
    if (lower.find(L"liked songs") == 0) return pairs[0];  // Harbor: Midnight's own second core, not Spotify's purple
    if (lower.find(L"calm") == 0) return pairs[0];
    if (lower.find(L"late night") == 0 || lower.find(L"late_night") == 0) return pairs[1];
    if (lower.find(L"energetic") == 0) return pairs[2];
    if (lower.find(L"focus") == 0) return pairs[5];
    if (lower.find(L"romance") == 0) return pairs[7];
    if (lower.find(L"love songs") == 0 || lower.find(L"love_songs") == 0) return pairs[7];
    if (lower.find(L"bedroom pop") == 0 || lower.find(L"bedroom_pop") == 0) return pairs[1];
    if (lower.find(L"heartbreak") == 0) return pairs[4];
    if (lower.find(L"chill pop") == 0 || lower.find(L"chill_pop") == 0) return pairs[0];
    if (lower.find(L"feel good") == 0 || lower.find(L"feel_good") == 0) return pairs[6];
    if (lower.find(L"workout") == 0) return pairs[2];
    if (lower.find(L"rainy day") == 0 || lower.find(L"rainy_day") == 0) return pairs[5];
    if (lower.find(L"road trip") == 0 || lower.find(L"road_trip") == 0) return pairs[3];
    return pairs[(unsigned)HueOf(name) % 8];
}

void ApplyThemeJson(const std::string& json, Theme& theme)
{
    HexColor(json, "bg", &theme.bg);
    HexColor(json, "surface", &theme.surface);
    HexColor(json, "surface2", &theme.surface2);
    HexColor(json, "text", &theme.text);
    HexColor(json, "subtext", &theme.subtext);
    HexColor(json, "accent", &theme.accent);
    HexColor(json, "accentText", &theme.accentText);
    int radius;
    if (NumberValue(json, "radius", &radius) && radius >= 0 && radius <= 40)
        theme.radius = radius;
}

std::string ThemeJson(const Theme& theme)
{
    const std::pair<const char*, Rgb> colors[] = {{"bg", theme.bg},           {"surface", theme.surface},
                                                  {"surface2", theme.surface2}, {"text", theme.text},
                                                  {"subtext", theme.subtext},   {"accent", theme.accent},
                                                  {"accentText", theme.accentText}};
    std::string out = "{";
    for (const auto& color : colors) {
        char line[48];
        std::snprintf(line, sizeof line, "\"%s\": \"#%02X%02X%02X\", ", color.first, (int)color.second.r,
                      (int)color.second.g, (int)color.second.b);
        out += line;
    }
    return out + "\"radius\": " + std::to_string(theme.radius) + "}\n";
}

void PickThemeColor(Theme& theme, int target, const double hsv[3])
{
    const double h = std::fmod(std::max(0.0, hsv[0]), 360.0) / 60, s = hsv[1], v = hsv[2];
    auto part = [&](int n) {
        const double k = std::fmod(n + h, 6.0);
        return (int)std::lround(255 * (v - v * s * std::max(0.0, std::min(1.0, std::min(k, 4 - k)))));
    };
    const Rgb picked{part(5), part(3), part(1)};
    const bool light = 0.299 * picked.r + 0.587 * picked.g + 0.114 * picked.b > 128;
    const Rgb white{255, 255, 255}, black{0, 0, 0};
    auto mix = [](Rgb a, Rgb b, double f) {
        return Rgb{(int)std::lround(a.r + (b.r - a.r) * f), (int)std::lround(a.g + (b.g - a.g) * f),
                   (int)std::lround(a.b + (b.b - a.b) * f)};
    };
    if (target == 0) {
        theme.accent = picked;
        theme.accentText = mix(picked, light ? black : white, 0.88);
        return;
    }
    const Rgb ink = light ? Rgb{22, 22, 26} : Theme{}.text;
    theme.bg = picked;
    theme.surface = mix(picked, ink, 0.04);
    theme.surface2 = mix(picked, ink, 0.09);
    theme.text = ink;
    theme.subtext = mix(picked, ink, 0.65);
}

void View::SyncColorSliders()
{
    const Rgb c = color_target_ == 0 ? theme.accent : theme.bg;
    Theme shown = theme;
    PickThemeColor(shown, color_target_, color_hsv_);
    const Rgb held = color_target_ == 0 ? shown.accent : shown.bg;
    if (held.r == c.r && held.g == c.g && held.b == c.b)
        return;
    const double r = c.r / 255.0, g = c.g / 255.0, b = c.b / 255.0;
    const double high = std::max({r, g, b}), span = high - std::min({r, g, b});
    double hue = !span ? color_hsv_[0] : high == r ? std::fmod((g - b) / span + 6, 6.0) : high == g ? (b - r) / span + 2
                                                                                        : (r - g) / span + 4;
    if (span)
        hue *= 60;
    color_hsv_[0] = hue, color_hsv_[1] = high ? span / high : 0, color_hsv_[2] = high;
}

std::wstring FriendlyOutputName(const std::wstring& fullName)
{
    std::wstring s = TrimWideWs(fullName);
    size_t sep = s.find(L": ");
    if (sep != std::wstring::npos && sep > 0) {
        std::wstring rest = TrimWideWs(s.substr(sep + 2));
        if (!rest.empty())
            return rest;
    }
    return s;
}

bool IsHeadphonesOutput(const std::wstring& name)
{
    std::wstring friendly = FriendlyOutputName(name);
    std::wstring low = Lower(friendly);
    if (low.find(L"headphone") != std::wstring::npos || low.find(L"headset") != std::wstring::npos ||
        low.find(L"earbud") != std::wstring::npos || low.find(L"earphone") != std::wstring::npos ||
        low.find(L"airpod") != std::wstring::npos || low.find(L"quest") != std::wstring::npos)
        return true;
    auto isAlphaNum = [](wchar_t c) { return iswalnum(c) != 0; };
    for (size_t pos = 0; (pos = low.find(L"vr", pos)) != std::wstring::npos; pos += 2) {
        bool leftBound = (pos == 0) || !isAlphaNum(low[pos - 1]) || (friendly[pos] == L'V' && friendly[pos + 1] == L'R');
        bool rightBound = (pos + 2 == low.size()) || !isAlphaNum(low[pos + 2]);
        if (leftBound && rightBound)
            return true;
    }
    return false;
}

bool IsDefaultSpeakersOutput(const std::wstring& fullName)
{
    std::wstring friendly = FriendlyOutputName(fullName);
    if (friendly.empty())
        return true;
    if (IsHeadphonesOutput(friendly))
        return false;
    std::wstring low = Lower(friendly);
    return low.find(L"default") != std::wstring::npos ||
           low.find(L"primary sound") != std::wstring::npos ||
           low.find(L"speaker") != std::wstring::npos;
}

LayoutRects ComputeLayout(int width, int height, bool rightPanelOpen, bool outputStrip, bool sidebarCollapsed)
{
    LayoutRects out;
    int w = std::max(0, width);
    int h = std::max(0, height);
    out.topBar = RECT{kGap, kGap, std::max(kGap, w - kGap), std::max(kGap, std::min(h - kGap, kGap + kTopBarHeight))};

    int barH = kNowBarHeight + (outputStrip ? kOutputStripHeight : 0);
    int barBottom = std::max(kGap, h - kGap);
    int barTop = std::max<int>(out.topBar.bottom + kGap, barBottom - barH);
    int panelTop = out.topBar.bottom + kGap;
    int panelBottom = std::max(panelTop, barTop - kGap);
    out.nowBar = RECT{kGap, barTop, std::max(kGap, w - kGap), barBottom};

    bool collapsed = sidebarCollapsed || (w < kSidebarCollapseWindow);
    out.sidebarCollapsed = collapsed;
    int sidebarW = collapsed ? kSidebarCollapsed : (w >= 1120 ? kSidebarWide : kSidebarMedium);
    out.sidebar = RECT{kGap, panelTop, std::max(kGap, std::min(kGap + sidebarW, w - kGap)), panelBottom};

    int mainLeft = out.sidebar.right + kGap;
    int mainRight = std::max<int>(mainLeft, w - kGap);
    if (rightPanelOpen && w >= kRightPanelMinWindow) {
        int wantW = (w >= 1200) ? kRightPanelWide : ((w >= 980) ? kRightPanelMedium : kRightPanelNarrow);
        int maxRp = std::max(240, (w - mainLeft - kGap * 2) * 2 / 5);
        int rpW = (w >= 1040) ? wantW : std::min(wantW, maxRp);
        int rpLeft = std::max(mainLeft + kGap, w - kGap - rpW);
        if (rpLeft - kGap - mainLeft >= 240) {
            out.rightPanel = RECT{rpLeft, panelTop, std::max(rpLeft, w - kGap), panelBottom};
            out.nowView = out.rightPanel;
            out.queuePanel = out.rightPanel;
            mainRight = std::max<int>(mainLeft, rpLeft - kGap);
        }
    }
    out.main = RECT{mainLeft, panelTop, mainRight, panelBottom};
    return out;
}

std::wstring FormatSleepRemaining(const SleepTimerState& timer, ULONGLONG nowMs)
{
    if (timer.mode == SleepTimerState::Mode::Off)
        return {};
    if (timer.mode == SleepTimerState::Mode::EndOfTrack)
        return L"End of track";
    ULONGLONG remMs = timer.endMs > nowMs ? (timer.endMs - nowMs) : 0;
    int totalSec = (int)((remMs + 999ULL) / 1000ULL);
    int mins = totalSec / 60;
    int secs = totalSec % 60;
    wchar_t buffer[24];
    swprintf(buffer, 24, L"%d:%02d", mins, secs);
    return buffer;
}

double SliderFraction(int x, const RECT& track)
{
    if (track.right <= track.left)
        return 0.0;
    double raw = (double)(x - track.left) / (double)(track.right - track.left);
    return std::max(0.0, std::min(1.0, raw));
}

bool EqualsPathIgnoreCase(const std::wstring& a, const std::wstring& b)
{
    return EqualsIgnoreCase(a, b);
}

std::string ReadFileBytes(const std::wstring& path)
{
    std::ifstream file(path, std::ios::binary);
    if (!file)
        return {};
    std::stringstream buffer;
    buffer << file.rdbuf();
    return buffer.str();
}

std::wstring ReadFirstLine(const std::wstring& path)
{
    std::string text = ReadFileBytes(path);
    if (text.size() >= 3 && (unsigned char)text[0] == 0xEF && (unsigned char)text[1] == 0xBB && (unsigned char)text[2] == 0xBF)
        text.erase(0, 3);
    size_t end = text.find_first_of("\r\n");
    text = text.substr(0, end);
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t'))
        text.pop_back();
    return FromUtf8(text);
}

bool SaveSquareProfilePng(const std::wstring& srcPath, const std::wstring& dstPath)
{
    if (srcPath.empty() || dstPath.empty())
        return false;
    CLSID pngClsid{};
    if (!FindPngEncoder(&pngClsid))
        return false;
    UINT outSide = 0;
    std::unique_ptr<Bitmap> square;
    {
        Bitmap src(srcPath.c_str());
        if (src.GetLastStatus() != Ok)
            return false;
        UINT w = src.GetWidth();
        UINT h = src.GetHeight();
        if (w == 0 || h == 0)
            return false;
        UINT side = std::min(w, h);
        UINT sx = (w - side) / 2;
        UINT sy = (h - side) / 2;
        outSide = std::max<UINT>(1, std::min<UINT>(side, 256));
        square.reset(new Bitmap(outSide, outSide, PixelFormat32bppPARGB));
        Graphics g(square.get());
        g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetPixelOffsetMode(PixelOffsetModeHighQuality);
        g.DrawImage(&src, RectF(0.0f, 0.0f, (REAL)outSide, (REAL)outSide), (REAL)sx, (REAL)sy, (REAL)side, (REAL)side, UnitPixel);
    }
    std::wstring tmp = dstPath + L".tmp";
    if (square->Save(tmp.c_str(), &pngClsid, nullptr) != Ok) {
        DeleteFileW(tmp.c_str());
        return false;
    }
    if (!MoveFileExW(tmp.c_str(), dstPath.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        DeleteFileW(tmp.c_str());
        return false;
    }
    return true;
}

View::View() : user_name_(DefaultUserName()), lyrics_pos_tick_(clock())
{
    settings_.animations = View::animations_enabled;
}

void View::ClearSelection()
{
    selected_list_ = -1;
    selected_track_ = -1;
    selected_path_.clear();
}

void View::LayoutConnectItems()
{
    device_items_.clear();
    device_item_rects_.clear();
    device_current_item_ = {};
    if (!connect_open()) {
        connect_panel_rect_ = RECT{};
        connect_close_rect_ = RECT{};
        device_list_rect_ = RECT{};
        device_content_height_ = 0;
        device_view_height_ = 0;
        return;
    }

    std::vector<std::wstring> uniqueOthers;
    for (const std::wstring& out : outputs_) {
        if (out.empty() || out == current_output_)
            continue;
        if (std::find(uniqueOthers.begin(), uniqueOthers.end(), out) == uniqueOthers.end())
            uniqueOthers.push_back(out);
    }

    std::map<std::wstring, int> friendlyCounts;
    if (!current_output_.empty())
        ++friendlyCounts[Lower(FriendlyOutputName(current_output_))];
    for (const std::wstring& out : uniqueOthers)
        ++friendlyCounts[Lower(FriendlyOutputName(out))];

    auto makeItem = [&](const std::wstring& full) -> DeviceItem {
        DeviceItem item;
        item.full = full;
        item.friendly = FriendlyOutputName(full);
        if (friendlyCounts[Lower(item.friendly)] > 1)
            item.driver = OutputDriverPrefix(full);
        item.headphones = IsHeadphonesOutput(full);
        return item;
    };

    if (!current_output_.empty())
        device_current_item_ = makeItem(current_output_);
    for (const std::wstring& out : uniqueOthers)
        device_items_.push_back(makeItem(out));

    int w = last_width_ > 0 ? last_width_ : 1280;
    int h = last_height_ > 0 ? last_height_ : 800;
    LayoutRects layout = ComputeLayout(w, h, true, ShowOutputStrip(), library_collapsed_);
    connect_panel_rect_ = layout.rightPanel;
    if (IsRectEmpty(&connect_panel_rect_)) {
        connect_close_rect_ = RECT{};
        device_list_rect_ = RECT{};
        device_content_height_ = 0;
        device_view_height_ = 0;
        return;
    }
    int px = connect_panel_rect_.left;
    int py = connect_panel_rect_.top;
    int pw = connect_panel_rect_.right - connect_panel_rect_.left;
    int ph = connect_panel_rect_.bottom - connect_panel_rect_.top;
    connect_close_rect_ = RECT{px + pw - 40, py + 12, px + pw - 12, py + 40};

    int headerOffset = kRightPanelHeaderH + 6;
    if (!device_current_item_.friendly.empty())
        headerOffset += 64 + 34;
    else
        headerOffset += 28;
    int listTop = py + headerOffset;
    int listBottom = std::max(listTop, py + ph - 12);
    device_list_rect_ = RECT{px, listTop, px + pw, listBottom};
    device_view_height_ = listBottom - listTop;
    device_content_height_ = device_items_.empty() ? 30 : (int)device_items_.size() * kDeviceItemH;
    int maxScroll = std::max(0, device_content_height_ - device_view_height_);
    device_scroll_ = std::max(0, std::min(maxScroll, device_scroll_));

    device_item_rects_.reserve(device_items_.size());
    for (int i = 0; i < (int)device_items_.size(); ++i) {
        int iy = listTop - device_scroll_ + i * kDeviceItemH;
        RECT raw{px + 12, iy, px + pw - 12, iy + kDeviceItemH};
        RECT clipped{};
        if (IntersectRect(&clipped, &raw, &device_list_rect_))
            device_items_[i].rect = clipped;
        else
            device_items_[i].rect = RECT{};
        device_item_rects_.push_back(device_items_[i].rect);
    }
}

bool View::SetOutputs(const std::wstring& current, const std::vector<std::wstring>& outputs)
{
    bool changed = (current_output_ != current) || (outputs_ != outputs);
    current_output_ = current;
    outputs_ = outputs;
    if (connect_open())
        LayoutConnectItems();
    return changed;
}

std::wstring View::output_strip_text() const
{
    if (!ShowOutputStrip())
        return {};
    return L"Playing on " + FriendlyOutputName(current_output_);
}

std::wstring View::device_current_friendly() const
{
    return FriendlyOutputName(current_output_);
}

std::vector<std::wstring> View::device_other_friendly() const
{
    std::vector<std::wstring> out;
    for (const auto& item : device_items_)
        out.push_back(item.friendly);
    return out;
}

static ULONGLONG RealClock()
{
    return GetTickCount64();
}

bool View::animations_enabled = true;
ULONGLONG (*View::clock)() = RealClock;

struct View::MiniPlayerBuffer {
    MiniPlayerBuffer(HDC dc, int width, int height) : width(width), height(height), memory(CreateCompatibleDC(dc))
    {
        if (!memory)
            return;
        BITMAPINFO info{};
        info.bmiHeader = {sizeof(BITMAPINFOHEADER), width, -height, 1, 32, BI_RGB};
        dib = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
        ready = dib && bits && SelectObject(memory, dib);
    }

    ~MiniPlayerBuffer()
    {
        if (memory)
            DeleteDC(memory);
        if (dib)
            DeleteObject(dib);
    }

    int width, height;
    HDC memory;
    HBITMAP dib = nullptr;
    void* bits = nullptr;
    bool ready = false;
};

void View::SetMiniPlayerOpen(bool open)
{
    mini_player_open_ = open;
    if (!open)
        mini_player_buffer_.reset();
}

void View::PaintMiniPlayer(HDC dc, int width, int height, POINT mouse)
{
    if (!dc || width <= 0 || height <= 0)
        return;
    auto& buffer = mini_player_buffer_;
    if (!buffer || buffer.use_count() > 1 || buffer->width != width || buffer->height != height) {
        buffer = std::make_shared<MiniPlayerBuffer>(dc, width, height);
        if (!buffer->ready) {
            buffer.reset();
            return;
        }
    }
    {
        Bitmap bitmap(width, height, width * 4, PixelFormat32bppPARGB, (BYTE*)buffer->bits);
        Graphics g(&bitmap);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
        Painter p{*this, g, theme, width, height};
        p.MiniPlayer(mouse);
    }
    BitBlt(dc, 0, 0, width, height, buffer->memory, 0, 0, SRCCOPY);
}

Action View::MiniPlayerHit(POINT point) const
{
    if (!mini_player_open_)
        return {};
    if (PtInRect(&kMiniRestore, point))
        return {Action::RestoreMainWindow};
    if (PtInRect(&kMiniPrevious, point))
        return {Action::Previous};
    if (PtInRect(&kMiniPlay, point))
        return {Action::TogglePlay};
    if (PtInRect(&kMiniNext, point))
        return {Action::Next};
    if (now_.duration > 0 && PtInRect(&kMiniSeek, point)) {
        Action seek{Action::Seek};
        seek.position = SliderFraction(point.x, kMiniSeek) * now_.duration;
        return seek;
    }
    return {};
}

void View::Paint(HDC dc, int width, int height)
{
    hits_.clear();
    row_hits_.clear();
    queue_row_hits_.clear();
    sidebar_list_hits_.clear();
    queue_next_rects_.clear();
    queue_next_remove_rects_.clear();
    queue_upcoming_rects_.clear();
    track_row_rects_.clear();
    track_heart_rects_.clear();
    queued_mark_rects_.clear();
    library_chip_rects_.clear();
    library_row_rects_.clear();
    shortcut_tile_rects_.clear();
    home_show_all_rects_.clear();
    top_bar_ = menu_btn_rect_ = back_btn_rect_ = forward_btn_rect_ = home_btn_rect_ = search_clear_rect_ =
        browse_btn_rect_ = library_create_rect_ = library_sort_rect_ = library_search_btn_rect_ =
            library_liked_rect_ = library_songs_rect_ = shuffle_rect_ = prev_rect_ = play_rect_ = next_rect_ = repeat_rect_ =
                seek_rect_ = volume_rect_ = heart_btn_rect_ = search_rect_ = search_caret_rect_ = avatar_rect_ =
                    setting_crossfade_rect_ = setting_equalizer_rect_ = setting_exclusive_rect_ = setting_dj_rect_ =
                        setting_animations_rect_ = setting_discord_rect_ = setting_visualizer_rect_ = setting_online_rect_ = setting_add_folder_rect_ =
                            setting_fade_rect_ = setting_sync_rect_ =
                            add_songs_rect_ = add_folder_rect_ = home_add_rect_ = dj_btn_rect_ = dj_back_rect_ = dj_next_rect_ = dj_off_rect_ =
                                right_panel_rect_ = now_view_rect_ = now_view_btn_rect_ = now_view_close_rect_ =
                                    now_view_heart_rect_ = now_view_about_rect_ = now_view_next_queue_rect_ =
                                        now_view_open_queue_rect_ = lyrics_btn_rect_ = lyrics_panel_rect_ = lyrics_close_rect_ =
                                            lyrics_area_rect_ = lyrics_earlier_rect_ = lyrics_later_rect_ = lyrics_offset_rect_ =
                                                device_btn_rect_ = output_strip_rect_ = connect_panel_rect_ = connect_close_rect_ =
                                                    device_list_rect_ = queue_btn_rect_ = queue_panel_rect_ =
                                                        queue_clear_rect_ = sleep_btn_rect_ = sleep_menu_rect_ =
                                                            playlist_title_rect_ = playlist_cover_rect_ = playlist_header_rect_ =
                                                                playlist_play_rect_ = playlist_shuffle_rect_ = playlist_save_rect_ =
                                                                    playlist_more_rect_ = RECT{};
    spectrum_rects_[0] = spectrum_rects_[1] = spectrum_rects_[2] = seek_thumb_rect_ = phone_sync_btn_rect_ = phone_sync_action_rect_ = RECT{};
    stats_btn_rect_ = stats_empty_rect_ = RECT{};
    scrobble_token_rect_ = scrobble_login_rect_ = scrobble_toggle_rect_ = scrobble_note_rect_ = RECT{};
    stats_tab_rects_ = {};
    lyrics_line_rects_.clear();
    scrollbars_.clear();
    scrollbar_main_rect_ = {};
    setting_remove_folder_rects_.clear();
    last_width_ = width;
    last_height_ = height;
    TrackTransitions();
    float pageEase = page_ == Page::Stats ? 1.0f : PageEase();
    bool rpOpen = !lyrics_open() && (right_panel_ != RightPanel::None);
    LayoutRects layout = ComputeLayout(width, height, rpOpen, ShowOutputStrip(), library_collapsed_ && !side_view_open());
    effective_library_collapsed_ = layout.sidebarCollapsed;
    top_bar_ = lyrics_open() ? RECT{} : layout.topBar;
    sidebar_ = lyrics_open() ? RECT{} : layout.sidebar;
    main_ = layout.main;
    right_panel_rect_ = layout.rightPanel;
    now_view_rect_ = (right_panel_ == RightPanel::NowPlaying) ? layout.rightPanel : RECT{};
    queue_panel_rect_ = (right_panel_ == RightPanel::Queue) ? layout.rightPanel : RECT{};
    lyrics_panel_rect_ = lyrics_open() ? RECT{layout.nowBar.left, layout.topBar.top, layout.nowBar.right, layout.main.bottom} : RECT{};
    connect_panel_rect_ = (right_panel_ == RightPanel::Connect) ? layout.rightPanel : RECT{};
    now_bar_rect_ = layout.nowBar;
    view_height_ = std::max(0, (int)(main_.bottom - main_.top));
    if (rpOpen && connect_open())
        LayoutConnectItems();

    // The frame is drawn into a DIB and copied with GDI's BitBlt: unlike a GDI+ DrawImage, BitBlt follows the scale
    // Windows puts on the canvas at 125% or 150% display scaling, so the picture lines up with the mouse positions
    // (they were off-centre with GDI+)
    BITMAPINFO info{};
    info.bmiHeader = {sizeof(BITMAPINFOHEADER), width, -height, 1, 32, BI_RGB};
    void* bits = nullptr;
    HDC memory = CreateCompatibleDC(dc);
    HBITMAP dib = memory ? CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0) : nullptr;
    if (!dib || !bits) {
        if (dib)
            DeleteObject(dib);
        if (memory)
            DeleteDC(memory);
        return;
    }
    HGDIOBJ previous = SelectObject(memory, dib);
    {
    Bitmap bitmap(width, height, width * 4, PixelFormat32bppPARGB, (BYTE*)bits);
    Graphics g(&bitmap);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
    g.Clear(Col(theme.bg));

    Painter p{*this, g, theme, width, height};
    if (lyrics_open()) {
        p.LyricsPanel();
        if (lyrics_open_anim_) {  // fades in from the window colour, as pages do
            float ease = EaseOutCubic(AnimProgress(lyrics_open_anim_start_, clock(), kPageAnimMs));
            SolidBrush veil(Col(theme.bg, (int)((1.0f - ease) * 255.0f)));
            g.FillRectangle(&veil, F(lyrics_panel_rect_));
        }
    } else {
        p.TopBar();
        p.Sidebar();

        RectF mainRect = F(main_);
        p.Fill(mainRect, theme.surface, 8.0f);
        GraphicsPath clip;
        RoundPath(clip, mainRect, 8.0f);
        g.SetClip(&clip);
        if (page_ == Page::Dj) {
            Rgb bgTop = dj_bg_cur_top_;
            Rgb bgMid = dj_bg_cur_mid_;
            int mainW = std::max(1, (int)(main_.right - main_.left));
            int mainH = std::max(1, (int)(main_.bottom - main_.top));
            auto drawGrad = [&](Graphics& target, RectF rect) {
                LinearGradientBrush grad(rect, Col(bgTop), Col(theme.surface), LinearGradientModeVertical);
                Color stops[3] = {Col(bgTop), Col(bgMid), Col(theme.surface)};
                REAL pos[3] = {0.0f, 0.54f, 1.0f};
                grad.SetInterpolationColors(stops, pos, 3);
                grad.SetWrapMode(WrapModeTileFlipXY);
                target.FillRectangle(&grad, rect);
            };
            if (!dj_bg_anim_) {
                if (!art_)
                    art_ = std::make_shared<ArtCache>();
                if (!art_->djBg || art_->djBgW != mainW || art_->djBgH != mainH || !SameRgb(art_->djBgTop, bgTop) ||
                    !SameRgb(art_->djBgMid, bgMid) || !SameRgb(art_->djBgSurf, theme.surface)) {
                    auto bmp = std::make_unique<Bitmap>(mainW, mainH, PixelFormat32bppPARGB);
                    if (bmp->GetLastStatus() == Ok) {
                        Graphics bgG(bmp.get());
                        drawGrad(bgG, RectF(0.0f, 0.0f, (REAL)mainW, (REAL)mainH));
                        art_->djBg = std::move(bmp);
                        art_->djBgW = mainW;
                        art_->djBgH = mainH;
                        art_->djBgTop = bgTop;
                        art_->djBgMid = bgMid;
                        art_->djBgSurf = theme.surface;
                    }
                }
                if (art_->djBg)
                    p.Blit(art_->djBg.get(), main_.left, main_.top);
                else
                    drawGrad(g, mainRect);
            } else {
                drawGrad(g, mainRect);
            }
        } else if (page_ != Page::Stats) {
            Rgb tint = theme.surface2;
            float bandHeight = 260.0f;
            if (page_ == Page::Playlist && list_ >= 0 && list_ < (int)library.lists.size()) {
                const PlaylistItem& cur = library.lists[list_];
                tint = Mix(theme.surface, CoverFor(!cur.subtitle.empty() ? cur.subtitle : cur.name).light, 0.45);
                bandHeight = 360.0f;
            } else if (page_ == Page::Liked) {
                tint = Mix(theme.surface, CoverFor(L"Liked Songs").light, 0.48);
                bandHeight = 360.0f;
            } else if (page_ == Page::Album) {
                tint = Mix(theme.surface, CoverFor(current_album_).light, 0.45);
                bandHeight = 360.0f;
            } else if (page_ == Page::Artist) {
                tint = Mix(theme.surface, CoverFor(current_artist_).light, 0.45);
                bandHeight = 360.0f;
            } else {
                tint = Mix(theme.surface, kHarbor, 0.24);
            }
            RectF band(mainRect.X, mainRect.Y - scroll_, mainRect.Width, bandHeight);
            LinearGradientBrush top(band, Col(tint), Col(theme.surface), LinearGradientModeVertical);
            top.SetWrapMode(WrapModeTileFlipXY);
            g.FillRectangle(&top, band);
        }
        if (page_ == Page::Dj)
            scroll_ = 0;
        int risePx = (int)((1.0f - pageEase) * kPageRisePixels);
        p.x0 = main_.left + kPad;
        p.cw = std::max(200, (int)(main_.right - main_.left) - 2 * kPad);
        p.y = main_.top + 18 - scroll_ + risePx;
        int start = p.y;
        switch (page_) {
        case Page::Home: p.Home(); break;
        case Page::Search: p.Search(); break;
        case Page::Playlist: p.PlaylistPage(); break;
        case Page::Liked: p.LikedPage(); break;
        case Page::Album: p.AlbumPage(); break;
        case Page::Artist: p.ArtistPage(); break;
        case Page::Dj: p.DjPage(risePx); break;
        case Page::Settings: p.SettingsPage(); break;
        case Page::Visualizer: p.VisualizerPage(); break;
        case Page::PhoneSync: p.PhoneSyncPage(); break;
        case Page::Stats: p.StatsPage(); break;
        }
        if (page_ == Page::Dj) {
            content_height_ = view_height_;
            scroll_ = 0;
        } else {
            content_height_ = p.y - start + 2 * kPad;
            int limit = std::max(0, content_height_ - view_height_);
            if (scroll_ > limit)
                scroll_ = limit;
        }
        if (pageEase < 1.0f) {
            SolidBrush veil(Col(theme.surface, (int)((1.0f - pageEase) * 235.0f)));
            g.FillRectangle(&veil, mainRect);
        }
        p.ScrollThumb(main_, scroll_, content_height_, view_height_, &scroll_);
        g.ResetClip();

        if (rpOpen && !IsRectEmpty(&right_panel_rect_)) {
            if (right_panel_ == RightPanel::NowPlaying)
                p.NowPlayingPanel();
            else if (right_panel_ == RightPanel::Queue)
                p.QueuePanel();
            else if (right_panel_ == RightPanel::Connect)
                p.ConnectPanel();
            if (now_amount_ < 0.999f) {
                RectF rpF = F(right_panel_rect_);
                GraphicsPath rpClip;
                RoundPath(rpClip, rpF, 8.0f);
                SolidBrush veil(Col(theme.surface, (int)((1.0f - now_amount_) * 220.0f)));
                g.FillPath(&veil, &rpClip);
            }
        }
    }

    p.NowPlayingBar();
    g.Flush(FlushIntentionSync);
    for (int i = 0; i < 3; ++i)
        DrawSpectrum(memory, i);

    if (menu_.open) {
        LayoutMenu();
        p.ContextMenu();
    }
    if (sleep_menu_open_) {
        LayoutSleepMenu();
        p.SleepMenu();
    }

    }
    BitBlt(dc, 0, 0, width, height, memory, 0, 0, SRCCOPY);
    SelectObject(memory, previous);
    DeleteObject(dib);
    DeleteDC(memory);
}
