#include "ui_painter.h"
#include "ui_icons.h"

#include <cerrno>
#include <cstdlib>
#include <sstream>

using namespace ui_detail;
using namespace Gdiplus;

struct LyricsCache {
    std::map<std::wstring, LyricsData> entries;
};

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

void Painter::LyricsPanel()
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
