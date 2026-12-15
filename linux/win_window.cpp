#include "shellapi.h"
#include "windowsx.h"
#include "media_controls.h"

#include <QApplication>
#include <QClipboard>
#include <QDragEnterEvent>
#include <QHash>
#include <QInputMethodEvent>
#include <QMimeData>
#include <QPainter>
#include <QScreen>
#include <QTimer>
#include <QUrl>
#include <QWidget>
#include <QWindow>
#include <QMessageBox>
#include <map>

namespace {
LPARAM Coordinates(QPoint point)
{
    return LPARAM(WORD(point.x()) | (DWORD(WORD(point.y())) << 16));
}

RECT Edges(QRect r) { return {r.x(), r.y(), r.x() + r.width(), r.y() + r.height()}; }

class Window : public QWidget {
public:
    Window(WNDPROC callback, Qt::WindowFlags flags) : QWidget(nullptr, flags), proc(callback)
    {
        setMouseTracking(true);
        setFocusPolicy(Qt::StrongFocus);
        setAttribute(Qt::WA_InputMethodEnabled);
    }

    LRESULT Send(UINT message, WPARAM w = 0, LPARAM l = 0)
    {
        return dead ? 0 : proc(this, message, w, l);
    }

    WNDPROC proc;
    LONG_PTR user = 0;
    QHash<QString, HANDLE> props;
    QImage frame;
    bool dead = false;
    bool primary = true;

protected:
    void paintEvent(QPaintEvent*) override
    {
        frame = QImage(size(), QImage::Format_ARGB32_Premultiplied);
        frame.fill(Qt::black);
        Send(WM_PAINT);
        QPainter(this).drawImage(0, 0, frame);
    }
    void closeEvent(QCloseEvent* event) override
    {
        Send(WM_CLOSE);
        event->setAccepted(dead);
    }
    void mousePressEvent(QMouseEvent* event) override
    {
        setFocus();
        if (event->button() == Qt::LeftButton) {
            if (!primary && Send(WM_NCHITTEST, 0, Coordinates(event->globalPosition().toPoint())) == HTCAPTION &&
                windowHandle() && windowHandle()->startSystemMove())
                return;
            Send(WM_LBUTTONDOWN, 0, Coordinates(event->position().toPoint()));
        } else if (event->button() == Qt::RightButton) {
            Send(WM_RBUTTONDOWN, 0, Coordinates(event->position().toPoint()));
        }
    }
    void mouseReleaseEvent(QMouseEvent* event) override
    {
        if (event->button() == Qt::LeftButton)
            Send(WM_LBUTTONUP, 0, Coordinates(event->position().toPoint()));
    }
    void mouseDoubleClickEvent(QMouseEvent* event) override
    {
        if (event->button() == Qt::LeftButton)
            Send(WM_LBUTTONDBLCLK, 0, Coordinates(event->position().toPoint()));
    }
    void mouseMoveEvent(QMouseEvent* event) override
    {
        if (!primary && !Send(WM_SETCURSOR, 0, HTCLIENT))
            unsetCursor();
        Send(WM_MOUSEMOVE, 0, Coordinates(event->position().toPoint()));
    }
    void leaveEvent(QEvent*) override { Send(WM_MOUSELEAVE); }
    void wheelEvent(QWheelEvent* event) override
    {
        const int delta = event->pixelDelta().isNull() ? event->angleDelta().y() : event->pixelDelta().y() * 2;
        Send(WM_MOUSEWHEEL, WPARAM(WORD(delta)) << 16, Coordinates(event->position().toPoint()));
    }
    void keyPressEvent(QKeyEvent* event) override
    {
        int key = event->key();
        switch (key) {
        case Qt::Key_Backspace:
            Send(WM_KEYDOWN, VK_BACK);
            Send(WM_CHAR, L'\b');
            return;
        case Qt::Key_Escape: key = VK_ESCAPE; break;
        case Qt::Key_Return:
        case Qt::Key_Enter: key = VK_RETURN; break;
        case Qt::Key_Delete: key = VK_DELETE; break;
        case Qt::Key_F4:
            if (event->modifiers() & Qt::AltModifier) {
                close();
                return;
            }
            key = VK_F4;
            break;
        case Qt::Key_MediaPlay: Send(WM_APP + 3, media_controls::kPlay); return;
        case Qt::Key_MediaPause: Send(WM_APP + 3, media_controls::kPause); return;
        case Qt::Key_MediaNext: Send(WM_APP + 3, media_controls::kNext); return;
        case Qt::Key_MediaPrevious: Send(WM_APP + 3, media_controls::kPrevious); return;
        case Qt::Key_MediaTogglePlayPause:
            if (primary)
                Send(WM_APP + 3, 0);
            return;
        default: break;
        }
        if (key <= 0xff)
            Send(WM_KEYDOWN, WPARAM(key));
        if (!event->modifiers().testFlag(Qt::ControlModifier) && !event->modifiers().testFlag(Qt::MetaModifier))
            for (wchar_t ch : event->text().toStdWString())
                if (ch >= 32)
                    Send(WM_CHAR, ch);
    }
    void inputMethodEvent(QInputMethodEvent* event) override
    {
        for (wchar_t ch : event->commitString().toStdWString())
            Send(WM_CHAR, ch);
    }
    void dragEnterEvent(QDragEnterEvent* event) override
    {
        if (event->mimeData()->hasUrls())
            event->acceptProposedAction();
    }
    void dropEvent(QDropEvent* event) override
    {
        QStringList files;
        for (const auto& url : event->mimeData()->urls())
            if (url.isLocalFile())
                files.append(url.toLocalFile());
        if (!files.isEmpty()) {
            Send(WM_DROPFILES, reinterpret_cast<WPARAM>(&files));
            event->acceptProposedAction();
        }
    }
};

QHash<QString, WNDPROC> classes;
std::map<std::pair<HWND, UINT_PTR>, QTimer*> timers;
UINT_PTR nextTimer = 1024;
std::wstring clipboardText;
}

BOOL RegisterClassW(const WNDCLASSW* wc)
{
    classes.insert(QString::fromWCharArray(wc->lpszClassName), wc->lpfnWndProc);
    return TRUE;
}

BOOL UnregisterClassW(LPCWSTR name, HINSTANCE) { return classes.remove(QString::fromWCharArray(name)) != 0; }

HWND CreateWindowExW(DWORD extended, LPCWSTR cls, LPCWSTR title, DWORD style, int x, int y, int width, int height,
                     HWND, HANDLE, HINSTANCE, void* data)
{
    const auto proc = classes.value(QString::fromWCharArray(cls));
    if (!proc)
        return nullptr;
    const bool popup = (style & WS_POPUP) != 0;
    Qt::WindowFlags flags = Qt::Window;
    if (popup)
        flags |= Qt::FramelessWindowHint;
    if (extended & WS_EX_TOPMOST)
        flags |= Qt::WindowStaysOnTopHint;
    auto* window = new Window(proc, flags);
    window->primary = !popup;
    window->setWindowTitle(QString::fromWCharArray(title));
    window->resize(width, height);
    if (x != CW_USEDEFAULT && y != CW_USEDEFAULT)
        window->move(x, y);
    if (!popup) {
        MINMAXINFO limit{};
        window->Send(WM_GETMINMAXINFO, 0, reinterpret_cast<LPARAM>(&limit));
        window->setMinimumSize(limit.ptMinTrackSize.x, limit.ptMinTrackSize.y);
    }
    CREATESTRUCTW create{data};
    window->Send(WM_NCCREATE, 0, reinterpret_cast<LPARAM>(&create));
    return window;
}

BOOL DestroyWindow(HWND hwnd)
{
    if (!IsWindow(hwnd))
        return FALSE;
    auto* window = static_cast<Window*>(hwnd);
    window->Send(WM_DESTROY);
    window->Send(WM_NCDESTROY);
    window->dead = true;
    window->hide();
    for (auto it = timers.begin(); it != timers.end();) {
        if (it->first.first == hwnd) {
            it->second->stop();
            it = timers.erase(it);
        } else {
            ++it;
        }
    }
    window->deleteLater();
    return TRUE;
}

LRESULT DefWindowProcW(HWND, UINT, WPARAM, LPARAM) { return 0; }
LRESULT CallWindowProcW(WNDPROC proc, HWND hwnd, UINT message, WPARAM w, LPARAM l) { return proc(hwnd, message, w, l); }
LONG_PTR GetWindowLongPtrW(HWND hwnd, int index)
{
    auto* window = static_cast<Window*>(hwnd);
    return index == GWLP_WNDPROC ? reinterpret_cast<LONG_PTR>(window->proc) : window->user;
}
LONG_PTR SetWindowLongPtrW(HWND hwnd, int index, LONG_PTR value)
{
    const LONG_PTR previous = GetWindowLongPtrW(hwnd, index);
    auto* window = static_cast<Window*>(hwnd);
    if (index == GWLP_WNDPROC)
        window->proc = reinterpret_cast<WNDPROC>(value);
    else
        window->user = value;
    return previous;
}
BOOL SetPropW(HWND hwnd, LPCWSTR key, HANDLE value)
{
    static_cast<Window*>(hwnd)->props.insert(QString::fromWCharArray(key), value);
    return TRUE;
}
HANDLE GetPropW(HWND hwnd, LPCWSTR key) { return static_cast<Window*>(hwnd)->props.value(QString::fromWCharArray(key)); }
HANDLE RemovePropW(HWND hwnd, LPCWSTR key) { return static_cast<Window*>(hwnd)->props.take(QString::fromWCharArray(key)); }
BOOL IsWindow(HWND hwnd) { return hwnd && !static_cast<Window*>(hwnd)->dead; }
BOOL IsWindowVisible(HWND hwnd) { return hwnd && hwnd->isVisible(); }
BOOL IsWindowEnabled(HWND hwnd)
{
    auto* modal = QApplication::activeModalWidget();
    return hwnd && hwnd->isEnabled() && (!modal || modal == hwnd);
}
BOOL IsIconic(HWND hwnd) { return hwnd && hwnd->isMinimized(); }
BOOL IsZoomed(HWND hwnd) { return hwnd && hwnd->isMaximized(); }
void ShowWindow(HWND hwnd, int command)
{
    if (command == SW_HIDE)
        hwnd->hide();
    else if (command == SW_MINIMIZE)
        hwnd->showMinimized();
    else if (command == SW_SHOWMAXIMIZED)
        hwnd->showMaximized();
    else if (command == SW_RESTORE || command == SW_SHOWNORMAL)
        hwnd->showNormal();
    else
        hwnd->show();
}
void SetForegroundWindow(HWND hwnd) { hwnd->activateWindow(); }
void BringWindowToTop(HWND hwnd) { hwnd->raise(); }
void SetFocus(HWND hwnd) { hwnd->setFocus(); }
BOOL SetWindowPos(HWND hwnd, HWND, int x, int y, int w, int h, UINT flags)
{
    if (!(flags & SWP_NOMOVE))
        hwnd->move(x, y);
    if (!(flags & SWP_NOSIZE))
        hwnd->resize(w, h);
    if (flags & SWP_SHOWWINDOW)
        hwnd->show();
    return TRUE;
}
BOOL GetWindowPlacement(HWND hwnd, WINDOWPLACEMENT* place)
{
    place->rcNormalPosition = Edges(hwnd->normalGeometry());
    place->showCmd = hwnd->isMaximized() ? SW_SHOWMAXIMIZED : SW_SHOWNORMAL;
    return TRUE;
}
BOOL SetWindowPlacement(HWND hwnd, const WINDOWPLACEMENT* place)
{
    auto r = place->rcNormalPosition;
    hwnd->setGeometry(r.left, r.top, r.right - r.left, r.bottom - r.top);
    ShowWindow(hwnd, place->showCmd);
    return TRUE;
}
HMONITOR MonitorFromWindow(HWND hwnd, DWORD) { return hwnd ? hwnd->screen() : QApplication::primaryScreen(); }
HMONITOR MonitorFromRect(const RECT* r, DWORD flags)
{
    for (auto* screen : QApplication::screens())
        if (screen->geometry().intersects(QRect(r->left, r->top, r->right - r->left, r->bottom - r->top)))
            return screen;
    return flags == MONITOR_DEFAULTTONULL ? nullptr : QApplication::primaryScreen();
}
BOOL GetMonitorInfoW(HMONITOR handle, MONITORINFO* info)
{
    auto* screen = static_cast<QScreen*>(handle);
    if (!screen)
        return FALSE;
    info->rcMonitor = Edges(screen->geometry());
    info->rcWork = Edges(screen->availableGeometry());
    return TRUE;
}
BOOL SystemParametersInfoW(UINT, UINT, RECT* work, UINT)
{
    MONITORINFO monitor{};
    if (!GetMonitorInfoW(QApplication::primaryScreen(), &monitor))
        return FALSE;
    *work = monitor.rcWork;
    return TRUE;
}
BOOL InvalidateRect(HWND hwnd, const RECT*, BOOL)
{
    if (!IsWindow(hwnd))
        return FALSE;
    hwnd->update();
    return TRUE;
}
BOOL GetClientRect(HWND hwnd, RECT* area) { *area = Edges(hwnd->rect()); return TRUE; }
BOOL GetCursorPos(POINT* out)
{
    const auto pos = QCursor::pos();
    *out = {pos.x(), pos.y()};
    return TRUE;
}
BOOL ScreenToClient(HWND hwnd, POINT* out)
{
    const auto pos = hwnd->mapFromGlobal(QPoint(out->x, out->y));
    *out = {pos.x(), pos.y()};
    return TRUE;
}
HDC BeginPaint(HWND hwnd, PAINTSTRUCT*) { return &static_cast<Window*>(hwnd)->frame; }
void EndPaint(HWND, PAINTSTRUCT*) {}
void SetCursor(HCURSOR cursor)
{
    if (auto* widget = QApplication::widgetAt(QCursor::pos()))
        widget->setCursor(reinterpret_cast<std::intptr_t>(cursor) == 32649 ? Qt::PointingHandCursor : Qt::ArrowCursor);
}
short GetKeyState(int key)
{
    auto flags = QApplication::keyboardModifiers();
    return (flags & (key == VK_CONTROL ? Qt::ControlModifier : Qt::ShiftModifier)) ? -1 : 0;
}
BOOL PostMessageW(HWND hwnd, UINT message, WPARAM w, LPARAM l)
{
    return hwnd && QMetaObject::invokeMethod(hwnd, [hwnd, message, w, l] {
        static_cast<Window*>(hwnd)->Send(message, w, l);
    }, Qt::QueuedConnection);
}
UINT_PTR SetTimer(HWND hwnd, UINT_PTR id, UINT interval, TIMERPROC proc)
{
    if (!id)
        id = nextTimer++;
    KillTimer(hwnd, id);
    QObject* owner = hwnd ? static_cast<QObject*>(hwnd) : qApp;
    auto* timer = new QTimer(owner);
    timers[{hwnd, id}] = timer;
    QObject::connect(timer, &QTimer::timeout, owner, [hwnd, id, proc] {
        if (proc)
            proc(hwnd, WM_TIMER, id, DWORD(GetTickCount64()));
        else if (hwnd)
            static_cast<Window*>(hwnd)->Send(WM_TIMER, id);
    });
    timer->start(int(interval));
    return id;
}
BOOL KillTimer(HWND hwnd, UINT_PTR id)
{
    auto it = timers.find({hwnd, id});
    if (it == timers.end())
        return FALSE;
    it->second->stop();
    it->second->deleteLater();
    timers.erase(it);
    return TRUE;
}
void PostQuitMessage(int status) { QApplication::exit(status); }

int MessageBoxW(HWND owner, LPCWSTR text, LPCWSTR title, UINT flags)
{
    const auto body = QString::fromWCharArray(text);
    const auto caption = QString::fromWCharArray(title);
    if (flags & MB_OKCANCEL)
        return QMessageBox::question(owner, caption, body, QMessageBox::Ok | QMessageBox::Cancel,
                                     QMessageBox::Cancel) == QMessageBox::Ok ? IDOK : 0;
    QMessageBox::information(owner, caption, body);
    return IDOK;
}
BOOL OpenClipboard(HWND) { clipboardText = QApplication::clipboard()->text().toStdWString(); return TRUE; }
HANDLE GetClipboardData(UINT) { return clipboardText.empty() ? nullptr : clipboardText.data(); }
void CloseClipboard() { clipboardText.clear(); }
void DragAcceptFiles(HWND hwnd, BOOL accept) { hwnd->setAcceptDrops(accept); }
UINT DragQueryFileW(HDROP handle, UINT index, wchar_t* out, UINT capacity)
{
    const auto& files = *static_cast<QStringList*>(handle);
    if (index == 0xffffffff)
        return UINT(files.size());
    if (index >= UINT(files.size()))
        return 0;
    const auto path = files.at(index).toStdWString();
    if (!out || !capacity)
        return UINT(path.size());
    const auto length = std::min<std::size_t>(path.size(), capacity - 1);
    std::copy_n(path.begin(), length, out);
    out[length] = 0;
    return UINT(length);
}
