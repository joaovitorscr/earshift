#define WIN32_LEAN_AND_MEAN
#define UNICODE
#define _UNICODE
#include <windows.h>
#include <shellapi.h>
#include <dwmapi.h>
#include <shlwapi.h>
#include <stdio.h>
#include <initializer_list>
#include "battery.h"
#include "startup.h"

UINT es_airpods(UINT index);
HANDLE watchPlayback();
void checkPlayback();
void stopPlaybackWatch();
bool startBattery(HWND target, UINT update, UINT unavailable) noexcept;
void stopBattery() noexcept;

extern "C" int es_name(UINT, char *, size_t);
extern "C" int es_state(UINT);

namespace {
constexpr wchar_t WindowClass[] = L"Earshift.AudioPanel";
constexpr UINT Tray = WM_APP + 1, Publish = WM_APP + 2, Open = WM_APP + 3;
constexpr UINT Battery = WM_APP + 4, BatteryUnavailable = WM_APP + 5;
constexpr int BatteryHeight = 66;
constexpr int PageSize = 5, Width = 400, Top = 68, RowHeight = 78;
constexpr int CloseId = 10, SwitchId = 11, PageId = 12, FirstRow = 20;
constexpr COLORREF Background = RGB(16, 24, 34), Card = RGB(28, 40, 54),
    Accent = RGB(100, 232, 207), White = RGB(242, 248, 252), Muted = RGB(169, 186, 204);

struct Row {
    int index, state;
    WCHAR name[512];
    UINT model;
    battery::History levels;
    bool duplicate;
};
struct Snapshot {
    Row *rows;
    int count;
    WCHAR message[256];
    bool failed;
    bool listening;
};

// Input is serialized by the auto-reset event. No endpoint pointers or
// Blood-owned buffers cross into the window thread.
HANDLE ready, clicked, thread;
HWND window;
int command;
Snapshot view;
HWND actions[PageSize], closeButton, switchButton, pageButton;
int page, switching = -1, dpi = 96, busyRow = -1;
bool busy = true, quitting;
bool showOnPublish;
UINT taskbarCreated;
NOTIFYICONDATAW tray{};
HICON icon;
HFONT title, body, captionFont, label, glyph;

int px(int n) { return MulDiv(n, dpi, 96); }
int visibleRows() { return max(1, min(PageSize, view.count - page)); }
int rowTop(int i) {
    int y = Top + i * RowHeight;
    for (int n = 0; n < i && page + n < view.count; ++n)
        if (view.rows[page + n].model) y += BatteryHeight;
    return y;
}
int footer() { return rowTop(visibleRows()); }
int height() {
    if (switching < 0 && view.count <= PageSize && !view.message[0]) return footer() + 6;
    return footer() + (view.failed ? 88 : 54);
}

void box(HDC dc, int x, int y, int w, int h, COLORREF color, int radius = 0) {
    HBRUSH brush = CreateSolidBrush(color);
    HGDIOBJ old = SelectObject(dc, brush);
    HGDIOBJ pen = SelectObject(dc, GetStockObject(NULL_PEN));
    RoundRect(dc, px(x), px(y), px(x + w + 1), px(y + h + 1), px(radius * 2), px(radius * 2));
    SelectObject(dc, pen);
    SelectObject(dc, old);
    DeleteObject(brush);
}

void text(HDC dc, LPCWSTR value, HFONT font, COLORREF color, int x, int y, int w, int h,
          UINT flags = DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS) {
    RECT rect{px(x), px(y), px(x + w), px(y + h)};
    auto old = SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, color);
    DrawTextW(dc, value, -1, &rect, flags | DT_NOPREFIX);
    SelectObject(dc, old);
}

HFONT makeFont(int size, int weight, LPCWSTR face = L"Segoe UI") {
    return CreateFontW(-px(size), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                       OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, face);
}

void fonts(bool create) {
    for (HFONT f : {title, body, captionFont, label, glyph}) if (f) DeleteObject(f);
    if (create) {
        title = makeFont(21, 650);
        body = makeFont(15, 600);
        captionFont = makeFont(13, 400);
        label = makeFont(13, 600);
        glyph = makeFont(21, 400, L"Segoe Fluent Icons");
    }
}

HICON makeIcon() {
    // Draw the waveform at tray resolution with a transparent silhouette.
    BYTE mask[128], pixels[32 * 32 * 4]{};
    ZeroMemory(mask, sizeof(mask));
    for (int y = 0; y < 32; ++y) {
        for (int x = 0; x < 32; ++x) {
            int d = abs(y - 16);
            bool wave = (x >= 1 && x <= 4 && d <= 3) || (x >= 8 && x <= 11 && d <= 9)
                     || (x >= 15 && x <= 18 && d <= 14);
            bool arrow = d <= 7 && x + d >= 27 && x + d <= 31;
            BYTE *p = pixels + (y * 32 + x) * 4;
            if (wave || arrow) {
                p[0] = arrow ? 255 : 207;
                p[1] = arrow ? 255 : 232;
                p[2] = arrow ? 255 : 100;
                p[3] = 255;
            }
        }
    }
    ICONINFO info{TRUE, 0, 0, CreateBitmap(32, 32, 1, 1, mask), CreateBitmap(32, 32, 1, 32, pixels)};
    HICON result = CreateIconIndirect(&info);
    DeleteObject(info.hbmMask);
    DeleteObject(info.hbmColor);
    return result;
}

void paintCell(HDC dc, int x, int y, LPCWSTR name, const battery::Cell &cell, battery::Time now,
               LPCWSTR missing) {
    bool known = cell.available(now);
    bool live = cell.fresh(now);
    WCHAR value[12] = L"\x2014", age[32]{};
    if (known) swprintf_s(value, L"%d%%", cell.percent);
    LPCWSTR detail = missing;
    if (live) detail = cell.charging ? L"Charging" : L"";
    else if (known) {
        unsigned minutes = unsigned((now - cell.seen) / 60000);
        if (!minutes) detail = L"Last seen <1m";
        else {
            swprintf_s(age, minutes < 60 ? L"%u min ago" : L"%u hr ago", minutes < 60 ? minutes : minutes / 60);
            detail = age;
        }
    }
    COLORREF color = !live ? Muted : cell.percent <= 20 && !cell.charging ? RGB(255, 174, 119) : Accent;
    text(dc, name, captionFont, Muted, x, y, 53, 20);
    text(dc, value, label, live ? White : Muted, x + 54, y, 44, 20, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    box(dc, x, y + 25, 98, 5, RGB(57, 73, 89), 2);
    if (known && cell.percent) box(dc, x, y + 25, 98 * cell.percent / 100, 5, color, 2);
    text(dc, detail, captionFont, live ? Accent : Muted, x, y + 33, 102, 21);
}

void paintBattery(HDC dc, const Row &row, int y) {
    auto now = GetTickCount64();
    if (row.duplicate || now < row.levels.ambiguousUntil || !view.listening) {
        text(dc, !view.listening ? L"Battery unavailable. Check Bluetooth and reopen."
                                 : L"Multiple matching AirPods. Battery readings paused.",
             captionFont, Muted, 30, y, 340, 54, DT_WORDBREAK);
        return;
    }
    paintCell(dc, 30, y, L"Left", row.levels.left, now, L"Waiting");
    paintCell(dc, 151, y, L"Right", row.levels.right, now, L"Waiting");
    paintCell(dc, 272, y, L"Case", row.levels.dock, now, L"Open lid");
}

void paint(HDC dc) {
    box(dc, 0, 0, Width, height(), Background);
    DrawIconEx(dc, px(21), px(21), icon, px(25), px(25), 0, nullptr, DI_NORMAL);
    text(dc, L"Earshift", title, White, 57, 15, 160, 35);
    if (!view.count) {
        text(dc, L"No Bluetooth stereo outputs", body, White, 24, Top + 5, 350, 24);
        text(dc, L"Pair your headphones in Windows, then reopen.", captionFont, Muted, 24, Top + 31, 352, 23);
    }
    for (int i = 0; i < PageSize && page + i < view.count; ++i) {
        const Row &row = view.rows[page + i];
        int y = rowTop(i);
        box(dc, 14, y, Width - 28, 70 + (row.model ? BatteryHeight : 0), Card, 12);
        if (row.model) paintBattery(dc, row, y + 64);
        text(dc, StrStrIW(row.name, L"AirPods") ? L"\xE95A" : L"\xE7F6",
             glyph, row.state == 1 ? Accent : Muted, 29, y + 19, 29, 32);
        text(dc, row.name, body, White, 66, y + 11, 198, 24);
        LPCWSTR state = row.state == 1 ? L"Connected" : row.state == 0 ? L"Disconnected" : L"Unavailable";
        if (busyRow == page + i) state = row.state == 1 ? L"Disconnecting..." : L"Connecting...";
        box(dc, 67, y + 43, 7, 7, row.state == 1 ? Accent : Muted, 4);
        text(dc, state, captionFont, Muted, 81, y + 35, 178, 22);
    }
    if (view.failed) {
        text(dc, view.message, captionFont, RGB(255, 178, 149), 22, footer() + 2, 355, 43, DT_WORDBREAK);
    } else if (view.message[0]) {
        text(dc, view.message, captionFont, Muted, 22, footer() + 3, 226, 32);
    }
}

void drawButton(const DRAWITEMSTRUCT &item) {
    int id = item.CtlID;
    bool row = id >= FirstRow;
    if (row && page + id - FirstRow >= view.count) return;
    bool primary = row && view.rows[page + id - FirstRow].state == 0;
    bool enabled = !(item.itemState & ODS_DISABLED);
    int width = row ? 104 : id == CloseId ? 32 : 128;
    int h = row ? 34 : 32;
    COLORREF bg = row ? Card : Background;
    box(item.hDC, 0, 0, width, h, bg);
    COLORREF fill = primary && enabled ? Accent : RGB(46, 63, 80);
    if (item.itemState & ODS_SELECTED) fill = RGB(127, 168, 183);
    if (id != CloseId) box(item.hDC, 0, 0, width, h, fill, 8);
    LPCWSTR caption = id == CloseId ? L"\x00D7" : id == SwitchId ? L"Switch" :
        id == PageId ? L"Next page" : primary ? L"Connect" : L"Disconnect";
    text(item.hDC, caption, id == CloseId ? title : label, !enabled ? Muted : primary ? Background : White,
         0, 0, width, h, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    if (item.itemState & ODS_FOCUS) {
        RECT r = item.rcItem;
        InflateRect(&r, -3, -3);
        DrawFocusRect(item.hDC, &r);
    }
}

void place(HWND button, int x, int y, int w, int h, bool enabled) {
    SetWindowPos(button, nullptr, px(x), px(y), px(w), px(h), SWP_NOZORDER | SWP_SHOWWINDOW);
    EnableWindow(button, enabled);
}

void layout() {
    switching = -1;
    if (view.count == 2 && view.rows[0].state + view.rows[1].state == 1 &&
        view.rows[0].state >= 0 && view.rows[1].state >= 0) {
        switching = view.rows[0].state;
    }
    RECT area{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &area, 0);
    SetWindowPos(window, HWND_TOPMOST, area.right - px(Width + 12), area.bottom - px(height() + 12),
                 px(Width), px(height()), SWP_NOACTIVATE);
    place(closeButton, 352, 16, 32, 32, true);
    for (int i = 0; i < PageSize; ++i) {
        if (page + i >= view.count) {
            ShowWindow(actions[i], SW_HIDE);
            continue;
        }
        const Row &row = view.rows[page + i];
        WCHAR name[560]{};
        swprintf_s(name, L"%s %s", row.state == 1 ? L"Disconnect" : L"Connect", row.name);
        SetWindowTextW(actions[i], name);
        place(actions[i], 268, rowTop(i) + 18, 104, 34, !busy && row.state >= 0);
    }
    int y = footer() + (view.failed ? 40 : 3);
    if (switching >= 0) place(switchButton, 252, y, 128, 32, !busy);
    else ShowWindow(switchButton, SW_HIDE);
    if (view.count > PageSize) place(pageButton, 252, y, 128, 32, !busy);
    else ShowWindow(pageButton, SW_HIDE);
    RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
}

void send(int index, bool swap = false) {
    if (busy || quitting || index >= view.count) return;
    if (index >= 0 && view.rows[index].state < 0) return;
    busy = true;
    busyRow = index;
    view.failed = false;
    view.message[0] = 0;
    // Negative commands refresh or exit. The remainder modulo 3 records
    // the intended operation so a concurrent state change can't invert it.
    command = index < 0 ? -1 : view.rows[index].index * 3 + (swap ? 2 : 1 - view.rows[index].state);
    layout();
    SetEvent(clicked);
}

void openPanel() {
    if (quitting) return;
    send(-1);
    ShowWindow(window, SW_SHOW);
    SetForegroundWindow(window);
    SetFocus(window);
}

void contextMenu() {
    startup::Shortcut shortcut;
    bool active = false;
    HRESULT result = shortcut.locate();
    if (SUCCEEDED(result)) result = shortcut.enabled(active);
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, 1, L"Open Earshift");
    AppendMenuW(menu, MF_STRING | (active ? MF_CHECKED : MF_UNCHECKED), 3, L"Start with Windows");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, 2, L"Quit Earshift");
    POINT point;
    GetCursorPos(&point);
    SetForegroundWindow(window);
    int choice = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, point.x, point.y, 0, window, nullptr);
    DestroyMenu(menu);
    if (choice == 1) openPanel();
    if (choice == 3) {
        if (SUCCEEDED(result)) result = shortcut.set(!active);
        if (FAILED(result)) {
            LPCWSTR message = result == HRESULT_FROM_WIN32(ERROR_ALREADY_EXISTS)
                ? L"A different Earshift shortcut already exists in your Startup folder."
                : L"Could not update Earshift in your Windows Startup folder.";
            MessageBoxW(window, message, L"Earshift", MB_ICONERROR);
        }
    }
    if (choice == 2) {
        quitting = true;
        ShowWindow(window, SW_HIDE);
        if (!busy) {
            command = -2;
            SetEvent(clicked);
        }
    }
}

LRESULT CALLBACK procedure(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == taskbarCreated && taskbarCreated) Shell_NotifyIconW(NIM_ADD, &tray);
    switch (msg) {
    case Publish: {
        if (quitting) return 0;
        auto &next = *reinterpret_cast<Snapshot *>(lp);
        for (int i = 0; i < next.count; ++i) {
            Row &row = next.rows[i];
            if (!row.model) continue;
            for (int j = 0; j < next.count; ++j)
                if (i != j && next.rows[j].model == row.model) row.duplicate = true;
            for (int j = 0; j < view.count; ++j)
                if (!row.duplicate && row.model == view.rows[j].model) row.levels = view.rows[j].levels;
        }
        if (view.rows) HeapFree(GetProcessHeap(), 0, view.rows);
        view = next;
        busy = false;
        busyRow = -1;
        if (page >= view.count) page = 0;
        layout();
        if (wp) {
            ShowWindow(hwnd, SW_SHOW);
            SetForegroundWindow(hwnd);
        }
        return 1;
    }
    case Battery:
        for (int i = 0; i < view.count; ++i) {
            Row &row = view.rows[i];
            if (!row.duplicate && row.model == (wp >> 24)) {
                view.listening = true;
                row.levels.receive(lp, wp, GetTickCount64());
                if (IsWindowVisible(hwnd)) InvalidateRect(hwnd, nullptr, FALSE);
            }
        }
        return 0;
    case BatteryUnavailable:
        view.listening = false;
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    case WM_SHOWWINDOW:
        if (wp) SetTimer(hwnd, 1, 5000, nullptr);
        else KillTimer(hwnd, 1);
        break;
    case WM_TIMER:
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    case WM_COMMAND: {
        int id = LOWORD(wp);
        if (HIWORD(wp) != BN_CLICKED) break;
        if (id == CloseId) ShowWindow(hwnd, SW_HIDE);
        if (id == PageId) {
            page += PageSize;
            if (page >= view.count) page = 0;
            layout();
        }
        if (id == SwitchId && switching >= 0) send(switching, true);
        if (id >= FirstRow && id < FirstRow + PageSize) send(page + id - FirstRow);
        return 0;
    }
    case Open:
        openPanel();
        return 0;
    case Tray:
        if (lp == WM_LBUTTONUP) openPanel();
        if (lp == WM_RBUTTONUP) contextMenu();
        return 0;
    case WM_ACTIVATE:
        if (LOWORD(wp) == WA_INACTIVE) ShowWindow(hwnd, SW_HIDE);
        return 0;
    case WM_CLOSE:
        ShowWindow(hwnd, SW_HIDE);
        return 0;
    case WM_DPICHANGED:
        dpi = HIWORD(wp);
        fonts(true);
        layout();
        return 0;
    case WM_DRAWITEM:
        drawButton(*reinterpret_cast<DRAWITEMSTRUCT *>(lp));
        return TRUE;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        HDC mem = CreateCompatibleDC(dc);
        HBITMAP bitmap = CreateCompatibleBitmap(dc, px(Width), px(height()));
        auto old = SelectObject(mem, bitmap);
        paint(mem);
        BitBlt(dc, 0, 0, px(Width), px(height()), mem, 0, 0, SRCCOPY);
        SelectObject(mem, old);
        DeleteObject(bitmap);
        DeleteDC(mem);
        EndPaint(hwnd, &ps);
        return 0;
    }
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

HWND button(int id, LPCWSTR caption) {
    return CreateWindowExW(0, L"BUTTON", caption, WS_CHILD | WS_TABSTOP | BS_OWNERDRAW,
                           0, 0, 0, 0, window, reinterpret_cast<HMENU>(INT_PTR(id)), nullptr, nullptr);
}

DWORD WINAPI windowThread(void *) {
    WNDCLASSW cls{};
    cls.hInstance = GetModuleHandleW(nullptr);
    cls.lpszClassName = WindowClass;
    cls.lpfnWndProc = procedure;
    cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassW(&cls);
    window = CreateWindowExW(WS_EX_TOOLWINDOW, WindowClass, L"Earshift", WS_POPUP | WS_CLIPCHILDREN,
                             0, 0, 0, 0, nullptr, nullptr, cls.hInstance, nullptr);
    if (!window) {
        SetEvent(ready);
        return 1;
    }
    HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    dpi = GetDpiForWindow(window);
    fonts(true);
    DWORD round = 2;
    DwmSetWindowAttribute(window, DWMWA_WINDOW_CORNER_PREFERENCE, &round, sizeof(round));
    for (int i = 0; i < PageSize; ++i) actions[i] = button(FirstRow + i, L"");
    switchButton = button(SwitchId, L"Switch headphones");
    pageButton = button(PageId, L"Next page");
    closeButton = button(CloseId, L"Hide Earshift");
    taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    tray.cbSize = sizeof(tray);
    tray.hWnd = window;
    tray.uID = 1;
    tray.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    tray.uCallbackMessage = Tray;
    tray.hIcon = icon = makeIcon();
    lstrcpyW(tray.szTip, L"Earshift");
    bool available = Shell_NotifyIconW(NIM_ADD, &tray) != 0;
    // At sign-in Explorer may still be initializing the notification area.
    for (int retry = 0; !available && !showOnPublish && retry < 10; ++retry) {
        Sleep(500);
        available = Shell_NotifyIconW(NIM_ADD, &tray) != 0;
    }
    if (!available) MessageBoxW(nullptr, L"Could not create the tray icon.", L"Earshift", MB_ICONERROR);
    SetEvent(ready);
    MSG msg;
    while (available && GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (msg.message == WM_KEYDOWN) {
            if ((msg.lParam & (1L << 30)) && msg.wParam != VK_TAB) continue;
            if (msg.wParam == VK_ESCAPE) { ShowWindow(window, SW_HIDE); continue; }
            if (msg.wParam == VK_TAB) {
                HWND next = GetNextDlgTabItem(window, GetFocus(), GetKeyState(VK_SHIFT) < 0);
                if (next) SetFocus(next);
                continue;
            }
            if (msg.wParam == VK_RETURN && GetFocus() != window) {
                SendMessageW(GetFocus(), BM_CLICK, 0, 0);
                continue;
            }
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    Shell_NotifyIconW(NIM_DELETE, &tray);
    DestroyWindow(window);
    DestroyIcon(icon);
    fonts(false);
    if (view.rows) HeapFree(GetProcessHeap(), 0, view.rows);
    if (SUCCEEDED(com)) CoUninitialize();
    return 0;
}
} // namespace

extern "C" int es_start_panel(int quiet) {
    FreeConsole();
    if (HWND existing = FindWindowW(WindowClass, nullptr)) {
        if (quiet) return 0;
        DWORD pid;
        GetWindowThreadProcessId(existing, &pid);
        AllowSetForegroundWindow(pid);
        PostMessageW(existing, Open, 0, 0);
        return 0;
    }
    showOnPublish = !quiet;
    ready = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    clicked = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!ready || !clicked) return -1;
    thread = CreateThread(nullptr, 0, windowThread, nullptr, 0, nullptr);
    if (!thread) return -1;
    WaitForSingleObject(ready, INFINITE);
    CloseHandle(ready);
    return window ? 1 : -1;
}

extern "C" int es_next(int count, const char *message, size_t length, int failed) {
    Snapshot snapshot{};
    bool needBattery = false;
    snapshot.failed = failed != 0;
    if (length) MultiByteToWideChar(CP_UTF8, 0, message, int(length), snapshot.message, 255);
    if (count > 0) {
        snapshot.rows = static_cast<Row *>(HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, count * sizeof(Row)));
        if (!snapshot.rows) return -2;
        snapshot.count = count;
        for (int i = 0; i < count; ++i) {
            Row row{};
            row.index = i;
            row.model = es_airpods(i);
            if (row.model) needBattery = true;
            row.state = es_state(i);
            char name[2048];
            int n = es_name(i, name, sizeof(name));
            MultiByteToWideChar(CP_UTF8, 0, name, n, row.name, 511);
            // Keep the rows alphabetical even when Windows reorders endpoints.
            int pos = i;
            while (pos > 0 && lstrcmpiW(snapshot.rows[pos - 1].name, row.name) > 0) {
                snapshot.rows[pos] = snapshot.rows[pos - 1];
                --pos;
            }
            snapshot.rows[pos] = row;
        }
    }
    if (needBattery) snapshot.listening = startBattery(window, Battery, BatteryUnavailable);
    else stopBattery();
    if (!SendMessageW(window, Publish, showOnPublish, reinterpret_cast<LPARAM>(&snapshot))) {
        if (snapshot.rows) HeapFree(GetProcessHeap(), 0, snapshot.rows);
        return -2;
    }
    showOnPublish = false;
    HANDLE waits[] = {clicked, thread, watchPlayback()};
    for (;;) {
        DWORD result = WaitForMultipleObjects(waits[2] ? 3 : 2, waits, FALSE, INFINITE);
        if (result == WAIT_OBJECT_0) return command;
        if (result != WAIT_OBJECT_0 + 2) return -2;
        checkPlayback();
    }
}

extern "C" void es_stop_panel() {
    stopPlaybackWatch();
    stopBattery();
    PostThreadMessageW(GetThreadId(thread), WM_QUIT, 0, 0);
    WaitForSingleObject(thread, INFINITE);
    CloseHandle(thread);
    CloseHandle(clicked);
}
