#include "ui_text.h"
#include "ui_view.h"
#include "album_names.h"

#include <algorithm>
using std::max;
using std::min;

#include <gdiplus.h>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <initializer_list>
#include <locale>
#include <map>
#include <memory>
#include <numeric>
#include <random>
#include <set>
#include <sstream>
#include <tuple>

using namespace Gdiplus;

GdiplusScope::GdiplusScope()
{
    GdiplusStartupInput input;
    GdiplusStartup(&token, &input, nullptr);
}

GdiplusScope::~GdiplusScope() { GdiplusShutdown(token); }

namespace {

const RECT kMiniRestore{310, 8, 342, 40};
const RECT kMiniPrevious{108, 55, 140, 89};
const RECT kMiniPlay{146, 54, 182, 90};
const RECT kMiniNext{188, 55, 220, 89};
const RECT kMiniSeek{108, 91, 338, 108};

// Phosphor Icons, SVG outlines flattened for GDI+. MIT, see assets/icon/PHOSPHOR_LICENSE.txt.
using IconOutline = std::initializer_list<std::initializer_list<Point>>;
const IconOutline kArrowsOutSimple{
    {{216, 48}, {216, 96}, {214, 102}, {208, 104}, {202, 102}, {200, 96}, {200, 67}, {150, 118},
     {144, 120}, {138, 118}, {136, 112}, {138, 106}, {189, 56}, {160, 56}, {154, 54}, {152, 48},
     {154, 42}, {160, 40}, {208, 40}, {214, 42}},
    {{106, 138}, {56, 189}, {56, 160}, {54, 154}, {48, 152}, {42, 154}, {40, 160}, {40, 208},
     {42, 214}, {48, 216}, {96, 216}, {102, 214}, {104, 208}, {102, 202}, {96, 200}, {67, 200},
     {118, 150}, {120, 144}, {118, 138}, {112, 136}},
};
const IconOutline kArrowsInSimple{
    {{214, 54}, {163, 104}, {192, 104}, {198, 106}, {200, 112}, {198, 118}, {192, 120}, {144, 120},
     {138, 118}, {136, 112}, {136, 64}, {138, 58}, {144, 56}, {150, 58}, {152, 64}, {152, 93},
     {202, 42}, {208, 40}, {214, 42}, {216, 48}},
    {{112, 136}, {64, 136}, {58, 138}, {56, 144}, {58, 150}, {64, 152}, {93, 152}, {42, 202},
     {40, 208}, {42, 214}, {48, 216}, {54, 214}, {104, 163}, {104, 192}, {106, 198}, {112, 200},
     {118, 198}, {120, 192}, {120, 144}, {118, 138}},
};
const IconOutline kSkipBackFill{
    {{208, 48}, {208, 208}, {206, 216}, {200, 222}, {192, 224}, {184, 222}, {64, 147}, {64, 216},
     {62, 222}, {56, 224}, {50, 222}, {48, 216}, {48, 40}, {50, 34}, {56, 32}, {62, 34},
     {64, 40}, {64, 109}, {184, 34}, {192, 32}, {200, 34}, {206, 40}},
};
const IconOutline kSkipForwardFill{
    {{208, 40}, {208, 216}, {206, 222}, {200, 224}, {194, 222}, {192, 216}, {192, 147}, {72, 222},
     {64, 224}, {56, 222}, {50, 216}, {48, 208}, {48, 48}, {50, 40}, {56, 34}, {64, 32},
     {72, 34}, {192, 109}, {192, 40}, {194, 34}, {200, 32}, {206, 34}},
};
const IconOutline kPlayCircleFill{
    {{128, 24}, {112, 25}, {98, 29}, {83, 34}, {70, 42}, {58, 51}, {48, 62}, {39, 74},
     {32, 88}, {27, 103}, {24, 118}, {24, 133}, {26, 148}, {30, 163}, {36, 177}, {44, 190},
     {54, 202}, {66, 212}, {79, 220}, {93, 226}, {108, 230}, {123, 232}, {138, 232}, {153, 229},
     {168, 224}, {182, 217}, {194, 208}, {205, 198}, {214, 186}, {222, 173}, {227, 158}, {231, 144},
     {232, 128}, {230, 107}, {224, 88}, {214, 70}, {202, 54}, {186, 42}, {168, 32}, {149, 26}},
    {{169, 135}, {117, 171}, {112, 172}, {108, 171}, {105, 168}, {104, 164}, {104, 92}, {105, 88},
     {108, 85}, {112, 84}, {117, 85}, {169, 121}, {171, 124}, {172, 128}, {171, 132}},
};
const IconOutline kPauseCircleFill{
    {{128, 24}, {112, 25}, {98, 29}, {83, 34}, {70, 42}, {58, 51}, {48, 62}, {39, 74},
     {32, 88}, {27, 103}, {24, 118}, {24, 133}, {26, 148}, {30, 163}, {36, 177}, {44, 190},
     {54, 202}, {66, 212}, {79, 220}, {93, 226}, {108, 230}, {123, 232}, {138, 232}, {153, 229},
     {168, 224}, {182, 217}, {194, 208}, {205, 198}, {214, 186}, {222, 173}, {227, 158}, {231, 144},
     {232, 128}, {230, 107}, {224, 88}, {214, 70}, {202, 54}, {186, 42}, {168, 32}, {149, 26}},
    {{112, 160}, {110, 166}, {104, 168}, {98, 166}, {96, 160}, {96, 96}, {98, 90}, {104, 88},
     {110, 90}, {112, 96}},
    {{160, 160}, {158, 166}, {152, 168}, {146, 166}, {144, 160}, {144, 96}, {146, 90}, {152, 88},
     {158, 90}, {160, 96}},
};
const IconOutline kWarningFill{
    {{237, 188}, {149, 36}, {145, 31}, {139, 26}, {132, 24}, {124, 24}, {117, 26}, {111, 31},
     {107, 36}, {19, 188}, {17, 194}, {16, 200}, {17, 206}, {19, 212}, {23, 217}, {28, 221},
     {34, 223}, {41, 224}, {215, 224}, {222, 223}, {228, 221}, {233, 217}, {237, 212}, {239, 206},
     {240, 200}, {239, 194}},
    {{120, 104}, {120, 102}, {121, 100}, {123, 98}, {125, 97}, {127, 96}, {129, 96}, {131, 97},
     {133, 98}, {135, 100}, {136, 102}, {136, 104}, {136, 144}, {136, 146}, {135, 148}, {133, 150},
     {131, 151}, {129, 152}, {127, 152}, {125, 151}, {123, 150}, {121, 148}, {120, 146}, {120, 144}},
    {{128, 192}, {125, 191}, {121, 190}, {119, 188}, {117, 185}, {116, 181}, {116, 178}, {117, 174},
     {120, 172}, {122, 169}, {126, 168}, {129, 168}, {133, 169}, {136, 171}, {138, 173}, {139, 177},
     {140, 180}, {140, 183}, {138, 186}, {136, 188}, {134, 190}, {131, 192}},
};

const int kPad = 24;
const int kGap = 8;
const int kTopBarHeight = 52;
const int kSidebarWide = 288;
const int kSidebarMedium = 268;
const int kSidebarCollapsed = 72;
const int kSidebarCollapseWindow = 960;
const int kRightPanelMinWindow = 700;
const int kRightPanelWide = 320;
const int kRightPanelMedium = 300;
const int kRightPanelNarrow = 272;
const int kNowBarHeight = 80;
const double kDjCharsPerSec = 28.0;
const double kPi = 3.14159265358979323846;
const int kTileHeight = 48;
const int kCardWidth = 168;
const int kRowHeight = 56;
const int kRecentCards = 12;
const int kMenuPad = 6;
const int kMenuItemH = 34;
const int kMenuSepH = 9;
const int kMenuMargin = 8;
const int kMenuMainW = 220;
const int kMenuSubW = 204;
const int kOutputStripHeight = 22;
const int kRightPanelHeaderH = 52;
const int kDeviceItemH = 48;
const int kQueueSectionH = 28;
const int kQueueRowH = 56;
const int kSleepMenuW = 196;
const int kSleepItemH = 32;
const int kSleepMenuPad = 6;
const Rgb kHarbor{0x3E, 0x7C, 0x86};

}  // namespace

struct LyricsCache {
    std::map<std::wstring, LyricsData> entries;
};

struct ArtCache {
    std::map<std::wstring, std::unique_ptr<Gdiplus::Image>> images;
    // Covers already scaled to the size they are drawn at, keyed by "path|use|width|height": scaling a full-size cover
    // with the high-quality filter on every hover or scroll step made the whole interface lag.
    std::map<std::wstring, std::unique_ptr<Gdiplus::Bitmap>> scaled;
    // Soft shadows drawn once per size: the stacked rings cost about a third of every paint.
    std::map<std::wstring, std::unique_ptr<Gdiplus::Bitmap>> shadows;
    // Composed browse tiles keyed by list, cover sources, and size so hover and scroll only blit.
    std::map<std::wstring, std::unique_ptr<Gdiplus::Bitmap>> browseTiles;
    std::unique_ptr<Gdiplus::Bitmap> djBg;
    int djBgW = 0, djBgH = 0;
    Rgb djBgTop{}, djBgMid{}, djBgSurf{};
};

namespace {

std::wstring TrimWideWs(const std::wstring& s)
{
    size_t start = s.find_first_not_of(L" \t");
    if (start == std::wstring::npos)
        return {};
    size_t end = s.find_last_not_of(L" \t");
    return s.substr(start, end - start + 1);
}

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

Color Col(Rgb c, int alpha = 255) { return Color(alpha, c.r, c.g, c.b); }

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

bool Hex4(const std::string& s, size_t pos, unsigned* out)
{
    if (pos + 4 > s.size())
        return false;
    unsigned v = 0;
    for (int j = 0; j < 4; ++j) {
        char c = s[pos + j];
        v <<= 4;
        if (c >= '0' && c <= '9') v |= (unsigned)(c - '0');
        else if (c >= 'a' && c <= 'f') v |= (unsigned)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') v |= (unsigned)(c - 'A' + 10);
        else return false;
    }
    *out = v;
    return true;
}

void AppendUtf8(std::string& out, unsigned cp)
{
    if (cp <= 0x7F) {
        out.push_back((char)cp);
    } else if (cp <= 0x7FF) {
        out.push_back((char)(0xC0 | (cp >> 6)));
        out.push_back((char)(0x80 | (cp & 0x3F)));
    } else if (cp <= 0xFFFF) {
        out.push_back((char)(0xE0 | (cp >> 12)));
        out.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back((char)(0x80 | (cp & 0x3F)));
    } else if (cp <= 0x10FFFF) {
        out.push_back((char)(0xF0 | (cp >> 18)));
        out.push_back((char)(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back((char)(0x80 | (cp & 0x3F)));
    }
}

void SkipWs(const std::string& s, size_t& i)
{
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n'))
        ++i;
}

bool ParseJsonString(const std::string& s, size_t& i, std::string& out)
{
    if (i >= s.size() || s[i] != '"')
        return false;
    ++i;
    out.clear();
    while (i < s.size()) {
        char c = s[i++];
        if (c == '"')
            return true;
        if (c != '\\') {
            out.push_back(c);
            continue;
        }
        if (i >= s.size())
            return false;
        char esc = s[i++];
        switch (esc) {
        case '"': out.push_back('"'); break;
        case '\\': out.push_back('\\'); break;
        case '/': out.push_back('/'); break;
        case 'b': out.push_back('\b'); break;
        case 'f': out.push_back('\f'); break;
        case 'n': out.push_back('\n'); break;
        case 'r': out.push_back('\r'); break;
        case 't': out.push_back('\t'); break;
        case 'u': {
            unsigned cp = 0;
            if (!Hex4(s, i, &cp))
                return false;
            i += 4;
            if (cp >= 0xD800 && cp <= 0xDBFF && i + 6 <= s.size() && s[i] == '\\' && s[i + 1] == 'u') {
                unsigned lo = 0;
                if (Hex4(s, i + 2, &lo) && lo >= 0xDC00 && lo <= 0xDFFF) {
                    cp = 0x10000 + (((cp - 0xD800) << 10) | (lo - 0xDC00));
                    i += 6;
                }
            }
            AppendUtf8(out, cp);
            break;
        }
        default: return false;
        }
    }
    return false;
}

bool ParseJsonInt(const std::string& s, size_t& i, long long& out)
{
    if (i >= s.size())
        return false;
    size_t start = i;
    if (s[i] == '-')
        ++i;
    if (i >= s.size() || s[i] < '0' || s[i] > '9')
        return false;
    while (i < s.size() && s[i] >= '0' && s[i] <= '9')
        ++i;
    if (i < s.size() && (s[i] == '.' || s[i] == 'e' || s[i] == 'E'))
        return false;
    char* end = nullptr;
    errno = 0;
    long long val = strtoll(s.c_str() + start, &end, 10);
    if (errno == ERANGE || end != s.c_str() + i)
        return false;
    out = val;
    return true;
}

bool SkipJsonValue(const std::string& s, size_t& i)
{
    SkipWs(s, i);
    if (i >= s.size())
        return false;
    if (s[i] == '"') {
        std::string ignored;
        return ParseJsonString(s, i, ignored);
    }
    if (s[i] == '{' || s[i] == '[') {
        int depth = 0;
        while (i < s.size()) {
            char c = s[i];
            if (c == '"') {
                std::string ignored;
                if (!ParseJsonString(s, i, ignored))
                    return false;
                continue;
            }
            if (c == '{' || c == '[')
                ++depth;
            else if (c == '}' || c == ']') {
                --depth;
                ++i;
                if (depth == 0)
                    return true;
                continue;
            }
            ++i;
        }
        return false;
    }
    size_t start = i;
    while (i < s.size() && s[i] != ',' && s[i] != '}' && s[i] != ']' && s[i] != ' ' && s[i] != '\t' && s[i] != '\r' && s[i] != '\n')
        ++i;
    return i > start;
}

Rgb FromHsl(double hue, double saturation, double lightness)
{
    double c = (1 - std::fabs(2 * lightness - 1)) * saturation;
    double x = c * (1 - std::fabs(std::fmod(hue / 60.0, 2.0) - 1));
    double m = lightness - c / 2, r = 0, g = 0, b = 0;
    int sector = (int)(hue / 60.0) % 6;
    switch (sector) {
    case 0: r = c; g = x; break;
    case 1: r = x; g = c; break;
    case 2: g = c; b = x; break;
    case 3: g = x; b = c; break;
    case 4: r = x; b = c; break;
    default: r = c; b = x; break;
    }
    return {(int)((r + m) * 255), (int)((g + m) * 255), (int)((b + m) * 255)};
}

double HueOf(const std::wstring& text)
{
    unsigned n = 0;
    for (wchar_t ch : text)
        n = n * 31 + ch;
    return n % 360;
}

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

std::wstring Time(int seconds)
{
    if (seconds <= 0)
        return L"";
    wchar_t buffer[16];
    swprintf(buffer, 16, L"%d:%02d", seconds / 60, seconds % 60);
    return buffer;
}

std::wstring FormatSeekTime(double seconds)
{
    if (!std::isfinite(seconds) || seconds < 0.0)
        seconds = 0.0;
    int total = (int)std::floor(seconds);
    int hours = total / 3600;
    int mins = (total % 3600) / 60;
    int secs = total % 60;
    wchar_t buffer[24];
    if (hours > 0)
        swprintf(buffer, 24, L"%d:%02d:%02d", hours, mins, secs);
    else
        swprintf(buffer, 24, L"%d:%02d", mins, secs);
    return buffer;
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

std::wstring FirstGenre(const std::wstring& genre)
{
    return genre.substr(0, genre.find(L';'));
}

std::wstring Pretty(const std::wstring& text)
{
    return text;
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

namespace {

bool ContainsTokenCI(const std::wstring& lowerHay, const wchar_t* needle)
{
    return lowerHay.find(needle) != std::wstring::npos;
}

bool EndsWithStr(const std::wstring& s, const wchar_t* suffix)
{
    size_t len = wcslen(suffix);
    return s.size() >= len && s.compare(s.size() - len, len, suffix) == 0;
}

std::vector<std::wstring> SplitGenresLower(const std::wstring& raw)
{
    std::vector<std::wstring> out;
    std::wstring cur;
    auto flush = [&]() {
        std::wstring t = TrimWideWs(Lower(cur));
        if (!t.empty() && std::find(out.begin(), out.end(), t) == out.end())
            out.push_back(std::move(t));
        cur.clear();
    };
    for (wchar_t c : raw) {
        if (c == L',' || c == L';' || c == L'/' || c == L'|')
            flush();
        else
            cur.push_back(c);
    }
    flush();
    return out;
}

struct MoodProfile {
    const wchar_t* label;
    const wchar_t* genres[22];
    const wchar_t* exclude[5];
};

const MoodProfile kMoodProfiles[] = {
    {L"calm",
     {L"ambient", L"acoustic", L"classical", L"jazz", L"lofi", L"lo-fi", L"chill", L"folk", L"piano", L"instrumental",
      L"soundtrack", L"new age", nullptr},
     {nullptr}},
    {L"energetic",
     {L"rock", L"metal", L"punk", L"edm", L"dance", L"electronic", L"house", L"techno", L"hip-hop", L"hip hop",
      L"rap", L"trance", L"j-rock", L"k-pop", L"anime", nullptr},
     {L"post-rock", L"soft rock", nullptr}},
    {L"focus",
     {L"ambient", L"instrumental", L"classical", L"lofi", L"lo-fi", L"electronic", L"post-rock", L"video game music",
      L"soundtrack", L"jazz fusion", nullptr},
     {nullptr}},
    {L"late night",
     {L"r&b", L"rnb", L"soul", L"synthwave", L"trip-hop", L"downtempo", L"jazz", L"city pop", L"jazz fusion",
      L"boogie", L"smooth jazz", L"neo soul", nullptr},
     {nullptr}},
    {L"romance",
     {L"romance", L"romantic", L"r&b", L"rnb", L"soul", L"neo-soul", L"neo soul", L"bossa nova", L"bolero",
      L"slow jam", L"quiet storm", L"smooth jazz", L"city pop", nullptr},
     {L"rap", L"hip hop", L"hip-hop", L"funk", nullptr}},
    {L"love songs",
     {L"love", L"love song", L"love songs", L"ballad", L"soft rock", L"r&b", L"rnb", L"soul", L"motown", L"doo-wop",
      L"adult contemporary", L"acoustic", L"city pop", L"j-pop", nullptr},
     {L"rap", L"hip hop", L"hip-hop", L"funk", nullptr}},
    {L"bedroom pop",
     {L"bedroom pop", L"dream pop", L"indie pop", L"lo-fi", L"lofi", L"chillwave", L"shoegaze", L"synth-pop",
      L"synth pop", L"indie", L"alternative", nullptr},
     {nullptr}},
    {L"heartbreak",
     {L"heartbreak", L"sad", L"emo", L"blues", L"ballad", L"slowcore", nullptr},
     {nullptr}},
    {L"chill pop",
     {L"chill pop", L"chill", L"soft pop", L"indie pop", L"synth-pop", L"synth pop", L"alt-pop", L"alt pop",
      L"electropop", L"pop", L"city pop", L"j-pop", L"k-pop", L"anime", L"asian music", nullptr},
     {L"dance pop", L"hyperpop", L"pop punk", L"power pop", nullptr}},
    {L"feel good",
     {L"feel good", L"funk", L"disco", L"nu-disco", L"nu disco", L"motown", L"reggae", L"ska", L"afrobeat",
      L"dance pop", L"indie pop", L"pop", L"soul", L"city pop", L"boogie", L"j-pop", L"k-pop", L"jazz fusion",
      nullptr},
     {nullptr}},
    {L"workout",
     {L"workout", L"gym", L"fitness", L"edm", L"dance", L"electronic", L"house", L"techno", L"trance", L"trap",
      L"dubstep", L"drum and bass", L"dnb", L"hip-hop", L"hip hop", L"rap", L"hard rock", L"metal", L"punk",
      L"j-rock", L"k-pop", nullptr},
     {L"post-rock", L"soft rock", nullptr}},
    {L"rainy day",
     {L"rainy", L"rainy day", L"ambient", L"acoustic", L"folk", L"indie folk", L"jazz", L"piano", L"chamber pop",
      L"singer-songwriter", L"trip-hop", L"downtempo", L"slowcore", L"city pop", nullptr},
     {nullptr}},
    {L"road trip",
     {L"road trip", L"classic rock", L"heartland rock", L"southern rock", L"folk rock", L"indie rock", L"alt-rock",
      L"alternative", L"americana", L"country rock", L"pop rock", L"synthwave", L"rock", L"city pop", L"jazz fusion",
      L"boogie", L"alternative rock", L"album rock", L"country", nullptr},
     {L"post-rock", L"death metal", L"black metal", nullptr}},
};

bool WordContained(const std::wstring& hay, const wchar_t* word)
{
    size_t wlen = wcslen(word);
    size_t pos = 0;
    auto isAlnumW = [](wchar_t c) { return iswalnum(c) != 0; };
    while ((pos = hay.find(word, pos)) != std::wstring::npos) {
        bool leftOk = (pos == 0 || !isAlnumW(hay[pos - 1]));
        bool rightOk = (pos + wlen >= hay.size() || !isAlnumW(hay[pos + wlen]));
        if (leftOk && rightOk)
            return true;
        pos += 1;
    }
    return false;
}

void CollectMoodsForGenre(const std::wstring& genreLower, std::set<int>& outMoods)
{
    if (genreLower.empty())
        return;
    for (int i = 0; i < (int)(sizeof(kMoodProfiles) / sizeof(kMoodProfiles[0])); ++i) {
        bool excluded = false;
        for (int e = 0; kMoodProfiles[i].exclude[e] != nullptr; ++e) {
            if (WordContained(genreLower, kMoodProfiles[i].exclude[e])) {
                excluded = true;
                break;
            }
        }
        if (excluded)
            continue;
        for (int g = 0; kMoodProfiles[i].genres[g] != nullptr; ++g) {
            if (WordContained(genreLower, kMoodProfiles[i].genres[g])) {
                outMoods.insert(i);
                break;
            }
        }
    }
}

bool IsWellPlayedPlaylist(const PlaylistItem& pl)
{
    std::wstring n = Lower(pl.name);
    std::wstring s = Lower(pl.subtitle);
    auto hasCue = [](const std::wstring& txt) {
        return ContainsTokenCI(txt, L"on repeat") || ContainsTokenCI(txt, L"most played") ||
               ContainsTokenCI(txt, L"heavy rotation") || ContainsTokenCI(txt, L"top songs") ||
               ContainsTokenCI(txt, L"favorites");
    };
    return hasCue(n) || hasCue(s);
}

}  // namespace

bool IsExcludedFromSmartShuffle(const TrackItem& track)
{
    static const wchar_t* kGameGenres[] = {
        L"areas & towns", L"dungeons", L"cutscenes", L"bosses", L"jingles & fanfares",
    };
    for (const std::wstring& g : SplitGenresLower(track.genre)) {
        for (const wchar_t* gg : kGameGenres) {
            if (g == gg)
                return true;
        }
    }
    size_t slash = track.path.find_last_of(L"\\/");
    if (slash != std::wstring::npos) {
        std::wstring dir = Lower(track.path.substr(0, slash));
        if (ContainsTokenCI(dir, L"ocarina of time") || ContainsTokenCI(dir, L"in-game sequences") ||
            ContainsTokenCI(dir, L"(game rips)") || ContainsTokenCI(dir, L"(game rip)") ||
            ContainsTokenCI(dir, L"(rips)") || ContainsTokenCI(dir, L"(rip)"))
            return true;
    }
    auto checkStemString = [](std::wstring s) {
        s = TrimWideWs(Lower(s));
        if (s.empty())
            return false;
        if (ContainsTokenCI(s, L"_model_"))
            return true;
        static const wchar_t* kStemSuffixes[] = {
            L"_(vocals)", L"_(instrumental)", L"_(no vocals)", L"(drums)", L"(bass)", L"(other)", L"(no vocals)",
        };
        for (const wchar_t* suf : kStemSuffixes) {
            if (EndsWithStr(s, suf))
                return true;
        }
        return false;
    };
    std::wstring fname = FileNameOf(track.path);
    size_t dot = fname.find_last_of(L'.');
    std::wstring stem = (dot != std::wstring::npos) ? fname.substr(0, dot) : fname;
    return checkStemString(stem) || checkStemString(track.title);
}

std::vector<TrackItem> ComputeSmartShufflePicks(const Library& library, const std::vector<std::wstring>& likes,
                                                const PlaylistItem& sourceList, int maxPicks)
{
    if (maxPicks <= 0 || sourceList.kind == L"dj")
        return {};

    std::set<std::wstring> inList;
    std::set<std::wstring> sourceArtists;
    std::set<std::wstring> sourceGenres;
    std::set<int> sourceMoods;

    auto absorbLabelMoods = [&](const std::wstring& txt) {
        std::wstring low = Lower(txt);
        for (int i = 0; i < (int)(sizeof(kMoodProfiles) / sizeof(kMoodProfiles[0])); ++i) {
            if (ContainsTokenCI(low, kMoodProfiles[i].label))
                sourceMoods.insert(i);
        }
        CollectMoodsForGenre(low, sourceMoods);
    };
    absorbLabelMoods(sourceList.subtitle);
    if (sourceList.kind != L"user")
        absorbLabelMoods(sourceList.name);

    for (const TrackItem& tr : sourceList.tracks) {
        if (!tr.path.empty())
            inList.insert(Lower(tr.path));
        std::wstring a = NormArtistKey(tr.artist);
        if (!a.empty())
            sourceArtists.insert(std::move(a));
        for (const std::wstring& g : SplitGenresLower(tr.genre)) {
            sourceGenres.insert(g);
            CollectMoodsForGenre(g, sourceMoods);
        }
    }

    std::set<std::wstring> likedSet;
    for (const std::wstring& lp : likes) {
        if (!lp.empty())
            likedSet.insert(Lower(lp));
    }

    std::set<std::wstring> wellPlayedSet;
    std::map<std::wstring, int> listAppearances;
    std::map<std::wstring, TrackItem> pool;

    auto collectFromPlaylist = [&](const PlaylistItem& pl) {
        bool wellPlayed = IsWellPlayedPlaylist(pl);
        for (const TrackItem& tr : pl.tracks) {
            if (tr.path.empty())
                continue;
            std::wstring key = Lower(tr.path);
            if (wellPlayed)
                wellPlayedSet.insert(key);
            if (pl.kind != L"library" && pl.kind != L"dj" && pl.kind != L"frequent")
                ++listAppearances[key];
            if (inList.count(key) || IsExcludedFromSmartShuffle(tr))
                continue;
            auto it = pool.find(key);
            if (it == pool.end()) {
                pool.emplace(key, tr);
            } else {
                if (it->second.genre.empty() && !tr.genre.empty())
                    it->second.genre = tr.genre;
                if (it->second.artist.empty() && !tr.artist.empty())
                    it->second.artist = tr.artist;
                if (it->second.art.empty() && !tr.art.empty())
                    it->second.art = tr.art;
            }
        }
    };

    for (const PlaylistItem& pl : library.lists) {
        if (pl.kind == L"library")
            collectFromPlaylist(pl);
    }
    for (const PlaylistItem& pl : library.lists) {
        if (pl.kind != L"library" && pl.kind != L"dj" && pl.kind != L"frequent")
            collectFromPlaylist(pl);
    }

    struct ScoredCandidate {
        TrackItem track;
        std::wstring artistKey;
        double score = 0.0;
    };
    std::vector<ScoredCandidate> scored;
    scored.reserve(pool.size());

    for (const auto& kv : pool) {
        const std::wstring& key = kv.first;
        const TrackItem& tr = kv.second;
        std::wstring aKey = NormArtistKey(tr.artist);
        bool artistMatch = !aKey.empty() && sourceArtists.count(aKey) > 0;

        std::set<int> trackMoods;
        int genreOverlap = 0;
        for (const std::wstring& g : SplitGenresLower(tr.genre)) {
            if (sourceGenres.count(g) > 0)
                ++genreOverlap;
            CollectMoodsForGenre(g, trackMoods);
        }
        bool moodMatch = false;
        for (int m : trackMoods) {
            if (sourceMoods.count(m) > 0) {
                moodMatch = true;
                break;
            }
        }
        if (!artistMatch && genreOverlap == 0 && !moodMatch)
            continue;

        bool liked = likedSet.count(key) > 0;
        bool wellPlayed = wellPlayedSet.count(key) > 0;
        int apps = listAppearances.count(key) ? listAppearances[key] : 0;

        double sc = (liked ? 100.0 : 0.0) + (wellPlayed ? 40.0 : 0.0) + (artistMatch ? 12.0 : 0.0) +
                    genreOverlap * 8.0 + (moodMatch ? 4.0 : 0.0) + std::min(5, apps) * 0.5;
        scored.push_back({tr, std::move(aKey), sc});
    }

    std::sort(scored.begin(), scored.end(), [](const ScoredCandidate& a, const ScoredCandidate& b) {
        if (a.score != b.score)
            return a.score > b.score;
        std::wstring aa = Lower(a.track.artist);
        std::wstring ba = Lower(b.track.artist);
        if (aa != ba)
            return aa < ba;
        return Lower(a.track.title) < Lower(b.track.title);
    });

    std::vector<TrackItem> out;
    std::vector<bool> used(scored.size(), false);
    std::vector<std::wstring> recentArtists;
    const size_t kArtistWindow = 3;

    while ((int)out.size() < maxPicks && out.size() < scored.size()) {
        int chosen = -1;
        for (size_t i = 0; i < scored.size(); ++i) {
            if (used[i])
                continue;
            const std::wstring& ak = scored[i].artistKey;
            bool recent = !ak.empty() && std::find(recentArtists.begin(), recentArtists.end(), ak) != recentArtists.end();
            if (!recent) {
                chosen = (int)i;
                break;
            }
        }
        if (chosen < 0) {
            for (size_t i = 0; i < scored.size(); ++i) {
                if (!used[i]) {
                    chosen = (int)i;
                    break;
                }
            }
        }
        if (chosen < 0)
            break;
        used[chosen] = true;
        if (!scored[chosen].artistKey.empty()) {
            recentArtists.push_back(scored[chosen].artistKey);
            if (recentArtists.size() > kArtistWindow)
                recentArtists.erase(recentArtists.begin());
        }
        out.push_back(std::move(scored[chosen].track));
    }
    return out;
}

struct EqualizerPresetGains {
    const wchar_t* name;
    std::array<float, 10> bands;
};
const EqualizerPresetGains kEqualizerPresets[] = {
    {L"Flat", {0, 0, 0, 0, 0, 0, 0, 0, 0, 0}},        {L"Bass", {6, 5, 4, 2, 0, 0, 0, 0, 0, 0}},
    {L"Treble", {0, 0, 0, 0, 0, 0, 2, 4, 5, 6}},      {L"Rock", {4, 3, 2, 0, -1, -1, 0, 2, 3, 4}},
    {L"Pop", {-1, 0, 1, 2, 3, 3, 2, 1, 0, -1}},       {L"Vocal", {-3, -2, -1, 1, 3, 4, 3, 2, 0, -1}},
    {L"Electronic", {4, 4, 2, 0, -1, 1, 0, 1, 3, 4}},
};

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

std::wstring VoiceServerCommand(const std::wstring& engineDir, bool (*exists)(const std::wstring&))
{
    if (engineDir.empty())
        return L"";
    // VoxCPM2 first (the radio-host voice), then Chatterbox-Turbo, then Sesame: the first one installed.
    static const wchar_t* const voices[][2] = {
        {L".venv-voxcpm", L"voxcpm_server.py"}, {L".venv-cb", L"turbo_server.py"}, {L".venv-csm", L"sesame_server.py"}};
    for (const auto& voice : voices)
    {
        std::wstring python = engineDir + L"\\..\\tts-local\\" + voice[0] + L"\\Scripts\\python.exe";
        std::wstring script = engineDir + L"\\" + voice[1];
        if (exists(python) && exists(script))
            return L"\"" + python + L"\" \"" + script + L"\"";
    }
    return L"";
}

std::wstring FindNextTrackPath(const std::vector<std::wstring>& tracks, int currentIndex, const std::wstring& currentPath, bool repeat)
{
    if (tracks.empty())
        return {};
    if (currentIndex >= 0 && currentIndex < (int)tracks.size() &&
        (currentPath.empty() || EqualsIgnoreCase(tracks[currentIndex], currentPath))) {
        if (currentIndex + 1 < (int)tracks.size())
            return tracks[currentIndex + 1];
        if (repeat)
            return tracks[0];
        return {};
    }
    if (!currentPath.empty()) {
        for (size_t i = 0; i < tracks.size(); ++i) {
            if (EqualsIgnoreCase(tracks[i], currentPath)) {
                if (i + 1 < tracks.size())
                    return tracks[i + 1];
                if (repeat)
                    return tracks[0];
                return {};
            }
        }
    }
    return {};
}

void DjPrepTracker::OnTrackStart(const std::wstring& path)
{
    path_ = path;
    triggered_ = false;
}

void DjPrepTracker::Reset()
{
    path_.clear();
    triggered_ = false;
}

bool DjPrepTracker::ShouldPrepare(double position, double duration)
{
    if (triggered_ || path_.empty())
        return false;
    if (!std::isfinite(position) || !std::isfinite(duration) || duration <= 0.0 || position < 0.0)
        return false;
    if (duration - position <= kLeadSeconds) {
        triggered_ = true;
        return true;
    }
    return false;
}

DjBreakMachine::Effects DjBreakMachine::BeginBreak(bool hasWav)
{
    Effects e = Cancel(false);
    // Like radio: the music keeps playing, ducked under the DJ, and comes back up when the DJ is done.
    mode_ = hasWav ? Mode::Wav : Mode::Sapi;
    e.startWav = hasWav;
    e.startSapi = !hasWav;
    if (hasWav) {
        e.duck = true;
        ducked_ = true;
    }
    return e;
}

DjBreakMachine::Effects DjBreakMachine::OnWavResult(bool started)
{
    Effects e;
    if (mode_ != Mode::Wav || started)
        return e;
    mode_ = Mode::Sapi;
    e.startSapi = true;
    return e;
}

DjBreakMachine::Effects DjBreakMachine::OnSapiResult(bool started)
{
    Effects e;
    if (mode_ != Mode::Sapi)
        return e;
    if (started) {
        e.duck = !ducked_;
        ducked_ = true;
    } else {
        mode_ = Mode::Caption;
        e.unduck = ducked_;
        ducked_ = false;
    }
    return e;
}

DjBreakMachine::Effects DjBreakMachine::Poll(bool wavDone, bool sapiDone, double captionAge, double fallbackDuration)
{
    Effects e;
    if ((mode_ == Mode::Wav && wavDone) || (mode_ == Mode::Sapi && sapiDone)) {
        e.stopWav = (mode_ == Mode::Wav);
        e.unduck = ducked_;
        ducked_ = false;
        mode_ = Mode::Idle;
    } else if (mode_ == Mode::Caption && captionAge >= fallbackDuration) {
        mode_ = Mode::Idle;
    }
    return e;
}

DjBreakMachine::Effects DjBreakMachine::Cancel(bool allowResume)
{
    (void)allowResume;
    Effects e;
    e.stopWav = (mode_ == Mode::Wav);
    e.stopSapi = (mode_ == Mode::Sapi);
    e.unduck = ducked_;
    ducked_ = false;
    mode_ = Mode::Idle;
    return e;
}

bool FindReadyIntro(const std::string& tsv, const std::wstring& path, DjLine& out)
{
    size_t start = 0;
    while (start < tsv.size()) {
        size_t end = tsv.find('\n', start);
        if (end == std::string::npos)
            end = tsv.size();
        std::string row = tsv.substr(start, end - start);
        start = end + 1;
        if (!row.empty() && row.back() == '\r')
            row.pop_back();
        size_t a = row.find('\t');
        size_t b = a == std::string::npos ? std::string::npos : row.find('\t', a + 1);
        if (b == std::string::npos)
            continue;
        std::wstring rowPath = FromUtf8(row.substr(0, a));
        if (!EqualsPathIgnoreCase(rowPath, path))
            continue;
        out = DjLine{};
        out.path = rowPath;
        out.audio = FromUtf8(row.substr(a + 1, b - a - 1));
        out.text = FromUtf8(row.substr(b + 1));
        return !out.audio.empty() && !out.text.empty();
    }
    return false;
}

float FadeVolume(float from, float to, double elapsed, double duration)
{
    if (duration <= 0.0 || elapsed >= duration)
        return to;
    if (elapsed <= 0.0)
        return from;
    double t = elapsed / duration;
    double eased = 1.0 - (1.0 - t) * (1.0 - t) * (1.0 - t);
    return (float)(from + (to - from) * eased);
}

DjIntroMachine::Effects DjIntroMachine::Begin(bool hasTrack)
{
    Effects e = Cancel();
    if (!hasTrack)
        return e;
    state_ = State::Waiting;
    e.startDj = true;
    return e;
}

DjIntroMachine::Effects DjIntroMachine::OnLaunchResult(bool launched)
{
    Effects e;
    if (state_ != State::Waiting || launched)
        return e;
    state_ = State::Idle;
    e.startPlayback = true;
    return e;
}

DjIntroMachine::Effects DjIntroMachine::OnLineReady(bool hasWav)
{
    Effects e;
    if (state_ != State::Waiting)
        return e;
    if (hasWav) {
        state_ = State::Wav;
        e.startWav = true;
    } else {
        state_ = State::Sapi;
        e.startSapi = true;
    }
    return e;
}

DjIntroMachine::Effects DjIntroMachine::OnWavResult(bool started)
{
    Effects e;
    if (state_ != State::Wav || started)
        return e;
    e.stopWav = true;
    state_ = State::Sapi;
    e.startSapi = true;
    return e;
}

DjIntroMachine::Effects DjIntroMachine::OnSapiResult(bool started)
{
    Effects e;
    if (state_ != State::Sapi)
        return e;
    if (!started) {
        state_ = State::Idle;
        e.startPlayback = true;
    }
    return e;
}

DjIntroMachine::Effects DjIntroMachine::PollWait(double waitElapsed, bool processDone)
{
    Effects e;
    if (state_ != State::Waiting)
        return e;
    if (processDone || waitElapsed >= kWaitTimeoutSeconds) {
        state_ = State::Idle;
        e.startPlayback = true;
    }
    return e;
}

DjIntroMachine::Effects DjIntroMachine::PollSpeech(bool wavDone, bool sapiDone, double speechElapsed)
{
    Effects e;
    bool timedOut = speechElapsed >= kSpeechTimeoutSeconds;
    if (state_ == State::Wav && (wavDone || timedOut)) {
        e.stopWav = true;
        e.startPlayback = true;
        state_ = State::Idle;
    } else if (state_ == State::Sapi && (sapiDone || timedOut)) {
        e.stopSapi = true;
        e.startPlayback = true;
        state_ = State::Idle;
    }
    return e;
}

DjIntroMachine::Effects DjIntroMachine::Cancel()
{
    Effects e;
    if (state_ == State::Wav)
        e.stopWav = true;
    else if (state_ == State::Sapi)
        e.stopSapi = true;
    state_ = State::Idle;
    return e;
}

bool ParseWavBytes(const std::string& bytes, WavData& out)
{
    out = {};
    if (bytes.size() < 12 || memcmp(bytes.data(), "RIFF", 4) != 0 || memcmp(bytes.data() + 8, "WAVE", 4) != 0)
        return false;
    auto u16 = [&](size_t off) -> WORD {
        return (WORD)((unsigned char)bytes[off] | ((unsigned char)bytes[off + 1] << 8));
    };
    auto u32 = [&](size_t off) -> DWORD {
        return (DWORD)((unsigned char)bytes[off] | ((unsigned char)bytes[off + 1] << 8) |
                       ((unsigned char)bytes[off + 2] << 16) | ((unsigned char)bytes[off + 3] << 24));
    };
    bool hasFmt = false, hasData = false;
    size_t pos = 12;
    while (pos + 8 <= bytes.size()) {
        DWORD sz = u32(pos + 4);
        size_t payload = pos + 8;
        if (sz > bytes.size() - payload)
            break;
        if (memcmp(bytes.data() + pos, "fmt ", 4) == 0 && sz >= 16) {
            WORD tag = u16(payload);
            if (tag != 1)
                return false;
            out.channels = u16(payload + 2);
            out.sampleRate = u32(payload + 4);
            out.avgBytesPerSec = u32(payload + 8);
            out.blockAlign = u16(payload + 12);
            out.bitsPerSample = u16(payload + 14);
            hasFmt = out.channels > 0 && out.sampleRate > 0 && out.blockAlign > 0 &&
                     (out.bitsPerSample == 8 || out.bitsPerSample == 16 || out.bitsPerSample == 24 || out.bitsPerSample == 32);
        } else if (memcmp(bytes.data() + pos, "data", 4) == 0 && sz > 0) {
            out.pcm.assign(bytes.begin() + payload, bytes.begin() + payload + sz);
            hasData = true;
        }
        pos = payload + sz + (sz & 1);
    }
    if (!hasFmt || !hasData || out.pcm.size() < out.blockAlign) {
        out = {};
        return false;
    }
    return true;
}

double DjWavLevel(const WavData& wav, size_t bytePos)
{
    if (wav.bitsPerSample != 16 || wav.pcm.size() < 2)
        return 0.0;
    size_t windowBytes = std::min<size_t>(wav.pcm.size(), 960);
    size_t end = std::min(wav.pcm.size(), std::max(bytePos, windowBytes)) & ~size_t(1);
    size_t start = (end > windowBytes ? end - windowBytes : 0) & ~size_t(1);
    if (end <= start)
        return 0.0;
    double sumSq = 0.0;
    size_t count = (end - start) / 2;
    for (size_t i = start; i + 1 < end; i += 2) {
        short sample = (short)((unsigned char)wav.pcm[i] | ((unsigned char)wav.pcm[i + 1] << 8));
        double norm = sample / 32768.0;
        sumSq += norm * norm;
    }
    double rms = std::sqrt(sumSq / (double)count);
    return std::max(0.0, std::min(1.0, rms * 3.5));
}

bool DjReadyNow(bool voiceExpected, bool markerExists, double secondsSinceOpen)
{
    return !voiceExpected || markerExists || secondsSinceOpen > 150.0;
}

long long DjSeenIdOnStart(bool haveLine, const DjLine& line, const std::wstring& firstSongPath, bool audioExists, long long spokenId, bool* ready)
{
    bool isReady = haveLine && line.id > 0 && line.id > spokenId && !line.audio.empty() && audioExists && EqualsPathIgnoreCase(line.path, firstSongPath);
    if (ready)
        *ready = isReady;
    if (!haveLine)
        return 0;
    return isReady ? line.id - 1 : line.id;
}

bool ParseListeningStats(const std::string& tsv, ListeningStats& out)
{
    std::istringstream lines(tsv);
    std::string line, kind;
    if (!std::getline(lines, line))
        return false;
    ListeningStats data;
    std::istringstream summary(line);
    summary.imbue(std::locale::classic());
    if (!(summary >> kind >> data.allPlays >> data.minutes >> data.plays >> data.skips >> data.songs) ||
        kind != "summary" || summary >> kind || data.allPlays < data.plays || data.plays < 0 ||
        data.skips < 0 || data.songs < 0 || !std::isfinite(data.minutes) || data.minutes < 0)
        return false;
    while (std::getline(lines, line)) {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        std::istringstream row(line);
        long long plays;
        if (!std::getline(row, kind, '\t') || !(row >> plays) || plays <= 0 || row.get() != '\t' ||
            !std::getline(row, line) || line.empty())
            return false;
        auto name = FromUtf8(line);
        if (name.empty())
            return false;
        if (kind == "artist")
            data.rankings[0].push_back({std::move(name), plays});
        else if (kind == "song")
            data.rankings[1].push_back({std::move(name), plays});
        else if (kind == "genre")
            data.rankings[2].push_back({std::move(name), plays});
        else
            return false;
    }
    data.step = ListeningStats::Ready;
    out = std::move(data);
    return true;
}

bool ParseDjLine(const std::string& json, long long lastId, DjLine& out)
{
    size_t i = 0;
    SkipWs(json, i);
    if (i >= json.size() || json[i] != '{')
        return false;
    ++i;
    bool hasId = false, hasText = false;
    long long parsedId = 0;
    std::string parsedTextUtf8, parsedPathUtf8, parsedAudioUtf8;
    for (;;) {
        SkipWs(json, i);
        if (i >= json.size())
            return false;
        if (json[i] == '}') {
            ++i;
            break;
        }
        std::string key;
        if (!ParseJsonString(json, i, key))
            return false;
        SkipWs(json, i);
        if (i >= json.size() || json[i] != ':')
            return false;
        ++i;
        SkipWs(json, i);
        if (key == "id") {
            if (!ParseJsonInt(json, i, parsedId))
                return false;
            hasId = true;
        } else if (key == "text") {
            if (!ParseJsonString(json, i, parsedTextUtf8))
                return false;
            hasText = true;
        } else if (key == "path" && i < json.size() && json[i] == '"') {
            if (!ParseJsonString(json, i, parsedPathUtf8))
                return false;
        } else if (key == "audio" && i < json.size() && json[i] == '"') {
            if (!ParseJsonString(json, i, parsedAudioUtf8))
                return false;
        } else {
            if (!SkipJsonValue(json, i))
                return false;
        }
        SkipWs(json, i);
        if (i < json.size() && json[i] == ',') {
            ++i;
            continue;
        }
        if (i < json.size() && json[i] == '}') {
            ++i;
            break;
        }
        return false;
    }
    if (!hasId || !hasText || parsedId <= lastId)
        return false;
    std::wstring text = FromUtf8(parsedTextUtf8);
    if (text.empty())
        return false;
    out.id = parsedId;
    out.text = std::move(text);
    out.path = FromUtf8(parsedPathUtf8);
    out.audio = FromUtf8(parsedAudioUtf8);
    return true;
}

static void AppendQuotedArg(std::wstring& cmd, const std::wstring& arg)
{
    cmd.push_back(L'"');
    int backslashes = 0;
    for (wchar_t c : arg) {
        if (c == L'\\') {
            ++backslashes;
        } else if (c == L'"') {
            cmd.append((size_t)(backslashes * 2 + 1), L'\\');
            cmd.push_back(L'"');
            backslashes = 0;
        } else {
            cmd.append((size_t)backslashes, L'\\');
            backslashes = 0;
            cmd.push_back(c);
        }
    }
    cmd.append((size_t)(backslashes * 2), L'\\');
    cmd.push_back(L'"');
}

std::wstring BuildDjCommand(const std::wstring& songPath, const std::wstring& prevPath)
{
    if (songPath.empty())
        return {};
    std::wstring cmd = L"python dj.py ";
    AppendQuotedArg(cmd, songPath);
    if (!prevPath.empty()) {
        cmd += L" --prev ";
        AppendQuotedArg(cmd, prevPath);
    }
    return cmd;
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

size_t DjRevealCount(const std::wstring& caption, double captionAge)
{
    if (caption.empty() || std::isnan(captionAge) || captionAge <= 0.0)
        return 0;
    if (!std::isfinite(captionAge))
        return caption.size();
    double raw = captionAge * kDjCharsPerSec;
    if (raw >= (double)caption.size())
        return caption.size();
    size_t n = (size_t)std::floor(raw);
    if (n > caption.size())
        n = caption.size();
    if (n > 0 && n < caption.size() && caption[n - 1] >= 0xD800 && caption[n - 1] <= 0xDBFF)
        ++n;
    return n;
}

double DjSynthesizeLevel(double clock)
{
    if (!std::isfinite(clock))
        return 0.0;
    double v = 0.45 + 0.25 * std::sin(clock * 7.3) + 0.18 * std::sin(clock * 13.7 + 1.1) + 0.12 * std::sin(clock * 21.1 + 2.4);
    return std::max(0.0, std::min(1.0, v));
}

bool VolumeDuck::Begin(float current, float* outDucked)
{
    if (active_)
        return false;
    active_ = true;
    saved_ = current;
    if (outDucked)
        *outDucked = std::max(0.0f, std::min(1.0f, current * kDuckLevel));
    return true;
}

bool VolumeDuck::Update(float target, float* outDucked)
{
    if (!active_)
        return false;
    float clamped = std::max(0.0f, std::min(1.0f, target));
    saved_ = clamped;
    if (outDucked)
        *outDucked = std::max(0.0f, std::min(1.0f, clamped * kDuckLevel));
    return true;
}

bool VolumeDuck::End(float* outRestore)
{
    if (!active_)
        return false;
    active_ = false;
    if (outRestore)
        *outRestore = saved_;
    return true;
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

void View::SetQuery(const std::wstring& query)
{
    if (query_ != query)
        ClearSelection();
    CloseMenu();
    CloseSleepMenu();
    query_ = query;
    scroll_ = 0;
    if (!query_.empty() && page_ == Page::Visualizer && settings_.visualizer) {
        side_view_ = SideView::Search;
        side_scroll_ = 0;
    } else if (!query_.empty() && page_ != Page::Search)
        Go(Page::Search, -1);
}

void View::SetLibrary(Library next)
{
    // The number of mixes changes from day to day: every remembered list is found again by kind and name
    std::vector<int> moved(library.lists.size(), -1);
    std::vector<bool> taken(next.lists.size());
    for (size_t i = 0; i < moved.size(); ++i)
        for (size_t j = 0; j < taken.size(); ++j)
            if (!taken[j] && next.lists[j].kind == library.lists[i].kind && next.lists[j].name == library.lists[i].name) {
                moved[i] = (int)j;
                taken[j] = true;
                break;
            }
    library = std::move(next);
    ++library_version_;
    smart_version_ = 0;
    CloseMenu();
    MoveLists(moved);
    if (now_.shuffleMode == ShuffleMode::Smart && !dj_.enabled) {
        int target = smart_list_index_ >= 0 ? smart_list_index_ : playing_list_index_;
        if (target >= 0 && target < (int)library.lists.size())
            RefreshSmartPicks(target);
        else
            ClearSmartPicks();
    }
}

void View::SetPlayingListIndex(int listIndex)
{
    playing_list_index_ = listIndex;
    if (now_.shuffleMode == ShuffleMode::Smart && !dj_.enabled) {
        int target = listIndex >= 0 ? listIndex : smart_list_index_;
        if (target >= 0 && target < (int)library.lists.size())
            RefreshSmartPicks(target);
    }
}

void View::RefreshSmartPicks(int listIndex)
{
    if (listIndex < 0 || listIndex >= (int)library.lists.size() || library.lists[listIndex].kind == L"dj") {
        ClearSmartPicks();
        return;
    }
    const PlaylistItem& src = library.lists[listIndex];
    int count = std::max(3, std::min(30, (int)(src.tracks.size() / 3 + 2)));
    smart_picks_ = ComputeSmartShufflePicks(library, likes_, src, count);
    smart_list_index_ = listIndex;
    smart_version_ = library_version_;
}

const std::vector<TrackItem>& View::PlaylistSuggestions(int listIndex)
{
    const int kCount = 10;
    if (listIndex < 0 || listIndex >= (int)library.lists.size() || library.lists[listIndex].kind != L"user") {
        suggestions_.clear();
        return suggestions_;
    }
    if (suggest_list_ != listIndex) {
        suggest_list_ = listIndex;
        suggest_page_ = 0;
        suggest_version_ = 0;
    }
    if (suggest_version_ == library_version_)
        return suggestions_;
    const PlaylistItem& list = library.lists[listIndex];
    // Smart Shuffle's fitting songs, best first; Refresh steps through them 10 at a time, then starts over
    const size_t wanted = kCount * (suggest_page_ + 1);
    std::vector<TrackItem> fitting = ComputeSmartShufflePicks(library, likes_, list, (int)wanted);
    // A short or empty list has few fitting songs: fill up from the whole library, liked songs first
    if (fitting.size() < wanted) {
        std::set<std::wstring> taken;
        for (const TrackItem& tr : list.tracks)
            taken.insert(Lower(tr.path));
        for (const TrackItem& tr : fitting)
            taken.insert(Lower(tr.path));
        int libIdx = LibraryListIndex();
        std::vector<const TrackItem*> liked, rest;
        if (libIdx >= 0) {
            std::set<std::wstring> likedSet;
            for (const std::wstring& lp : likes_)
                likedSet.insert(Lower(lp));
            for (const TrackItem& tr : library.lists[libIdx].tracks) {
                std::wstring key = Lower(tr.path);
                if (tr.path.empty() || taken.count(key) || IsExcludedFromSmartShuffle(tr))
                    continue;
                (likedSet.count(key) ? liked : rest).push_back(&tr);
            }
        }
        std::mt19937 rng((unsigned)std::hash<std::wstring>{}(list.name));
        std::shuffle(rest.begin(), rest.end(), rng);
        liked.insert(liked.end(), rest.begin(), rest.end());
        for (size_t i = 0; i < liked.size() && fitting.size() < wanted; ++i)
            fitting.push_back(*liked[i]);
    }
    if (fitting.size() <= wanted - kCount)
        suggest_page_ = 0;
    size_t first = kCount * suggest_page_;
    suggestions_.assign(fitting.begin() + first, fitting.begin() + std::min(fitting.size(), first + kCount));
    suggest_version_ = library_version_;
    return suggestions_;
}

void View::DeletePlaylist(int listIndex)
{
    if (listIndex < 0 || listIndex >= (int)library.lists.size() || library.lists[listIndex].kind != L"user")
        return;
    CloseMenu();
    std::vector<int> moved(library.lists.size());
    for (int i = 0; i < (int)moved.size(); ++i)
        moved[i] = i == listIndex ? -1 : i - (i > listIndex);
    library.lists.erase(library.lists.begin() + listIndex);
    ++library_version_;
    MoveLists(moved);
}

// moved[old position] is the list's new position, -1 when it is gone
void View::MoveLists(const std::vector<int>& moved)
{
    auto move = [&](int& i) {
        if (i >= 0)
            i = i < (int)moved.size() ? moved[i] : -1;
    };
    bool renaming = renaming_list_ >= 0;
    for (int* i : {&active_user_list_, &selected_list_, &anim_list_, &smart_list_index_, &playing_list_index_,
                   &row_drag_list_, &suggest_list_, &renaming_list_})
        move(*i);
    if (renaming && renaming_list_ < 0)
        CancelRename();
    for (std::vector<NavState>* stack : {&back_, &forward_}) {
        for (NavState& n : *stack)
            if (n.page == Page::Playlist)
                move(n.list);
        stack->erase(std::remove_if(stack->begin(), stack->end(),
                                    [](const NavState& n) { return n.page == Page::Playlist && n.list == -1; }),
                     stack->end());
    }
    bool wasOpen = page_ == Page::Playlist && list_ >= 0;
    move(list_);
    if (wasOpen && list_ < 0) {
        page_ = Page::Home;
        scroll_ = 0;
    }
    ClearBrowseTileCache();
}

void View::ClearSmartPicks()
{
    smart_picks_.clear();
    smart_list_index_ = -1;
    smart_version_ = 0;
}

std::vector<QueueItem> View::PlaylistDisplayTracks(int listIndex) const
{
    PlaylistItem scratch;
    const PlaylistItem* pl = ResolvePlaylist(listIndex, &scratch);
    if (!pl)
        return {};
    std::vector<QueueItem> out;
    bool useSmart = (now_.shuffleMode == ShuffleMode::Smart && !dj_.enabled && listIndex >= 0 &&
                     listIndex < (int)library.lists.size() && pl->kind != L"dj");
    std::vector<TrackItem> picks;
    if (useSmart) {
        if (smart_list_index_ == listIndex && smart_version_ == library_version_)
            picks = smart_picks_;
        else
            picks = ComputeSmartShufflePicks(library, likes_, *pl,
                                             std::max(3, std::min(30, (int)(pl->tracks.size() / 3 + 2))));
    }
    out.reserve(pl->tracks.size() + picks.size());
    size_t pickIdx = 0;
    const size_t kEvery = 3;
    for (size_t i = 0; i < pl->tracks.size(); ++i) {
        out.push_back({pl->tracks[i], false});
        if (useSmart && pickIdx < picks.size() && ((i + 1) % kEvery == 0))
            out.push_back({picks[pickIdx++], true});
    }
    if (useSmart && pl->tracks.size() < kEvery) {
        while (pickIdx < picks.size() && pickIdx < 3)
            out.push_back({picks[pickIdx++], true});
    }
    return out;
}

void View::ClearBrowseTileCache()
{
    if (art_)
        art_->browseTiles.clear();
}

int View::FindLikeIndex(const std::wstring& path) const
{
    if (path.empty())
        return -1;
    for (int i = 0; i < (int)likes_.size(); ++i)
        if (likes_[i] == path)
            return i;
    for (int i = 0; i < (int)likes_.size(); ++i)
        if (EqualsPathIgnoreCase(likes_[i], path))
            return i;
    return -1;
}

void View::SetLikes(std::vector<std::wstring> likes)
{
    likes_.clear();
    for (auto& path : likes) {
        if (!path.empty() && FindLikeIndex(path) < 0)
            likes_.push_back(std::move(path));
    }
    smart_version_ = 0;
    if (now_.shuffleMode == ShuffleMode::Smart && !dj_.enabled && smart_list_index_ >= 0 &&
        smart_list_index_ < (int)library.lists.size()) {
        RefreshSmartPicks(smart_list_index_);
    }
}

void View::ToggleLikePath(const std::wstring& path, int list, int track, Action* action)
{
    if (path.empty())
        return;
    int idx = FindLikeIndex(path);
    if (idx < 0) {
        likes_.push_back(path);
        *action = {Action::LikeTrack, list, track, -1, path};
    } else {
        likes_.erase(likes_.begin() + idx);
        if (page_ == Page::Liked && selected_list_ == kLikedList) {
            if (EqualsPathIgnoreCase(selected_path_, path))
                ClearSelection();
            else if (selected_track_ > idx)
                --selected_track_;
        }
        *action = {Action::UnlikeTrack, list, track, -1, path};
    }
    smart_version_ = 0;
    if (now_.shuffleMode == ShuffleMode::Smart && !dj_.enabled && smart_list_index_ >= 0 &&
        smart_list_index_ < (int)library.lists.size()) {
        RefreshSmartPicks(smart_list_index_);
    }
}

bool View::ToggleBarLike(Action* action)
{
    if (now_.path.empty())
        return false;
    ToggleLikePath(now_.path, -1, -1, action);
    return true;
}

void View::InvalidateArt(const std::wstring& path)
{
    if (!art_ || path.empty())
        return;
    art_->images.erase(path);
    std::wstring prefix = path + L"|";
    for (auto it = art_->scaled.lower_bound(prefix); it != art_->scaled.end() && it->first.compare(0, prefix.size(), prefix) == 0;)
        it = art_->scaled.erase(it);
    art_->browseTiles.clear();
}

void View::SetProfileImage(const std::wstring& path)
{
    InvalidateArt(profile_image_);
    InvalidateArt(path);
    profile_image_ = path;
}

void View::SetUserName(const std::wstring& name)
{
    user_name_ = name;
}

std::wstring View::DefaultAvatarLetter() const
{
    for (wchar_t ch : user_name_) {
        if (!iswspace(ch))
            return std::wstring(1, (wchar_t)towupper(ch));
    }
    return L"U";
}

bool View::IsLiked(const std::wstring& path) const
{
    return FindLikeIndex(path) >= 0;
}

namespace {

std::wstring FormatSongCount(size_t n)
{
    return n == 1 ? L"1 song" : std::to_wstring(n) + L" songs";
}

std::wstring ListSaveKey(const PlaylistItem& list)
{
    return Lower(list.kind + L":" + list.name);
}

bool PreferArtistName(const std::wstring& candidate, const std::wstring& name)
{
    const auto rank = [](const std::wstring& text) {
        return std::make_pair(text.find_first_of(L"([") != std::wstring::npos, text.size());
    };
    return rank(candidate) < rank(name);
}

bool ContainsFolded(const std::wstring& haystack, const std::wstring& needle)
{
    if (needle.empty())
        return true;
    return Lower(haystack).find(Lower(needle)) != std::wstring::npos;
}

template <class Fn>
void ForEachLibraryTrack(const Library& lib, Fn&& fn)
{
    std::set<std::wstring> seen;
    auto scan = [&](const PlaylistItem& pl) {
        for (const TrackItem& tr : pl.tracks) {
            std::wstring key = Lower(tr.path);
            if (!key.empty() && !seen.insert(key).second)
                continue;
            fn(tr);
        }
    };
    for (const PlaylistItem& pl : lib.lists)
        if (pl.kind == L"library")
            scan(pl);
    for (const PlaylistItem& pl : lib.lists)
        if (pl.kind == L"user")
            scan(pl);
    for (const PlaylistItem& pl : lib.lists)
        if (pl.kind != L"library" && pl.kind != L"user" && pl.kind != L"browse" && pl.kind != L"dj" && pl.kind != L"frequent")
            scan(pl);
    for (const PlaylistItem& pl : lib.lists)
        if (pl.kind == L"browse")
            scan(pl);
}

}  // namespace

PlaylistItem View::BuildLikedPlaylist() const
{
    PlaylistItem out{L"Liked Songs", L"liked", {}};
    int libIdx = LibraryListIndex();
    auto findTrack = [&](const std::wstring& path, TrackItem& found) -> bool {
        auto scanList = [&](const PlaylistItem& list, bool exact) -> bool {
            for (const TrackItem& tr : list.tracks) {
                if (exact ? (tr.path == path) : EqualsPathIgnoreCase(tr.path, path)) {
                    found = tr;
                    return true;
                }
            }
            return false;
        };
        for (int pass = 0; pass < 2; ++pass) {
            bool exact = (pass == 0);
            if (libIdx >= 0 && scanList(library.lists[libIdx], exact))
                return true;
            for (int i = 0; i < (int)library.lists.size(); ++i) {
                if (i == libIdx || library.lists[i].kind == L"browse")
                    continue;
                if (scanList(library.lists[i], exact))
                    return true;
            }
            for (const PlaylistItem& list : library.lists) {
                if (list.kind == L"browse" && scanList(list, exact))
                    return true;
            }
        }
        return false;
    };
    for (const std::wstring& path : likes_) {
        TrackItem tr;
        if (!findTrack(path, tr)) {
            tr.path = path;
            size_t slash = path.find_last_of(L"\\/");
            tr.title = slash == std::wstring::npos ? path : path.substr(slash + 1);
        }
        out.tracks.push_back(std::move(tr));
    }
    return out;
}

void View::SetArtistMerges(std::map<std::wstring, std::wstring> merges)
{
    if (artist_merges_ != merges) {
        artist_merges_ = std::move(merges);
        library_entries_valid_ = false;
    }
}

std::wstring View::ArtistKey(const std::wstring& artist) const
{
    std::wstring key = NormArtistKey(artist);
    const auto merge = artist_merges_.find(key);
    return merge == artist_merges_.end() ? key : merge->second;
}

PlaylistItem View::BuildArtistPlaylist(const std::wstring& artist) const
{
    const std::wstring key = ArtistKey(artist);
    PlaylistItem out{TrimWideWs(artist), L"artist", {}, L"Artist", L""};
    ForEachLibraryTrack(library, [&](const TrackItem& tr) {
        if (ArtistKey(tr.artist) != key)
            return;
        std::wstring name = TrimWideWs(tr.artist);
        if (out.tracks.empty() || PreferArtistName(name, out.name))
            out.name = std::move(name);
        if (out.cover.empty() && !tr.art.empty())
            out.cover = tr.art;
        out.tracks.push_back(tr);
    });
    return out;
}

PlaylistItem View::BuildAlbumPlaylist(const std::wstring& album, const std::wstring& artist) const
{
    std::wstring trimmedAlbum = TrimWideWs(album);
    const std::wstring key = AlbumKey(trimmedAlbum);
    std::wstring trimmedArtist = TrimWideWs(artist);
    const std::wstring artistKey = ArtistKey(trimmedArtist);
    PlaylistItem out{trimmedAlbum, L"album", {}, trimmedArtist.empty() ? L"Album" : trimmedArtist, L""};
    std::wstring firstArtist, firstArtistKey;
    bool mixedArtists = false;
    ForEachLibraryTrack(library, [&](const TrackItem& tr) {
        std::wstring name = TrimWideWs(tr.album);
        if (name.empty() || AlbumKey(name) != key)
            return;
        std::wstring ta = TrimWideWs(tr.artist);
        const std::wstring trackArtistKey = ArtistKey(ta);
        if (!trimmedArtist.empty() && trackArtistKey != artistKey)
            return;
        if (out.tracks.empty() || name.size() < out.name.size())
            out.name = std::move(name);
        if (out.cover.empty() && !tr.art.empty())
            out.cover = tr.art;
        if (!ta.empty()) {
            if (firstArtist.empty()) {
                firstArtist = ta;
                firstArtistKey = trackArtistKey;
            } else if (firstArtistKey != trackArtistKey) {
                mixedArtists = true;
            } else if (PreferArtistName(ta, firstArtist)) {
                firstArtist = ta;
            }
        }
        out.tracks.push_back(tr);
    });
    if (!firstArtist.empty())
        out.subtitle = mixedArtists ? L"Various artists" : firstArtist;
    if (readAlbumTags) {
        for (TrackItem& track : out.tracks) {
            if (!readAlbumTags(track))
                out.albumTagsPending = true;
        }
    }
    if (!out.albumTagsPending) {
        std::set<std::tuple<unsigned, unsigned, std::wstring>> seen;
        out.tracks.erase(std::remove_if(out.tracks.begin(), out.tracks.end(), [&](const TrackItem& track) {
            if (!track.trackNumber)
                return false;
            std::wstring title = TrackTitleKey(track.title);
            return !title.empty() &&
                   !seen.emplace(std::max(1u, track.discNumber), track.trackNumber, std::move(title)).second;
        }), out.tracks.end());
        std::stable_sort(out.tracks.begin(), out.tracks.end(), [](const TrackItem& a, const TrackItem& b) {
            if (!a.trackNumber || !b.trackNumber)
                return a.trackNumber && !b.trackNumber;
            return std::make_pair(std::max(1u, a.discNumber), a.trackNumber) <
                   std::make_pair(std::max(1u, b.discNumber), b.trackNumber);
        });
    }
    return out;
}

std::vector<View::AlbumEntry> View::CollectAlbums(
    const std::function<bool(const std::wstring&, const std::wstring&)>& matches) const
{
    std::vector<AlbumEntry> out;
    std::map<std::wstring, size_t> indexByAlbum;
    ForEachLibraryTrack(library, [&](const TrackItem& tr) {
        std::wstring al = TrimWideWs(tr.album);
        if (al.empty())
            return;
        std::wstring ar = TrimWideWs(tr.artist);
        auto spot = indexByAlbum.emplace(AlbumKey(al), out.size());
        if (spot.second) {
            const bool matched = matches(al, ar);
            out.push_back({std::move(al), std::move(ar), tr.art, matched});
        } else {
            AlbumEntry& entry = out[spot.first->second];
            entry.matches = entry.matches || matches(al, ar);
            if (al.size() < entry.name.size())
                entry.name = std::move(al);
            if (entry.artist.empty())
                entry.artist = std::move(ar);
            if (entry.cover.empty())
                entry.cover = tr.art;
        }
    });
    out.erase(std::remove_if(out.begin(), out.end(), [](const AlbumEntry& album) { return !album.matches; }), out.end());
    return out;
}

std::vector<View::ArtistEntry> View::CollectArtists(
    const std::function<bool(const std::wstring&)>& matches) const
{
    std::vector<ArtistEntry> out;
    std::map<std::wstring, size_t> indexByArtist;
    ForEachLibraryTrack(library, [&](const TrackItem& tr) {
        std::wstring name = TrimWideWs(tr.artist);
        std::wstring key = ArtistKey(name);
        if (key.empty())
            return;
        auto spot = indexByArtist.emplace(std::move(key), out.size());
        if (spot.second) {
            const bool matched = matches(name);
            out.push_back({std::move(name), tr.art, matched});
        } else {
            ArtistEntry& entry = out[spot.first->second];
            entry.matches = entry.matches || matches(name);
            if (PreferArtistName(name, entry.name))
                entry.name = std::move(name);
            if (entry.cover.empty())
                entry.cover = tr.art;
        }
    });
    out.erase(std::remove_if(out.begin(), out.end(), [](const ArtistEntry& artist) { return !artist.matches; }), out.end());
    return out;
}

bool View::TypeLibraryChar(wchar_t ch)
{
    if (!library_search_open_)
        return false;
    if (ch == 27)
        return ClearLibrarySearch();
    if (ch == L'\r' || ch == L'\n')
        return true;
    if (ch == L'\b') {
        if (library_query_.empty())
            return false;
        library_query_.pop_back();
        sidebar_scroll_ = 0;
        return true;
    }
    if (ch < 32)
        return false;
    if (library_query_.size() >= 80)
        return false;
    library_query_.push_back(ch);
    sidebar_scroll_ = 0;
    return true;
}

bool View::ClearLibrarySearch()
{
    bool changed = library_search_open_ || !library_query_.empty();
    library_search_open_ = false;
    library_query_.clear();
    sidebar_scroll_ = 0;
    return changed;
}

bool View::IsListSaved(int listIndex) const
{
    if (listIndex < 0 || listIndex >= (int)library.lists.size())
        return false;
    const PlaylistItem& list = library.lists[listIndex];
    if (list.kind == L"library" || list.kind == L"user" || list.kind == L"dj")
        return true;
    std::wstring key = ListSaveKey(list);
    return std::find(unsaved_lists_.begin(), unsaved_lists_.end(), key) == unsaved_lists_.end();
}

void View::ToggleSaveList(int listIndex)
{
    if (listIndex < 0 || listIndex >= (int)library.lists.size())
        return;
    const PlaylistItem& list = library.lists[listIndex];
    if (list.kind == L"library" || list.kind == L"user" || list.kind == L"dj")
        return;
    std::wstring key = ListSaveKey(list);
    auto it = std::find(unsaved_lists_.begin(), unsaved_lists_.end(), key);
    if (it == unsaved_lists_.end())
        unsaved_lists_.push_back(key);
    else
        unsaved_lists_.erase(it);
}

std::vector<View::LibraryEntry> View::BuildLibraryEntries() const
{
    // Albums and artists come from every song in the library: building them on each frame made the window crawl
    // with a real library (1000+ songs). Rebuild only when something the list shows has changed.
    size_t sig = 1469598103934665603ull;
    auto mix = [&](size_t v) { sig = (sig ^ v) * 1099511628211ull; };
    std::hash<std::wstring> h;
    mix(library.lists.size());
    for (const PlaylistItem& pl : library.lists) {
        mix(h(pl.name));
        mix(h(pl.kind));
        mix(h(pl.cover));
        mix(pl.tracks.size());
        if (!pl.tracks.empty()) {
            mix(h(pl.tracks.front().path));
            mix(h(pl.tracks.back().path));
        }
    }
    mix(likes_.size());
    mix((size_t)library_filter_);
    mix((size_t)library_sort_);
    mix(h(library_query_));
    mix((size_t)(playing_list_index_ + 3));
    mix(dj_.enabled ? 7 : 11);
    if (!library_entries_valid_ || sig != library_entries_sig_) {
        library_entries_cache_ = BuildLibraryEntriesFresh();
        library_entries_sig_ = sig;
        library_entries_valid_ = true;
    }
    return library_entries_cache_;
}

std::vector<View::LibraryEntry> View::BuildLibraryEntriesFresh() const
{
    std::vector<LibraryEntry> out;
    auto collectArts = [&](const PlaylistItem& pl, int maxCount) {
        std::vector<std::wstring> arts;
        if (!pl.cover.empty()) {
            arts.push_back(pl.cover);
            return arts;
        }
        for (const TrackItem& tr : pl.tracks) {
            if (tr.art.empty())
                continue;
            if (std::find(arts.begin(), arts.end(), tr.art) == arts.end()) {
                arts.push_back(tr.art);
                if ((int)arts.size() >= maxCount)
                    break;
            }
        }
        return arts;
    };

    bool wantPlaylists = (library_filter_ == LibraryFilter::All || library_filter_ == LibraryFilter::Playlists);
    bool wantMixes = (library_filter_ == LibraryFilter::All || library_filter_ == LibraryFilter::Mixes);
    bool wantAlbums = (library_filter_ == LibraryFilter::All || library_filter_ == LibraryFilter::Albums);
    bool wantArtists = (library_filter_ == LibraryFilter::All || library_filter_ == LibraryFilter::Artists);

    auto pushIfMatch = [&](LibraryEntry entry) {
        if (!ContainsFolded(entry.name, library_query_) && !ContainsFolded(entry.subtitle, library_query_))
            return;
        out.push_back(std::move(entry));
    };

    if (wantPlaylists) {
        LibraryEntry liked;
        liked.kind = LibraryEntry::Kind::Liked;
        liked.listIndex = kLikedList;
        liked.name = L"Liked Songs";
        liked.subtitle = L"Playlist \x2022 " + FormatSongCount(likes_.size());
        liked.isPlaying = (!dj_.enabled && playing_list_index_ == kLikedList);
        pushIfMatch(std::move(liked));
    }

    if (settings_.dj && (library_filter_ == LibraryFilter::All || library_filter_ == LibraryFilter::Mixes)) {
        LibraryEntry djRow;
        djRow.kind = LibraryEntry::Kind::Dj;
        djRow.listIndex = DjListIndex();
        djRow.name = L"DJ";
        djRow.subtitle = L"DJ";
        djRow.isPlaying = dj_.enabled;
        pushIfMatch(std::move(djRow));
    }

    int libIdx = LibraryListIndex();
    if (wantPlaylists) {
        LibraryEntry e;
        e.kind = LibraryEntry::Kind::LibrarySongs;
        e.listIndex = libIdx;
        if (libIdx >= 0) {
            const PlaylistItem& libList = library.lists[libIdx];
            e.name = libList.name.empty() ? L"Your songs" : libList.name;
            e.subtitle = L"Playlist \x2022 " + FormatSongCount(libList.tracks.size());
            e.arts = collectArts(libList, 4);
            e.isPlaying = (!dj_.enabled && playing_list_index_ == libIdx);
        } else {
            e.name = L"Your songs";
            e.subtitle = L"Playlist \x2022 " + FormatSongCount(0);
        }
        pushIfMatch(std::move(e));
    }

    if (wantPlaylists) {
        for (int i = 0; i < (int)library.lists.size(); ++i) {
            if (library.lists[i].kind != L"user")
                continue;
            LibraryEntry e;
            e.kind = LibraryEntry::Kind::UserPlaylist;
            e.listIndex = i;
            e.name = library.lists[i].name;
            e.subtitle = L"Playlist \x2022 " + FormatSongCount(library.lists[i].tracks.size());
            e.arts = collectArts(library.lists[i], 4);
            e.isPlaying = (!dj_.enabled && playing_list_index_ == i);
            pushIfMatch(std::move(e));
        }
    }

    if (wantMixes) {
        for (int i = 0; i < (int)library.lists.size(); ++i) {
            const std::wstring& k = library.lists[i].kind;
            if ((k != L"daily" && k != L"mood") || !IsListSaved(i))
                continue;
            LibraryEntry e;
            e.kind = LibraryEntry::Kind::Mix;
            e.listIndex = i;
            e.name = library.lists[i].name;
            e.subtitle = L"Mix";
            e.arts = collectArts(library.lists[i], 4);
            e.isPlaying = (!dj_.enabled && playing_list_index_ == i);
            pushIfMatch(std::move(e));
        }
    }

    if (wantAlbums) {
        auto matches = [&](const std::wstring& name, const std::wstring& artist) {
            return ContainsFolded(name, library_query_) ||
                   ContainsFolded(artist.empty() ? L"Album" : L"Album \x2022 " + artist, library_query_);
        };
        for (const AlbumEntry& album : CollectAlbums(matches)) {
            LibraryEntry e;
            e.kind = LibraryEntry::Kind::Album;
            e.listIndex = kAlbumList;
            e.name = album.name;
            e.artist = album.artist;
            e.album = album.name;
            e.subtitle = album.artist.empty() ? L"Album" : (L"Album \x2022 " + album.artist);
            if (!album.cover.empty())
                e.arts.push_back(album.cover);
            e.isPlaying = false;
            out.push_back(std::move(e));
        }
    }

    if (wantArtists) {
        auto matches = [&](const std::wstring& name) {
            return ContainsFolded(name, library_query_) || ContainsFolded(L"Artist", library_query_);
        };
        for (const ArtistEntry& artist : CollectArtists(matches)) {
            LibraryEntry e;
            e.kind = LibraryEntry::Kind::Artist;
            e.listIndex = kArtistList;
            e.name = artist.name;
            e.artist = artist.name;
            e.subtitle = L"Artist";
            e.roundCover = true;
            if (!artist.cover.empty())
                e.arts.push_back(artist.cover);
            e.isPlaying = false;
            out.push_back(std::move(e));
        }
    }

    if (library_sort_ == LibrarySort::Alphabetical && out.size() > 1) {
        size_t pinned = 0;
        while (pinned < out.size() && out[pinned].kind == LibraryEntry::Kind::Liked)
            ++pinned;
        std::stable_sort(out.begin() + pinned, out.end(), [](const LibraryEntry& a, const LibraryEntry& b) {
            return Lower(a.name) < Lower(b.name);
        });
    }
    return out;
}

const PlaylistItem* View::ResolvePlaylist(int listIndex, PlaylistItem* scratch) const
{
    if (listIndex >= 0 && listIndex < (int)library.lists.size())
        return &library.lists[listIndex];
    if (listIndex == kLikedList && scratch) {
        *scratch = BuildLikedPlaylist();
        return scratch;
    }
    if (listIndex == kAlbumList && scratch) {
        *scratch = BuildAlbumPlaylist(current_album_, current_artist_);
        return scratch;
    }
    if (listIndex == kArtistList && scratch) {
        *scratch = BuildArtistPlaylist(current_artist_);
        return scratch;
    }
    return nullptr;
}

void View::ClearSelection()
{
    selected_list_ = -1;
    selected_track_ = -1;
    selected_path_.clear();
}

void View::CloseMenu()
{
    menu_.open = false;
    menu_.submenuOpen = false;
    menu_.mainItems.clear();
    menu_.subItems.clear();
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

bool View::SetDj(const DjState& state)
{
    DjState before = dj_;
    dj_ = state;
    if (dj_.enabled) {
        now_.shuffle = false;
        now_.shuffleMode = ShuffleMode::Off;
        ClearSmartPicks();
    }
    if (before.enabled != dj_.enabled || before.ready != dj_.ready || before.warming != dj_.warming)
        return true;
    if (before.art != dj_.art && page_ == Page::Dj)
        return true;
    if (!dj_.enabled || page_ != Page::Dj)
        return false;
    if (before.setActive != dj_.setActive)
        return true;
    if (before.speaking != dj_.speaking)
        return true;
    if (before.clock != dj_.clock)
        return true;
    if (dj_.speaking && before.level != dj_.level)
        return true;
    if (before.caption != dj_.caption)
        return true;
    if (DjRevealCount(before.caption, before.captionAge) != DjRevealCount(dj_.caption, dj_.captionAge))
        return true;
    return false;
}

bool View::SetNowPlaying(const NowPlaying& state)
{
    NowPlaying before = now_;
    NowPlaying next = state;
    if (next.state < 0 || next.state > 2)
        next.state = 0;
    if (!std::isfinite(next.duration) || next.duration < 0.0)
        next.duration = 0.0;
    if (!std::isfinite(next.position) || next.position < 0.0)
        next.position = 0.0;
    if (next.duration > 0.0 && next.position > next.duration)
        next.position = next.duration;
    if (!std::isfinite(next.volume))
        next.volume = before.volume;
    next.volume = std::max(0.0f, std::min(1.0f, next.volume));
    if (dj_.enabled) {
        next.shuffle = false;
        next.shuffleMode = ShuffleMode::Off;
    } else if (next.shuffleMode != ShuffleMode::Off) {
        next.shuffle = true;
    } else if (next.shuffle) {
        next.shuffleMode = ShuffleMode::On;
    }

    if (drag_ == Drag::Seek) {
        if (next.path == before.path && next.duration > 0.0 && next.state != 0)
            next.position = std::min(before.position, next.duration);
        else
            drag_ = Drag::None;
    }
    if (drag_ == Drag::Volume)
        next.volume = before.volume;

    ULONGLONG now = clock();
    bool pathChanged = !EqualsIgnoreCase(before.path, next.path);
    int activeBefore = (lyrics_open() && !pathChanged) ? ActiveLyricLine(LiveLyricPosition()) : -1;

    now_ = next;
    lyrics_pos_tick_ = now;
    if (before.shuffleMode == ShuffleMode::Smart && next.shuffleMode != ShuffleMode::Smart) {
        ClearSmartPicks();
    } else if (next.shuffleMode == ShuffleMode::Smart && before.shuffleMode != ShuffleMode::Smart) {
        int target = playing_list_index_ >= 0 ? playing_list_index_ : (page_ == Page::Playlist ? list_ : -1);
        if (target >= 0 && target < (int)library.lists.size())
            RefreshSmartPicks(target);
    }
    if (pathChanged) {
        lyrics_ = {};
        lyrics_loaded_path_.clear();
        lyrics_has_ = false;
        lyrics_offset_ = LookupLyricOffset(now_.path);
        lyrics_manual_until_ = 0;
        lyrics_scroll_ = 0;
        lyrics_scroll_f_ = 0.0f;
        lyrics_scroll_target_ = 0;
        lyrics_scroll_anim_ = false;
        lyrics_layout_dirty_ = true;
        lyrics_snap_follow_ = true;
        lyrics_fade_init_ = false;
        lyrics_fade_anim_ = false;
        lyrics_fade_jumped_ = false;
        lyrics_fade_active_ = -2;
        lyrics_line_alpha_.clear();
        lyrics_line_from_.clear();
        lyrics_line_target_.clear();
        ++lyrics_version_;
        if (lyrics_open())
            EnsureLyricsLoaded(false);
    }
    if (lyrics_open() && lyrics_has_ && !lyrics_.plain && !lyrics_.lines.empty())
        StepLyricsFade(now);

    bool beforeHas = !before.path.empty() || !before.title.empty();
    bool afterHas = !next.path.empty() || !next.title.empty();
    if (beforeHas != afterHas || before.state != next.state || before.shuffle != next.shuffle ||
        before.shuffleMode != next.shuffleMode || before.repeat != next.repeat)
        return true;

    int volW = (volume_rect_.right > volume_rect_.left) ? (volume_rect_.right - volume_rect_.left) : 110;
    if ((int)std::lround(before.volume * volW) != (int)std::lround(next.volume * volW))
        return true;

    if (!afterHas)
        return pathChanged;

    if (before.path != next.path || before.title != next.title || before.artist != next.artist)
        return true;
    if (lyrics_open() && lyrics_has_ && !lyrics_.plain && !lyrics_.lines.empty()) {
        if (activeBefore != ActiveLyricLine(LiveLyricPosition()))
            return true;
    }
    if ((int)std::floor(before.duration) != (int)std::floor(next.duration))
        return true;
    if ((int)std::floor(before.position) != (int)std::floor(next.position))
        return true;
    if (next.duration > 0.0) {
        int seekW = (seek_rect_.right > seek_rect_.left) ? (seek_rect_.right - seek_rect_.left) : 350;
        int pxBefore = before.duration > 0.0 ? (int)std::lround((before.position / before.duration) * seekW) : 0;
        int pxAfter = (int)std::lround((next.position / next.duration) * seekW);
        if (pxBefore != pxAfter)
            return true;
    }
    return false;
}

namespace {

bool ParseLrcTimestamp(const std::string& s, size_t& pos, int& outMs)
{
    if (pos >= s.size() || s[pos] != '[')
        return false;
    size_t close = s.find(']', pos + 1);
    if (close == std::string::npos || close == pos + 1)
        return false;
    size_t i = pos + 1;
    int mm = 0, minDigits = 0;
    while (i < close && s[i] >= '0' && s[i] <= '9' && minDigits < 3) {
        mm = mm * 10 + (s[i++] - '0');
        ++minDigits;
    }
    if (minDigits == 0 || i >= close || s[i] != ':')
        return false;
    ++i;
    if (i + 2 > close || s[i] < '0' || s[i] > '9' || s[i + 1] < '0' || s[i + 1] > '9')
        return false;
    int ss = (s[i] - '0') * 10 + (s[i + 1] - '0');
    i += 2;
    if (ss >= 60)
        return false;
    int ms = 0;
    if (i < close) {
        if (s[i] != '.' && s[i] != ':')
            return false;
        ++i;
        int fracDigits = 0;
        int fracVal = 0;
        while (i < close && s[i] >= '0' && s[i] <= '9') {
            if (fracDigits >= 3)
                return false;
            fracVal = fracVal * 10 + (s[i++] - '0');
            ++fracDigits;
        }
        if (fracDigits == 0 || i != close)
            return false;
        if (fracDigits == 1)
            ms = fracVal * 100;
        else if (fracDigits == 2)
            ms = fracVal * 10;
        else
            ms = fracVal;
    }
    outMs = (mm * 60 + ss) * 1000 + ms;
    pos = close + 1;
    return true;
}

bool ParseOffsetTag(const std::string& tagStart, int& outOffsetMs)
{
    if (tagStart.empty() || tagStart[0] != '[')
        return false;
    size_t close = tagStart.find(']');
    if (close == std::string::npos || close <= 8)
        return false;
    std::string inner = tagStart.substr(1, close - 1);
    size_t colon = inner.find(':');
    if (colon == std::string::npos)
        return false;
    std::string key = inner.substr(0, colon);
    for (char& c : key)
        c = (char)tolower((unsigned char)c);
    if (key != "offset")
        return false;
    size_t vStart = colon + 1;
    while (vStart < inner.size() && (inner[vStart] == ' ' || inner[vStart] == '\t'))
        ++vStart;
    size_t vEnd = inner.size();
    while (vEnd > vStart && (inner[vEnd - 1] == ' ' || inner[vEnd - 1] == '\t'))
        --vEnd;
    if (vStart >= vEnd)
        return false;
    std::string val = inner.substr(vStart, vEnd - vStart);
    char* end = nullptr;
    errno = 0;
    long parsed = strtol(val.c_str(), &end, 10);
    if (errno == ERANGE || end != val.c_str() + val.size())
        return false;
    outOffsetMs = (int)parsed;
    return true;
}

bool EndsWithIgnoreCase(const std::wstring& s, const std::wstring& suffix)
{
    return s.size() >= suffix.size() && EqualsIgnoreCase(s.substr(s.size() - suffix.size()), suffix);
}

bool FileExistsLocal(const std::wstring& path)
{
    if (path.empty())
        return false;
    DWORD attr = GetFileAttributesW(path.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY);
}

}  // namespace

bool ParseLrc(const std::string& utf8, LyricsData& out)
{
    out = {};
    out.plain = false;
    size_t startPos = 0;
    SkipUtf8Bom(utf8, startPos);

    int offsetMs = 0;
    struct RawEntry {
        int timeMs = 0;
        size_t order = 0;
        std::wstring text;
    };
    std::vector<RawEntry> raw;

    std::istringstream stream(startPos ? utf8.substr(startPos) : utf8);
    std::string line;
    while (std::getline(stream, line)) {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        size_t i = 0;
        while (i < line.size() && (line[i] == ' ' || line[i] == '\t'))
            ++i;
        if (i >= line.size() || line[i] != '[')
            continue;

        std::vector<int> times;
        while (i < line.size() && line[i] == '[') {
            int tMs = 0;
            size_t next = i;
            if (!ParseLrcTimestamp(line, next, tMs))
                break;
            times.push_back(tMs);
            i = next;
            while (i < line.size() && (line[i] == ' ' || line[i] == '\t'))
                ++i;
        }
        if (times.empty()) {
            ParseOffsetTag(line.substr(i), offsetMs);
            continue;
        }
        std::wstring text = TrimWideWs(FromUtf8(line.substr(i)));
        for (int tMs : times)
            raw.push_back({tMs, raw.size(), text});
    }
    if (raw.empty())
        return false;

    for (RawEntry& e : raw)
        e.timeMs = std::max(0, e.timeMs + offsetMs);
    std::stable_sort(raw.begin(), raw.end(), [](const RawEntry& a, const RawEntry& b) {
        return a.timeMs != b.timeMs ? a.timeMs < b.timeMs : a.order < b.order;
    });

    bool hasPrev = false;
    int prevTime = 0;
    bool hasEmpty = false;
    int emptyStart = 0;
    for (const RawEntry& e : raw) {
        if (e.text.empty()) {
            if (!hasEmpty) {
                hasEmpty = true;
                emptyStart = e.timeMs;
            }
            continue;
        }
        if (hasEmpty) {
            if (e.timeMs - emptyStart > 8000)
                out.lines.push_back({emptyStart, kLyricsGap});
            hasEmpty = false;
        } else if (hasPrev && e.timeMs - prevTime > 8000) {
            out.lines.push_back({prevTime + 4000, kLyricsGap});
        }
        out.lines.push_back({e.timeMs, e.text});
        prevTime = e.timeMs;
        hasPrev = true;
    }
    return !out.lines.empty();
}

bool ParsePlainLyrics(const std::string& utf8, LyricsData& out)
{
    out = {};
    out.plain = true;
    size_t startPos = 0;
    SkipUtf8Bom(utf8, startPos);

    std::istringstream stream(startPos ? utf8.substr(startPos) : utf8);
    std::string line;
    std::vector<std::wstring> rawLines;
    bool anyText = false;
    while (std::getline(stream, line)) {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        std::wstring wide = TrimWideWs(FromUtf8(line));
        if (wide.empty()) {
            if (anyText && !rawLines.empty() && !rawLines.back().empty())
                rawLines.push_back({});
        } else {
            anyText = true;
            rawLines.push_back(std::move(wide));
        }
    }
    while (!rawLines.empty() && rawLines.back().empty())
        rawLines.pop_back();
    if (!anyText || rawLines.empty())
        return false;
    for (auto& text : rawLines)
        out.lines.push_back({0, std::move(text)});
    return true;
}

bool ResolveLyricsForSong(const std::wstring& songPath, const std::wstring& dataDir, LyricsData& out)
{
    out = {};
    if (songPath.empty())
        return false;
    if (songPath.find(L"://") == std::wstring::npos) {
        size_t slash = songPath.find_last_of(L"\\/");
        size_t dot = songPath.find_last_of(L'.');
        std::wstring base = (dot != std::wstring::npos && (slash == std::wstring::npos || dot > slash))
                                ? songPath.substr(0, dot)
                                : songPath;
        std::wstring lrcPath = base + L".lrc";
        if (FileExistsLocal(lrcPath) && ParseLrc(ReadFileBytes(lrcPath), out))
            return true;
        std::wstring txtPath = base + L".txt";
        if (FileExistsLocal(txtPath) && ParsePlainLyrics(ReadFileBytes(txtPath), out))
            return true;
    }
    if (!dataDir.empty()) {
        std::wstring indexPath = dataDir + L"\\lyrics\\index.tsv";
        std::string tsv = ReadFileBytes(indexPath);
        if (!tsv.empty()) {
            size_t startPos = 0;
            SkipUtf8Bom(tsv, startPos);
            std::istringstream stream(startPos ? tsv.substr(startPos) : tsv);
            std::string row;
            while (std::getline(stream, row)) {
                if (!row.empty() && row.back() == '\r')
                    row.pop_back();
                size_t tab = row.find('\t');
                if (tab == std::string::npos)
                    continue;
                std::wstring rowSong = FromUtf8(row.substr(0, tab));
                std::wstring rowFile = FromUtf8(row.substr(tab + 1));
                if (rowSong.empty() || rowFile.empty() || !EqualsPathIgnoreCase(rowSong, songPath))
                    continue;
                if (!FileExistsLocal(rowFile)) {
                    bool isRelative = rowFile.find(L':') == std::wstring::npos && rowFile[0] != L'\\' && rowFile[0] != L'/';
                    if (isRelative)
                        rowFile = dataDir + L"\\lyrics\\" + rowFile;
                    else if (!FileExistsLocal(rowFile)) {  // the data folder moved: same file name, current folder
                        size_t slash = rowFile.find_last_of(L"\\/");
                        rowFile = dataDir + L"\\lyrics\\" + rowFile.substr(slash + 1);
                    }
                }
                if (!FileExistsLocal(rowFile))
                    continue;
                if (EndsWithIgnoreCase(rowFile, L".lrc")) {
                    if (ParseLrc(ReadFileBytes(rowFile), out))
                        return true;
                } else {
                    if (ParsePlainLyrics(ReadFileBytes(rowFile), out))
                        return true;
                }
            }
        }
    }
    out = {};
    return false;
}

void View::SetLyricsDir(const std::wstring& dir)
{
    if (EqualsIgnoreCase(lyrics_dir_, dir))
        return;
    lyrics_dir_ = dir;
    lyrics_cache_ = std::make_shared<LyricsCache>();
    lyrics_loaded_path_.clear();
    lyrics_has_ = false;
    lyrics_ = {};
    lyrics_layout_dirty_ = true;
    lyrics_fade_init_ = false;
    lyrics_fade_anim_ = false;
    lyrics_fade_jumped_ = false;
    lyrics_fade_active_ = -2;
    lyrics_line_alpha_.clear();
    lyrics_line_from_.clear();
    lyrics_line_target_.clear();
    ++lyrics_version_;
    if (lyrics_open())
        EnsureLyricsLoaded(false);
}

void View::EnsureLyricsLoaded(bool force)
{
    if (now_.path.empty()) {
        lyrics_ = {};
        lyrics_has_ = false;
        lyrics_loaded_path_.clear();
        lyrics_offset_ = 0.0;
        lyrics_layout_dirty_ = true;
        lyrics_fade_init_ = false;
        lyrics_fade_anim_ = false;
        lyrics_fade_jumped_ = false;
        lyrics_fade_active_ = -2;
        lyrics_line_alpha_.clear();
        lyrics_line_from_.clear();
        lyrics_line_target_.clear();
        ++lyrics_version_;
        return;
    }
    lyrics_offset_ = LookupLyricOffset(now_.path);
    std::wstring key = Lower(now_.path);
    if (!force && lyrics_loaded_path_ == key)
        return;
    if (!lyrics_cache_)
        lyrics_cache_ = std::make_shared<LyricsCache>();
    auto cached = lyrics_cache_->entries.find(key);
    LyricsData loaded;
    bool ok = false;
    if (cached != lyrics_cache_->entries.end()) {
        loaded = cached->second;
        ok = true;
    } else if (ResolveLyricsForSong(now_.path, lyrics_dir_, loaded)) {
        if (lyrics_cache_->entries.size() >= 64)
            lyrics_cache_->entries.clear();
        lyrics_cache_->entries[key] = loaded;
        ok = true;
    }
    lyrics_ = ok ? std::move(loaded) : LyricsData{};
    lyrics_has_ = ok;
    lyrics_loaded_path_ = key;
    lyrics_layout_dirty_ = true;
    lyrics_fade_init_ = false;
    lyrics_fade_anim_ = false;
    lyrics_fade_jumped_ = false;
    lyrics_fade_active_ = -2;
    lyrics_line_alpha_.clear();
    lyrics_line_from_.clear();
    lyrics_line_target_.clear();
    if (ok)
        lyrics_snap_follow_ = true;
    ++lyrics_version_;
}

bool View::RefreshLyrics()
{
    if (now_.path.empty() || lyrics_has_)
        return false;
    EnsureLyricsLoaded(true);
    return lyrics_has_;
}

bool View::NeedsLyricsPoll() const
{
    return lyrics_open() && !now_.path.empty() && !lyrics_has_;
}

bool View::NeedsLyricsLiveTimer() const
{
    return lyrics_open() && lyrics_has_ && !lyrics_.plain && !lyrics_.lines.empty() && now_.state == 2;
}

double View::LiveLyricPosition() const
{
    double pos = now_.position;
    if (now_.state == 2 && drag_ != Drag::Seek) {
        ULONGLONG now = clock();
        if (now > lyrics_pos_tick_)
            pos += (double)(now - lyrics_pos_tick_) / 1000.0;
    }
    if (now_.duration > 0.0 && pos > now_.duration)
        pos = now_.duration;
    return std::max(0.0, pos);
}

double View::LookupLyricOffset(const std::wstring& path) const
{
    if (path.empty())
        return 0.0;
    for (const auto& entry : lyrics_offsets_) {
        if (EqualsPathIgnoreCase(entry.first, path))
            return entry.second;
    }
    return 0.0;
}

void View::SetLyricsOffsets(std::vector<std::pair<std::wstring, double>> offsets)
{
    lyrics_offsets_.clear();
    for (auto& entry : offsets) {
        if (entry.first.empty())
            continue;
        double rounded = RoundLyricOffset(entry.second);
        auto it = std::find_if(lyrics_offsets_.begin(), lyrics_offsets_.end(), [&](const auto& existing) {
            return EqualsPathIgnoreCase(existing.first, entry.first);
        });
        if (rounded == 0.0) {
            if (it != lyrics_offsets_.end())
                lyrics_offsets_.erase(it);
        } else if (it != lyrics_offsets_.end()) {
            it->first = std::move(entry.first);
            it->second = rounded;
        } else {
            lyrics_offsets_.emplace_back(std::move(entry.first), rounded);
        }
    }
    lyrics_offset_ = LookupLyricOffset(now_.path);
    if (lyrics_open() && lyrics_has_ && !lyrics_.plain && !lyrics_.lines.empty()) {
        ULONGLONG now = clock();
        StepLyricsFade(now);
        StepLyricsScroll(now);
    }
}

bool View::NudgeLyricOffset(double deltaSeconds, Action* action)
{
    if (action)
        *action = {};
    if (now_.path.empty() || !lyrics_has_ || lyrics_.plain || lyrics_.lines.empty())
        return false;
    double cur = LookupLyricOffset(now_.path);
    double next = std::max(-kLyricsOffsetMaxSeconds, std::min(kLyricsOffsetMaxSeconds, cur + deltaSeconds));
    next = RoundLyricOffset(next);
    if (std::fabs(next - cur) < 1e-6)
        return false;
    auto it = std::find_if(lyrics_offsets_.begin(), lyrics_offsets_.end(), [&](const auto& entry) {
        return EqualsPathIgnoreCase(entry.first, now_.path);
    });
    if (next == 0.0) {
        if (it != lyrics_offsets_.end())
            lyrics_offsets_.erase(it);
    } else if (it != lyrics_offsets_.end()) {
        it->second = next;
    } else {
        lyrics_offsets_.emplace_back(now_.path, next);
    }
    lyrics_offset_ = next;
    lyrics_manual_until_ = 0;
    ULONGLONG now = clock();
    StepLyricsFade(now);
    StepLyricsScroll(now);
    if (action)
        *action = {Action::SetLyricsOffset, -1, -1, -1, now_.path, next, 0.0f};
    return true;
}

bool View::ResetLyricOffset(Action* action)
{
    if (action)
        *action = {};
    if (now_.path.empty() || !lyrics_has_ || lyrics_.plain || lyrics_.lines.empty())
        return false;
    auto it = std::find_if(lyrics_offsets_.begin(), lyrics_offsets_.end(), [&](const auto& entry) {
        return EqualsPathIgnoreCase(entry.first, now_.path);
    });
    bool hadOffset = (it != lyrics_offsets_.end()) || std::fabs(lyrics_offset_) >= 1e-6;
    if (it != lyrics_offsets_.end())
        lyrics_offsets_.erase(it);
    lyrics_offset_ = 0.0;
    if (!hadOffset)
        return false;
    lyrics_manual_until_ = 0;
    ULONGLONG now = clock();
    StepLyricsFade(now);
    StepLyricsScroll(now);
    if (action)
        *action = {Action::SetLyricsOffset, -1, -1, -1, now_.path, 0.0, 0.0f};
    return true;
}

int View::ActiveLyricLine(double positionSeconds) const
{
    if (!lyrics_has_ || lyrics_.plain || lyrics_.lines.empty())
        return -1;
    double effectiveSec = std::max(0.0, positionSeconds) + kLyricsLeadSeconds + lyrics_offset_;
    long long posMs = (long long)std::llround(effectiveSec * 1000.0);
    auto it = std::upper_bound(lyrics_.lines.begin(), lyrics_.lines.end(), posMs,
                               [](long long ms, const LyricLine& line) { return ms < line.timeMs; });
    return it == lyrics_.lines.begin() ? -1 : (int)std::distance(lyrics_.lines.begin(), it) - 1;
}

int View::LyricsTargetScroll() const
{
    if (!lyrics_has_ || lyrics_.plain || lyrics_.lines.empty() || lyrics_view_height_ <= 0 ||
        lyrics_line_tops_.size() != lyrics_.lines.size())
        return 0;
    int maxScroll = std::max(0, lyrics_content_height_ - lyrics_view_height_);
    int active = ActiveLyricLine(LiveLyricPosition());
    if (active < 0)
        return 0;
    int focus = lyrics_view_height_ / 3;
    int target = lyrics_line_tops_[active] + std::min(focus, lyrics_line_heights_[active] / 2) - focus;
    return std::max(0, std::min(maxScroll, target));
}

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

bool View::SetSettings(const SettingsState& state)
{
    bool changed = settings_.crossfade != state.crossfade || settings_.equalizer != state.equalizer ||
                   settings_.exclusive != state.exclusive || settings_.exclusiveAvailable != state.exclusiveAvailable ||
                   settings_.exclusiveActive != state.exclusiveActive ||
                   settings_.animations != state.animations || settings_.musicDirs != state.musicDirs ||
                   settings_.ownPlayer != state.ownPlayer || settings_.crossfadeSeconds != state.crossfadeSeconds ||
                   settings_.bands != state.bands || settings_.levelling != state.levelling ||
                   settings_.visualizerSync != state.visualizerSync ||
                   settings_.startWithWindows != state.startWithWindows || settings_.visualizer != state.visualizer;
    settings_ = state;
    return changed;
}

bool View::SetDraggedSetting(int x, int y)
{
    if (drag_setting_ == 10) {
        double seconds = 1.0 + std::round(SliderFraction(x, setting_fade_rect_) * 11.0);
        bool changed = seconds != settings_.crossfadeSeconds;
        settings_.crossfadeSeconds = seconds;
        return changed;
    }
    if (drag_setting_ == 11) {   // 10 ms steps from -60 (earlier) to +120 (later)
        int ms = -60 + 10 * (int)std::lround(SliderFraction(x, setting_sync_rect_) * 18.0);
        bool changed = ms != settings_.visualizerSync;
        settings_.visualizerSync = ms;
        return changed;
    }
    const RECT& r = setting_band_rects_[drag_setting_];
    if (r.bottom <= r.top)
        return false;
    double up = std::max(0.0, std::min(1.0, (double)(r.bottom - y) / (r.bottom - r.top)));
    float gain = (float)std::round(up * 24.0 - 12.0);
    bool changed = gain != settings_.bands[drag_setting_];
    settings_.bands[drag_setting_] = gain;
    return changed;
}

std::wstring View::FindTrackArt(const std::wstring& path) const
{
    if (path.empty())
        return {};
    auto scan = [&](const PlaylistItem& list, bool exact) -> std::wstring {
        for (const TrackItem& tr : list.tracks) {
            if (tr.art.empty())
                continue;
            if (exact ? (tr.path == path) : EqualsIgnoreCase(tr.path, path))
                return tr.art;
        }
        return {};
    };
    int libIdx = LibraryListIndex();
    for (int pass = 0; pass < 2; ++pass) {
        bool exact = (pass == 0);
        if (libIdx >= 0) {
            std::wstring art = scan(library.lists[libIdx], exact);
            if (!art.empty())
                return art;
        }
        for (int i = 0; i < (int)library.lists.size(); ++i) {
            if (i == libIdx)
                continue;
            std::wstring art = scan(library.lists[i], exact);
            if (!art.empty())
                return art;
        }
    }
    return {};
}

static ULONGLONG RealClock()
{
    return GetTickCount64();
}

bool View::animations_enabled = true;
ULONGLONG (*View::clock)() = RealClock;

void View::SeekToLyric(double seconds, Action* action)
{
    double pos = std::max(0.0, seconds - lyrics_offset_);
    if (now_.duration > 0.0)
        pos = std::min(pos, now_.duration);
    now_.position = pos;
    ULONGLONG now = clock();
    lyrics_pos_tick_ = now;
    lyrics_manual_until_ = 0;
    StepLyricsFade(now);
    StepLyricsScroll(now);
    *action = {Action::Seek, -1, -1, -1, {}, pos, 0.0f};
}

void View::StepLyricsScroll(ULONGLONG now)
{
    if (!lyrics_open() || !lyrics_has_ || lyrics_.plain || lyrics_layout_dirty_ || lyrics_snap_follow_) {
        lyrics_scroll_anim_ = false;
        return;
    }
    if (lyrics_manual_until_ != 0 && now < lyrics_manual_until_) {
        lyrics_scroll_anim_ = false;
        return;
    }
    lyrics_manual_until_ = 0;
    int target = LyricsTargetScroll();
    if (!animations_enabled) {
        lyrics_scroll_anim_ = false;
        if (lyrics_scroll_ != target) {
            lyrics_scroll_ = target;
            lyrics_scroll_f_ = (float)target;
            lyrics_scroll_target_ = target;
            lyrics_scroll_jumped_ = true;
        }
        return;
    }
    int goalNow = lyrics_scroll_anim_ ? lyrics_scroll_target_ : lyrics_scroll_;
    if (target != goalNow) {
        lyrics_scroll_from_ = (int)std::lround(lyrics_scroll_f_);
        lyrics_scroll_target_ = target;
        lyrics_scroll_anim_start_ = now;
        lyrics_scroll_anim_ = true;
    }
    if (lyrics_scroll_anim_) {
        float p = AnimProgress(lyrics_scroll_anim_start_, now, kLyricsScrollAnimMs);
        lyrics_scroll_f_ = lyrics_scroll_from_ + (lyrics_scroll_target_ - lyrics_scroll_from_) * EaseOutCubic(p);
        lyrics_scroll_ = (int)std::lround(lyrics_scroll_f_);
        if (p >= 1.0f) {
            lyrics_scroll_anim_ = false;
            lyrics_scroll_f_ = (float)lyrics_scroll_target_;
            lyrics_scroll_ = lyrics_scroll_target_;
        }
    }
}

int View::TargetLyricAlpha(size_t index, int active) const
{
    if (!lyrics_has_ || lyrics_.plain)
        return 235;
    if ((int)index == active)
        return 255;
    if (active >= 0 && (int)index < active)
        return 178;
    return 97;
}

void View::StepLyricsFade(ULONGLONG now)
{
    if (!lyrics_open() || !lyrics_has_ || lyrics_.plain || lyrics_.lines.empty()) {
        lyrics_fade_anim_ = false;
        return;
    }
    size_t n = lyrics_.lines.size();
    int active = ActiveLyricLine(LiveLyricPosition());
    if (!lyrics_fade_init_ || lyrics_line_alpha_.size() != n || lyrics_line_from_.size() != n ||
        lyrics_line_target_.size() != n) {
        lyrics_line_alpha_.resize(n);
        lyrics_line_from_.resize(n);
        lyrics_line_target_.resize(n);
        for (size_t i = 0; i < n; ++i) {
            float a = (float)TargetLyricAlpha(i, active);
            lyrics_line_alpha_[i] = lyrics_line_from_[i] = lyrics_line_target_[i] = a;
        }
        lyrics_fade_init_ = true;
        lyrics_fade_anim_ = false;
        lyrics_fade_active_ = active;
        return;
    }
    if (!animations_enabled) {
        for (size_t i = 0; i < n; ++i) {
            float a = (float)TargetLyricAlpha(i, active);
            lyrics_line_alpha_[i] = lyrics_line_from_[i] = lyrics_line_target_[i] = a;
        }
        lyrics_fade_anim_ = false;
        if (active != lyrics_fade_active_) {
            lyrics_fade_active_ = active;
            lyrics_fade_jumped_ = true;
        }
        return;
    }
    if (active != lyrics_fade_active_) {
        lyrics_line_from_ = lyrics_line_alpha_;
        for (size_t i = 0; i < n; ++i)
            lyrics_line_target_[i] = (float)TargetLyricAlpha(i, active);
        lyrics_fade_active_ = active;
        lyrics_fade_start_ = now;
        lyrics_fade_anim_ = true;
    }
    if (lyrics_fade_anim_) {
        float p = AnimProgress(lyrics_fade_start_, now, kLyricsFadeAnimMs);
        float e = EaseOutCubic(p);
        for (size_t i = 0; i < n; ++i)
            lyrics_line_alpha_[i] = lyrics_line_from_[i] + (lyrics_line_target_[i] - lyrics_line_from_[i]) * e;
        if (p >= 1.0f) {
            lyrics_line_alpha_ = lyrics_line_target_;
            lyrics_fade_anim_ = false;
        }
    }
}

int View::lyric_line_alpha(size_t index) const
{
    if (!lyrics_has_ || index >= lyrics_.lines.size())
        return 0;
    if (lyrics_.plain)
        return 235;
    if (index < lyrics_line_alpha_.size())
        return std::max(0, std::min(255, (int)std::lround(lyrics_line_alpha_[index])));
    return TargetLyricAlpha(index, ActiveLyricLine(LiveLyricPosition()));
}

void View::StepDjBg(ULONGLONG now)
{
    bool hasTrack = !now_.path.empty() || !now_.title.empty();
    std::wstring songKey = hasTrack ? (!now_.title.empty() ? now_.title : FileNameOf(now_.path)) : std::wstring(L"DJ");
    CoverPair pair = CoverFor(songKey);
    Rgb light = dj_.enabled ? pair.light : Desaturate(pair.light, 0.35);
    Rgb dark = dj_.enabled ? pair.dark : Desaturate(pair.dark, 0.35);
    Rgb targetTop = Mix(theme.surface, Mix(light, dark, 0.22), dj_.enabled ? 0.62 : 0.36);
    Rgb targetMid = Mix(theme.surface, dark, dj_.enabled ? 0.58 : 0.32);

    if (page_ != Page::Dj || !animations_enabled || !dj_bg_init_) {
        dj_bg_cur_top_ = dj_bg_from_top_ = dj_bg_target_top_ = targetTop;
        dj_bg_cur_mid_ = dj_bg_from_mid_ = dj_bg_target_mid_ = targetMid;
        dj_bg_anim_ = false;
        dj_bg_init_ = (page_ == Page::Dj);
        return;
    }
    if (!SameRgb(targetTop, dj_bg_target_top_) || !SameRgb(targetMid, dj_bg_target_mid_)) {
        dj_bg_from_top_ = dj_bg_cur_top_;
        dj_bg_from_mid_ = dj_bg_cur_mid_;
        dj_bg_target_top_ = targetTop;
        dj_bg_target_mid_ = targetMid;
        dj_bg_anim_start_ = now;
        dj_bg_anim_ = true;
    }
    if (dj_bg_anim_) {
        float raw = AnimProgress(dj_bg_anim_start_, now, kDjBgAnimMs);
        float eased = EaseOutCubic(raw);
        dj_bg_cur_top_ = Mix(dj_bg_from_top_, dj_bg_target_top_, eased);
        dj_bg_cur_mid_ = Mix(dj_bg_from_mid_, dj_bg_target_mid_, eased);
        if (raw >= 1.0f) {
            dj_bg_anim_ = false;
            dj_bg_cur_top_ = dj_bg_target_top_;
            dj_bg_cur_mid_ = dj_bg_target_mid_;
        }
    }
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

void View::SetQueueOpen(bool open)
{
    if (open)
        OpenRightPanel(RightPanel::Queue);
    else if (queue_open())
        CloseRightPanel();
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

void View::StartRename(int listIndex)
{
    if (listIndex < 0 || listIndex >= (int)library.lists.size() || library.lists[listIndex].kind != L"user")
        return;
    CloseMenu();
    CloseSleepMenu();
    CancelRowDrag();
    renaming_list_ = listIndex;
    rename_draft_ = library.lists[listIndex].name;
}

bool View::TypeRenameChar(wchar_t ch, Action* action)
{
    if (action)
        *action = {};
    if (renaming_list_ < 0)
        return false;
    if (ch == L'\r' || ch == L'\n')
        return CommitRename(action);
    if (ch == 27) {
        CancelRename();
        return true;
    }
    if (ch == L'\b') {
        if (rename_draft_.empty())
            return false;
        rename_draft_.pop_back();
        return true;
    }
    if (ch == 1 || ch == L'\t' || ch < 32)
        return false;
    if (rename_draft_.size() >= 120)
        return false;
    rename_draft_.push_back(ch);
    return true;
}

// A token has no spaces, so spaces and control keys are not typed into it.
bool View::TypeScrobbleChar(wchar_t ch)
{
    if (!scrobble_focus_)
        return false;
    std::wstring& field = scrobble_token_;
    if (ch == L'\b') {
        if (field.empty())
            return false;
        field.pop_back();
        return true;
    }
    if (ch <= 32 || ch == 127 || field.size() >= 64)
        return false;
    field.push_back(ch);
    return true;
}

bool View::ScrobblePaste(const std::wstring& text)
{
    bool changed = false;
    for (wchar_t ch : text)
        changed = (ch > 32 && TypeScrobbleChar(ch)) || changed;
    return changed;
}

bool View::ClearScrobbleField()
{
    if (!scrobble_focus_ || scrobble_token_.empty())
        return false;
    scrobble_token_.clear();
    return true;
}

void View::ScrobbleLoggedIn(const std::wstring& user)
{
    scrobble_token_.clear();
    scrobble_focus_ = 0;
    scrobble = {ScrobbleState::Idle, true, true, user, {}};
}

bool View::RenameClear(Action* action)
{
    if (action)
        *action = {};
    if (renaming_list_ < 0 || rename_draft_.empty())
        return false;
    rename_draft_.clear();
    return true;
}

bool View::RenamePaste(const std::wstring& text)
{
    if (renaming_list_ < 0)
        return false;
    std::wstring before = rename_draft_;
    for (wchar_t ch : text) {
        if (ch == L'\r' || ch == L'\n' || ch == L'\t' || ch < 32)
            continue;
        if (rename_draft_.size() >= 120)
            break;
        rename_draft_.push_back(ch);
    }
    return rename_draft_ != before;
}

bool View::CommitRename(Action* action)
{
    if (action)
        *action = {};
    if (renaming_list_ < 0)
        return false;
    int idx = renaming_list_;
    std::wstring trimmed = TrimWideWs(rename_draft_);
    renaming_list_ = -1;
    rename_draft_.clear();
    bool taken = false;  // lists are told apart by name
    for (int i = 0; i < (int)library.lists.size(); ++i)
        taken = taken || (i != idx && EqualsIgnoreCase(library.lists[i].name, trimmed));
    if (!trimmed.empty() && idx < (int)library.lists.size() && library.lists[idx].kind == L"user" &&
        library.lists[idx].name != trimmed && !taken) {
        library.lists[idx].name = trimmed;
        ClearBrowseTileCache();
        if (action)
            *action = {Action::RenamePlaylist, idx, -1, -1, trimmed};
    }
    return true;
}

void View::CancelRename()
{
    renaming_list_ = -1;
    rename_draft_.clear();
}

void View::SetPlaylistCover(int listIndex, const std::wstring& coverPath)
{
    if (listIndex < 0 || listIndex >= (int)library.lists.size() || library.lists[listIndex].kind != L"user")
        return;
    InvalidateArt(library.lists[listIndex].cover);
    InvalidateArt(coverPath);
    library.lists[listIndex].cover = coverPath;
    ClearBrowseTileCache();
}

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

int View::LibraryListIndex() const
{
    for (int i = 0; i < (int)library.lists.size(); ++i)
        if (library.lists[i].kind == L"library")
            return i;
    return -1;
}

int View::EnsureLibraryList()
{
    int idx = LibraryListIndex();
    if (idx >= 0)
        return idx;
    auto it = std::find_if(library.lists.begin(), library.lists.end(),
                           [](const PlaylistItem& p) { return p.kind == L"browse"; });
    int insertIdx = (int)std::distance(library.lists.begin(), it);
    std::vector<int> moved(library.lists.size());
    for (int i = 0; i < (int)moved.size(); ++i)
        moved[i] = i + (i >= insertIdx);
    library.lists.insert(it, PlaylistItem{L"Your songs", L"library", {}, L"Library"});
    MoveLists(moved);
    return insertIdx;
}

int View::AddTracksToPlaylist(int listIndex, const std::vector<TrackItem>& tracks)
{
    if (listIndex < 0 || listIndex >= (int)library.lists.size())
        return 0;
    PlaylistItem& dst = library.lists[listIndex];
    std::set<std::wstring> paths;
    for (const auto& existing : dst.tracks)
        paths.insert(MusicPathKey(existing.path));
    int added = 0;
    for (const TrackItem& tr : tracks) {
        if (!tr.path.empty() && paths.insert(MusicPathKey(tr.path)).second) {
            dst.tracks.push_back(tr);
            ++added;
        }
    }
    if (added > 0) {
        ++library_version_;
        if (now_.shuffleMode == ShuffleMode::Smart && !dj_.enabled && smart_list_index_ == listIndex)
            RefreshSmartPicks(listIndex);
    }
    return added;
}

void View::OpenPlaylistPage(int listIndex)
{
    if (listIndex >= 0 && listIndex < (int)library.lists.size())
        Go(Page::Playlist, listIndex);
}

int View::DjListIndex() const
{
    for (int i = 0; i < (int)library.lists.size(); ++i)
        if (library.lists[i].kind == L"dj" && !library.lists[i].tracks.empty())
            return i;
    return -1;
}

int View::ActiveUserList() const
{
    if (active_user_list_ >= 0 && active_user_list_ < (int)library.lists.size() &&
        library.lists[active_user_list_].kind == L"user")
        return active_user_list_;
    return -1;
}

std::wstring View::NextUserPlaylistName() const
{
    for (int n = 1;; ++n) {
        std::wstring candidate = L"My Playlist " + std::to_wstring(n);
        bool taken = false;
        for (const PlaylistItem& list : library.lists) {
            if (list.name == candidate) {
                taken = true;
                break;
            }
        }
        if (!taken)
            return candidate;
    }
}

int View::CreateUserPlaylist()
{
    library.lists.push_back({NextUserPlaylistName(), L"user", {}});
    int index = (int)library.lists.size() - 1;
    active_user_list_ = index;
    return index;
}

bool View::HasTrack(int listIndex, const std::wstring& path) const
{
    if (listIndex < 0 || listIndex >= (int)library.lists.size())
        return false;
    for (const TrackItem& tr : library.lists[listIndex].tracks)
        if (tr.path == path)
            return true;
    return false;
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
            *action = {Action::ChangeSound};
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
            ++library_version_;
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
    if (menu_.open) {
        if (menu_.submenuOpen && PtInRect(&menu_.subRect, p)) {
            for (const MenuHit& item : menu_.subItems) {
                if (!PtInRect(&item.rect, p))
                    continue;
                if (item.cmd == MenuCmd::AddToPlaylist) {
                    if (!HasTrack(item.list, menu_.item.path)) {
                        library.lists[item.list].tracks.push_back(menu_.item);
                        ++library_version_;
                        *action = {Action::AddTrack, item.list, menu_.track, menu_.list, menu_.item.path};
                    }
                    CloseMenu();
                    return true;
                }
                if (item.cmd == MenuCmd::NewPlaylistWithTrack) {
                    int created = CreateUserPlaylist();
                    library.lists[created].tracks.push_back(menu_.item);
                    ++library_version_;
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
                        ++library_version_;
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
    if (sleep_menu_open_) {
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
                    ++library_version_;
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
                ++library_version_;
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
        case Nav::OpenSettings:
            Go(Page::Settings, -1);
            *action = {Action::OpenSettings};
            break;
        case Nav::OpenPhoneSync:
            Go(Page::PhoneSync, -1);
            *action = {Action::StartPhoneSync};
            break;
        case Nav::OpenStats:
            Go(Page::Stats, -1);
            stats = {};
            *action = {Action::LoadStats};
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
            SetDraggedSetting(x, y);
            *action = {Action::ChangeSound};
            return true;
        case Nav::EqualizerPreset:
            settings_.bands = kEqualizerPresets[hit.action.track].bands;
            settings_.equalizer = true;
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
        case Nav::RemovePlaylistCover:
            SetPlaylistCover(hit.action.list, L"");
            *action = {Action::RemovePlaylistCover, hit.action.list, -1, -1};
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
                    ++library_version_;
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
    return false;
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

std::wstring HomeGreeting(int hour, int weekday, int yearDay)
{
    hour = ((hour % 24) + 24) % 24;
    weekday = ((weekday % 7) + 7) % 7;
    if (weekday == 5 && hour >= 17)
        return L"Happy Friday";
    if (weekday == 6 && hour >= 5 && hour < 12)
        return L"Saturday morning";
    if (weekday == 0 && hour >= 5 && hour < 12)
        return L"Slow Sunday";
    static const std::vector<std::wstring> lateNight = {L"Late night", L"Still up?", L"Night owl hours", L"Good night"};
    static const std::vector<std::wstring> morning = {L"Good morning", L"Morning", L"Easy morning", L"Rise and shine"};
    static const std::vector<std::wstring> afternoon = {L"Good afternoon", L"Afternoon", L"Afternoon break"};
    static const std::vector<std::wstring> evening = {L"Good evening", L"Evening", L"Winding down", L"Tonight"};
    const std::vector<std::wstring>& pool = hour < 5 || hour >= 23 ? lateNight
                                            : hour < 12             ? morning
                                            : hour < 18             ? afternoon
                                                                    : evening;
    return pool[(size_t)(((yearDay % 366) + 366) % 366) % pool.size()];
}

std::wstring HomeRowTitle(int day)
{
    static const wchar_t* const kTitles[10] = {
        L"Jump back in",
        L"Get your groove back on",
        L"Let's jump in",
        L"Where were we?",
        L"Run it back",
        L"Pick up where you left off",
        L"Back for more",
        L"Your usual",
        L"Press play on these",
        L"Right where you left it",
    };
    return kTitles[((day % 10) + 10) % 10];
}

namespace {

int LocalDayNow()
{
    time_t now = time(nullptr);
    tm local{};
    if (localtime_s(&local, &now) != 0)
        return 0;
    int y = local.tm_year + 1900;
    int m = local.tm_mon + 1;
    int d = local.tm_mday;
    y -= m <= 2 ? 1 : 0;
    int era = (y >= 0 ? y : y - 399) / 400;
    int yoe = y - era * 400;
    int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

}  // namespace

int View::Greeting() const
{
    time_t now = time(nullptr);
    tm local;
    localtime_s(&local, &now);
    return local.tm_hour;
}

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

struct Painter {
    View& v;
    Graphics& g;
    const Theme& t;
    int width, height;
    int y = 0;
    int x0 = 0, cw = 0;

    const FontFamily& family{AppFont()};

    void Fill(RectF r, Rgb color, float radius)
    {
        GraphicsPath path;
        RoundPath(path, r, radius);
        SolidBrush brush(Col(color));
        g.FillPath(&brush, &path);
    }

    // Thin overlay thumb on the right edge of a scrolling area; it widens and brightens when the pointer is near it.
    void ScrollThumb(const RECT& area, int scroll, int content, int view, int* target = nullptr)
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

    void Text(const std::wstring& text, float size, bool bold, Rgb color, RectF box, StringAlignment align = StringAlignmentNear,
              StringAlignment line = StringAlignmentNear)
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

    void TextWrap(const std::wstring& text, float size, bool bold, Rgb color, RectF box,
                  StringAlignment align = StringAlignmentNear, StringAlignment line = StringAlignmentNear)
    {
        Font font(&family, size, bold ? FontStyleBold : FontStyleRegular, UnitPixel);
        StringFormat format(StringFormatFlagsLineLimit);
        format.SetTrimming(StringTrimmingEllipsisWord);
        format.SetAlignment(align);
        format.SetLineAlignment(line);
        SolidBrush brush(Col(color));
        g.DrawString(text.c_str(), -1, &font, box, &format, &brush);
    }

    float Measure(const std::wstring& text, float size, bool bold, bool trailingSpaces = false)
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
    float CaretOffset(const std::wstring& text, float size, bool bold)
    {
        return text.empty() ? 0.0f : Measure(text, size, bold, true) - (size < 20.0f ? size / 6.0f : 0.0f) + 1.0f;
    }

    // Soft drop shadow: stacked translucent shapes that fade outwards.
    void Shadow(RectF r, float radius, int spread, int alpha, float dy)
    {
        if (!v.art_)
            v.art_ = std::make_shared<ArtCache>();
        int w = (int)std::ceil(r.Width), h = (int)std::ceil(r.Height), pad = spread + 2;
        if (w <= 0 || h <= 0 || w > 8000 || h > 8000)
            return;
        int bw = w + 2 * pad, bh = h + 2 * pad + (int)std::ceil(dy);
        std::wstring key = std::to_wstring(w) + L"x" + std::to_wstring(h) + L"|" + std::to_wstring((int)(radius * 4)) + L"|" +
                           std::to_wstring(spread) + L"|" + std::to_wstring(alpha) + L"|" + std::to_wstring((int)(dy * 4));
        auto found = v.art_->shadows.find(key);
        if (found == v.art_->shadows.end()) {
            if (v.art_->shadows.size() > 2000)
                v.art_->shadows.clear();
            auto bitmap = std::make_unique<Bitmap>(bw, bh, PixelFormat32bppPARGB);
            if (bitmap->GetLastStatus() != Ok)
                return;
            Graphics sg(bitmap.get());
            sg.SetSmoothingMode(SmoothingModeAntiAlias);
            RectF local((REAL)pad, (REAL)pad, (REAL)w, (REAL)h);
            for (int i = spread; i > 0; i -= 2) {
                RectF s(local.X - i, local.Y - i + dy, local.Width + 2.0f * i, local.Height + 2.0f * i);
                int a = (int)(alpha * (1.0 - i / (double)(spread + 1)) / (spread / 2 + 1));
                GraphicsPath path;
                RoundPath(path, s, radius + i);
                SolidBrush brush(Color(std::max(1, a), 2, 5, 12));
                sg.FillPath(&brush, &path);
            }
            found = v.art_->shadows.emplace(key, std::move(bitmap)).first;
        }
        Blit(found->second.get(), (int)std::lround(r.X) - pad, (int)std::lround(r.Y) - pad);
    }

    // Soft glossy duotone from the cover family, one broad sheen from the top-left, a lit edge. No pattern, no letters.
    Image* Art(const std::wstring& path)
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
    Bitmap* Scaled(const std::wstring& path, const wchar_t* use, RectF src, int width, int height, int soften = 0)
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
    void Blit(Bitmap* bitmap, int x, int y)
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
    std::vector<std::wstring> ArtsOf(const PlaylistItem& list)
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
    bool DrawArts(const std::vector<std::wstring>& arts, RectF r)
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

    void Cover(const std::wstring& name, RectF r, float radius, const std::vector<std::wstring>& arts = {})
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

    void LikedCover(RectF r, float radius, float heartSize)
    {
        Cover(L"Liked Songs", r, radius);
        Heart(r.X + r.Width * 0.5f, r.Y + r.Height * 0.5f, heartSize, t.text, true);
    }

    void DjCover(RectF r, float radius, float iconSize)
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

    void PlayButton(RectF r, bool hover, bool playing = false, bool boneStyle = false)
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

    struct RoundPen : Pen {
        RoundPen(Rgb color, float box = 24.0f)
            : Pen(Color(255, color.r, color.g, color.b), 1.75f * (box / 24.0f))
        {
            SetStartCap(LineCapRound);
            SetEndCap(LineCapRound);
            SetLineJoin(LineJoinRound);
        }
    };

    void Heart(float cx, float cy, float size, Rgb color, bool filled, float penWidth = 1.75f)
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
    void PlayGlyph(float cx, float cy, float size, Rgb color)
    {
        float s = size * 0.38f;
        SolidBrush brush(Col(color));
        PointF tri[3] = {PointF(cx - s * 0.7f, cy - s * 1.0f), PointF(cx - s * 0.7f, cy + s * 1.0f), PointF(cx + s * 1.05f, cy)};
        g.FillPolygon(&brush, tri, 3);
    }

    void MoreDotsIcon(float cx, float cy, Rgb color, float spacing = 5.0f)
    {
        SolidBrush b(Col(color));
        for (int i = -1; i <= 1; ++i)
            g.FillEllipse(&b, cx + i * spacing - 1.5f, cy - 1.5f, 3.0f, 3.0f);
    }

    void ChevronIcon(float cx, float cy, bool right, Rgb color, float size = 12.0f)
    {
        RoundPen pen(color);
        float dx = right ? size * 0.28f : -size * 0.28f;
        PointF pts[3] = {PointF(cx - dx, cy - size * 0.48f), PointF(cx + dx, cy), PointF(cx - dx, cy + size * 0.48f)};
        g.DrawLines(&pen, pts, 3);
    }

    void CloseIcon(float cx, float cy, float radius, Rgb color)
    {
        RoundPen pen(color);
        g.DrawLine(&pen, cx - radius, cy - radius, cx + radius, cy + radius);
        g.DrawLine(&pen, cx + radius, cy - radius, cx - radius, cy + radius);
    }

    void PlusIcon(float cx, float cy, float radius, Rgb color)
    {
        RoundPen pen(color);
        g.DrawLine(&pen, cx - radius, cy, cx + radius, cy);
        g.DrawLine(&pen, cx, cy - radius, cx, cy + radius);
    }

    void CheckIcon(float cx, float cy, Rgb color)
    {
        RoundPen pen(color);
        PointF pts[3] = {PointF(cx - 5.0f, cy), PointF(cx - 1.5f, cy + 3.8f), PointF(cx + 5.2f, cy - 3.8f)};
        g.DrawLines(&pen, pts, 3);
    }

    void HomeIcon(float cx, float cy, Rgb color, bool filled)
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

    void SearchIcon(float cx, float cy, Rgb color)
    {
        RoundPen pen(color);
        g.DrawEllipse(&pen, cx - 7.0f, cy - 7.0f, 11.5f, 11.5f);
        g.DrawLine(&pen, cx + 2.8f, cy + 2.8f, cx + 7.5f, cy + 7.5f);
    }

    void BrowseIcon(float cx, float cy, Rgb color, bool filled)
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

    void LibraryCollapseIcon(float cx, float cy, Rgb color)
    {
        RoundPen pen(color);
        g.DrawLine(&pen, cx - 7.0f, cy - 7.0f, cx - 7.0f, cy + 7.0f);
        g.DrawLine(&pen, cx - 2.0f, cy - 7.0f, cx - 2.0f, cy + 7.0f);
        g.DrawLine(&pen, cx + 2.5f, cy - 6.8f, cx + 7.2f, cy + 7.0f);
    }

    void SortListIcon(float cx, float cy, Rgb color)
    {
        RoundPen pen(color);
        for (int row = -1; row <= 1; ++row) {
            float ry = cy + row * 4.5f;
            SolidBrush dot(Col(color));
            g.FillEllipse(&dot, cx - 6.8f, ry - 1.0f, 2.0f, 2.0f);
            g.DrawLine(&pen, cx - 2.5f, ry, cx + 6.5f, ry);
        }
    }

    void ClockIcon(float cx, float cy, Rgb color)
    {
        RoundPen pen(color, 18.0f);
        g.DrawEllipse(&pen, cx - 6.5f, cy - 6.5f, 13.0f, 13.0f);
        g.DrawLine(&pen, cx, cy - 3.5f, cx, cy + 0.3f);
        g.DrawLine(&pen, cx, cy + 0.3f, cx + 2.8f, cy + 1.8f);
    }

    void HeadphonesGlyph(float cx, float cy, float size, Rgb color, bool filled)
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

    void SpeakerDeviceGlyph(float cx, float cy, float size, Rgb color)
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

    void DeviceTypeIcon(float cx, float cy, float size, bool headphones, Rgb color, bool filled)
    {
        if (headphones)
            HeadphonesGlyph(cx, cy, size, color, filled);
        else
            SpeakerDeviceGlyph(cx, cy, size, color);
    }

    bool Hover(const RECT& r) const
    {
        return !v.menu_.open && !v.sleep_menu_open_ && v.drag_ == View::Drag::None && PtInRect(&r, v.mouse_) != 0;
    }

    void AddHit(RECT r, bool navigates, View::Nav nav, Action action, bool scrolls)
    {
        if (scrolls) {
            RECT clipped;
            if (!IntersectRect(&clipped, &r, &v.main_))
                return;
            r = clipped;
        }
        v.hits_.push_back({r, navigates, nav, action, scrolls});
    }

    RECT Rc(float x, float y, float w, float h) const
    {
        return RECT{(LONG)x, (LONG)y, (LONG)(x + w), (LONG)(y + h)};
    }

    void TopBar()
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
    void SidePanel(const RECT& r)
    {
        const int sw = r.right - r.left;
        int ry = r.top + 12;
        RECT closeRc = Rc((float)r.right - 44.0f, (float)ry, 32.0f, 32.0f);
        v.side_close_rect_ = closeRc;
        if (Hover(closeRc))
            Fill(F(closeRc), Mix(t.surface2, t.text, 0.08), 8.0f);
        CloseIcon((closeRc.left + closeRc.right) * 0.5f, (closeRc.top + closeRc.bottom) * 0.5f, 5.0f,
                  Hover(closeRc) ? t.text : t.subtext);
        AddHit(closeRc, true, View::Nav::CloseSideView, {}, false);

        PlaylistItem liked;
        const PlaylistItem* list = nullptr;
        std::wstring title = L"Search";
        std::vector<std::pair<int, int>> refs;
        if (v.side_view_ == View::SideView::List) {
            if (v.side_list_ == View::kLikedList) {
                liked = v.BuildLikedPlaylist();
                list = &liked;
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

    void Sidebar()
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
            v.library_collapse_rect_ = colRc;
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
        v.library_collapse_rect_ = colRc;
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

    void FillDuotone(Bitmap& dst, int w, int h, const CoverPair& pair)
    {
        Graphics dg(&dst);
        LinearGradientBrush grad(PointF(0.0f, 0.0f), PointF((REAL)w, (REAL)h), Col(pair.light), Col(pair.dark));
        grad.SetWrapMode(WrapModeTileFlipXY);
        dg.FillRectangle(&grad, 0, 0, w, h);
    }

    void BlendTileCovers(Bitmap& raw, Bitmap* bmpL, Bitmap* bmpR, int w, int h, int sideW, const CoverPair& pair)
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
    std::vector<std::wstring> TileArts(const PlaylistItem& list, std::set<std::wstring>& used)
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
    Bitmap* BrowseTile(int index, const PlaylistItem& list, const std::wstring& coverKey, const std::vector<std::wstring>& arts,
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

    void Chips(const std::vector<int>& lists, int maxVisible = -1)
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

    void ShelfHeading(const std::wstring& text, int shelfIndex = -1, bool showAllToggle = false)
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

    void Heading(const std::wstring& text, int size = 24)
    {
        Text(text, (float)size, true, t.text, RectF((REAL)x0, (REAL)y, (REAL)cw, (REAL)size + 10));
        y += size + 16;
    }

    std::wstring CoverKey(const PlaylistItem& list) const
    {
        return !list.subtitle.empty() ? list.subtitle : list.name;
    }

    std::wstring MixArtistSummary(const PlaylistItem& list) const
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

    std::wstring FormatPlaylistMeta(const PlaylistItem& list) const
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

    void SongTile(int listIndex, int trackIndex, RectF r)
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

    void Card(const std::wstring& name, const std::wstring& sub, RectF r, bool navigates, Action action, int openList,
              const std::vector<std::wstring>& arts, const std::wstring& coverName = {}, bool roundCover = false,
              View::Nav customNav = View::Nav::OpenList, const std::wstring& customArg = L"")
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

    int Columns(int minWidth, int maxColumns, int gap) const
    {
        return std::max(1, std::min(maxColumns, (cw + gap) / (minWidth + gap)));
    }

    void Cards(const std::vector<int>& lists, bool expanded)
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

    void TrackCards(int listIndex, int maxItems)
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

    void TrackRows(const std::vector<std::pair<int, int>>& refs, const PlaylistItem* overrideList = nullptr,
                   const std::vector<QueueItem>* overrideTracks = nullptr)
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

    std::vector<int> ListsOfKind(const std::vector<std::wstring>& kinds) const
    {
        std::vector<int> out;
        for (int i = 0; i < (int)v.library.lists.size(); ++i)
            for (auto& kind : kinds)
                if (v.library.lists[i].kind == kind && !v.library.lists[i].tracks.empty())
                    out.push_back(i);
        return out;
    }

    void Home()
    {
        if (cw >= 480) {
            const float addW = 104.0f;
            v.home_add_rect_ = ActionPill(v.scanning ? L"Scanning..." : L"Add music", (float)(x0 + cw) - addW, (float)y + 1.0f, addW,
                                          30.0f, View::Nav::HomeAddMenu, {});
            v.phone_sync_btn_rect_ = ActionPill(L"Sync phone", (float)(x0 + cw) - addW - 108.0f, (float)y + 1.0f, 100.0f, 30.0f,
                                                View::Nav::OpenPhoneSync, {});
            y += 48;
        }

        std::vector<int> frequent = ListsOfKind({L"frequent"});
        std::vector<int> djLists = ListsOfKind({L"dj"});
        std::vector<int> dailyMixes = ListsOfKind({L"daily", L"discover"});
        std::vector<int> moodMixes = ListsOfKind({L"mood"});
        std::vector<int> browse = ListsOfKind({L"browse"});
        std::vector<int> recent = ListsOfKind({L"recent"});
        std::vector<int> userAndLib = ListsOfKind({L"user", L"library", L"repeat"});

        std::vector<int> madeForYou;
        madeForYou.insert(madeForYou.end(), djLists.begin(), djLists.end());
        madeForYou.insert(madeForYou.end(), dailyMixes.begin(), dailyMixes.end());
        if (madeForYou.empty())
            madeForYou = moodMixes;

        if (frequent.empty() && madeForYou.empty() && moodMixes.empty() && userAndLib.empty() && browse.empty() && recent.empty()) {
            Text(L"Add songs or a music folder to start building your library.", 14.0f, false, t.subtext,
                 RectF((REAL)x0, (REAL)y, (REAL)cw, 24.0f));
            y += 40;
            return;
        }

        if (!frequent.empty()) {
            const int listIndex = frequent[0];
            const int trackCount = (int)v.library.lists[listIndex].tracks.size();
            ShelfHeading(HomeRowTitle(LocalDayNow()));
            int columns = Columns(220, 4, 8);
            float w = (float)(cw - (columns - 1) * 8) / columns;
            int count = std::min(columns, trackCount);
            for (int n = 0; n < count; ++n)
                SongTile(listIndex, n, RectF((float)x0 + n * (w + 8), (float)y, w, (REAL)kTileHeight));
            y += kTileHeight + 26;
        }

        if (!madeForYou.empty()) {
            ShelfHeading(L"Made for you", 0, (int)madeForYou.size() > Columns(kCardWidth, 8, 12));
            Cards(madeForYou, v.expanded_shelf_ == 0);
            y += 18;
        }

        const std::vector<int>& moodsList = !browse.empty() ? browse : moodMixes;
        if (!moodsList.empty()) {
            int browseCols = Columns(140, 8, 10);
            ShelfHeading(L"Moods", 1, (int)moodsList.size() > browseCols);
            Chips(moodsList, v.expanded_shelf_ == 1 ? -1 : browseCols);
            y += 24;
        }

        if (!recent.empty()) {
            ShelfHeading(L"Recently played", 2, (int)v.library.lists[recent[0]].tracks.size() > Columns(kCardWidth, 8, 12));
            TrackCards(recent[0], v.expanded_shelf_ == 2 ? kRecentCards : Columns(kCardWidth, 8, 12));
            y += 18;
        }

        std::vector<int> jumpBack = userAndLib;
        for (int idx : moodMixes)
            if (std::find(jumpBack.begin(), jumpBack.end(), idx) == jumpBack.end())
                jumpBack.push_back(idx);
        if (!jumpBack.empty()) {
            ShelfHeading(L"Your playlists", 3, (int)jumpBack.size() > Columns(kCardWidth, 8, 12));
            Cards(jumpBack, v.expanded_shelf_ == 3);
        }
    }

    void Search()
    {
        const std::wstring query = Lower(v.query_);
        if (query.empty()) {
            Heading(L"Browse all", 24);
            std::vector<int> browse = ListsOfKind({L"browse"});
            if (browse.empty())
                browse = ListsOfKind({L"mood"});
            if (browse.empty()) {
                Text(L"Mood mixes will appear once your library has songs.", 14.0f, false, t.subtext,
                     RectF((REAL)x0, (REAL)y, (REAL)cw, 24.0f));
                y += 36;
                return;
            }
            Chips(browse);
            return;
        }
        std::vector<std::wstring> words;
        std::wstringstream parts(query);
        for (std::wstring word; parts >> word;)
            words.push_back(word);
        auto matchesWords = [&](const std::wstring& hay) {
            std::wstring low = Lower(hay);
            for (const auto& w : words)
                if (low.find(w) == std::wstring::npos)
                    return false;
            return true;
        };

        std::vector<std::pair<int, int>> refs;
        std::vector<std::wstring> seen;
        int libIdx = v.LibraryListIndex();
        int firstList = libIdx >= 0 ? libIdx : 0;
        int endList = libIdx >= 0 ? libIdx + 1 : (int)v.library.lists.size();
        for (int i = firstList; i < endList; ++i) {
            if (libIdx < 0 && (v.library.lists[i].kind == L"browse" || v.library.lists[i].kind == L"frequent"))
                continue;
            for (int j = 0; j < (int)v.library.lists[i].tracks.size(); ++j) {
                const TrackItem& tr = v.library.lists[i].tracks[j];
                if (std::find(seen.begin(), seen.end(), tr.path) != seen.end())
                    continue;
                if (matchesWords(tr.title + L" " + tr.artist + L" " + tr.album + L" " + tr.genre)) {
                    seen.push_back(tr.path);
                    refs.push_back({i, j});
                }
            }
        }

        const auto matchedArtists = v.CollectArtists(matchesWords);
        const auto matchedAlbums = v.CollectAlbums([&](const std::wstring& name, const std::wstring& artist) {
            return matchesWords(name + L" " + artist);
        });

        Heading(L"Songs", 24);
        if (refs.empty()) {
            Text(L"No songs found.", 14.0f, false, t.subtext, RectF((REAL)x0, (REAL)y, (REAL)cw, 24.0f));
            y += 32;
        } else {
            TrackRows(refs);
            y += 18;
        }

        if (!matchedArtists.empty()) {
            Heading(L"Artists", 24);
            int cols = Columns(kCardWidth, 8, 12);
            float w = (float)(cw - (cols - 1) * 12) / cols;
            float h = (w - 16.0f) + 8.0f + 10.0f + 20.0f + 2.0f + 36.0f + 8.0f;
            int count = std::min<int>(cols, (int)matchedArtists.size());
            for (int n = 0; n < count; ++n) {
                const View::ArtistEntry& found = matchedArtists[n];
                Card(found.name, L"Artist", RectF((float)x0 + n * (w + 12.0f), (float)y, w, h), true, {}, -1,
                     found.cover.empty() ? std::vector<std::wstring>{} : std::vector<std::wstring>{found.cover}, found.name,
                     true, View::Nav::OpenArtist, found.name);
            }
            y += (int)h + 18;
        }

        if (!matchedAlbums.empty()) {
            Heading(L"Albums", 24);
            int cols = Columns(kCardWidth, 8, 12);
            float w = (float)(cw - (cols - 1) * 12) / cols;
            float h = (w - 16.0f) + 8.0f + 10.0f + 20.0f + 2.0f + 36.0f + 8.0f;
            int count = std::min<int>(cols, (int)matchedAlbums.size());
            for (int n = 0; n < count; ++n) {
                const View::AlbumEntry& found = matchedAlbums[n];
                Card(found.name, found.artist.empty() ? L"Album" : found.artist,
                     RectF((float)x0 + n * (w + 12.0f), (float)y, w, h), true, {}, -1,
                     found.cover.empty() ? std::vector<std::wstring>{} : std::vector<std::wstring>{found.cover}, found.name,
                     false, View::Nav::OpenAlbum, found.name);
            }
            y += (int)h + 18;
        }
    }

    void DrawPlaylist(const PlaylistItem& list, int listIndex)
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
    void RecommendedSongs(int listIndex)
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

    void PlaylistPage()
    {
        if (v.list_ < 0 || v.list_ >= (int)v.library.lists.size()) {
            Heading(L"Playlist not found", 24);
            return;
        }
        DrawPlaylist(v.library.lists[v.list_], v.list_);
    }

    void LikedPage()
    {
        PlaylistItem liked = v.BuildLikedPlaylist();
        DrawPlaylist(liked, View::kLikedList);
    }

    void AlbumPage()
    {
        PlaylistItem album = v.BuildAlbumPlaylist(v.current_album_, v.current_artist_);
        DrawPlaylist(album, View::kAlbumList);
    }

    void ArtistPage()
    {
        PlaylistItem artist = v.BuildArtistPlaylist(v.current_artist_);
        DrawPlaylist(artist, View::kArtistList);
    }

    RECT ActionPill(const wchar_t* label, float bx, float by, float bw, float bh, View::Nav nav, Action action,
                    bool selected = false)
    {
        RECT rc = Rc(bx, by, bw, bh);
        RectF rf = F(rc);
        bool hover = Hover(rc);
        Fill(rf, selected ? Theme{}.accent : hover ? Mix(t.surface2, t.text, 0.10) : t.surface2, bh * 0.5f);
        Text(label, 13.0f, true, selected ? Theme{}.accentText : hover ? t.text : Mix(t.text, t.subtext, 0.15),
             rf, StringAlignmentCenter, StringAlignmentCenter);
        AddHit(rc, true, nav, action, true);
        RECT clipped{};
        return IntersectRect(&clipped, &rc, &v.main_) ? clipped : RECT{};
    }

    RECT SettingToggleRow(const wchar_t* title, const wchar_t* subtitle, bool on, bool enabled, View::Nav nav, Action action,
                          float panelW, bool warning = false)
    {
        RECT row = Rc((float)x0, (float)y, panelW, 60.0f);
        RectF rf = F(row);
        bool hover = enabled && Hover(row);
        Fill(rf, hover ? Mix(t.surface2, t.text, 0.06) : t.surface2, 8.0f);
        Rgb titleCol = enabled ? t.text : Mix(t.surface2, t.subtext, 0.55);
        Text(title, 14.0f, true, titleCol, RectF(rf.X + 16.0f, rf.Y + 10.0f, panelW - 84.0f, 20.0f), StringAlignmentNear,
             StringAlignmentCenter);
        float subtitleX = 16.0f;
        if (warning) {  // the danger sign sits in front of the line, in the accent colour
            RECT sign = Rc(rf.X + 16.0f, rf.Y + 32.0f, 16.0f, 18.0f);
            PhosphorIcon(sign, 16.0f, t.accent, kWarningFill);
            subtitleX += 22.0f;
        }
        Text(subtitle, 13.0f, false, t.subtext, RectF(rf.X + subtitleX, rf.Y + 32.0f, panelW - 68.0f - subtitleX, 18.0f),
             StringAlignmentNear, StringAlignmentCenter);

        float sw = 40.0f, sh = 22.0f;
        float sx = rf.GetRight() - 16.0f - sw;
        float sy = rf.Y + (rf.Height - sh) * 0.5f;
        Rgb trackCol = !enabled ? Mix(t.surface, t.text, 0.08) : (on ? t.accent : Mix(t.surface, t.text, 0.18));
        Fill(RectF(sx, sy, sw, sh), trackCol, sh * 0.5f);
        float knobD = 16.0f;
        float kx = on ? (sx + sw - knobD - 3.0f) : (sx + 3.0f);
        SolidBrush knob(Col(enabled ? t.text : t.subtext));
        g.FillEllipse(&knob, kx, sy + 3.0f, knobD, knobD);

        RECT clipped{};
        IntersectRect(&clipped, &row, &v.main_);
        if (enabled)
            AddHit(row, true, nav, action, true);
        y += 68;
        return clipped;
    }

    void SettingsSectionLabel(const wchar_t* label)
    {
        Text(label, 13.0f, true, t.subtext, RectF((REAL)x0, (REAL)y, (REAL)cw, 20.0f), StringAlignmentNear, StringAlignmentCenter);
        y += 26;
    }

    void Slider(const RectF& bar, float at, bool on)
    {
        float cy = bar.Y + bar.Height * 0.5f, x = bar.X + bar.Width * at;
        Fill(RectF(bar.X, cy - 2.0f, bar.Width, 4.0f), Mix(t.surface2, t.text, 0.18), 2.0f);
        if (at > 0.0f)
            Fill(RectF(bar.X, cy - 2.0f, x - bar.X, 4.0f), on ? t.accent : t.subtext, 2.0f);
        SolidBrush knob(Col(on ? t.text : t.subtext));
        g.FillEllipse(&knob, x - 6.0f, cy - 6.0f, 12.0f, 12.0f);
    }

    void EqualizerCard(float panelW, bool enabled)
    {
        static const wchar_t* const names[10] = {L"31", L"62", L"125", L"250", L"500", L"1k", L"2k", L"4k", L"8k", L"16k"};
        bool on = enabled && v.settings_.equalizer;
        RectF card((REAL)x0, (REAL)y, panelW, 248.0f);
        Fill(card, t.surface2, 8.0f);
        float px = card.X + 16.0f, py = card.Y + 14.0f;
        for (int i = 0; i < (int)std::size(kEqualizerPresets); ++i) {
            float w = 30.0f + 7.5f * (float)wcslen(kEqualizerPresets[i].name);
            if (px + w > card.GetRight() - 16.0f)
                break;
            RECT pill = Rc(px, py, w, 28.0f);
            bool chosen = on && v.settings_.bands == kEqualizerPresets[i].bands;
            Fill(F(pill), chosen ? t.text : Mix(t.surface2, t.text, enabled && Hover(pill) ? 0.16 : 0.08), 14.0f);
            Text(kEqualizerPresets[i].name, 13.0f, false, chosen ? t.bg : enabled ? t.text : t.subtext,
                 F(pill), StringAlignmentCenter, StringAlignmentCenter);
            Action choose;
            choose.track = i;
            if (enabled)
                AddHit(pill, true, View::Nav::EqualizerPreset, choose, true);
            px += w + 8.0f;
        }
        float step = (panelW - 32.0f) / 10.0f, top = card.Y + 84.0f, height = 120.0f;
        for (int i = 0; i < 10; ++i) {
            float cx = card.X + 16.0f + step * (i + 0.5f);
            float gain = v.settings_.bands[i], mid = top + height * 0.5f;
            float ky = mid - gain / 12.0f * height * 0.5f;
            RECT area = Rc(cx - step * 0.5f, top, step, height);
            v.setting_band_rects_[i] = area;
            Fill(RectF(cx - 2.0f, top, 4.0f, height), Mix(t.surface2, t.text, 0.18), 2.0f);
            if (gain != 0.0f)
                Fill(RectF(cx - 2.0f, std::min(ky, mid), 4.0f, std::fabs(ky - mid)), on ? t.accent : t.subtext, 2.0f);
            SolidBrush knob(Col(on ? t.text : t.subtext));
            g.FillEllipse(&knob, cx - 6.0f, ky - 6.0f, 12.0f, 12.0f);
            std::wstring value = (gain > 0.0f ? L"+" : L"") + std::to_wstring((int)gain);
            Text(value, 11.0f, false, t.subtext, RectF(cx - step * 0.5f, top - 26.0f, step, 16.0f), StringAlignmentCenter,
                 StringAlignmentCenter);
            Text(names[i], 11.0f, false, t.subtext, RectF(cx - step * 0.5f, top + height + 12.0f, step, 16.0f), StringAlignmentCenter,
                 StringAlignmentCenter);
            Action drag;
            drag.track = i;
            if (enabled)
                AddHit(area, true, View::Nav::DragSetting, drag, true);
        }
        y += 256;
    }

    // The token box: with the typing it has a ring and a caret, and the token shows as dots
    RECT ScrobbleBox(const wchar_t* hint, const std::wstring& text, bool secret, bool focused, float panelW, View::Nav nav)
    {
        RECT rc = Rc((float)x0 + 16.0f, (float)y, panelW - 32.0f, 40.0f);
        RectF box = F(rc);
        Fill(box, Mix(t.surface, t.text, 0.08), 8.0f);
        if (focused) {
            Pen ring(Col(kHarbor), 1.6f);
            GraphicsPath ringPath;
            RoundPath(ringPath, box, 8.0f);
            g.DrawPath(&ring, &ringPath);
        }
        const std::wstring shown = secret ? std::wstring(text.size(), L'\x2022') : text;
        Text(text.empty() ? std::wstring(hint) : shown, 14.0f, false, text.empty() ? t.subtext : t.text,
             RectF(box.X + 12.0f, box.Y, box.Width - 24.0f, box.Height), StringAlignmentNear, StringAlignmentCenter);
        if (focused) {
            float caretX = box.X + 12.0f + std::min(box.Width - 26.0f, CaretOffset(shown, 14.0f, false));
            SolidBrush caretBrush(Col(t.text));
            g.FillRectangle(&caretBrush, caretX, box.Y + 10.0f, 2.0f, box.Height - 20.0f);
        }
        AddHit(rc, true, nav, {}, false);
        y += 48;
        RECT clipped{};
        return IntersectRect(&clipped, &rc, &v.main_) ? clipped : RECT{};
    }

    void ScrobbleSection(float panelW)
    {
        const ScrobbleState& s = v.scrobble;
        SettingsSectionLabel(L"Scrobbling");
        if (s.connected) {
            std::wstring who = s.user.empty() ? L"Sending what you play to ListenBrainz" : L"Sending what you play to ListenBrainz as " + s.user;
            v.scrobble_toggle_rect_ = SettingToggleRow(L"Scrobbling", who.c_str(), s.on, true, View::Nav::ScrobbleSetOn, {}, panelW);
            if (!s.error.empty())
                Text(s.error, 13.0f, false, t.accent, RectF((REAL)x0, (REAL)y - 4.0f, panelW, 20.0f), StringAlignmentNear,
                     StringAlignmentCenter);
            ActionPill(L"Disconnect", (float)x0, (float)y + (s.error.empty() ? 0.0f : 20.0f), 120.0f, 32.0f,
                       View::Nav::ScrobbleDisconnect, {});
            y += 50 + (s.error.empty() ? 0 : 20);
            return;
        }
        const float cardH = 176.0f;
        RectF card((REAL)x0, (REAL)y, panelW, cardH);
        Fill(card, t.surface2, 8.0f);
        Text(L"Connect ListenBrainz", 14.0f, true, t.text, RectF(card.X + 16.0f, card.Y + 10.0f, panelW - 190.0f, 20.0f),
             StringAlignmentNear, StringAlignmentCenter);
        ActionPill(L"Get my token", card.GetRight() - 16.0f - 130.0f, card.Y + 8.0f, 130.0f, 28.0f,
                   View::Nav::OpenScrobbleTokenPage, {});
        Text(L"Log in to the free ListenBrainz site, copy your user token from its settings page and paste it here.", 13.0f, false,
             t.subtext, RectF(card.X + 16.0f, card.Y + 38.0f, panelW - 32.0f, 20.0f), StringAlignmentNear, StringAlignmentCenter);
        y += 68;
        v.scrobble_token_rect_ = ScrobbleBox(L"User token", v.scrobble_token_, true, v.scrobble_focus_ == 1, panelW,
                                             View::Nav::FocusScrobbleToken);
        const bool busy = s.step == ScrobbleState::Working;
        const float bx = card.X + 16.0f, by = (float)y + 4.0f;
        RECT loginRc = Rc(bx, by, 150.0f, 32.0f);
        if (busy || v.scrobble_token_.empty()) {
            Fill(F(loginRc), Mix(t.surface2, t.text, 0.04), 16.0f);
            Text(busy ? L"Checking\x2026" : L"Connect", 13.0f, true, Mix(t.surface2, t.subtext, 0.6), F(loginRc),
                 StringAlignmentCenter, StringAlignmentCenter);
            IntersectRect(&v.scrobble_login_rect_, &loginRc, &v.main_);
        } else {
            v.scrobble_login_rect_ = ActionPill(L"Connect", bx, by, 150.0f, 32.0f, View::Nav::ScrobbleConnect,
                                                {Action::ScrobbleConnect, -1, -1, -1, v.scrobble_token_}, true);
        }
        if (!s.error.empty())
            Text(s.error, 13.0f, false, t.accent, RectF(bx + 162.0f, by, panelW - 32.0f - 162.0f, 32.0f), StringAlignmentNear,
                 StringAlignmentCenter);
        y = (int)(card.Y + cardH) + 10;
    }

    void SettingsPage()
    {
        Heading(L"Settings", 28);
        float panelW = std::min<float>(680.0f, (float)cw);

        SettingsSectionLabel(L"Playback");
        const bool effects = !v.settings_.exclusiveActive;
        if (v.settings_.ownPlayer) {
            const bool exclusiveFallback = v.settings_.exclusive && !v.settings_.exclusiveActive && v.now_.state == 2;
            const wchar_t* exclusiveHint = !v.settings_.exclusiveAvailable ? L"Unavailable (BASS WASAPI could not load)" :
                exclusiveFallback ? L"Using shared output for this song; the device won't take its format" :
                L"You will not be able to hear anything else with this on";
            v.setting_exclusive_rect_ = SettingToggleRow(
                L"Exclusive mode", exclusiveHint, v.settings_.exclusive, v.settings_.exclusiveAvailable,
                View::Nav::ToggleExclusive, {Action::ChangeSound}, panelW,
                v.settings_.exclusiveAvailable && !exclusiveFallback);
        }
        v.setting_crossfade_rect_ = SettingToggleRow(
            L"Crossfade", effects ? L"Blend tracks smoothly when switching songs" : L"Paused in exclusive mode",
            v.settings_.crossfade, effects,
            View::Nav::ToggleCrossfade, {Action::ToggleCrossfade}, panelW);
        if (v.settings_.ownPlayer) {
            RectF card((REAL)x0, (REAL)y, panelW, 48.0f);
            Fill(card, t.surface2, 8.0f);
            Text(L"Crossfade length", 14.0f, true, t.text, RectF(card.X + 16.0f, card.Y, 150.0f, 48.0f), StringAlignmentNear,
                 StringAlignmentCenter);
            Text(std::to_wstring((int)v.settings_.crossfadeSeconds) + L" s", 13.0f, false, t.subtext,
                 RectF(card.GetRight() - 56.0f, card.Y, 40.0f, 48.0f), StringAlignmentFar, StringAlignmentCenter);
            RECT bar = Rc(card.X + 180.0f, card.Y + 14.0f, panelW - 250.0f, 20.0f);
            v.setting_fade_rect_ = bar;
            Slider(F(bar), (float)((v.settings_.crossfadeSeconds - 1.0) / 11.0), effects && v.settings_.crossfade);
            Action drag;
            drag.track = 10;
            if (effects)
                AddHit(bar, true, View::Nav::DragSetting, drag, true);
            y += 56;
            SettingToggleRow(L"Normalize volume",
                             effects ? L"Makes sure all songs play at the same volume" : L"Paused in exclusive mode",
                             v.settings_.levelling, effects,
                             View::Nav::ToggleLevelling, {Action::ChangeSound}, panelW);
        }
        v.setting_equalizer_rect_ = SettingToggleRow(
            L"Equalizer", !effects ? L"Paused in exclusive mode" :
            v.settings_.ownPlayer ? L"Shape the sound with the sliders below" : L"Use player equalizer settings",
            v.settings_.equalizer, effects, View::Nav::ToggleEqualizer, {Action::ToggleEqualizer}, panelW);
        if (v.settings_.ownPlayer)
            EqualizerCard(panelW, effects);
        y += 10;

        SettingsSectionLabel(L"Midnight");
        v.setting_dj_rect_ = {};
        if (v.settings_.dj)
            v.setting_dj_rect_ = SettingToggleRow(
                L"Midnight DJ", v.dj_.ready ? L"Voice intros and curated sets" : L"Loading DJ assets...", v.dj_.enabled,
                v.dj_.ready, View::Nav::ToggleDj, {Action::ToggleDj}, panelW);
        v.setting_animations_rect_ = SettingToggleRow(
            L"Animations", L"Fade and slide transitions between screens", v.settings_.animations, true,
            View::Nav::ToggleAnimations, {Action::ToggleAnimations}, panelW);
        v.setting_discord_rect_ = SettingToggleRow(
            L"Discord status", L"Share current song activity in Discord", v.settings_.discord, true,
            View::Nav::ToggleDiscord, {Action::ToggleDiscord}, panelW);
        if (v.settings_.ownPlayer)
            v.setting_visualizer_rect_ = SettingToggleRow(
                L"Visualizer", L"Bars and pictures that move with the music", v.settings_.visualizer, true,
                View::Nav::ToggleVisualizer, {Action::ToggleVisualizer}, panelW);
        if (v.settings_.ownPlayer && v.settings_.visualizer) {
            RectF card((REAL)x0, (REAL)y, panelW, 48.0f);
            Fill(card, t.surface2, 8.0f);
            Text(L"Visualizer sync", 14.0f, true, t.text, RectF(card.X + 16.0f, card.Y, 150.0f, 48.0f), StringAlignmentNear,
                 StringAlignmentCenter);
            const int ms = v.settings_.visualizerSync;
            Text((ms > 0 ? L"+" : L"") + std::to_wstring(ms) + L" ms", 13.0f, false, t.subtext,
                 RectF(card.GetRight() - 70.0f, card.Y, 54.0f, 48.0f), StringAlignmentFar, StringAlignmentCenter);
            RECT bar = Rc(card.X + 180.0f, card.Y + 14.0f, panelW - 264.0f, 20.0f);
            v.setting_sync_rect_ = bar;
            Slider(F(bar), (float)((ms + 60) / 180.0), true);
            Action drag;
            drag.track = 11;
            AddHit(bar, true, View::Nav::DragSetting, drag, true);
            y += 56;
        }
        v.setting_online_rect_ = SettingToggleRow(
            L"Online lookups", L"Find missing covers, lyrics and song facts on the web", v.settings_.online, true,
            View::Nav::ToggleOnline, {Action::ToggleOnline}, panelW);
        y += 10;

        float btnW = 108.0f;
        Text(L"Library folders", 13.0f, true, t.subtext, RectF((REAL)x0, (REAL)y, panelW - btnW - 12.0f, 20.0f),
             StringAlignmentNear, StringAlignmentCenter);
        Text(L"Folders scanned for Your songs and mixes", 13.0f, false, t.subtext,
             RectF((REAL)x0, (REAL)y + 19.0f, panelW - btnW - 12.0f, 18.0f), StringAlignmentNear, StringAlignmentCenter);
        v.setting_add_folder_rect_ = ActionPill(L"Add folder", (float)x0 + panelW - btnW, (float)y + 2.0f, btnW, 32.0f,
                                                View::Nav::AddMusicFolder, {Action::AddMusicFolder});
        y += 44;

        int dirCount = (int)v.settings_.musicDirs.size();
        float cardH = dirCount > 0 ? (float)dirCount * 46.0f : 48.0f;
        RectF card((REAL)x0, (REAL)y, panelW, cardH);
        Fill(card, t.surface2, 8.0f);
        if (dirCount == 0) {
            Text(L"No folders added yet.", 13.0f, false, t.subtext, RectF(card.X + 16.0f, card.Y, panelW - 32.0f, cardH),
                 StringAlignmentNear, StringAlignmentCenter);
        } else {
            for (int i = 0; i < dirCount; ++i) {
                float ry = card.Y + i * 46.0f;
                if (i > 0) {
                    Pen sep(Col(Mix(t.surface2, t.text, 0.08)), 1.0f);
                    g.DrawLine(&sep, card.X + 14.0f, ry, card.GetRight() - 14.0f, ry);
                }
                Text(v.settings_.musicDirs[i], 13.0f, false, t.text,
                     RectF(card.X + 16.0f, ry, std::max(40.0f, panelW - 116.0f), 46.0f), StringAlignmentNear, StringAlignmentCenter);
                v.setting_remove_folder_rects_.push_back(ActionPill(L"Remove", card.GetRight() - 88.0f, ry + 9.0f, 74.0f, 28.0f,
                                                                    View::Nav::RemoveMusicFolder,
                                                                    {Action::RemoveMusicFolder, -1, i, -1}));
            }
        }
        y += (int)cardH + 18;

        if (v.settings_.ownPlayer) {
            SettingsSectionLabel(L"Sound output");
            RectF card((REAL)x0, (REAL)y, panelW, 60.0f);
            Fill(card, t.surface2, 8.0f);
            Text(L"Playing on", 14.0f, true, t.text, RectF(card.X + 16.0f, card.Y + 10.0f, panelW - 140.0f, 20.0f),
                 StringAlignmentNear, StringAlignmentCenter);
            Text(FriendlyOutputName(v.current_output_), 13.0f, false, t.subtext,
                 RectF(card.X + 16.0f, card.Y + 32.0f, panelW - 140.0f, 18.0f), StringAlignmentNear, StringAlignmentCenter);
            ActionPill(L"Change", card.GetRight() - 100.0f, card.Y + 14.0f, 84.0f, 32.0f, View::Nav::ToggleConnectPanel, {});
            y += 78;
            SettingsSectionLabel(L"System");
            SettingToggleRow(L"Start with Windows", L"Open Midnight when you sign in", v.settings_.startWithWindows, true,
                             View::Nav::ToggleStartWithWindows, {Action::ChangeSound}, panelW);
        }
        y += 10;
        ScrobbleSection(panelW);
    }

    void VisualizerPage()
    {
        RectF card((REAL)x0, (REAL)y, (REAL)cw, std::max(120.0f, (REAL)(v.main_.bottom - kPad - y)));
        Fill(card, Rgb{0, 0, 0}, 8.0f);
        if (!v.settings_.visualizer)
            Text(L"The visualizer is off. You can turn it on in Settings.", 14.0f, false, t.subtext, card, StringAlignmentCenter,
                 StringAlignmentCenter);
        else {
            // The sync slider sits under the picture, so the timing can be set while watching it move
            const float strip = 44.0f, base = card.GetBottom() - strip;
            v.spectrum_rects_[2] = Rc(card.X + 8.0f, card.Y + 8.0f, card.Width - 16.0f, card.Height - 16.0f - strip);
            Text(L"Visualizer sync", 13.0f, true, t.text, RectF(card.X + 16.0f, base, 130.0f, strip), StringAlignmentNear,
                 StringAlignmentCenter);
            const int ms = v.settings_.visualizerSync;
            Text((ms > 0 ? L"+" : L"") + std::to_wstring(ms) + L" ms", 13.0f, false, t.subtext,
                 RectF(card.GetRight() - 80.0f, base, 64.0f, strip), StringAlignmentFar, StringAlignmentCenter);
            RECT bar = Rc(card.X + 160.0f, base + 12.0f, std::max(60.0f, card.Width - 260.0f), 20.0f);
            v.setting_sync_rect_ = bar;
            Slider(F(bar), (float)((ms + 60) / 180.0), true);
            Action drag;
            drag.track = 11;
            AddHit(bar, true, View::Nav::DragSetting, drag, true);
        }
        y = v.main_.top;  // the page fills the panel and never scrolls
    }

    void StatsPage()
    {
        Heading(L"Listening stats", 28);
        const wchar_t* tabs[] = {L"Week", L"Month", L"Year", L"All time"};
        float tabW = std::min(88.0f, (cw - 18.0f) / 4);
        const ListeningStats& stats = v.stats;
        for (int i = 0; i < 4; ++i)
            v.stats_tab_rects_[i] = ActionPill(tabs[i], x0 + i * (tabW + 6.0f), (float)y, tabW, 32.0f,
                                             View::Nav::SelectStatsPeriod, {Action::None, i}, i == v.stats_period_);
        y += 52;
        if (stats.step != ListeningStats::Ready) {
            const wchar_t* message = stats.step == ListeningStats::Failed ?
                L"Couldn't load listening stats. Select a tab to try again." : L"Loading your stats...";
            TextWrap(message, 15.0f, false, t.subtext, RectF((REAL)x0, (REAL)y, (REAL)cw, 54.0f));
            y += 54;
            return;
        }

        std::wostringstream hours;
        hours.imbue(std::locale::classic());
        hours << std::fixed << std::setprecision(1) << stats.minutes / 60.0;
        const std::wstring totals[] = {hours.str(), std::to_wstring(stats.plays), std::to_wstring(stats.skips),
                                       std::to_wstring(stats.songs)};
        const wchar_t* labels[] = {L"Hours listened", L"Plays", L"Skips", L"Songs"};
        int columns = cw >= 440 ? 4 : 2;
        float cardW = (cw - 12.0f * (columns - 1)) / columns;
        for (int i = 0; i < 4; ++i) {
            RectF card(x0 + (i % columns) * (cardW + 12), (REAL)(y + (i / columns) * 86), cardW, 74.0f);
            Fill(card, t.surface2, 8.0f);
            Text(totals[i], 27.0f, true, t.text, RectF(card.X + 10, card.Y + 7, cardW - 20, 34));
            Text(labels[i], 13.0f, false, t.subtext, RectF(card.X + 10, card.Y + 43, cardW - 20, 20));
        }
        y += (4 / columns) * 86 + 10;

        if (stats.allPlays < 10) {
            v.stats_empty_rect_ = Rc((float)x0, (float)y, (float)cw, 54.0f);
            TextWrap(L"You gotta listen more before knowing about these!", 15.0f, false, t.subtext, F(v.stats_empty_rect_));
            y += 54;
            return;
        }

        if (stats.plays == 0) {
            Text(L"No plays in this period.", 14.0f, false, t.subtext, RectF((REAL)x0, (REAL)y, (REAL)cw, 26.0f));
            y += 26;
            return;
        }

        const wchar_t* headings[] = {L"Top artists", L"Top songs", L"Top genres"};
        bool sideBySide = cw >= 690;
        float width = sideBySide ? (cw - 40.0f) / 3 : (float)cw;
        float bottom = (float)y;
        for (int i = 0; i < 3; ++i) {
            float x = x0 + (sideBySide ? i * (width + 20) : 0);
            float top = sideBySide ? (float)y : bottom;
            Text(headings[i], 19.0f, true, t.text, RectF(x, top, width - 44, 30));
            Text(L"Plays", 12.0f, false, t.subtext, RectF(x + width - 44, top, 44, 30),
                 StringAlignmentFar, StringAlignmentCenter);
            top += 35;
            const auto& rows = stats.rankings[i];
            if (rows.empty()) {
                Text(L"No data for this period", 13.0f, false, t.subtext, RectF(x, top, width, 28));
                top += 28;
            }
            for (size_t rank = 0; rank < rows.size(); ++rank) {
                const auto& row = rows[rank];
                auto plays = std::to_wstring(row.plays);
                float playsW = std::max(36.0f, Measure(plays, 13.0f, false) + 4.0f);
                Text(std::to_wstring(rank + 1), 13.0f, false, t.subtext, RectF(x, top, 22, 30),
                     StringAlignmentNear, StringAlignmentCenter);
                Text(row.name, 14.0f, false, t.text, RectF(x + 28, top, width - playsW - 36, 30),
                     StringAlignmentNear, StringAlignmentCenter);
                Text(plays, 13.0f, false, t.subtext, RectF(x + width - playsW, top, playsW, 30),
                     StringAlignmentFar, StringAlignmentCenter);
                top += 30;
            }
            bottom = std::max(bottom, top + 14);
        }
        y = (int)bottom;
    }

    void PhoneSyncPage()
    {
        const PhoneSyncState& sync = v.phone_sync;
        Heading(L"Sync with your phone", 28);
        auto line = [&](const wchar_t* text, Rgb color) {
            TextWrap(text, 14.0f, false, color, RectF((REAL)x0, (REAL)y, (REAL)std::min(cw, 620), 40.0f));
            y += Measure(text, 14.0f, false) > (float)std::min(cw, 620) ? 46 : 26;
        };
        auto button = [&](const wchar_t* label) {
            y += 10;
            v.phone_sync_action_rect_ = ActionPill(label, (float)x0, (float)y, 120.0f, 32.0f, View::Nav::OpenPhoneSync, {});
            y += 44;
        };
        if (sync.step == PhoneSyncState::Ready) {
            line(L"On your phone, open Midnight, then Settings, then Phone sync.", t.text);
            line(L"First time: type this code there. After that, just tap Sync on the phone.", t.text);
            line(L"Your phone and this PC must be on the same home network.", t.subtext);
            y += 10;
            std::wstring code = sync.code.substr(0, 5) + L" " + sync.code.substr(5);
            RectF card((REAL)x0, (REAL)y, Measure(code, 40.0f, true) + 64.0f, 88.0f);
            Fill(card, t.surface2, 8.0f);
            Text(code, 40.0f, true, t.text, card, StringAlignmentCenter, StringAlignmentCenter);
            y += 100;
        } else if (sync.step == PhoneSyncState::Done) {
            line(L"Sync complete.", t.text);
            button(L"Sync again");
        } else if (sync.step == PhoneSyncState::Stopped) {
            line(L"Syncing was turned off: no phone connected, or the code was wrong too often.", t.text);
            button(L"Try again");
        } else if (sync.step == PhoneSyncState::Failed) {
            line(L"Phone sync could not start. Midnight may already be syncing in another window.", t.text);
            button(L"Try again");
        } else {
            line(L"Getting ready", t.subtext);
        }
    }

    void DjPage(int risePx)
    {
        int mainW = std::max(120, (int)(v.main_.right - v.main_.left));
        int mainH = std::max(200, (int)(v.main_.bottom - v.main_.top));
        float cx = (float)v.main_.left + (float)mainW * 0.5f;
        int effCw = std::max(80, mainW - 2 * kPad);

        int topY = v.main_.top + kPad + risePx;
        v.dj_back_rect_ = v.back_btn_rect_;
        Text(L"DJ", 28.0f, true, t.text, RectF((REAL)x0, (REAL)topY, (REAL)effCw, 34.0f), StringAlignmentNear, StringAlignmentNear);
        Text(L"Midnight", 13.0f, false, t.subtext, RectF((REAL)x0, (REAL)topY + 34.0f, (REAL)effCw, 18.0f),
             StringAlignmentNear, StringAlignmentNear);

        float headerBottom = (float)topY + 56.0f;
        float bottomPad = std::min(24.0f, std::max(12.0f, (float)mainH * 0.04f));
        float bigDiam = std::min(58.0f, std::max(44.0f, (float)mainH * 0.105f));
        float offDiam = (float)std::round(bigDiam * 0.64f);
        float gapArtToText = mainH >= 540 ? 22.0f : 14.0f;
        float gapTextToBtn = mainH >= 540 ? 20.0f : 12.0f;
        float titleSize = mainH >= 540 ? 22.0f : 18.0f;
        float artistSize = mainH >= 540 ? 14.0f : 13.0f;
        float titleH = titleSize + 6.0f;
        float artistH = artistSize + 6.0f;
        float textBlockH = titleH + 2.0f + artistH;

        float topStart = headerBottom + (mainH >= 540 ? 12.0f : 6.0f);
        float bottomLimit = (float)v.main_.bottom + (float)risePx - bottomPad;
        float availH = bottomLimit - topStart - gapArtToText - textBlockH - gapTextToBtn - bigDiam;
        float availW = (float)effCw - 44.0f;
        float artSize = std::max(88.0f, std::min({284.0f, availW, availH}));
        float contentH = artSize + gapArtToText + textBlockH + gapTextToBtn + bigDiam;
        float slack = std::max(0.0f, (bottomLimit - topStart) - contentH);
        float artY = topStart + (float)std::floor(slack * 0.38f);
        RectF artRect(cx - artSize * 0.5f, artY, artSize, artSize);

        bool hasTrack = !v.now_.path.empty() || !v.now_.title.empty();
        std::wstring title = hasTrack ? (!v.now_.title.empty() ? v.now_.title : FileNameOf(v.now_.path)) : std::wstring(L"DJ");
        std::wstring art = hasTrack ? v.FindTrackArt(v.now_.path) : std::wstring();
        std::vector<std::wstring> arts;
        if (!art.empty())
            arts.push_back(art);
        bool speaking = v.dj_.enabled && v.dj_.speaking;

        Cover(title, artRect, 8.0f, arts);
        if (!v.dj_.enabled) {
            GraphicsPath dimPath;
            RoundPath(dimPath, artRect, 8.0f);
            SolidBrush dimBrush(Col(t.surface, 88));
            g.FillPath(&dimBrush, &dimPath);
        }
        if (speaking) {
            RectF frame(artRect.X - 4.0f, artRect.Y - 4.0f, artRect.Width + 8.0f, artRect.Height + 8.0f);
            GraphicsPath fp;
            RoundPath(fp, frame, 10.0f);
            Pen borderPen(Col(t.accent), 2.0f);
            g.DrawPath(&borderPen, &fp);
        }

        float textY = artRect.GetBottom() + gapArtToText;
        float textW = std::min(560.0f, (float)effCw);
        if (hasTrack) {
            Rgb titleCol = v.dj_.enabled ? t.text : Mix(t.text, t.subtext, 0.30);
            Text(title, titleSize, true, titleCol, RectF(cx - textW * 0.5f, textY, textW, titleH),
                 StringAlignmentCenter, StringAlignmentCenter);
            if (!v.now_.artist.empty()) {
                Text(v.now_.artist, artistSize, false, t.subtext,
                     RectF(cx - textW * 0.5f, textY + titleH + 2.0f, textW, artistH),
                     StringAlignmentCenter, StringAlignmentCenter);
            }
        }

        float btnY = textY + textBlockH + gapTextToBtn;
        RECT djRc = Rc(cx - bigDiam * 0.5f, btnY, bigDiam, bigDiam);
        bool djReady = v.dj_.ready;
        bool djHover = djReady && Hover(djRc);
        RectF djF = F(djRc);
        {
            Rgb discCol = !djReady ? Mix(t.surface2, t.accent, 0.30)
                                   : (djHover ? Mix(t.accent, t.text, 0.14) : t.accent);
            SolidBrush disc(Col(discCol));
            g.FillEllipse(&disc, djF);
        }
        {
            Rgb ink = djReady ? t.accentText : Mix(t.surface2, t.subtext, 0.65);
            HeadphonesGlyph(djF.X + djF.Width * 0.5f, djF.Y + djF.Height * 0.5f, bigDiam * 0.48f, ink, true);
        }
        if (djReady) {
            if (v.dj_.enabled)
                AddHit(djRc, false, View::Nav::Home, {Action::Next}, true);
            else
                AddHit(djRc, true, View::Nav::ActivateDj, {Action::ActivateDj, v.DjListIndex(), 0, -1}, true);
            RECT clipped{};
            v.dj_next_rect_ = IntersectRect(&clipped, &djRc, &v.main_) ? clipped : RECT{};
        }

        if (v.dj_.enabled) {
            float offGap = std::min(18.0f, std::max(10.0f, (float)effCw * 0.04f));
            float offX = djF.GetRight() + offGap;
            float offY = djF.Y + (bigDiam - offDiam) * 0.5f;
            RECT offRc = Rc(offX, offY, offDiam, offDiam);
            RectF offF = F(offRc);
            bool offHover = Hover(offRc);
            SolidBrush offBg(Col(offHover ? Mix(t.surface2, t.text, 0.14) : t.surface2));
            g.FillEllipse(&offBg, offF);
            float px = offF.X + offF.Width * 0.5f;
            float py = offF.Y + offF.Height * 0.5f;
            float ps = offDiam / 38.0f;
            Pen pwrPen(Col(offHover ? t.text : t.subtext), 1.8f);
            pwrPen.SetStartCap(LineCapRound);
            pwrPen.SetEndCap(LineCapRound);
            g.DrawArc(&pwrPen, px - 6.5f * ps, py - 5.5f * ps, 13.0f * ps, 13.0f * ps, -50.0f, 280.0f);
            g.DrawLine(&pwrPen, px, py - 7.8f * ps, px, py - 0.5f * ps);
            AddHit(offRc, true, View::Nav::DeactivateDj, {Action::ToggleDj, -1, -1, -1}, true);
            RECT clipped{};
            v.dj_off_rect_ = IntersectRect(&clipped, &offRc, &v.main_) ? clipped : RECT{};
        }
        y = (int)(btnY + bigDiam);
    }

    void DrawMenuPanel(const RECT& panelRect, const std::vector<View::MenuHit>& items, bool isSub)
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

    void ContextMenu()
    {
        if (!v.menu_.open)
            return;
        DrawMenuPanel(v.menu_.mainRect, v.menu_.mainItems, false);
        if (v.menu_.submenuOpen)
            DrawMenuPanel(v.menu_.subRect, v.menu_.subItems, true);
    }

    void DrawSlider(float left, float width, float cy, double fraction, Rgb fillColor, bool active, bool showThumb)
    {
        float h = 4.0f;
        float top = cy - h * 0.5f;
        RectF track(left, top, width, h);
        Fill(track, Mix(t.surface2, t.text, 0.16), h * 0.5f);
        double frac = std::max(0.0, std::min(1.0, fraction));
        float fillW = (float)(width * frac);
        if (fillW > 0.5f)
            Fill(RectF(left, top, fillW, h), fillColor, h * 0.5f);
        if (showThumb && active) {
            float d = 12.0f;
            SolidBrush knob(Col(t.text));
            g.FillEllipse(&knob, left + fillW - d * 0.5f, cy - d * 0.5f, d, d);
        }
    }

    void SpeakerIcon(float cx, float cy, float volume, Rgb color)
    {
        PointF body[6] = {
            PointF(cx - 6.5f, cy - 2.6f), PointF(cx - 3.2f, cy - 2.6f), PointF(cx + 0.8f, cy - 5.6f),
            PointF(cx + 0.8f, cy + 5.6f), PointF(cx - 3.2f, cy + 2.6f), PointF(cx - 6.5f, cy + 2.6f),
        };
        SolidBrush brush(Col(color));
        g.FillPolygon(&brush, body, 6);
        RoundPen pen(color, 22.0f);
        if (volume <= 0.01f) {
            g.DrawLine(&pen, cx + 3.2f, cy - 2.4f, cx + 7.2f, cy + 2.4f);
            g.DrawLine(&pen, cx + 7.2f, cy - 2.4f, cx + 3.2f, cy + 2.4f);
        } else {
            g.DrawArc(&pen, cx - 1.0f, cy - 3.6f, 6.4f, 7.2f, -52.0f, 104.0f);
            if (volume > 0.5f)
                g.DrawArc(&pen, cx - 1.5f, cy - 6.0f, 10.6f, 12.0f, -52.0f, 104.0f);
        }
    }

    void ShuffleIcon(float cx, float cy, Rgb color, bool smart = false)
    {
        RoundPen pen(color, 22.0f);
        PointF up[4] = {PointF(cx - 6.5f, cy + 4.0f), PointF(cx - 2.6f, cy + 4.0f), PointF(cx + 2.6f, cy - 4.0f), PointF(cx + 6.2f, cy - 4.0f)};
        PointF down[4] = {PointF(cx - 6.5f, cy - 4.0f), PointF(cx - 2.6f, cy - 4.0f), PointF(cx + 2.6f, cy + 4.0f), PointF(cx + 6.2f, cy + 4.0f)};
        g.DrawLines(&pen, up, 4);
        g.DrawLines(&pen, down, 4);
        PointF upHead[3] = {PointF(cx + 3.8f, cy - 6.2f), PointF(cx + 6.5f, cy - 4.0f), PointF(cx + 3.8f, cy - 1.8f)};
        PointF downHead[3] = {PointF(cx + 3.8f, cy + 1.8f), PointF(cx + 6.5f, cy + 4.0f), PointF(cx + 3.8f, cy + 6.2f)};
        g.DrawLines(&pen, upHead, 3);
        g.DrawLines(&pen, downHead, 3);
        if (smart) {
            RoundPen plusPen(color, 20.0f);
            float px = cx + 8.5f, py = cy - 6.5f;
            g.DrawLine(&plusPen, px - 2.4f, py, px + 2.4f, py);
            g.DrawLine(&plusPen, px, py - 2.4f, px, py + 2.4f);
        }
    }

    void RepeatIcon(float cx, float cy, Rgb color)
    {
        RoundPen pen(color, 22.0f);
        GraphicsPath topPath;
        topPath.AddLine(cx - 6.0f, cy - 0.5f, cx - 6.0f, cy - 2.0f);
        topPath.AddArc(cx - 6.0f, cy - 4.0f, 4.0f, 4.0f, 180.0f, 90.0f);
        topPath.AddLine(cx - 4.0f, cy - 4.0f, cx + 5.6f, cy - 4.0f);
        g.DrawPath(&pen, &topPath);
        PointF topHead[3] = {PointF(cx + 3.4f, cy - 6.2f), PointF(cx + 6.0f, cy - 4.0f), PointF(cx + 3.4f, cy - 1.8f)};
        g.DrawLines(&pen, topHead, 3);

        GraphicsPath botPath;
        botPath.AddLine(cx + 6.0f, cy + 0.5f, cx + 6.0f, cy + 2.0f);
        botPath.AddArc(cx + 2.0f, cy, 4.0f, 4.0f, 0.0f, 90.0f);
        botPath.AddLine(cx + 4.0f, cy + 4.0f, cx - 5.6f, cy + 4.0f);
        g.DrawPath(&pen, &botPath);
        PointF botHead[3] = {PointF(cx - 3.4f, cy + 1.8f), PointF(cx - 6.0f, cy + 4.0f), PointF(cx - 3.4f, cy + 6.2f)};
        g.DrawLines(&pen, botHead, 3);
    }

    void ConnectDevicesIcon(float cx, float cy, Rgb color, bool filled)
    {
        RoundPen pen(color, 22.0f);
        GraphicsPath screen;
        RoundPath(screen, RectF(cx - 7.5f, cy - 5.2f, 9.2f, 7.2f), 1.4f);
        if (filled) {
            SolidBrush fill(Col(color));
            g.FillPath(&fill, &screen);
        } else {
            g.DrawPath(&pen, &screen);
        }
        g.DrawLine(&pen, cx - 2.9f, cy + 2.2f, cx - 2.9f, cy + 4.8f);
        g.DrawLine(&pen, cx - 5.2f, cy + 4.8f, cx - 0.6f, cy + 4.8f);
        GraphicsPath speaker;
        RoundPath(speaker, RectF(cx + 3.2f, cy - 4.2f, 4.8f, 9.2f), 1.3f);
        g.DrawPath(&pen, &speaker);
        SolidBrush cone(Col(color));
        g.FillEllipse(&cone, cx + 4.7f, cy + 1.0f, 1.8f, 1.8f);
    }

    void QueueIcon(float cx, float cy, Rgb color, bool filled)
    {
        RoundPen pen(color, 22.0f);
        if (filled) {
            SolidBrush tri(Col(color));
            PointF pts[3] = {PointF(cx - 6.2f, cy - 6.0f), PointF(cx - 6.2f, cy - 1.5f), PointF(cx - 2.4f, cy - 3.75f)};
            g.FillPolygon(&tri, pts, 3);
            g.DrawLine(&pen, cx - 0.5f, cy - 3.8f, cx + 6.2f, cy - 3.8f);
            g.DrawLine(&pen, cx - 6.0f, cy + 0.5f, cx + 6.2f, cy + 0.5f);
            g.DrawLine(&pen, cx - 6.0f, cy + 4.8f, cx + 3.5f, cy + 4.8f);
        } else {
            g.DrawLine(&pen, cx - 6.0f, cy - 4.5f, cx + 6.0f, cy - 4.5f);
            g.DrawLine(&pen, cx - 6.0f, cy + 0.0f, cx + 6.0f, cy + 0.0f);
            g.DrawLine(&pen, cx - 6.0f, cy + 4.5f, cx + 3.0f, cy + 4.5f);
        }
    }

    void MicIcon(float cx, float cy, Rgb color, bool filled)
    {
        RoundPen pen(color, 22.0f);
        GraphicsPath capsule;
        RoundPath(capsule, RectF(cx - 2.6f, cy - 6.8f, 5.2f, 8.6f), 2.6f);
        if (filled) {
            SolidBrush b(Col(color));
            g.FillPath(&b, &capsule);
        } else {
            g.DrawPath(&pen, &capsule);
        }
        g.DrawArc(&pen, cx - 5.2f, cy - 4.5f, 10.4f, 8.8f, 0.0f, 180.0f);
        g.DrawLine(&pen, cx, cy + 4.3f, cx, cy + 7.2f);
        g.DrawLine(&pen, cx - 3.0f, cy + 7.2f, cx + 3.0f, cy + 7.2f);
    }

    void NowPlayingViewIcon(float cx, float cy, Rgb color, bool active)
    {
        RoundPen pen(color, 22.0f);
        GraphicsPath box;
        RoundPath(box, RectF(cx - 7.5f, cy - 5.5f, 15.0f, 11.0f), 2.0f);
        g.DrawPath(&pen, &box);
        if (active) {
            SolidBrush stripe(Col(color));
            g.FillRectangle(&stripe, cx + 1.8f, cy - 3.8f, 4.2f, 7.6f);
        } else {
            PlayGlyph(cx - 1.5f, cy, 7.5f, color);
        }
    }

    void MoonIcon(float cx, float cy, Rgb color, bool filled)
    {
        GraphicsPath moon;
        moon.AddBezier(cx + 1.5f, cy - 6.5f, cx - 6.5f, cy - 5.5f, cx - 6.5f, cy + 5.5f, cx + 1.5f, cy + 6.5f);
        moon.AddBezier(cx + 1.5f, cy + 6.5f, cx + 4.5f, cy + 6.3f, cx + 6.2f, cy + 4.2f, cx + 6.0f, cy + 2.0f);
        moon.AddBezier(cx + 6.0f, cy + 2.0f, cx + 1.0f, cy + 3.0f, cx - 1.2f, cy - 1.5f, cx + 1.5f, cy - 6.5f);
        moon.CloseFigure();
        if (filled) {
            SolidBrush brush(Col(color));
            g.FillPath(&brush, &moon);
        } else {
            RoundPen pen(color, 22.0f);
            g.DrawPath(&pen, &moon);
        }
    }

    void NowPlayingBar()
    {
        RECT bar = v.now_bar_rect_;
        int barW = bar.right - bar.left;
        int barH = bar.bottom - bar.top;
        if (barW <= 40 || barH <= 20)
            return;

        // Drawn directly on the window Ink ground (no panel box or shadow).
        bool showStrip = v.ShowOutputStrip() && barH >= kNowBarHeight + kOutputStripHeight;
        int controlsH = showStrip ? (barH - kOutputStripHeight) : barH;
        float barTop = (float)bar.top;
        const int rightIconsW = 232;
        const int minVolumeW = 56;
        const int rightGap = 16;
        const int edge = 8;
        int midpoint = bar.left + barW / 2;
        int maxCenterRight = bar.right - edge - rightIconsW - minVolumeW - rightGap;
        int centerW = std::min(std::clamp(barW * 38 / 100, 240, 440), std::max(240, 2 * (maxCenterRight - midpoint)));
        int cx = std::min(midpoint, maxCenterRight - (centerW + 1) / 2);
        int centerLeft = cx - centerW / 2;
        int centerRight = centerLeft + centerW;

        bool hasTrack = !v.now_.path.empty() || !v.now_.title.empty();
        float coverSize = 56.0f;
        float coverX = (float)bar.left + 8.0f;
        float coverY = barTop + (controlsH - coverSize) * 0.5f;
        float textLeft = coverX + coverSize + 12.0f;
        float zoneRight = (float)(centerLeft - 16);
        float zoneW = std::max(0.0f, zoneRight - textLeft);

        if (hasTrack) {
            std::wstring art = v.FindTrackArt(v.now_.path);
            std::wstring displayTitle = !v.now_.title.empty() ? v.now_.title : FileNameOf(v.now_.path);
            Cover(displayTitle, RectF(coverX, coverY, coverSize, coverSize), 4.0f,
                  art.empty() ? std::vector<std::wstring>{} : std::vector<std::wstring>{art});

            const float heartHit = 32.0f;
            const float heartGap = 6.0f;
            bool canHeart = !v.now_.path.empty() && zoneW >= heartHit + 16.0f;
            float maxTextW = canHeart ? (zoneW - heartGap - heartHit) : zoneW;
            float titleW = Measure(displayTitle, 14.0f, true);
            float artistW = !v.now_.artist.empty() ? Measure(v.now_.artist, 12.0f, false) : 0.0f;
            float blockW = std::ceil(std::max(titleW, artistW)) + 2.0f;
            float textW = canHeart ? std::min(maxTextW, blockW) : maxTextW;

            if (maxTextW > 10.0f && textW > 0.0f) {
                if (!v.now_.artist.empty()) {
                    Text(displayTitle, 14.0f, true, t.text, RectF(textLeft, barTop + 18.0f, textW, 22.0f), StringAlignmentNear,
                         StringAlignmentCenter);
                    Text(v.now_.artist, 12.0f, false, t.subtext, RectF(textLeft, barTop + 40.0f, textW, 18.0f), StringAlignmentNear,
                         StringAlignmentCenter);
                } else {
                    Text(displayTitle, 14.0f, true, t.text, RectF(textLeft, barTop + 20.0f, textW, 40.0f), StringAlignmentNear,
                         StringAlignmentCenter);
                }
            }
            if (canHeart) {
                float heartLeft = textLeft + (maxTextW > 10.0f && textW > 0.0f ? textW + heartGap : 0.0f);
                float heartCy = barTop + (float)controlsH * 0.5f;
                RECT heartRc = Rc(heartLeft, heartCy - heartHit * 0.5f, heartHit, heartHit);
                v.heart_btn_rect_ = heartRc;
                bool hover = Hover(heartRc);
                bool liked = v.IsLiked(v.now_.path);
                Rgb col = liked ? t.accent : (hover ? t.text : t.subtext);
                Heart((heartRc.left + heartRc.right) * 0.5f, (heartRc.top + heartRc.bottom) * 0.5f, 16.0f, col, liked);
                AddHit(heartRc, true, View::Nav::ToggleBarLike, {}, false);
            }
        } else {
            RectF emptyCover(coverX, coverY, coverSize, coverSize);
            Fill(emptyCover, t.surface2, 4.0f);
            if (zoneW > 10.0f) {
                Text(L"Nothing playing", 13.0f, false, t.subtext, RectF(textLeft, barTop, zoneW, (REAL)controlsH), StringAlignmentNear,
                     StringAlignmentCenter);
            }
        }

        int btnCy = bar.top + 25;
        RECT playRc = Rc((float)cx - 17.0f, (float)btnCy - 17.0f, 34.0f, 34.0f);
        RECT prevRc = Rc((float)playRc.left - 14.0f - 32.0f, (float)btnCy - 16.0f, 32.0f, 32.0f);
        RECT shuffleRc = Rc((float)prevRc.left - 12.0f - 32.0f, (float)btnCy - 16.0f, 32.0f, 32.0f);
        RECT nextRc = Rc((float)playRc.right + 14.0f, (float)btnCy - 16.0f, 32.0f, 32.0f);
        RECT repeatRc = Rc((float)nextRc.right + 12.0f, (float)btnCy - 16.0f, 32.0f, 32.0f);
        v.shuffle_rect_ = shuffleRc;
        v.prev_rect_ = prevRc;
        v.play_rect_ = playRc;
        v.next_rect_ = nextRc;
        v.repeat_rect_ = repeatRc;

        {
            bool disabled = v.dj_.enabled;
            bool hover = !disabled && Hover(shuffleRc);
            bool smart = !disabled && (v.now_.shuffleMode == ShuffleMode::Smart);
            bool shufOn = !disabled && (v.now_.shuffleMode != ShuffleMode::Off);
            Rgb col = disabled ? Mix(t.bg, t.subtext, 0.42)
                               : (shufOn ? t.accent : (hover ? t.text : t.subtext));
            float scx = (shuffleRc.left + shuffleRc.right) * 0.5f;
            float scy = (shuffleRc.top + shuffleRc.bottom) * 0.5f;
            ShuffleIcon(scx, scy, col, smart);
            if (shufOn) {
                SolidBrush dot(Col(t.accent));
                g.FillEllipse(&dot, scx - 1.5f, scy + 9.0f, 3.0f, 3.0f);
            }
            if (!disabled)
                AddHit(shuffleRc, true, View::Nav::ToggleShuffle, {Action::ToggleShuffle, (int)v.now_.shuffleMode}, false);
        }

        {
            bool hover = Hover(prevRc);
            Rgb col = hover ? t.text : t.subtext;
            SolidBrush brush(Col(col));
            float px = (prevRc.left + prevRc.right) * 0.5f, py = (prevRc.top + prevRc.bottom) * 0.5f;
            g.FillRectangle(&brush, px - 5.5f, py - 5.5f, 1.8f, 11.0f);
            PointF tri[3] = {PointF(px + 5.0f, py - 5.5f), PointF(px + 5.0f, py + 5.5f), PointF(px - 3.0f, py)};
            g.FillPolygon(&brush, tri, 3);
            AddHit(prevRc, false, View::Nav::Home, {Action::Previous}, false);
        }

        PlayButton(F(playRc), Hover(playRc), v.now_.state == 2, true);
        AddHit(playRc, false, View::Nav::Home, {Action::TogglePlay}, false);

        {
            bool hover = Hover(nextRc);
            Rgb col = hover ? t.text : t.subtext;
            SolidBrush brush(Col(col));
            float nx = (nextRc.left + nextRc.right) * 0.5f, ny = (nextRc.top + nextRc.bottom) * 0.5f;
            PointF tri[3] = {PointF(nx - 5.0f, ny - 5.5f), PointF(nx - 5.0f, ny + 5.5f), PointF(nx + 3.0f, ny)};
            g.FillPolygon(&brush, tri, 3);
            g.FillRectangle(&brush, nx + 3.7f, ny - 5.5f, 1.8f, 11.0f);
            AddHit(nextRc, false, View::Nav::Home, {Action::Next}, false);
        }

        {
            bool hover = Hover(repeatRc);
            Rgb col = v.now_.repeat ? t.accent : (hover ? t.text : t.subtext);
            float rcx = (repeatRc.left + repeatRc.right) * 0.5f;
            float rcy = (repeatRc.top + repeatRc.bottom) * 0.5f;
            RepeatIcon(rcx, rcy, col);
            if (v.now_.repeat) {
                SolidBrush dot(Col(t.accent));
                g.FillEllipse(&dot, rcx - 1.5f, rcy + 9.0f, 3.0f, 3.0f);
            }
            AddHit(repeatRc, true, View::Nav::ToggleRepeat, {Action::ToggleRepeat}, false);
        }

        int seekCy = bar.top + 60;
        int timeW = 44;
        int timeGap = 8;
        int seekLeft = centerLeft + timeW + timeGap;
        int seekRight = centerRight - timeW - timeGap;
        std::wstring elapsedStr = hasTrack ? FormatSeekTime(v.now_.position) : L"--:--";
        std::wstring totalStr = (hasTrack && v.now_.duration > 0.0) ? FormatSeekTime(v.now_.duration) : L"--:--";
        Text(elapsedStr, 11.5f, false, t.subtext, RectF((REAL)centerLeft, (REAL)(seekCy - 9), (REAL)timeW, 18.0f),
             StringAlignmentFar, StringAlignmentCenter);
        Text(totalStr, 11.5f, false, t.subtext, RectF((REAL)(centerRight - timeW), (REAL)(seekCy - 9), (REAL)timeW, 18.0f),
             StringAlignmentNear, StringAlignmentCenter);

        if (seekRight > seekLeft + 20) {
            RECT seekRc{seekLeft, seekCy - 9, seekRight, seekCy + 9};
            v.seek_rect_ = seekRc;
            bool canSeek = hasTrack && v.now_.duration > 0.0;
            bool seekActive = (v.drag_ == View::Drag::Seek) || (canSeek && Hover(seekRc));
            double frac = canSeek ? std::max(0.0, std::min(1.0, v.now_.position / v.now_.duration)) : 0.0;
            DrawSlider((float)seekLeft, (float)(seekRight - seekLeft), (float)seekCy, frac, t.accent, seekActive, canSeek);
            if (canSeek)
                AddHit(seekRc, true, View::Nav::Seek, {Action::Seek}, false);
            // Plain "Scrobbling" under the seek bar while plays are going to ListenBrainz; clicking it turns that off
            if (hasTrack && v.scrobble.connected && v.scrobble.on) {
                RECT note = Rc((float)seekLeft, (float)seekCy + 9.0f, (float)(seekRight - seekLeft), 10.0f);
                const bool hover = Hover(note);
                Text(L"Scrobbling", 10.0f, false, hover ? t.text : t.subtext, F(note), StringAlignmentCenter, StringAlignmentCenter);
                v.scrobble_note_rect_ = note;
                AddHit(note, true, View::Nav::ScrobbleSetOn, {}, false);
            }
            // Bars of the sound stand on both ends of the seek bar only with the built-in player
            if (v.settings_.ownPlayer && v.settings_.visualizer) {
                const int w = 52, tall = seekLeft + w < shuffleRc.left ? 40 : 14;  // low where the buttons are above them
                v.spectrum_rects_[0] = {seekLeft + 2, seekCy - 2 - tall, seekLeft + 2 + w, seekCy - 2};
                v.spectrum_rects_[1] = {seekRight - 2 - w, seekCy - 2 - tall, seekRight - 2, seekCy - 2};
                int thumb = seekLeft + (int)((seekRight - seekLeft) * frac);
                if (canSeek && seekActive)
                    v.seek_thumb_rect_ = {thumb - 7, seekCy - 7, thumb + 7, seekCy + 7};
            }
        }

        int availRight = (bar.right - edge) - (centerRight + rightGap);
        int volW = std::min(100, std::max(minVolumeW, availRight - rightIconsW));
        int volRight = bar.right - edge;
        int volLeft = volRight - volW;
        int volCy = bar.top + controlsH / 2;
        if (volLeft > centerRight + 32) {
            RECT volRc{volLeft, volCy - 10, volRight, volCy + 10};
            v.volume_rect_ = volRc;
            bool volActive = (v.drag_ == View::Drag::Volume) || Hover(volRc);

            RECT miniRc{volLeft - 62, volCy - 14, volLeft - 34, volCy + 14};
            RECT viewRc{miniRc.left - 34, volCy - 14, miniRc.left - 6, volCy + 14};
            RECT deviceRc{viewRc.left - 34, volCy - 14, viewRc.left - 6, volCy + 14};
            RECT queueRc{deviceRc.left - 34, volCy - 14, deviceRc.left - 6, volCy + 14};
            RECT lyricsRc{queueRc.left - 34, volCy - 14, queueRc.left - 6, volCy + 14};
            RECT sleepRc{lyricsRc.left - 34, volCy - 14, lyricsRc.left - 6, volCy + 14};

            auto drawIndicatorDot = [&](const RECT& rc, Rgb col) {
                SolidBrush dot(Col(col));
                g.FillEllipse(&dot, (rc.left + rc.right) * 0.5f - 1.5f, (REAL)rc.bottom + 1.0f, 3.0f, 3.0f);
            };

            if (sleepRc.left > centerRight + 4) {
                bool sleepOn = v.sleep_active();
                RECT hitRc = sleepOn
                                 ? RECT{sleepRc.left, sleepRc.top, sleepRc.right, std::min((LONG)bar.bottom - 2, (LONG)sleepRc.bottom + 14)}
                                 : sleepRc;
                v.sleep_btn_rect_ = hitRc;
                bool hover = Hover(hitRc);
                Rgb col = sleepOn ? t.accent : (v.sleep_menu_open_ || hover ? t.text : t.subtext);
                float mcy = sleepOn ? ((sleepRc.top + sleepRc.bottom) * 0.5f - 2.0f) : ((sleepRc.top + sleepRc.bottom) * 0.5f);
                MoonIcon((sleepRc.left + sleepRc.right) * 0.5f, mcy, col, sleepOn);
                if (sleepOn) {
                    std::wstring rem = (v.sleep_.mode == SleepTimerState::Mode::EndOfTrack)
                                           ? L"End"
                                           : FormatSleepRemaining(v.sleep_, v.clock());
                    Text(rem, 10.0f, true, t.accent,
                         RectF((REAL)sleepRc.left - 5.0f, (REAL)sleepRc.bottom - 2.0f, (REAL)(sleepRc.right - sleepRc.left) + 10.0f, 15.0f),
                         StringAlignmentCenter, StringAlignmentCenter);
                }
                AddHit(hitRc, true, View::Nav::ToggleSleepMenu, {}, false);
            }
            if (lyricsRc.left > centerRight + 4) {
                v.lyrics_btn_rect_ = lyricsRc;
                bool hover = Hover(lyricsRc);
                bool active = v.lyrics_open();
                Rgb col = active ? t.accent : (hover ? t.text : t.subtext);
                MicIcon((lyricsRc.left + lyricsRc.right) * 0.5f, (lyricsRc.top + lyricsRc.bottom) * 0.5f, col, active);
                if (active)
                    drawIndicatorDot(lyricsRc, t.accent);
                AddHit(lyricsRc, true, View::Nav::ToggleLyrics, {Action::ToggleLyrics}, false);
            }
            if (queueRc.left > centerRight + 4) {
                v.queue_btn_rect_ = queueRc;
                bool hover = Hover(queueRc);
                bool active = !v.lyrics_open() && v.queue_open();
                Rgb col = active ? t.accent : (hover ? t.text : t.subtext);
                QueueIcon((queueRc.left + queueRc.right) * 0.5f, (queueRc.top + queueRc.bottom) * 0.5f, col, active);
                if (active)
                    drawIndicatorDot(queueRc, t.accent);
                AddHit(queueRc, true, View::Nav::ToggleQueue, {Action::ToggleQueue}, false);
            }
            if (deviceRc.left > centerRight + 4) {
                v.device_btn_rect_ = deviceRc;
                bool hover = Hover(deviceRc);
                bool connectVisible = !v.lyrics_open() && v.connect_open();
                bool active = connectVisible || showStrip;
                Rgb col = active ? t.accent : (hover ? t.text : t.subtext);
                ConnectDevicesIcon((deviceRc.left + deviceRc.right) * 0.5f, (deviceRc.top + deviceRc.bottom) * 0.5f, col,
                                   connectVisible);
                if (active)
                    drawIndicatorDot(deviceRc, t.accent);
                AddHit(deviceRc, true, View::Nav::ToggleConnectPanel, {}, false);
            }
            if (viewRc.left > centerRight + 4) {
                v.now_view_btn_rect_ = viewRc;
                bool hover = Hover(viewRc);
                bool active = !v.lyrics_open() && v.now_view_open();
                Rgb col = active ? t.accent : (hover ? t.text : t.subtext);
                NowPlayingViewIcon((viewRc.left + viewRc.right) * 0.5f, (viewRc.top + viewRc.bottom) * 0.5f, col, active);
                if (active)
                    drawIndicatorDot(viewRc, t.accent);
                AddHit(viewRc, true, View::Nav::ToggleNowView, {Action::ToggleNowView}, false);
            }
            PanelIcon(miniRc, Hover(miniRc), kArrowsOutSimple);
            AddHit(miniRc, true, View::Nav::OpenMiniPlayer, {}, false);
            SpeakerIcon((float)volLeft - 18.0f, (float)volCy, v.now_.volume, volActive ? t.text : t.subtext);
            DrawSlider((float)volLeft, (float)volW, (float)volCy, v.now_.volume, volActive ? t.accent : t.text, volActive, true);
            AddHit(volRc, true, View::Nav::SetVolume, {Action::SetVolume}, false);
            if (Hover(miniRc)) {
                const std::wstring label = L"Open Mini-Player";
                float tooltipWidth = Measure(label, 13.0f, false) + 18.0f;
                RectF tooltip((REAL)miniRc.right - tooltipWidth, (REAL)bar.top - 30.0f, tooltipWidth, 26.0f);
                Fill(tooltip, t.surface2, 6.0f);
                Text(label, 13.0f, false, t.text, tooltip, StringAlignmentCenter, StringAlignmentCenter);
            }
        }

        if (showStrip) {
            RECT stripRc{bar.left, bar.bottom - kOutputStripHeight, bar.right, bar.bottom};
            v.output_strip_rect_ = stripRc;
            bool stripHover = Hover(stripRc);
            Rgb stripBg = stripHover ? Mix(t.accent, t.text, 0.12) : t.accent;
            Fill(F(stripRc), stripBg, 6.0f);
            std::wstring stripText = v.output_strip_text();
            float maxTextW = std::max(20.0f, (float)barW - 56.0f);
            float textDrawW = std::min(maxTextW, Measure(stripText, 12.0f, true));
            float textStart = (float)bar.right - 14.0f - textDrawW;
            float stripCy = stripRc.top + kOutputStripHeight * 0.5f;
            DeviceTypeIcon(textStart - 11.0f, stripCy, 13.0f, IsHeadphonesOutput(v.current_output_), t.accentText, true);
            Text(stripText, 12.0f, true, t.accentText,
                 RectF(textStart, (REAL)stripRc.top, textDrawW + 4.0f, (REAL)kOutputStripHeight),
                 StringAlignmentNear, StringAlignmentCenter);
            AddHit(stripRc, true, View::Nav::ToggleConnectPanel, {}, false);
        }
    }

    void PhosphorIcon(RECT button, float size, Rgb color, const IconOutline& outline)
    {
        GraphicsPath path(FillModeAlternate);
        for (const auto& contour : outline)
            path.AddPolygon(contour.begin(), (int)contour.size());
        Matrix transform(size / 256.0f, 0, 0, size / 256.0f,
                         (button.left + button.right - size) * 0.5f, (button.top + button.bottom - size) * 0.5f);
        path.Transform(&transform);
        SolidBrush brush(Col(color));
        g.FillPath(&brush, &path);
    }

    void PanelIcon(RECT button, bool hover, const IconOutline& outline)
    {
        if (hover)
            Fill(F(button), Mix(t.surface2, t.text, 0.10), 14.0f);
        PhosphorIcon(button, 18.0f, hover ? t.text : t.subtext, outline);
    }

    void MiniPlayer(POINT mouse)
    {
        g.Clear(Col(t.surface));
        RectF cover(12.0f, 12.0f, 84.0f, 84.0f);
        Fill(cover, t.surface2, 6.0f);
        std::wstring art = v.FindTrackArt(v.now_.path);
        if (!art.empty()) {
            GraphicsPath clip;
            RoundPath(clip, cover, 6.0f);
            GraphicsState state = g.Save();
            g.SetClip(&clip);
            DrawArts({art}, cover);
            g.Restore(state);
        }

        std::wstring title = v.now_.title.empty() ? FileNameOf(v.now_.path) : v.now_.title;
        Text(title.empty() ? L"Nothing playing" : title, 15.5f, true, t.text, RectF(108, 12, 198, 22));
        Text(v.now_.artist, 13.0f, false, t.subtext, RectF(108, 34, 198, 20));
        PanelIcon(kMiniRestore, PtInRect(&kMiniRestore, mouse) != 0, kArrowsInSimple);
        PhosphorIcon(kMiniPrevious, 18.0f, PtInRect(&kMiniPrevious, mouse) ? t.text : t.subtext, kSkipBackFill);
        PhosphorIcon(kMiniPlay, 40.0f, PtInRect(&kMiniPlay, mouse) ? Mix(t.text, {255, 255, 255}, 0.22) : t.text,
                     v.now_.state == 2 ? kPauseCircleFill : kPlayCircleFill);
        PhosphorIcon(kMiniNext, 18.0f, PtInRect(&kMiniNext, mouse) ? t.text : t.subtext, kSkipForwardFill);

        bool canSeek = v.now_.duration > 0;
        double fraction = canSeek ? v.now_.position / v.now_.duration : 0.0;
        DrawSlider((float)kMiniSeek.left, (float)(kMiniSeek.right - kMiniSeek.left), 99.0f, fraction, t.accent,
                   canSeek && PtInRect(&kMiniSeek, mouse), canSeek);
    }

    RECT RightPanelHeader(RECT panel, const std::wstring& title, RECT& outCloseRect, int closeOffset = 0)
    {
        int pw = panel.right - panel.left;
        Text(title, 15.5f, true, t.text,
             RectF((REAL)panel.left + 16.0f, (REAL)panel.top + 8.0f, std::max(40.0f, (REAL)pw - 64.0f - closeOffset), 36.0f),
             StringAlignmentNear, StringAlignmentCenter);
        RECT closeRc{panel.right - 40 - closeOffset, panel.top + 12, panel.right - 12 - closeOffset, panel.top + 40};
        outCloseRect = closeRc;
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

    void NowPlayingPanel()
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
        RightPanelHeader(panel, headerTitle, v.now_view_close_rect_, 32);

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
            RECT aboutRc = Rc((float)panel.left + pad, (REAL)ny, innerW, 88.0f);
            RectF aboutF = F(aboutRc);
            bool abHover = Hover(aboutRc);
            Fill(aboutF, abHover ? Mix(t.surface2, t.text, 0.06) : t.surface2, 8.0f);
            Text(L"About the artist", 13.0f, true, t.subtext,
                 RectF(aboutF.X + 14.0f, aboutF.Y + 12.0f, innerW - 28.0f, 18.0f));
            Text(v.now_.artist, 16.0f, true, t.text,
                 RectF(aboutF.X + 14.0f, aboutF.Y + 34.0f, innerW - 28.0f, 22.0f));
            size_t artistTracks = v.BuildArtistPlaylist(v.now_.artist).tracks.size();
            std::wstring countLine = (artistTracks == 1)
                                         ? L"1 song in your library"
                                         : std::to_wstring(artistTracks) + L" songs in your library";
            Text(countLine, 13.0f, false, t.subtext,
                 RectF(aboutF.X + 14.0f, aboutF.Y + 58.0f, innerW - 28.0f, 18.0f));
            RECT abClipped{};
            if (IntersectRect(&abClipped, &aboutRc, &bodyArea)) {
                v.now_view_about_rect_ = abClipped;
                AddHit(abClipped, true, View::Nav::OpenArtist, {Action::None, -1, -1, -1, v.now_.artist}, false);
            }
            ny += 100;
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

    void LyricsPanel()
    {
        RECT workspace = v.lyrics_panel_rect_;
        if (IsRectEmpty(&workspace))
            return;
        RectF backdrop = F(workspace);
        bool hasTrack = !v.now_.path.empty() || !v.now_.title.empty();
        std::wstring title = !v.now_.title.empty() ? v.now_.title : FileNameOf(v.now_.path);
        Rgb coverColor = hasTrack ? CoverFor(title).light : kHarbor;
        Fill(backdrop, Mix(t.bg, coverColor, 0.20), 8.0f);

        GraphicsPath workspaceClip;
        RoundPath(workspaceClip, backdrop, 8.0f);
        GraphicsState workspaceState = g.Save();
        g.SetClip(&workspaceClip, CombineModeIntersect);
        std::wstring art = v.FindTrackArt(v.now_.path);
        if (Image* image = Art(art)) {
            float iw = (REAL)image->GetWidth(), ih = (REAL)image->GetHeight();
            const int blurSize = 16;
            RectF source(0, 0, iw, ih);
            if (Bitmap* blurred = Scaled(art, L"lyrics", source, blurSize, blurSize)) {
                float scale = std::max(backdrop.Width / iw, backdrop.Height / ih);
                float sw = blurSize * backdrop.Width / (iw * scale);
                float sh = blurSize * backdrop.Height / (ih * scale);
                g.DrawImage(blurred, backdrop, (blurSize - sw) / 2, (blurSize - sh) / 2, sw, sh, UnitPixel);
            }
            if (Bitmap* sample = Scaled(art, L"lyrics tint", source, 1, 1)) {
                Color color;
                if (sample->GetPixel(0, 0, &color) == Ok && color.GetA() > 0)
                    coverColor = {color.GetR(), color.GetG(), color.GetB()};
            }
            SolidBrush shade(Col(t.bg, 188));
            g.FillRectangle(&shade, backdrop);
        }
        RECT closeRc{workspace.right - 42, workspace.top + 6, workspace.right - 14, workspace.top + 34};
        v.lyrics_close_rect_ = closeRc;
        PanelIcon(closeRc, Hover(closeRc), kArrowsInSimple);
        AddHit(closeRc, true, View::Nav::ToggleLyrics, {Action::ToggleLyrics}, false);
        g.Restore(workspaceState);

        int inset = std::max(24, ((int)backdrop.Width - 1000) / 2);
        RECT panel{workspace.left + inset, workspace.top + 42, workspace.right - inset, workspace.bottom - 24};
        if (IsRectEmpty(&panel))
            return;
        RectF panelF = F(panel);
        Fill(panelF, Mix(t.surface, coverColor, 0.22), 8.0f);
        GraphicsPath panelClip;
        RoundPath(panelClip, panelF, 8.0f);
        GraphicsState pState = g.Save();
        g.SetClip(&panelClip, CombineModeIntersect);

        int pw = panel.right - panel.left;
        float pad = pw >= 900 ? 44.0f : 28.0f;
        float innerW = std::max(60.0f, (float)pw - pad * 2.0f);
        int topY = panel.top + 16;
        Text(L"Lyrics", 16.0f, true, t.text, RectF(panelF.X + pad, (REAL)topY, innerW, 22.0f));
        topY += 26;

        if (hasTrack) {
            Text(title, 14.0f, true, t.text, RectF((REAL)panel.left + pad, (REAL)topY, innerW, 20.0f),
                 StringAlignmentNear, StringAlignmentCenter);
            if (!v.now_.artist.empty()) {
                Text(v.now_.artist, 12.5f, false, t.subtext, RectF((REAL)panel.left + pad, (REAL)topY + 19.0f, innerW, 18.0f),
                     StringAlignmentNear, StringAlignmentCenter);
            }
            topY += 42;
        }

        bool showOffsetControls = v.lyrics_has_ && !v.lyrics_.plain && !v.lyrics_.lines.empty();
        if (showOffsetControls) {
            const float btnH = 26.0f;
            float laterW = std::ceil(Measure(L"Later", 12.0f, true)) + 16.0f;
            float earlierW = std::ceil(Measure(L"Earlier", 12.0f, true)) + 16.0f;
            RECT earlierRc = Rc((float)panel.left + pad, (float)topY, earlierW, btnH);
            RECT laterRc = Rc((float)earlierRc.right + 6.0f, (float)topY, laterW, btnH);

            bool eHover = Hover(earlierRc);
            Fill(F(earlierRc), eHover ? Mix(t.surface2, t.text, 0.14) : t.surface2, 6.0f);
            Text(L"Earlier", 12.0f, true, eHover ? t.text : t.subtext, F(earlierRc), StringAlignmentCenter, StringAlignmentCenter);
            AddHit(earlierRc, true, View::Nav::LyricsEarlier, {}, false);
            v.lyrics_earlier_rect_ = earlierRc;

            bool lHover = Hover(laterRc);
            Fill(F(laterRc), lHover ? Mix(t.surface2, t.text, 0.14) : t.surface2, 6.0f);
            Text(L"Later", 12.0f, true, lHover ? t.text : t.subtext, F(laterRc), StringAlignmentCenter, StringAlignmentCenter);
            AddHit(laterRc, true, View::Nav::LyricsLater, {}, false);
            v.lyrics_later_rect_ = laterRc;

            std::wstring offsetLabel = FormatLyricOffset(v.lyrics_offset_);
            if (!offsetLabel.empty()) {
                float lblW = std::ceil(Measure(offsetLabel, 12.0f, false)) + 12.0f;
                RECT lblRc = Rc((float)laterRc.right + 6.0f, (float)topY, lblW, btnH);
                bool rHover = Hover(lblRc);
                if (rHover)
                    Fill(F(lblRc), Mix(t.surface2, t.text, 0.12), 6.0f);
                Text(offsetLabel, 12.0f, false, rHover ? t.text : t.subtext, F(lblRc),
                     StringAlignmentCenter, StringAlignmentCenter);
                AddHit(lblRc, true, View::Nav::LyricsResetOffset, {}, false);
                v.lyrics_offset_rect_ = lblRc;
            }
            topY += 40;
        }

        RECT area{panel.left, topY, panel.right, std::max<int>(topY, panel.bottom - 10)};
        v.lyrics_area_rect_ = area;
        int vpH = std::max(0, (int)(area.bottom - area.top));
        bool heightChanged = v.lyrics_view_height_ != vpH;
        v.lyrics_view_height_ = vpH;
        v.lyrics_line_rects_.assign(v.lyrics_.lines.size(), RECT{});

        GraphicsState lyrState = g.Save();
        g.SetClip(F(area), CombineModeIntersect);

        if (!v.lyrics_has_ || v.lyrics_.lines.empty()) {
            Text(L"No lyrics available", 14.0f, false, t.subtext,
                 RectF((REAL)panel.left + pad, (REAL)area.top, innerW, (REAL)vpH),
                 StringAlignmentCenter, StringAlignmentCenter);
            v.lyrics_content_height_ = vpH;
            v.lyrics_scroll_ = 0;
            v.lyrics_scroll_f_ = 0.0f;
            v.lyrics_scroll_target_ = 0;
            v.lyrics_line_tops_.clear();
            v.lyrics_line_heights_.clear();
            v.lyrics_layout_dirty_ = false;
            g.Restore(lyrState);
            g.Restore(pState);
            return;
        }

        float textX = (float)panel.left + pad;
        float colW = innerW;
        int layoutW = (int)colW;
        float fontSize = width >= 1000 ? 36.0f : 30.0f;
        Font lyricFont(&family, fontSize, FontStyleBold, UnitPixel);
        StringFormat lyricFmt;
        lyricFmt.SetAlignment(StringAlignmentNear);
        lyricFmt.SetLineAlignment(StringAlignmentNear);

        bool reflow = v.lyrics_layout_dirty_ || v.lyrics_layout_version_ != v.lyrics_version_ || v.lyrics_layout_width_ != layoutW;
        const int lineGap = 20;
        if (reflow) {
            v.lyrics_line_tops_.resize(v.lyrics_.lines.size());
            v.lyrics_line_heights_.resize(v.lyrics_.lines.size());
            int ly = 10;
            for (size_t i = 0; i < v.lyrics_.lines.size(); ++i) {
                v.lyrics_line_tops_[i] = ly;
                const std::wstring& txt = v.lyrics_.lines[i].text;
                int lh = (int)fontSize / 2;
                if (!txt.empty()) {
                    RectF measured;
                    g.MeasureString(txt.c_str(), -1, &lyricFont, RectF(0, 0, colW, 0), &lyricFmt, &measured);
                    lh = std::max((int)fontSize, (int)std::ceil(measured.Height));
                }
                v.lyrics_line_heights_[i] = lh;
                ly += lh + lineGap;
            }
            v.lyrics_layout_version_ = v.lyrics_version_;
            v.lyrics_layout_width_ = layoutW;
            v.lyrics_layout_dirty_ = false;
        }
        if (reflow || heightChanged) {
            int endY = v.lyrics_line_tops_.back() + v.lyrics_line_heights_.back();
            v.lyrics_content_height_ = endY + (endY <= vpH || v.lyrics_.plain ? 20 : std::max(40, vpH * 2 / 3));
            if (v.lyrics_manual_until_ == 0)
                v.lyrics_snap_follow_ = true;
        }

        int maxScroll = std::max(0, v.lyrics_content_height_ - vpH);
        if (v.lyrics_snap_follow_) {
            v.lyrics_snap_follow_ = false;
            if (!v.lyrics_.plain) {
                int target = v.LyricsTargetScroll();
                v.lyrics_scroll_ = target;
                v.lyrics_scroll_f_ = (float)target;
                v.lyrics_scroll_target_ = target;
                v.lyrics_scroll_anim_ = false;
            }
        }
        if (v.lyrics_scroll_ > maxScroll) {
            v.lyrics_scroll_ = maxScroll;
            v.lyrics_scroll_f_ = (float)maxScroll;
        }

        int active = v.ActiveLyricLine(v.LiveLyricPosition());
        int baseY = area.top - v.lyrics_scroll_;
        size_t lo = 0, hi = v.lyrics_.lines.size();
        while (lo < hi) {
            size_t mid = lo + (hi - lo) / 2;
            if (baseY + v.lyrics_line_tops_[mid] + v.lyrics_line_heights_[mid] <= area.top)
                lo = mid + 1;
            else
                hi = mid;
        }
        for (size_t i = lo; i < v.lyrics_.lines.size(); ++i) {
            int ly = baseY + v.lyrics_line_tops_[i];
            if (ly >= area.bottom)
                break;
            int lh = v.lyrics_line_heights_[i];
            const std::wstring& txt = v.lyrics_.lines[i].text;
            if (txt.empty())
                continue;
            int alpha = v.lyric_line_alpha(i);
            RECT rawRc = Rc(textX - 6.0f, (float)(ly - 3), colW + 12.0f, (float)(lh + 6));
            RECT clipped{};
            if (IntersectRect(&clipped, &rawRc, &area)) {
                v.lyrics_line_rects_[i] = clipped;
                if (!v.lyrics_.plain) {
                    bool hover = Hover(clipped);
                    if (hover) {
                        GraphicsPath hp;
                        RoundPath(hp, F(rawRc), 6.0f);
                        SolidBrush hb(Color(24, t.text.r, t.text.g, t.text.b));
                        g.FillPath(&hb, &hp);
                        if ((int)i != active)
                            alpha = std::max(alpha, 220);
                    }
                    AddHit(clipped, true, View::Nav::SeekLyric,
                           {Action::Seek, -1, -1, -1, {}, v.lyrics_.lines[i].timeSeconds(), 0.0f}, false);
                }
            }
            if (!v.lyrics_.plain && txt == kLyricsGap) {
                // Three dots that fill in one after another while the break runs out, like the singer's cue in Spotify
                double nowMs = (v.LiveLyricPosition() + kLyricsLeadSeconds + v.lyrics_offset_) * 1000.0;
                double from = v.lyrics_.lines[i].timeMs;
                double to = i + 1 < v.lyrics_.lines.size() ? v.lyrics_.lines[i + 1].timeMs : from + 4000.0;
                double done = to > from ? std::max(0.0, std::min(1.0, (nowMs - from) / (to - from))) : 1.0;
                const float d = fontSize * 0.4f;
                for (int k = 0; k < 3; ++k) {
                    double lit = std::max(0.0, std::min(1.0, done * 3.0 - k));
                    SolidBrush dot(Col(t.text, (int)std::lround(alpha * (0.3 + 0.7 * lit))));
                    g.FillEllipse(&dot, textX + k * d * 1.9f, (REAL)ly + ((REAL)lh - d) / 2.0f, d, d);
                }
                continue;
            }
            SolidBrush brush(Col(t.text, alpha));
            g.DrawString(txt.c_str(), -1, &lyricFont, RectF(textX, (REAL)ly, colW, (REAL)lh + 4.0f), &lyricFmt, &brush);
        }

        if (vpH > 40)
            ScrollThumb(area, v.lyrics_scroll_, v.lyrics_content_height_, vpH);
        g.Restore(lyrState);
        g.Restore(pState);
    }

    void ConnectPanel()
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

        RightPanelHeader(panel, L"Connect", v.connect_close_rect_);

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

    void SleepMenu()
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

    void QueuePanel()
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
        RightPanelHeader(panel, L"Queue", v.queue_close_rect_);

        RECT listArea{panel.left, panel.top + kRightPanelHeaderH, panel.right, panel.bottom};
        v.queue_list_rect_ = listArea;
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
                                    std::vector<RECT>& outRowRects, std::vector<RECT>& outRemRects) {
            outRowRects.assign(items.size(), RECT{});
            outRemRects.assign(items.size(), RECT{});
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
                    outRemRects[idx] = xClipped;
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
                drawQueueSection(v.queue_next_, 0, v.queue_next_rects_, v.queue_next_remove_rects_);
                qy += 10;
            }
        }

        if (!v.queue_upcoming_.empty()) {
            std::wstring upTitle = L"Next from " + (v.queue_list_name_.empty() ? L"playlist" : v.queue_list_name_);
            Text(upTitle, 13.0f, true, t.subtext, RectF((REAL)rx + 4.0f, (REAL)qy, (REAL)(rw - 8), (REAL)kQueueSectionH),
                 StringAlignmentNear, StringAlignmentCenter);
            qy += kQueueSectionH;
            drawQueueSection(v.queue_upcoming_, 1, v.queue_upcoming_rects_, v.queue_upcoming_remove_rects_);
        } else {
            v.queue_upcoming_rects_.clear();
            v.queue_upcoming_remove_rects_.clear();
        }

        v.queue_content_height_ = std::max(0, qy - startY + 12);
        int qlimit = std::max(0, v.queue_content_height_ - v.queue_view_height_);
        if (v.queue_scroll_ > qlimit)
            v.queue_scroll_ = qlimit;

        g.Restore(lState);
        g.Restore(pState);
    }
};


bool View::SetSpectrum(const Spectrum& levels, double seconds)
{
    bool moving = false;
    // The numbers below were set for 30 updates a second: scale them by how long it really was
    const float steps = (float)std::clamp(seconds * 30.0, 0.1, 6.0);
    // The loudest recent level, forgotten over a couple of seconds: the small bars are scaled so it reaches the top
    spectrum_peak_ = std::max(*std::max_element(levels.begin(), levels.end()), spectrum_peak_ * std::pow(0.995f, steps));
    const float settle = 1.0f - std::pow(0.9f, steps);  // how fast "what a band has been sitting at" follows it
    for (size_t i = 0; i < levels.size(); ++i) {
        float next = std::max(levels[i], spectrum_[i] - 0.05f * steps);
        spectrum_[i] = next;
        spectrum_avg_[i] += (next - spectrum_avg_[i]) * settle;
        spectrum_band_peak_[i] = std::max(levels[i], spectrum_band_peak_[i] * std::pow(0.995f, steps));
        spectrum_caps_[i] = std::max(next, spectrum_caps_[i] - 0.015f * steps);
        moving = moving || spectrum_caps_[i] > 0.0f;
    }
    return moving;
}

uint32_t* View::PictureBuffer(int& width, int& height)
{
    const RECT& rc = spectrum_rects_[2];
    if (page_ != Page::Visualizer || IsRectEmpty(&rc))
        return nullptr;
    // as big as it is shown, up to 1080 rows
    height = std::min<int>(rc.bottom - rc.top, 1080);
    width = std::max(16, std::min(4096, (int)((rc.right - rc.left) * (long long)height / (rc.bottom - rc.top))));
    if (width != picture_width_ || height != picture_height_) {
        picture_width_ = width;
        picture_height_ = height;
        picture_.assign((size_t)width * height, 0);
    }
    return picture_.data();
}

// A tunnel of rings that stays where it is and turns very slowly. The sound moves the blocks: the far rings follow the
// bass, the middle ones the middle of the sound and the near ones the top, and each block of a ring follows its own band,
// so a block grows inwards when its band is loud. Nothing may flash: the colours stay deep and drift slowly, and only sizes
// change with the sound.
void View::DrawTunnel()
{
    int width = 0, height = 0;
    uint32_t* picture = PictureBuffer(width, height);
    if (!picture)
        return;
    const ULONGLONG now = clock();
    beat_ += std::min<ULONGLONG>(now - beat_tick_, 100) / 1000.0;  // seconds, for the slow turn
    beat_tick_ = now;
    const double drift = beat_ * 0.05;

    // the picture's rows are bottom first, so the stride runs backwards from the last row in memory
    Bitmap canvas(width, height, -width * 4, PixelFormat32bppRGB, (BYTE*)(picture + (size_t)width * (height - 1)));
    Graphics g(&canvas);
    g.Clear(Color(0, 0, 0));
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(PixelOffsetModeHalf);

    const double pi = 3.14159265358979, middleX = width * 0.5, middleY = height * 0.5;
    const double reach = std::min(width, height) * 0.5;  // the nearest ring fills the height, no more
    const int rings = 16, sides = 6;
    for (int i = rings - 1; i >= 0; --i) {  // far ones first
        const double away = i + 1;
        const double radius = reach / away;
        const double turn = (i % 2 ? -drift : drift) + i * 0.19;  // neighbours turn the other way
        // far rings: the bass, middle rings: the middle of the sound, near rings: the top
        const int lowest = i >= 7 ? 0 : (i >= 3 ? 8 : 20), count = i >= 7 ? 8 : (i >= 3 ? 12 : 12);
        const double light = std::min(1.0, (rings - away) / (rings * 0.7)) * std::min(1.0, away * 0.8);
        const double hue = std::fmod(3.0 + i * 0.2 + drift * 0.6, 6.0);
        auto part = [&](double shift) {
            const double k = std::fmod(shift + hue, 6.0);
            return (BYTE)(200 * (1.0 - 0.8 * std::max(0.0, std::min(std::min(k, 4.0 - k), 1.0))));
        };
        const BYTE red = part(5), green = part(3), blue = part(1);
        SolidBrush fill(Color((BYTE)(255 * light), red, green, blue));
        Pen glow(Color((BYTE)(60 * light), red, green, blue), (REAL)(radius * 0.045));
        glow.SetLineJoin(LineJoinRound);
        auto corner = [&](double side, double distance) {
            const double angle = turn + side * 2 * pi / sides;
            return PointF((REAL)(middleX + std::cos(angle) * distance), (REAL)(middleY + std::sin(angle) * distance));
        };
        auto along = [](PointF a, PointF b, REAL t) { return PointF(a.X + (b.X - a.X) * t, a.Y + (b.Y - a.Y) * t); };
        for (int side = 0; side < sides; ++side) {
            const float level = BandLevel(lowest + (side * count / sides + i * 2) % count);
            // the block grows inwards with its band, but never past the next ring: far rings are packed close, so at rest
            // their blocks are thin enough to stay apart, and they fill the gap only when their band is loud
            const double inner = 1.0 - std::min(0.11 + 0.25 * level, (0.4 + 0.5 * level) / (i + 2));
            const PointF outA = corner(side, radius), outB = corner(side + 1, radius);
            const PointF inA = corner(side, radius * inner), inB = corner(side + 1, radius * inner);
            // each block is a U with its opening towards the middle: the middle of its inner side is cut away
            auto at = [&](float t, float b) { return along(along(outA, outB, t), along(inA, inB, t), b); };
            const PointF block[] = {at(0.07f, 0), at(0.93f, 0), at(0.9f, 1), at(0.68f, 1),
                                    at(0.68f, 0.45f), at(0.32f, 0.45f), at(0.32f, 1), at(0.1f, 1)};
            g.DrawPolygon(&glow, block, 8);
            g.FillPolygon(&fill, block, 8);
        }
    }
}

// How loud a band is just now, 0..1, as the small bars show it: stretched so the loudest recent hit reaches the top, and a
// band that has just jumped above where it has been sitting gets its jump stressed.
// The stretch for bands [from, to): their own loudest recent hit is brought to the top, so the bass, which is always louder,
// does not tower over the middle and the top. Quiet noise is not blown up: at most x1.6, and more only when the music is loud
// somewhere.
float View::BandGain(int from, int to) const
{
    const float peak = *std::max_element(spectrum_band_peak_.begin() + from, spectrum_band_peak_.begin() + to);
    if (peak <= 0.0f)
        return 1.0f;
    const float room = 1.6f + 0.8f * std::clamp((spectrum_peak_ - 0.3f) / 0.3f, 0.0f, 1.0f);
    return std::min(room, std::max(1.0f, 0.95f / peak));
}

float View::BandLevel(int band) const
{
    const float gain = BandGain(band, band + 1);
    float shown = spectrum_[band];
    shown += 0.8f * std::max(0.0f, shown - spectrum_avg_[band]);
    return std::min(1.0f, gain * shown);
}

void View::DrawSpectrum(HDC dc, int which) const
{
    const RECT& rc = spectrum_rects_[which];
    if (IsRectEmpty(&rc))
        return;
    int width = rc.right - rc.left, height = rc.bottom - rc.top;
    if (which == 2) {
        if (picture_.empty())
            return;  // nothing has played yet: the black card stays
        BITMAPINFO info{};
        info.bmiHeader = {sizeof(BITMAPINFOHEADER), picture_width_, picture_height_, 1, 32, BI_RGB};  // rows bottom first
        SetStretchBltMode(dc, COLORONCOLOR);
        StretchDIBits(dc, rc.left, rc.top, width, height, 0, 0, picture_width_, picture_height_, picture_.data(), &info,
                      DIB_RGB_COLORS, SRCCOPY);
        return;
    }
    const int bars = 8, group = 4, gap = 2;
    HDC memory = CreateCompatibleDC(dc);
    HBITMAP bitmap = CreateCompatibleBitmap(dc, width, height);
    HGDIOBJ previous = SelectObject(memory, bitmap);
    auto fill = [&](const RECT& r, Rgb color) {
        SetDCBrushColor(memory, RGB(color.r, color.g, color.b));
        FillRect(memory, &r, (HBRUSH)GetStockObject(DC_BRUSH));
    };
    fill({0, 0, width, height}, theme.bg);
    // Music rarely drives a band to the top: stretch what each bar hears so its own loudest recent hit fills it
    for (int i = 0; i < bars; ++i) {
        const float gain = BandGain(i * group, (i + 1) * group);
        // A band that has just jumped above where it has been sitting gets its jump stressed, so kicks and snares stand out
        // from held notes and voices
        float shown = *std::max_element(spectrum_.begin() + i * group, spectrum_.begin() + (i + 1) * group);
        const float sitting = *std::max_element(spectrum_avg_.begin() + i * group, spectrum_avg_.begin() + (i + 1) * group);
        shown += 0.8f * std::max(0.0f, shown - sitting);
        float level = std::min(1.0f, gain * shown);
        int slot = which == 0 ? bars - 1 - i : i;  // the bass is towards the middle on both sides
        int left = slot * (width + gap) / bars, right = (slot + 1) * (width + gap) / bars - gap;
        int top = height - std::max(2, (int)(level * height));
        if (level > 0.0f)
            fill({left, top, right, height}, theme.bars);
        float cap = std::min(1.0f, gain * *std::max_element(spectrum_caps_.begin() + i * group, spectrum_caps_.begin() + (i + 1) * group));
        int capTop = height - (int)(cap * height);
        if (capTop < top - 1)
            fill({left, capTop, right, capTop + 1}, theme.text);
    }
    int saved = SaveDC(dc);
    ExcludeClipRect(dc, seek_thumb_rect_.left, seek_thumb_rect_.top, seek_thumb_rect_.right, seek_thumb_rect_.bottom);
    BitBlt(dc, rc.left, rc.top, width, height, memory, 0, 0, SRCCOPY);
    RestoreDC(dc, saved);
    SelectObject(memory, previous);
    DeleteObject(bitmap);
    DeleteDC(memory);
}

void View::PaintSpectrum(HDC dc) const
{
    if (Animating())
        return;  // a page is moving: the next full picture has them
    int saved = SaveDC(dc);
    // The bars keep moving under an open menu: draw around it and its shadow
    auto keep = [&](RECT r) {
        InflateRect(&r, 24, 24);
        ExcludeClipRect(dc, r.left, r.top, r.right, r.bottom);
    };
    if (menu_.open)
        keep(menu_.mainRect);
    if (menu_.open && menu_.submenuOpen)
        keep(menu_.subRect);
    if (sleep_menu_open_)
        keep(sleep_menu_rect_);
    for (int i = 0; i < 3; ++i)
        DrawSpectrum(dc, i);
    RestoreDC(dc, saved);
}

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
    queue_upcoming_remove_rects_.clear();
    track_row_rects_.clear();
    track_heart_rects_.clear();
    queued_mark_rects_.clear();
    library_chip_rects_.clear();
    library_row_rects_.clear();
    shortcut_tile_rects_.clear();
    home_show_all_rects_.clear();
    top_bar_ = menu_btn_rect_ = back_btn_rect_ = forward_btn_rect_ = home_btn_rect_ = search_clear_rect_ =
        browse_btn_rect_ = library_collapse_rect_ = library_create_rect_ = library_sort_rect_ = library_search_btn_rect_ =
            library_liked_rect_ = library_songs_rect_ = shuffle_rect_ = prev_rect_ = play_rect_ = next_rect_ = repeat_rect_ =
                seek_rect_ = volume_rect_ = heart_btn_rect_ = search_rect_ = search_caret_rect_ = avatar_rect_ =
                    settings_btn_rect_ = setting_crossfade_rect_ = setting_equalizer_rect_ = setting_exclusive_rect_ = setting_dj_rect_ =
                        setting_animations_rect_ = setting_discord_rect_ = setting_visualizer_rect_ = setting_online_rect_ = setting_add_folder_rect_ =
                            setting_fade_rect_ = setting_sync_rect_ =
                            add_songs_rect_ = add_folder_rect_ = home_add_rect_ = dj_btn_rect_ = dj_back_rect_ = dj_next_rect_ = dj_off_rect_ =
                                right_panel_rect_ = now_view_rect_ = now_view_btn_rect_ = now_view_close_rect_ =
                                    now_view_heart_rect_ = now_view_about_rect_ = now_view_next_queue_rect_ =
                                        now_view_open_queue_rect_ = lyrics_btn_rect_ = lyrics_panel_rect_ = lyrics_close_rect_ =
                                            lyrics_area_rect_ = lyrics_earlier_rect_ = lyrics_later_rect_ = lyrics_offset_rect_ =
                                                device_btn_rect_ = output_strip_rect_ = connect_panel_rect_ = connect_close_rect_ =
                                                    device_list_rect_ = queue_btn_rect_ = queue_panel_rect_ = queue_list_rect_ =
                                                        queue_close_rect_ = queue_clear_rect_ = sleep_btn_rect_ = sleep_menu_rect_ =
                                                            playlist_title_rect_ = playlist_cover_rect_ = playlist_header_rect_ =
                                                                playlist_play_rect_ = playlist_shuffle_rect_ = playlist_save_rect_ =
                                                                    playlist_more_rect_ = choose_cover_rect_ =
                                                                        remove_cover_rect_ = RECT{};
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
