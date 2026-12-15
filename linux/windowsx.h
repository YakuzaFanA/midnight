#pragma once
#include "win_window.h"

inline int GET_X_LPARAM(LPARAM value) { return std::int16_t(value); }
inline int GET_Y_LPARAM(LPARAM value) { return std::int16_t(value >> 16); }
inline int GET_WHEEL_DELTA_WPARAM(WPARAM value) { return std::int16_t(value >> 16); }
