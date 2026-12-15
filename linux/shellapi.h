#pragma once
#include "win_window.h"

void DragAcceptFiles(HWND, BOOL);
UINT DragQueryFileW(HDROP, UINT, wchar_t*, UINT);
inline void DragFinish(HDROP) {}
