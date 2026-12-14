#include "ui_painter.h"

#include <iomanip>
#include <locale>
#include <sstream>

using namespace ui_detail;
using namespace Gdiplus;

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

void Painter::StatsPage()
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
