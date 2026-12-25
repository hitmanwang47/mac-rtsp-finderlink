#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif
#ifndef WINVER
#define WINVER 0x0601
#endif

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>

#include "config_history.h"
#include "locator.h"
#include "resource.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace rtsp_finder;

namespace {

const wchar_t kWindowClass[] = L"LanRtspShortcutFinderWindow";
const wchar_t kWindowTitle[] = L"RTSP 快捷方式生成器";

const int IDC_COMBO_PRESET = 1000;
const int IDC_EDIT_MAC = 1001;
const int IDC_EDIT_USER = 1002;
const int IDC_EDIT_PASS = 1003;
const int IDC_CHECK_SHOW = 1004;
const int IDC_BTN_GO = 1005;
const int IDC_BTN_OPEN = 1006;
const int IDC_HISTORY_MAC = 1007;
const int IDC_HISTORY_USER = 1008;
const int IDC_HISTORY_PASS = 1009;
const int ID_HISTORY_ITEM_BASE = 41000;

const UINT WM_APP_PROGRESS = WM_APP + 10;
const UINT WM_APP_RESULT = WM_APP + 11;
const UINT EM_SET_CUE_BANNER = 0x1501;

enum UiState {
    UI_IDLE,
    UI_SCANNING,
    UI_SUCCESS,
    UI_ERROR
};

enum HistoryField {
    HISTORY_MAC,
    HISTORY_USER,
    HISTORY_PASSWORD
};

struct WorkerStart {
    HWND window;
    MacAddress mac;
};

struct UiResult {
    SearchResult result;
};

struct InputLayout {
    int frameX;
    int frameY;
    int frameWidth;
    int frameHeight;
    int editX;
    int editY;
    int editWidth;
    int editHeight;
    int arrowX;
    int arrowY;
    int arrowWidth;
    int arrowHeight;
};

COLORREF Rgb(int red, int green, int blue) {
    return RGB(red, green, blue);
}

const InputLayout kMacLayout = {
    32, 202, 616, 38,
    34, 204, 570, 34,
    604, 204, 42, 34
};

const InputLayout kUserLayout = {
    32, 291, 286, 38,
    34, 293, 240, 34,
    274, 293, 42, 34
};

const InputLayout kPassLayout = {
    334, 291, 236, 38,
    336, 293, 190, 34,
    526, 293, 42, 34
};

HINSTANCE g_instance = NULL;
HWND g_window = NULL;
HWND g_hCombo = NULL;
HWND g_hMac = NULL;
HWND g_hUser = NULL;
HWND g_hPass = NULL;
HWND g_hShow = NULL;
HWND g_hGo = NULL;
HWND g_hOpen = NULL;
HWND g_hHistoryMac = NULL;
HWND g_hHistoryUser = NULL;
HWND g_hHistoryPass = NULL;
HWND g_hTooltip = NULL;

WNDPROC g_oldEditProc = NULL;
WNDPROC g_oldButtonProc = NULL;

HFONT g_fontTitle = NULL;
HFONT g_fontLabel = NULL;
HFONT g_fontInput = NULL;
HFONT g_fontButton = NULL;
HFONT g_fontStatus = NULL;
HFONT g_fontSmall = NULL;
HFONT g_fontPath = NULL;

HBRUSH g_brushWindowBg = NULL;
HBRUSH g_brushWhite = NULL;
HBRUSH g_brushHeader = NULL;
HBRUSH g_brushAccent = NULL;
HBRUSH g_brushFooter = NULL;
HBRUSH g_brushPrimary = NULL;
HBRUSH g_brushPrimaryHover = NULL;
HBRUSH g_brushPrimaryPressed = NULL;
HBRUSH g_brushPrimaryDisabled = NULL;

volatile LONG g_cancelFlag = 0;
volatile LONG g_scanningFlag = 0;
int g_dpi = 96;
UiState g_uiState = UI_IDLE;
int g_progress = 0;
int g_focusedControl = 0;
HWND g_hoverButton = NULL;
bool g_hasShortcut = false;

AppConfig g_config;
std::vector<HistoryRecord> g_history;
MacAddress g_inputMac;
std::wstring g_username;
std::wstring g_password;
std::wstring g_statusText;
std::wstring g_outputDirectory;
std::wstring g_dataDirectory;
std::wstring g_configPath;
std::wstring g_historyPath;
std::wstring g_lastShortcutPath;

int S(int logicalPixels) {
    return MulDiv(logicalPixels, g_dpi, 96);
}

HFONT MakeFont(int pixelHeight, int weight) {
    return CreateFontW(
        -S(pixelHeight), 0, 0, 0,
        weight, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
        L"Microsoft YaHei UI");
}

void FillRectColor(HDC dc, int left, int top, int right, int bottom, HBRUSH brush) {
    RECT rect;
    rect.left = left;
    rect.top = top;
    rect.right = right;
    rect.bottom = bottom;
    FillRect(dc, &rect, brush);
}

void DrawRoundedFill(HDC dc,
                     int left, int top, int right, int bottom,
                     int radius, COLORREF fill) {
    HBRUSH brush = CreateSolidBrush(fill);
    HPEN pen = CreatePen(PS_SOLID, 1, fill);
    HGDIOBJ oldBrush = SelectObject(dc, brush);
    HGDIOBJ oldPen = SelectObject(dc, pen);
    RoundRect(dc, left, top, right, bottom, radius * 2, radius * 2);
    SelectObject(dc, oldPen);
    SelectObject(dc, oldBrush);
    DeleteObject(pen);
    DeleteObject(brush);
}

void DrawRoundedOutline(HDC dc,
                        int left, int top, int right, int bottom,
                        int radius, COLORREF color, int width) {
    HPEN pen = CreatePen(PS_SOLID, width, color);
    HGDIOBJ oldBrush = SelectObject(dc, GetStockObject(NULL_BRUSH));
    HGDIOBJ oldPen = SelectObject(dc, pen);
    RoundRect(dc, left, top, right, bottom, radius * 2, radius * 2);
    SelectObject(dc, oldPen);
    SelectObject(dc, oldBrush);
    DeleteObject(pen);
}

void DrawTextLine(HDC dc,
                  HFONT font,
                  COLORREF color,
                  const std::wstring& text,
                  int left, int top, int right, int bottom,
                  UINT format) {
    HGDIOBJ oldFont = SelectObject(dc, font);
    SetTextColor(dc, color);
    SetBkMode(dc, TRANSPARENT);
    RECT rect;
    rect.left = left;
    rect.top = top;
    rect.right = right;
    rect.bottom = bottom;
    DrawTextW(dc, text.c_str(), static_cast<int>(text.size()),
              &rect, format | DT_NOPREFIX);
    SelectObject(dc, oldFont);
}

void DrawEditFrame(HDC dc,
                   const InputLayout& layout,
                   bool focused,
                   bool enabled) {
    COLORREF color;
    int stroke = 1;
    if (!enabled) {
        color = Rgb(211, 222, 219);
    } else if (focused) {
        color = Rgb(12, 113, 107);
        stroke = S(2);
        if (stroke < 2) {
            stroke = 2;
        }
    } else {
        color = Rgb(190, 205, 201);
    }
    DrawRoundedOutline(
        dc,
        S(layout.frameX), S(layout.frameY),
        S(layout.frameX + layout.frameWidth),
        S(layout.frameY + layout.frameHeight),
        S(8), color, stroke);
}

void DrawNetworkMark(HDC dc) {
    HPEN linePen = CreatePen(PS_SOLID, S(2), Rgb(65, 109, 105));
    HGDIOBJ oldPen = SelectObject(dc, linePen);
    MoveToEx(dc, S(566), S(48), NULL);
    LineTo(dc, S(608), S(29));
    MoveToEx(dc, S(566), S(48), NULL);
    LineTo(dc, S(622), S(67));

    HBRUSH tealBrush = CreateSolidBrush(Rgb(75, 132, 126));
    HBRUSH amberBrush = CreateSolidBrush(Rgb(222, 143, 49));
    HGDIOBJ oldBrush = SelectObject(dc, tealBrush);
    HGDIOBJ oldDotPen = SelectObject(dc, GetStockObject(NULL_PEN));

    Ellipse(dc, S(601), S(22), S(615), S(36));
    Ellipse(dc, S(615), S(60), S(629), S(74));
    SelectObject(dc, amberBrush);
    Ellipse(dc, S(559), S(41), S(573), S(55));

    SelectObject(dc, oldDotPen);
    SelectObject(dc, oldBrush);
    SelectObject(dc, oldPen);
    DeleteObject(amberBrush);
    DeleteObject(tealBrush);
    DeleteObject(linePen);
}

void PaintWindow(HWND hwnd) {
    PAINTSTRUCT paint;
    HDC target = BeginPaint(hwnd, &paint);
    RECT client;
    GetClientRect(hwnd, &client);
    const int width = client.right - client.left;
    const int height = client.bottom - client.top;

    HDC dc = CreateCompatibleDC(target);
    HBITMAP bitmap = CreateCompatibleBitmap(target, width, height);
    HGDIOBJ oldBitmap = SelectObject(dc, bitmap);

    FillRectColor(dc, 0, 0, width, height, g_brushWindowBg);
    FillRectColor(dc, 0, 0, width, S(96), g_brushHeader);
    FillRectColor(dc, 0, 0, S(6), S(96), g_brushAccent);

    DrawTextLine(dc, g_fontTitle, Rgb(255, 255, 255), kWindowTitle,
                 S(32), S(20), S(520), S(76),
                 DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    DrawNetworkMark(dc);

    FillRectColor(dc, 0, S(96), width, S(436), g_brushWhite);
    FillRectColor(dc, 0, S(436), width, height, g_brushFooter);
    HPEN footerLinePen = CreatePen(PS_SOLID, 1, Rgb(211, 223, 219));
    HGDIOBJ oldFooterLine = SelectObject(dc, footerLinePen);
    MoveToEx(dc, 0, S(436), NULL);
    LineTo(dc, width, S(436));
    SelectObject(dc, oldFooterLine);
    DeleteObject(footerLinePen);

    DrawTextLine(dc, g_fontLabel, Rgb(35, 58, 55), L"RTSP 格式",
                 S(32), S(108), S(280), S(132),
                 DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    std::wstring presetSummary = L"共 " +
        std::to_wstring(g_config.presets.size()) + L" 种预设";
    if (g_config.selectedIndex >= 0 &&
        g_config.selectedIndex < static_cast<int>(g_config.presets.size())) {
        presetSummary = L"当前：" +
            g_config.presets[static_cast<size_t>(g_config.selectedIndex)].name +
            L"  ·  " + presetSummary;
    }
    DrawTextLine(dc, g_fontSmall, Rgb(92, 115, 111), presetSummary,
                 S(290), S(135), S(648), S(174),
                 DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    DrawTextLine(dc, g_fontLabel, Rgb(35, 58, 55), L"MAC 地址",
                 S(32), S(177), S(648), S(200),
                 DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    const bool enabled = g_uiState != UI_SCANNING;
    DrawEditFrame(dc, kMacLayout, g_focusedControl == IDC_EDIT_MAC, enabled);

    HPEN dividerPen = CreatePen(PS_SOLID, 1, Rgb(229, 236, 234));
    HGDIOBJ oldDivider = SelectObject(dc, dividerPen);
    MoveToEx(dc, S(32), S(257), NULL);
    LineTo(dc, S(648), S(257));
    SelectObject(dc, oldDivider);
    DeleteObject(dividerPen);

    DrawTextLine(dc, g_fontLabel, Rgb(35, 58, 55), L"用户名",
                 S(32), S(267), S(318), S(290),
                 DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    DrawTextLine(dc, g_fontLabel, Rgb(35, 58, 55), L"密码",
                 S(334), S(267), S(570), S(290),
                 DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    DrawEditFrame(dc, kUserLayout, g_focusedControl == IDC_EDIT_USER, enabled);
    DrawEditFrame(dc, kPassLayout, g_focusedControl == IDC_EDIT_PASS, enabled);

    DrawTextLine(dc, g_fontSmall, Rgb(92, 115, 111), L"保存目录",
                 S(32), S(449), S(220), S(471),
                 DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    const int pathRight = g_hasShortcut ? S(504) : S(648);
    DrawTextLine(dc, g_fontPath, Rgb(31, 55, 52), g_outputDirectory,
                 S(32), S(473), pathRight, S(497),
                 DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_PATH_ELLIPSIS);

    COLORREF stateColor = Rgb(108, 130, 126);
    COLORREF progressColor = Rgb(12, 113, 107);
    if (g_uiState == UI_SCANNING) {
        stateColor = Rgb(11, 105, 100);
    } else if (g_uiState == UI_SUCCESS) {
        stateColor = Rgb(21, 126, 89);
        progressColor = Rgb(24, 139, 97);
    } else if (g_uiState == UI_ERROR) {
        stateColor = Rgb(181, 70, 46);
        progressColor = Rgb(190, 77, 52);
    }

    HBRUSH dotBrush = CreateSolidBrush(stateColor);
    HGDIOBJ oldDotBrush = SelectObject(dc, dotBrush);
    HGDIOBJ oldDotPen = SelectObject(dc, GetStockObject(NULL_PEN));
    Ellipse(dc, S(35), S(529), S(47), S(541));
    SelectObject(dc, oldDotPen);
    SelectObject(dc, oldDotBrush);
    DeleteObject(dotBrush);

    DrawTextLine(dc, g_fontStatus, stateColor, g_statusText,
                 S(55), S(522), S(648), S(550),
                 DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    const int trackLeft = S(32);
    const int trackTop = S(568);
    const int trackRight = S(648);
    const int trackBottom = S(576);
    const int radius = S(4);
    DrawRoundedFill(dc, trackLeft, trackTop, trackRight, trackBottom,
                    radius, Rgb(219, 230, 227));
    if (g_progress > 0) {
        int fillRight = trackLeft +
            ((trackRight - trackLeft) * g_progress) / 100;
        if (fillRight < trackLeft + S(8)) {
            fillRight = trackLeft + S(8);
        }
        if (fillRight > trackRight) {
            fillRight = trackRight;
        }
        DrawRoundedFill(dc, trackLeft, trackTop, fillRight, trackBottom,
                        radius, progressColor);
    }

    BitBlt(target, 0, 0, width, height, dc, 0, 0, SRCCOPY);
    SelectObject(dc, oldBitmap);
    DeleteObject(bitmap);
    DeleteDC(dc);
    EndPaint(hwnd, &paint);
}

void DrawHistoryArrow(const DRAWITEMSTRUCT* draw) {
    RECT rect = draw->rcItem;
    HDC dc = draw->hDC;
    const bool disabled = (draw->itemState & ODS_DISABLED) != 0;
    const bool pressed = (draw->itemState & ODS_SELECTED) != 0;
    const bool hover = g_hoverButton == draw->hwndItem;
    COLORREF fillColor = Rgb(255, 255, 255);
    COLORREF iconColor = Rgb(48, 88, 83);
    COLORREF dividerColor = Rgb(222, 232, 229);
    if (disabled) {
        fillColor = Rgb(246, 248, 247);
        iconColor = Rgb(157, 173, 169);
        dividerColor = Rgb(230, 236, 234);
    } else if (pressed) {
        fillColor = Rgb(226, 238, 235);
        iconColor = Rgb(7, 85, 80);
    } else if (hover) {
        fillColor = Rgb(241, 247, 245);
        iconColor = Rgb(12, 113, 107);
    }

    HBRUSH fillBrush = CreateSolidBrush(fillColor);
    HGDIOBJ oldBrush = SelectObject(dc, fillBrush);
    HGDIOBJ oldPen = SelectObject(dc, GetStockObject(NULL_PEN));
    Rectangle(dc, rect.left, rect.top, rect.right + 1, rect.bottom + 1);
    SelectObject(dc, oldPen);
    SelectObject(dc, oldBrush);
    DeleteObject(fillBrush);

    HPEN dividerPen = CreatePen(PS_SOLID, 1, dividerColor);
    HGDIOBJ oldDivider = SelectObject(dc, dividerPen);
    MoveToEx(dc, rect.left, rect.top + S(5), NULL);
    LineTo(dc, rect.left, rect.bottom - S(5));
    SelectObject(dc, oldDivider);
    DeleteObject(dividerPen);

    const int centerX = (rect.left + rect.right) / 2;
    const int centerY = (rect.top + rect.bottom) / 2;
    HPEN chevronPen = CreatePen(PS_SOLID, std::max(2, S(2)), iconColor);
    HGDIOBJ oldChevron = SelectObject(dc, chevronPen);
    MoveToEx(dc, centerX - S(5), centerY - S(2), NULL);
    LineTo(dc, centerX, centerY + S(3));
    LineTo(dc, centerX + S(5), centerY - S(2));
    SelectObject(dc, oldChevron);
    DeleteObject(chevronPen);

    if ((draw->itemState & ODS_FOCUS) != 0 && !disabled) {
        RECT focusRect = rect;
        InflateRect(&focusRect, -S(3), -S(3));
        DrawRoundedOutline(dc, focusRect.left, focusRect.top,
                           focusRect.right, focusRect.bottom,
                           S(4), Rgb(12, 113, 107), 1);
    }
}

void DrawOwnerButton(const DRAWITEMSTRUCT* draw) {
    if (draw == NULL) {
        return;
    }
    if (draw->CtlID == IDC_HISTORY_MAC ||
        draw->CtlID == IDC_HISTORY_USER ||
        draw->CtlID == IDC_HISTORY_PASS) {
        DrawHistoryArrow(draw);
        return;
    }

    const bool primary = draw->CtlID == IDC_BTN_GO;
    const bool disabled = (draw->itemState & ODS_DISABLED) != 0;
    const bool pressed = (draw->itemState & ODS_SELECTED) != 0;
    const bool hover = g_hoverButton == draw->hwndItem;
    RECT rect = draw->rcItem;
    HDC dc = draw->hDC;

    if (primary) {
        HBRUSH fill = g_brushPrimary;
        COLORREF fillColor = Rgb(12, 113, 107);
        if (disabled) {
            fill = g_brushPrimaryDisabled;
            fillColor = Rgb(157, 183, 178);
        } else if (pressed) {
            fill = g_brushPrimaryPressed;
            fillColor = Rgb(7, 85, 80);
        } else if (hover) {
            fill = g_brushPrimaryHover;
            fillColor = Rgb(11, 98, 93);
        }

        HPEN pen = CreatePen(PS_SOLID, 1, fillColor);
        HGDIOBJ oldPen = SelectObject(dc, pen);
        HGDIOBJ oldBrush = SelectObject(dc, fill);
        RoundRect(dc, rect.left, rect.top, rect.right, rect.bottom,
                  S(16), S(16));
        SelectObject(dc, oldBrush);
        SelectObject(dc, oldPen);
        DeleteObject(pen);
    } else {
        COLORREF fillColor = Rgb(255, 255, 255);
        COLORREF borderColor = hover ? Rgb(12, 113, 107) : Rgb(185, 206, 201);
        if (pressed) {
            fillColor = Rgb(229, 239, 236);
        }
        if (disabled) {
            fillColor = Rgb(244, 247, 246);
            borderColor = Rgb(210, 222, 219);
        }
        DrawRoundedFill(dc, rect.left, rect.top, rect.right, rect.bottom,
                        S(8), fillColor);
        DrawRoundedOutline(dc, rect.left, rect.top, rect.right, rect.bottom,
                           S(8), borderColor, 1);
    }

    wchar_t label[64];
    GetWindowTextW(draw->hwndItem, label, 64);
    COLORREF textColor;
    if (primary) {
        textColor = disabled ? Rgb(237, 244, 242) : Rgb(255, 255, 255);
    } else {
        textColor = disabled ? Rgb(138, 157, 153) : Rgb(31, 79, 73);
    }
    HGDIOBJ oldFont = SelectObject(dc, g_fontButton);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, textColor);
    DrawTextW(dc, label, -1, &rect,
              DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(dc, oldFont);

    if ((draw->itemState & ODS_FOCUS) != 0 && !disabled) {
        RECT focusRect = rect;
        InflateRect(&focusRect, -S(5), -S(5));
        HPEN focusPen = CreatePen(PS_DOT, 1,
                                  primary ? Rgb(205, 235, 229) : Rgb(12, 113, 107));
        HGDIOBJ oldFocusPen = SelectObject(dc, focusPen);
        HGDIOBJ oldFocusBrush = SelectObject(dc, GetStockObject(NULL_BRUSH));
        RoundRect(dc, focusRect.left, focusRect.top,
                  focusRect.right, focusRect.bottom, S(10), S(10));
        SelectObject(dc, oldFocusBrush);
        SelectObject(dc, oldFocusPen);
        DeleteObject(focusPen);
    }
}

LRESULT CALLBACK EditSubclassProc(HWND hwnd, UINT message,
                                  WPARAM wParam, LPARAM lParam) {
    if (message == WM_KEYDOWN && wParam == VK_RETURN) {
        if (g_uiState != UI_SCANNING) {
            PostMessageW(g_window, WM_COMMAND,
                         MAKEWPARAM(IDC_BTN_GO, BN_CLICKED),
                         reinterpret_cast<LPARAM>(g_hGo));
        }
        return 0;
    }
    return CallWindowProcW(g_oldEditProc, hwnd, message, wParam, lParam);
}

LRESULT CALLBACK ButtonSubclassProc(HWND hwnd, UINT message,
                                    WPARAM wParam, LPARAM lParam) {
    if (message == WM_MOUSEMOVE) {
        if (g_hoverButton != hwnd) {
            HWND previous = g_hoverButton;
            g_hoverButton = hwnd;
            if (previous != NULL) {
                InvalidateRect(previous, NULL, TRUE);
            }
            TRACKMOUSEEVENT tracking;
            tracking.cbSize = sizeof(tracking);
            tracking.dwFlags = TME_LEAVE;
            tracking.hwndTrack = hwnd;
            tracking.dwHoverTime = HOVER_DEFAULT;
            TrackMouseEvent(&tracking);
            InvalidateRect(hwnd, NULL, TRUE);
        }
    } else if (message == WM_MOUSELEAVE) {
        if (g_hoverButton == hwnd) {
            g_hoverButton = NULL;
        }
        InvalidateRect(hwnd, NULL, TRUE);
    }
    return CallWindowProcW(g_oldButtonProc, hwnd, message, wParam, lParam);
}

void SetStatus(UiState state, const std::wstring& text, int progress) {
    g_uiState = state;
    g_statusText = text;
    g_progress = progress;
    InvalidateRect(g_window, NULL, FALSE);
}

void SetControlsEnabled(bool enabled) {
    EnableWindow(g_hCombo, enabled ? TRUE : FALSE);
    EnableWindow(g_hMac, enabled ? TRUE : FALSE);
    EnableWindow(g_hUser, enabled ? TRUE : FALSE);
    EnableWindow(g_hPass, enabled ? TRUE : FALSE);
    EnableWindow(g_hShow, enabled ? TRUE : FALSE);
    EnableWindow(g_hHistoryMac, enabled ? TRUE : FALSE);
    EnableWindow(g_hHistoryUser, enabled ? TRUE : FALSE);
    EnableWindow(g_hHistoryPass, enabled ? TRUE : FALSE);
}

void SetInputError(const std::wstring& text, HWND focusControl) {
    SetControlsEnabled(true);
    EnableWindow(g_hGo, TRUE);
    SetWindowTextW(g_hGo, L"查找并生成");
    SetStatus(UI_ERROR, text, 0);
    if (focusControl != NULL) {
        SetFocus(focusControl);
        SendMessageW(focusControl, EM_SETSEL, 0, -1);
    }
}

void CALLBACK ProgressCallback(void* user, int done, int total) {
    HWND window = reinterpret_cast<HWND>(user);
    PostMessageW(window, WM_APP_PROGRESS,
                 static_cast<WPARAM>(done),
                 static_cast<LPARAM>(total));
}

DWORD WINAPI SearchThreadProc(LPVOID parameter) {
    WorkerStart* start = reinterpret_cast<WorkerStart*>(parameter);
    SearchCallbacks callbacks;
    callbacks.onProgress = ProgressCallback;
    callbacks.user = start->window;

    SearchResult result = FindIpByMac(start->mac, callbacks, &g_cancelFlag);
    UiResult* uiResult = new UiResult;
    uiResult->result = result;
    if (!PostMessageW(start->window, WM_APP_RESULT, 0,
                      reinterpret_cast<LPARAM>(uiResult))) {
        delete uiResult;
    }
    delete start;
    return 0;
}

void StartSearch(HWND window) {
    if (InterlockedCompareExchange(&g_scanningFlag, 0, 0) != 0) {
        return;
    }

    wchar_t macBuffer[64];
    GetWindowTextW(g_hMac, macBuffer, 64);
    MacAddress mac;
    if (!ParseMacAddress(macBuffer, mac)) {
        SetInputError(
            L"MAC 格式不正确，请输入 6 组十六进制，并用冒号或连字符分隔。",
            g_hMac);
        return;
    }

    int userLength = GetWindowTextLengthW(g_hUser);
    int passwordLength = GetWindowTextLengthW(g_hPass);
    if (userLength <= 0) {
        SetInputError(L"请输入用户名。", g_hUser);
        return;
    }
    if (passwordLength <= 0) {
        SetInputError(L"请输入密码。", g_hPass);
        return;
    }
    if (g_config.selectedIndex < 0 ||
        g_config.selectedIndex >= static_cast<int>(g_config.presets.size())) {
        SetInputError(L"没有可用的 RTSP 格式预设，请检查 config.ini。", g_hCombo);
        return;
    }

    std::wstring username(static_cast<size_t>(userLength + 1), L'\0');
    std::wstring password(static_cast<size_t>(passwordLength + 1), L'\0');
    GetWindowTextW(g_hUser, &username[0], userLength + 1);
    GetWindowTextW(g_hPass, &password[0], passwordLength + 1);
    username.resize(static_cast<size_t>(userLength));
    password.resize(static_cast<size_t>(passwordLength));

    g_inputMac = mac;
    g_username = username;
    g_password = password;
    g_lastShortcutPath.clear();
    g_hasShortcut = false;
    g_cancelFlag = 0;
    InterlockedExchange(&g_scanningFlag, 1);

    SetControlsEnabled(false);
    EnableWindow(g_hGo, FALSE);
    EnableWindow(g_hOpen, FALSE);
    ShowWindow(g_hOpen, SW_HIDE);
    SetWindowTextW(g_hGo, L"正在查找...");
    SetStatus(UI_SCANNING, L"正在读取本机网络接口...", 4);

    WorkerStart* start = new WorkerStart;
    start->window = window;
    start->mac = mac;
    HANDLE thread = CreateThread(NULL, 0, SearchThreadProc, start, 0, NULL);
    if (thread == NULL) {
        delete start;
        InterlockedExchange(&g_scanningFlag, 0);
        SetInputError(L"无法启动后台查找线程。", g_hMac);
        return;
    }
    CloseHandle(thread);
}

void OpenShortcutFolder(HWND window) {
    if (g_lastShortcutPath.empty()) {
        return;
    }
    std::wstring parameters = L"/select,\"" + g_lastShortcutPath + L"\"";
    HINSTANCE result = ShellExecuteW(window, L"open", L"explorer.exe",
                                     parameters.c_str(), NULL, SW_SHOWNORMAL);
    if (reinterpret_cast<INT_PTR>(result) <= 32) {
        ShellExecuteW(window, L"open", g_outputDirectory.c_str(),
                      NULL, NULL, SW_SHOWNORMAL);
    }
}

void FinishSearch(UiResult* uiResult) {
    InterlockedExchange(&g_scanningFlag, 0);
    SetControlsEnabled(true);
    EnableWindow(g_hGo, TRUE);
    SetWindowTextW(g_hGo, L"查找并生成");

    const SearchResult& result = uiResult->result;
    if (!result.found) {
        std::wstring message = result.detail;
        if (message.empty()) {
            message = L"未在局域网中找到该 MAC 地址。";
        }
        SetStatus(UI_ERROR, message, 0);
        return;
    }

    const RtspPreset& preset =
        g_config.presets[static_cast<size_t>(g_config.selectedIndex)];
    const std::string url = BuildRtspUrlFromTemplate(
        preset.urlTemplate, g_username, g_password, result.ip);
    const std::wstring fileName = BuildShortcutFileName(g_inputMac);
    std::wstring fullPath;
    std::wstring error;
    if (!WriteUrlShortcut(g_outputDirectory, fileName, url, fullPath, error)) {
        SetStatus(UI_ERROR, error, 0);
        MessageBoxW(g_window, error.c_str(), L"无法生成快捷方式",
                    MB_OK | MB_ICONERROR);
        return;
    }

    g_lastShortcutPath = fullPath;
    g_hasShortcut = true;
    EnableWindow(g_hOpen, TRUE);
    ShowWindow(g_hOpen, SW_SHOWNOACTIVATE);

    std::wstring success =
        L"已定位 " + result.ip + L" 并生成快捷方式";
    HistoryRecord record;
    record.mac = g_inputMac.CanonicalColon();
    record.username = g_username;
    record.password = g_password;
    std::wstring historyError;
    if (!AppendHistory(g_historyPath, record, g_history, historyError)) {
        success += L"；历史未保存";
        MessageBoxW(g_window, historyError.c_str(), L"历史记录保存失败",
                    MB_OK | MB_ICONWARNING);
    }
    SetStatus(UI_SUCCESS, success, 100);
}

HWND CreateInput(HWND parent, int controlId, DWORD extraStyle,
                 const wchar_t* cue, const InputLayout& layout,
                 int maxLength) {
    HWND edit = CreateWindowExW(
        0, L"EDIT", L"",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL | extraStyle,
        S(layout.editX), S(layout.editY),
        S(layout.editWidth), S(layout.editHeight),
        parent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(controlId)),
        g_instance, NULL);
    SendMessageW(edit, WM_SETFONT, reinterpret_cast<WPARAM>(g_fontInput), TRUE);
    SendMessageW(edit, EM_SETLIMITTEXT, static_cast<WPARAM>(maxLength), 0);
    SendMessageW(edit, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN,
                 MAKELPARAM(S(10), S(10)));
    SendMessageW(edit, EM_SET_CUE_BANNER, TRUE,
                 reinterpret_cast<LPARAM>(cue));
    if (g_oldEditProc == NULL) {
        g_oldEditProc = reinterpret_cast<WNDPROC>(
            SetWindowLongPtrW(edit, GWLP_WNDPROC,
                              reinterpret_cast<LONG_PTR>(EditSubclassProc)));
    } else {
        SetWindowLongPtrW(edit, GWLP_WNDPROC,
                          reinterpret_cast<LONG_PTR>(EditSubclassProc));
    }
    return edit;
}

HWND CreateOwnerButton(HWND parent, int controlId, const wchar_t* text,
                       int x, int y, int width, int height,
                       bool visible, bool notify) {
    DWORD style = WS_CHILD | WS_TABSTOP | BS_OWNERDRAW;
    if (visible) {
        style |= WS_VISIBLE;
    }
    if (notify) {
        style |= BS_NOTIFY;
    }
    HWND button = CreateWindowExW(
        0, L"BUTTON", text, style,
        S(x), S(y), S(width), S(height),
        parent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(controlId)),
        g_instance, NULL);
    if (g_oldButtonProc == NULL) {
        g_oldButtonProc = reinterpret_cast<WNDPROC>(
            SetWindowLongPtrW(button, GWLP_WNDPROC,
                              reinterpret_cast<LONG_PTR>(ButtonSubclassProc)));
    } else {
        SetWindowLongPtrW(button, GWLP_WNDPROC,
                          reinterpret_cast<LONG_PTR>(ButtonSubclassProc));
    }
    return button;
}

void AddArrowTooltip(HWND parent, HWND control, const wchar_t* text) {
    if (g_hTooltip == NULL || control == NULL) {
        return;
    }
    TOOLINFOW tool;
    std::memset(&tool, 0, sizeof(tool));
    tool.cbSize = sizeof(tool);
    tool.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
    tool.hwnd = parent;
    tool.uId = reinterpret_cast<UINT_PTR>(control);
    tool.lpszText = const_cast<LPWSTR>(text);
    SendMessageW(g_hTooltip, TTM_ADDTOOLW, 0,
                 reinterpret_cast<LPARAM>(&tool));
}

void CreateChildControls(HWND parent) {
    g_hCombo = CreateWindowExW(
        0, L"COMBOBOX", L"",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP |
            CBS_DROPDOWNLIST | WS_VSCROLL,
        S(32), S(136), S(240), S(180),
        parent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_COMBO_PRESET)),
        g_instance, NULL);
    SendMessageW(g_hCombo, WM_SETFONT,
                 reinterpret_cast<WPARAM>(g_fontInput), TRUE);
    SendMessageW(g_hCombo, CB_SETMINVISIBLE, 8, 0);
    for (size_t i = 0; i < g_config.presets.size(); ++i) {
        SendMessageW(g_hCombo, CB_ADDSTRING, 0,
                     reinterpret_cast<LPARAM>(
                         g_config.presets[i].name.c_str()));
    }
    if (g_config.selectedIndex >= 0) {
        SendMessageW(g_hCombo, CB_SETCURSEL,
                     static_cast<WPARAM>(g_config.selectedIndex), 0);
    }

    g_hMac = CreateInput(parent, IDC_EDIT_MAC, 0,
                         L"00:00:00:00:00:00/00-00-00-00-00-00",
                         kMacLayout, 32);
    g_hHistoryMac = CreateOwnerButton(
        parent, IDC_HISTORY_MAC, L"", kMacLayout.arrowX, kMacLayout.arrowY,
        kMacLayout.arrowWidth, kMacLayout.arrowHeight, true, true);

    g_hUser = CreateInput(parent, IDC_EDIT_USER, 0,
                          L"输入用户名", kUserLayout, 255);
    g_hHistoryUser = CreateOwnerButton(
        parent, IDC_HISTORY_USER, L"", kUserLayout.arrowX, kUserLayout.arrowY,
        kUserLayout.arrowWidth, kUserLayout.arrowHeight, true, true);

    g_hPass = CreateInput(parent, IDC_EDIT_PASS, ES_PASSWORD,
                          L"输入密码", kPassLayout, 255);
    g_hHistoryPass = CreateOwnerButton(
        parent, IDC_HISTORY_PASS, L"", kPassLayout.arrowX, kPassLayout.arrowY,
        kPassLayout.arrowWidth, kPassLayout.arrowHeight, true, true);

    g_hShow = CreateWindowExW(
        0, L"BUTTON", L"显示密码",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
        S(576), S(295), S(72), S(28),
        parent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_CHECK_SHOW)),
        g_instance, NULL);

    g_hGo = CreateOwnerButton(
        parent, IDC_BTN_GO, L"查找并生成",
        32, 348, 190, 44, true, false);
    g_hOpen = CreateOwnerButton(
        parent, IDC_BTN_OPEN, L"打开目录",
        520, 448, 128, 32, false, false);

    SendMessageW(g_hShow, WM_SETFONT,
                 reinterpret_cast<WPARAM>(g_fontSmall), TRUE);
    SendMessageW(g_hGo, WM_SETFONT,
                 reinterpret_cast<WPARAM>(g_fontButton), TRUE);
    SendMessageW(g_hOpen, WM_SETFONT,
                 reinterpret_cast<WPARAM>(g_fontSmall), TRUE);

    g_hTooltip = CreateWindowExW(
        WS_EX_TOPMOST, TOOLTIPS_CLASSW, NULL,
        WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX,
        CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
        parent, NULL, g_instance, NULL);
    SendMessageW(g_hTooltip, TTM_SETMAXTIPWIDTH, 0, S(280));
    AddArrowTooltip(parent, g_hHistoryMac, L"选择历史 MAC 地址");
    AddArrowTooltip(parent, g_hHistoryUser, L"选择历史用户名");
    AddArrowTooltip(parent, g_hHistoryPass, L"选择历史密码");
}

void InitializeResources(HINSTANCE instance) {
    g_instance = instance;
    HDC screen = GetDC(NULL);
    g_dpi = GetDeviceCaps(screen, LOGPIXELSX);
    ReleaseDC(NULL, screen);
    if (g_dpi <= 0) {
        g_dpi = 96;
    }

    g_fontTitle = MakeFont(29, FW_SEMIBOLD);
    g_fontLabel = MakeFont(14, FW_SEMIBOLD);
    g_fontInput = MakeFont(16, FW_NORMAL);
    g_fontButton = MakeFont(15, FW_SEMIBOLD);
    g_fontStatus = MakeFont(15, FW_SEMIBOLD);
    g_fontSmall = MakeFont(13, FW_NORMAL);
    g_fontPath = MakeFont(14, FW_NORMAL);

    g_brushWindowBg = CreateSolidBrush(Rgb(255, 255, 255));
    g_brushWhite = CreateSolidBrush(Rgb(255, 255, 255));
    g_brushHeader = CreateSolidBrush(Rgb(20, 48, 48));
    g_brushAccent = CreateSolidBrush(Rgb(222, 143, 49));
    g_brushFooter = CreateSolidBrush(Rgb(243, 247, 246));
    g_brushPrimary = CreateSolidBrush(Rgb(12, 113, 107));
    g_brushPrimaryHover = CreateSolidBrush(Rgb(11, 98, 93));
    g_brushPrimaryPressed = CreateSolidBrush(Rgb(7, 85, 80));
    g_brushPrimaryDisabled = CreateSolidBrush(Rgb(157, 183, 178));
}

void DestroyResources() {
    DeleteObject(g_fontTitle);
    DeleteObject(g_fontLabel);
    DeleteObject(g_fontInput);
    DeleteObject(g_fontButton);
    DeleteObject(g_fontStatus);
    DeleteObject(g_fontSmall);
    DeleteObject(g_fontPath);
    DeleteObject(g_brushWindowBg);
    DeleteObject(g_brushWhite);
    DeleteObject(g_brushHeader);
    DeleteObject(g_brushAccent);
    DeleteObject(g_brushFooter);
    DeleteObject(g_brushPrimary);
    DeleteObject(g_brushPrimaryHover);
    DeleteObject(g_brushPrimaryPressed);
    DeleteObject(g_brushPrimaryDisabled);
}

std::wstring EscapeMenuText(const std::wstring& value) {
    std::wstring result;
    const size_t limit = 96;
    size_t rawCount = 0;
    for (size_t i = 0; i < value.size() && rawCount < limit; ++i, ++rawCount) {
        wchar_t ch = value[i];
        if (ch == L'\r' || ch == L'\n' || ch == L'\t') {
            ch = L' ';
        }
        if (ch == L'&') {
            result += L"&&";
        } else {
            result.push_back(ch);
        }
    }
    if (rawCount < value.size()) {
        result += L"...";
    }
    return result;
}

void ShowHistoryMenu(HWND window, int controlId) {
    HistoryField field = HISTORY_MAC;
    HWND sourceButton = g_hHistoryMac;
    HWND targetEdit = g_hMac;
    if (controlId == IDC_HISTORY_USER) {
        field = HISTORY_USER;
        sourceButton = g_hHistoryUser;
        targetEdit = g_hUser;
    } else if (controlId == IDC_HISTORY_PASS) {
        field = HISTORY_PASSWORD;
        sourceButton = g_hHistoryPass;
        targetEdit = g_hPass;
    }

    std::vector<HistoryRecord> latest;
    std::wstring error;
    const bool loaded = EnsureAndLoadHistory(g_historyPath, latest, error);
    if (loaded) {
        g_history.swap(latest);
    }

    std::vector<std::wstring> values;
    if (loaded) {
        for (size_t index = g_history.size(); index > 0; --index) {
            const HistoryRecord& record = g_history[index - 1];
            std::wstring value;
            if (field == HISTORY_MAC) {
                value = record.mac;
            } else if (field == HISTORY_USER) {
                value = record.username;
            } else {
                value = record.password;
            }
            if (!value.empty() &&
                std::find(values.begin(), values.end(), value) == values.end()) {
                values.push_back(value);
                if (values.size() >= 20000) {
                    break;
                }
            }
        }
    }

    HMENU menu = CreatePopupMenu();
    if (!loaded) {
        AppendMenuW(menu, MF_STRING | MF_GRAYED, 0,
                    L"无法读取 history.csv");
    } else if (values.empty()) {
        AppendMenuW(menu, MF_STRING | MF_GRAYED, 0,
                    L"暂无历史记录");
    } else {
        for (size_t i = 0; i < values.size(); ++i) {
            std::wstring display = EscapeMenuText(values[i]);
            AppendMenuW(menu, MF_STRING,
                        static_cast<UINT_PTR>(ID_HISTORY_ITEM_BASE + i),
                        display.c_str());
        }
    }

    RECT buttonRect;
    GetWindowRect(sourceButton, &buttonRect);
    g_hoverButton = NULL;
    SetForegroundWindow(window);
    const UINT flags = TPM_RETURNCMD | TPM_NONOTIFY |
                       TPM_LEFTALIGN | TPM_TOPALIGN | TPM_RIGHTBUTTON;
    int selected = static_cast<int>(TrackPopupMenuEx(
        menu, flags, buttonRect.left, buttonRect.bottom, window, NULL));
    DestroyMenu(menu);
    PostMessageW(window, WM_NULL, 0, 0);
    InvalidateRect(sourceButton, NULL, TRUE);

    if (selected >= ID_HISTORY_ITEM_BASE && loaded) {
        size_t index = static_cast<size_t>(selected - ID_HISTORY_ITEM_BASE);
        if (index < values.size()) {
            SetWindowTextW(targetEdit, values[index].c_str());
            SetFocus(targetEdit);
            int length = GetWindowTextLengthW(targetEdit);
            SendMessageW(targetEdit, EM_SETSEL,
                         static_cast<WPARAM>(length),
                         static_cast<LPARAM>(length));
        }
    }
}

LRESULT CALLBACK WindowProc(HWND hwnd, UINT message,
                            WPARAM wParam, LPARAM lParam) {
    switch (message) {
        case WM_CREATE:
            g_window = hwnd;
            CreateChildControls(hwnd);
            SetFocus(g_hMac);
            return 0;

        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT:
            PaintWindow(hwnd);
            return 0;

        case WM_DRAWITEM:
            DrawOwnerButton(reinterpret_cast<const DRAWITEMSTRUCT*>(lParam));
            return TRUE;

        case WM_CTLCOLOREDIT: {
            HDC dc = reinterpret_cast<HDC>(wParam);
            SetTextColor(dc, Rgb(28, 45, 42));
            SetBkColor(dc, Rgb(255, 255, 255));
            return reinterpret_cast<LRESULT>(g_brushWhite);
        }

        case WM_CTLCOLORSTATIC: {
            HDC dc = reinterpret_cast<HDC>(wParam);
            HWND control = reinterpret_cast<HWND>(lParam);
            if (control == g_hMac || control == g_hUser || control == g_hPass) {
                SetTextColor(dc, Rgb(118, 137, 133));
                SetBkColor(dc, Rgb(246, 248, 247));
                static HBRUSH disabledBrush = NULL;
                if (disabledBrush == NULL) {
                    disabledBrush = CreateSolidBrush(Rgb(246, 248, 247));
                }
                return reinterpret_cast<LRESULT>(disabledBrush);
            }
            SetTextColor(dc, Rgb(48, 77, 72));
            SetBkColor(dc, Rgb(255, 255, 255));
            return reinterpret_cast<LRESULT>(g_brushWhite);
        }

        case WM_COMMAND: {
            const int controlId = LOWORD(wParam);
            const int notification = HIWORD(wParam);

            if (controlId == IDC_COMBO_PRESET &&
                notification == CBN_SELCHANGE) {
                int selected = static_cast<int>(
                    SendMessageW(g_hCombo, CB_GETCURSEL, 0, 0));
                if (selected >= 0 &&
                    selected < static_cast<int>(g_config.presets.size())) {
                    g_config.selectedIndex = selected;
                    if (g_uiState != UI_SCANNING) {
                        SetStatus(
                            UI_IDLE,
                            L"当前 RTSP 格式：" +
                                g_config.presets[static_cast<size_t>(selected)].name,
                            0);
                    } else {
                        InvalidateRect(hwnd, NULL, FALSE);
                    }
                }
                return 0;
            }

            if (controlId == IDC_EDIT_MAC ||
                controlId == IDC_EDIT_USER ||
                controlId == IDC_EDIT_PASS) {
                if (notification == EN_SETFOCUS) {
                    g_focusedControl = controlId;
                    InvalidateRect(hwnd, NULL, FALSE);
                } else if (notification == EN_KILLFOCUS) {
                    if (g_focusedControl == controlId) {
                        g_focusedControl = 0;
                    }
                    InvalidateRect(hwnd, NULL, FALSE);
                }
                return 0;
            }

            if (notification == BN_SETFOCUS || notification == BN_KILLFOCUS) {
                InvalidateRect(hwnd, NULL, FALSE);
                return 0;
            }

            if (notification == BN_CLICKED) {
                if (controlId == IDC_CHECK_SHOW) {
                    bool show =
                        SendMessageW(g_hShow, BM_GETCHECK, 0, 0) == BST_CHECKED;
                    SendMessageW(g_hPass, EM_SETPASSWORDCHAR,
                                 show ? 0 : static_cast<WPARAM>(L'\x25CF'), 0);
                    InvalidateRect(g_hPass, NULL, TRUE);
                    return 0;
                }
                if (controlId == IDC_BTN_GO) {
                    StartSearch(hwnd);
                    return 0;
                }
                if (controlId == IDC_BTN_OPEN) {
                    OpenShortcutFolder(hwnd);
                    return 0;
                }
                if (controlId == IDC_HISTORY_MAC ||
                    controlId == IDC_HISTORY_USER ||
                    controlId == IDC_HISTORY_PASS) {
                    ShowHistoryMenu(hwnd, controlId);
                    return 0;
                }
            }
            break;
        }

        case WM_APP_PROGRESS:
            if (g_uiState == UI_SCANNING) {
                const int done = static_cast<int>(wParam);
                const int total = static_cast<int>(lParam);
                if (total <= 0) {
                    SetStatus(UI_SCANNING, L"正在检查 ARP 缓存...", 10);
                } else {
                    int progress = 12 + (done * 80) / total;
                    if (progress < 10) {
                        progress = 10;
                    }
                    if (progress > 92) {
                        progress = 92;
                    }
                    wchar_t text[96];
                    std::swprintf(text, 96,
                                  L"正在探测局域网... %d / %d", done, total);
                    SetStatus(UI_SCANNING, text, progress);
                }
            }
            return 0;

        case WM_APP_RESULT: {
            UiResult* result = reinterpret_cast<UiResult*>(lParam);
            if (result != NULL) {
                if (g_uiState == UI_SCANNING) {
                    FinishSearch(result);
                }
                delete result;
            }
            return 0;
        }

        case WM_CLOSE:
            if (InterlockedCompareExchange(&g_scanningFlag, 0, 0) != 0) {
                InterlockedExchange(&g_cancelFlag, 1);
            }
            DestroyWindow(hwnd);
            return 0;

        case WM_DESTROY:
            InterlockedExchange(&g_cancelFlag, 1);
            DestroyResources();
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, message, wParam, lParam);
}

bool RegisterWindowClass(HINSTANCE instance) {
    WNDCLASSEXW windowClass;
    std::memset(&windowClass, 0, sizeof(windowClass));
    windowClass.cbSize = sizeof(windowClass);
    windowClass.style = CS_HREDRAW | CS_VREDRAW;
    windowClass.lpfnWndProc = WindowProc;
    windowClass.hInstance = instance;
    windowClass.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(IDI_APP_ICON));
    windowClass.hIconSm = LoadIconW(instance, MAKEINTRESOURCEW(IDI_APP_ICON));
    windowClass.hCursor = LoadCursorW(NULL, IDC_ARROW);
    windowClass.hbrBackground = NULL;
    windowClass.lpszClassName = kWindowClass;
    return RegisterClassExW(&windowClass) != 0;
}

HWND CreateMainWindow(HINSTANCE instance) {
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU |
                  WS_MINIMIZEBOX | WS_CLIPCHILDREN;
    DWORD extendedStyle = WS_EX_APPWINDOW;
    RECT rect;
    rect.left = 0;
    rect.top = 0;
    rect.right = S(680);
    rect.bottom = S(616);
    AdjustWindowRectEx(&rect, style, FALSE, extendedStyle);
    const int width = rect.right - rect.left;
    const int height = rect.bottom - rect.top;
    const int screenWidth = GetSystemMetrics(SM_CXSCREEN);
    const int screenHeight = GetSystemMetrics(SM_CYSCREEN);
    const int x = (screenWidth - width) / 2;
    const int y = (screenHeight - height) / 2;

    return CreateWindowExW(extendedStyle, kWindowClass, kWindowTitle, style,
                           x, y, width, height,
                           NULL, NULL, instance, NULL);
}

std::wstring DirectoryFromModulePath() {
    wchar_t modulePath[32768];
    DWORD length = GetModuleFileNameW(NULL, modulePath, 32768);
    if (length == 0 || length >= 32768) {
        return g_outputDirectory;
    }
    std::wstring path(modulePath, length);
    size_t slash = path.find_last_of(L"\\/");
    if (slash == std::wstring::npos) {
        return g_outputDirectory;
    }
    return path.substr(0, slash);
}

std::wstring JoinPath(const std::wstring& directory,
                      const wchar_t* fileName) {
    if (directory.empty()) {
        return std::wstring(fileName);
    }
    std::wstring result = directory;
    if (result[result.size() - 1] != L'\\' &&
        result[result.size() - 1] != L'/') {
        result.push_back(L'\\');
    }
    result += fileName;
    return result;
}

void LoadStartupData() {
    g_dataDirectory = DirectoryFromModulePath();
    g_configPath = JoinPath(g_dataDirectory, L"config.ini");
    g_historyPath = JoinPath(g_dataDirectory, L"history.csv");

    std::wstring notice;
    std::wstring configError;
    if (!EnsureAndLoadConfig(g_configPath, g_config, configError)) {
        notice = configError;
    } else if (!g_config.warning.empty()) {
        notice = g_config.warning;
    }

    std::wstring historyError;
    if (!EnsureAndLoadHistory(g_historyPath, g_history, historyError) &&
        notice.empty()) {
        notice = historyError;
    }

    if (notice.empty()) {
        g_uiState = UI_IDLE;
        g_statusText = L"等待输入";
    } else {
        g_uiState = UI_ERROR;
        g_statusText = notice;
    }
}

}  // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int showCommand) {
    wchar_t directoryBuffer[32768];
    DWORD directoryLength = GetCurrentDirectoryW(32768, directoryBuffer);
    if (directoryLength == 0 || directoryLength >= 32768) {
        wcscpy(directoryBuffer, L".");
    }
    g_outputDirectory = directoryBuffer;
    LoadStartupData();

    INITCOMMONCONTROLSEX commonControls;
    commonControls.dwSize = sizeof(commonControls);
    commonControls.dwICC = ICC_WIN95_CLASSES | ICC_STANDARD_CLASSES;
    InitCommonControlsEx(&commonControls);

    InitializeResources(instance);
    if (!RegisterWindowClass(instance)) {
        MessageBoxW(NULL, L"无法注册程序窗口。", kWindowTitle,
                    MB_OK | MB_ICONERROR);
        DestroyResources();
        return 1;
    }

    HWND window = CreateMainWindow(instance);
    if (window == NULL) {
        MessageBoxW(NULL, L"无法创建程序窗口。", kWindowTitle,
                    MB_OK | MB_ICONERROR);
        DestroyResources();
        return 1;
    }
    ShowWindow(window, showCommand);
    UpdateWindow(window);

    MSG message;
    while (GetMessageW(&message, NULL, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    return static_cast<int>(message.wParam);
}
