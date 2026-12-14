#pragma once

#include "ui_text.h"
#include "ui_view.h"

namespace ui_detail {

inline constexpr RECT kMiniRestore{310, 8, 342, 40};
inline constexpr RECT kMiniPrevious{108, 55, 140, 89};
inline constexpr RECT kMiniPlay{146, 54, 182, 90};
inline constexpr RECT kMiniNext{188, 55, 220, 89};
inline constexpr RECT kMiniSeek{108, 91, 338, 108};

inline constexpr int kPad = 24;
inline constexpr int kGap = 8;
inline constexpr int kTopBarHeight = 52;
inline constexpr int kSidebarWide = 288;
inline constexpr int kSidebarMedium = 268;
inline constexpr int kSidebarCollapsed = 72;
inline constexpr int kSidebarCollapseWindow = 960;
inline constexpr int kRightPanelMinWindow = 700;
inline constexpr int kRightPanelWide = 320;
inline constexpr int kRightPanelMedium = 300;
inline constexpr int kRightPanelNarrow = 272;
inline constexpr int kNowBarHeight = 80;
inline constexpr double kDjCharsPerSec = 28.0;
inline constexpr double kPi = 3.14159265358979323846;
inline constexpr int kTileHeight = 48;
inline constexpr int kCardWidth = 168;
inline constexpr int kRowHeight = 56;
inline constexpr int kRecentCards = 12;
inline constexpr int kMenuPad = 6;
inline constexpr int kMenuItemH = 34;
inline constexpr int kMenuSepH = 9;
inline constexpr int kMenuMargin = 8;
inline constexpr int kMenuMainW = 220;
inline constexpr int kMenuSubW = 204;
inline constexpr int kOutputStripHeight = 22;
inline constexpr int kRightPanelHeaderH = 52;
inline constexpr int kDeviceItemH = 48;
inline constexpr int kQueueSectionH = 28;
inline constexpr int kQueueRowH = 56;
inline constexpr int kSleepMenuW = 196;
inline constexpr int kSleepItemH = 32;
inline constexpr int kSleepMenuPad = 6;
inline constexpr Rgb kHarbor{0x3E, 0x7C, 0x86};

struct EqualizerPresetGains {
    const wchar_t* name;
    std::array<float, 10> bands;
};
inline constexpr EqualizerPresetGains kEqualizerPresets[] = {
    {L"Flat", {0, 0, 0, 0, 0, 0, 0, 0, 0, 0}},        {L"Bass", {6, 5, 4, 2, 0, 0, 0, 0, 0, 0}},
    {L"Treble", {0, 0, 0, 0, 0, 0, 2, 4, 5, 6}},      {L"Rock", {4, 3, 2, 0, -1, -1, 0, 2, 3, 4}},
    {L"Pop", {-1, 0, 1, 2, 3, 3, 2, 1, 0, -1}},       {L"Vocal", {-3, -2, -1, 1, 3, 4, 3, 2, 0, -1}},
    {L"Electronic", {4, 4, 2, 0, -1, 1, 0, 1, 3, 4}},
};

std::wstring TrimWideWs(const std::wstring& s);
bool EqualsIgnoreCase(const std::wstring& a, const std::wstring& b);

}  // namespace ui_detail
