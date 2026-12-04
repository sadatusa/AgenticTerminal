#include "common.h"
#include "serial.h"
#include "config.h"
#include "terminal_ui.h"
#include "ipc.h"

AppState g_app;

// ---------------------------------------------------------------------------
// History & Path Helpers
// ---------------------------------------------------------------------------
void HistoryInit(ByteHistory* h) {
    h->cap = HISTORY_MIN_CAP;
    h->len = 0;
    h->data = static_cast<char*>(malloc(h->cap));
    if (h->data) h->data[0] = '\0';
}

void HistoryFree(ByteHistory* h) {
    if (h->data) {
        free(h->data);
        h->data = NULL;
    }
    h->len = 0;
    h->cap = 0;
}

void HistoryClear(ByteHistory* h) {
    h->len = 0;
    if (h->data) h->data[0] = '\0';
}

void HistoryAppend(ByteHistory* h, const char* bytes, size_t count) {
    if (!h || !h->data || !bytes || count == 0) return;
    if (count >= h->cap) {
        size_t offset = count - (h->cap - 1);
        memcpy(h->data, bytes + offset, h->cap - 1);
        h->len = h->cap - 1;
        h->data[h->len] = '\0';
        return;
    }
    if (h->len + count >= h->cap) {
        size_t drop = (h->len + count) - (h->cap - 1);
        memmove(h->data, h->data + drop, h->len - drop);
        h->len -= drop;
    }
    memcpy(h->data + h->len, bytes, count);
    h->len += count;
    h->data[h->len] = '\0';
}

BOOL HistorySaveToFile(const ByteHistory* h, const wchar_t* path) {
    HANDLE hFile = CreateFileW(path, GENERIC_WRITE, 0, NULL,
                               CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hFile == INVALID_HANDLE_VALUE) return FALSE;
    BOOL ok = TRUE;
    if (h && h->data && h->len > 0) {
        DWORD written = 0;
        ok = WriteFile(hFile, h->data, static_cast<DWORD>(h->len), &written, NULL);
    }
    CloseHandle(hFile);
    return ok;
}

void GetAppDirPath(const wchar_t* fileName, wchar_t* outPath, size_t maxChars) {
    wchar_t exePath[MAX_PATH];
    DWORD n = GetModuleFileNameW(NULL, exePath, MAX_PATH);
    if (n > 0 && n < MAX_PATH) {
        wchar_t* slash = wcsrchr(exePath, L'\\');
        if (slash) {
            *(slash + 1) = L'\0';
            _snwprintf(outPath, maxChars - 1, L"%ls%ls", exePath, fileName);
            outPath[maxChars - 1] = L'\0';
            return;
        }
    }
    wcsncpy(outPath, fileName, maxChars - 1);
    outPath[maxChars - 1] = L'\0';
}

// ---------------------------------------------------------------------------
// UI Helpers & Config Reading
// ---------------------------------------------------------------------------
static HWND CreateCtrl(
    HWND parent, const wchar_t* cls, const wchar_t* text,
    DWORD style, DWORD exStyle, int x, int y, int w, int h, int id
) {
    HWND hwnd = CreateWindowExW(
        exStyle, cls, text, WS_CHILD | WS_VISIBLE | style,
        x, y, w, h, parent,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
        GetModuleHandleW(NULL), NULL
    );
    if (hwnd && g_app.hFont) {
        SendMessageW(hwnd, WM_SETFONT, reinterpret_cast<WPARAM>(g_app.hFont), TRUE);
    }
    return hwnd;
}

static void ReadConfigFromUI(SerialConfig* cfg) {
    ZeroMemory(cfg, sizeof(*cfg));

    LRESULT comSel = SendMessageW(g_app.hComboCom, CB_GETCURSEL, 0, 0);
    if (comSel != CB_ERR) {
        SendMessageW(g_app.hComboCom, CB_GETLBTEXT, static_cast<WPARAM>(comSel),
                     reinterpret_cast<LPARAM>(cfg->portName));
    }

    static const DWORD kBauds[] = {
        110, 300, 600, 1200, 2400, 4800, 9600, 14400,
        19200, 38400, 56000, 57600, 115200, 128000, 256000
    };
    LRESULT baudSel = SendMessageW(g_app.hComboBaud, CB_GETCURSEL, 0, 0);
    if (baudSel >= 0 && baudSel < static_cast<LRESULT>(sizeof(kBauds) / sizeof(kBauds[0]))) {
        cfg->baudRate = kBauds[baudSel];
    } else {
        cfg->baudRate = 9600;
    }

    static const BYTE kParities[] = { NOPARITY, ODDPARITY, EVENPARITY, MARKPARITY, SPACEPARITY };
    LRESULT parSel = SendMessageW(g_app.hComboParity, CB_GETCURSEL, 0, 0);
    cfg->parity = (parSel >= 0 && parSel < 5) ? kParities[parSel] : NOPARITY;

    LRESULT dbSel = SendMessageW(g_app.hComboDataBits, CB_GETCURSEL, 0, 0);
    cfg->dataBits = (dbSel == 0) ? 7 : 8;

    static const BYTE kStops[] = { ONESTOPBIT, ONE5STOPBITS, TWOSTOPBITS };
    LRESULT sbSel = SendMessageW(g_app.hComboStopBits, CB_GETCURSEL, 0, 0);
    cfg->stopBits = (sbSel >= 0 && sbSel < 3) ? kStops[sbSel] : ONESTOPBIT;

    LRESULT flSel = SendMessageW(g_app.hComboFlow, CB_GETCURSEL, 0, 0);
    cfg->flowControl = (flSel >= 0 && flSel < 4) ? static_cast<int>(flSel) : FLOW_NONE;

    cfg->rtsState = g_app.activeCfg.rtsState;
    cfg->dtrState = g_app.activeCfg.dtrState;
}

static void UpdateCharCountLabels(void) {
    wchar_t buf[64];
    if (g_app.hLblSend) {
        _snwprintf(buf, 63, L"Send (Live) / Char-Count=%ld", g_app.charsSent);
        buf[63] = L'\0';
        SetWindowTextW(g_app.hLblSend, buf);
    }
    if (g_app.hLblRecv) {
        _snwprintf(buf, 63, L"Received / Char-Count=%ld", g_app.charsRecv);
        buf[63] = L'\0';
        SetWindowTextW(g_app.hLblRecv, buf);
    }
}

static void UpdateStatusBar(void) {
    if (!g_app.hStatus) return;

    wchar_t part0[64];
    if (g_app.isConnected) {
        _snwprintf(part0, 63, L"Connected to %ls", g_app.activeCfg.portName);
    } else {
        _snwprintf(part0, 63, L"Disconnected");
    }
    part0[63] = L'\0';
    SendMessageW(g_app.hStatus, SB_SETTEXTW, 0, reinterpret_cast<LPARAM>(part0));

    SerialConfig cur;
    if (g_app.isConnected) {
        cur = g_app.activeCfg;
    } else {
        ReadConfigFromUI(&cur);
    }

    const wchar_t* parChar = L"N";
    switch (cur.parity) {
        case ODDPARITY:   parChar = L"O"; break;
        case EVENPARITY:  parChar = L"E"; break;
        case MARKPARITY:  parChar = L"M"; break;
        case SPACEPARITY: parChar = L"S"; break;
    }
    const wchar_t* sbStr = L"1";
    switch (cur.stopBits) {
        case ONE5STOPBITS: sbStr = L"1.5"; break;
        case TWOSTOPBITS:  sbStr = L"2";   break;
    }

    wchar_t part1[64];
    _snwprintf(part1, 63, L"%lu/%ls/%u/%ls", cur.baudRate, parChar,
               static_cast<unsigned>(cur.dataBits), sbStr);
    part1[63] = L'\0';
    SendMessageW(g_app.hStatus, SB_SETTEXTW, 1, reinterpret_cast<LPARAM>(part1));

    // Part 2: 50% width File Transfer Progress Bar (owner-drawn)
    // Part 3: CTS (owner-drawn), Part 4: DSR (owner-drawn)
    SendMessageW(g_app.hStatus, SB_SETTEXTW, 2 | SBT_OWNERDRAW, 0);
    SendMessageW(g_app.hStatus, SB_SETTEXTW, 3 | SBT_OWNERDRAW, 0);
    SendMessageW(g_app.hStatus, SB_SETTEXTW, 4 | SBT_OWNERDRAW, 0);

    UpdateCharCountLabels();
}

static void UpdateConnectionButtons(void) {
    EnableWindow(g_app.hBtnConnect, !g_app.isConnected);
    EnableWindow(g_app.hBtnDisconnect, g_app.isConnected);
    EnableWindow(g_app.hBtnUpdate, g_app.isConnected);
    EnableWindow(g_app.hBtnRts, g_app.isConnected);
    EnableWindow(g_app.hBtnDtr, g_app.isConnected);
    EnableWindow(g_app.hBtnSendFile, g_app.isConnected);
    for (int i = 0; i < NUM_QUICK_BUTTONS; ++i) {
        EnableWindow(g_app.hQuickBtns[i], g_app.isConnected);
    }
    if (g_app.hBtnRts) InvalidateRect(g_app.hBtnRts, NULL, FALSE);
    if (g_app.hBtnDtr) InvalidateRect(g_app.hBtnDtr, NULL, FALSE);
    UpdateStatusBar();
}

static void DoConnect(BOOL showPopupOnError) {
    SerialConfig cfg;
    ReadConfigFromUI(&cfg);
    wchar_t err[256] = L"";
    if (!SerialConnect(&cfg, err, 256)) {
        if (showPopupOnError) {
            MessageBoxW(g_app.hMain, err, L"Connection Error", MB_OK | MB_ICONERROR);
        }
    } else {
        SetTimer(g_app.hMain, IDT_MODEM_POLL, 100, NULL);
    }
    UpdateConnectionButtons();
}

static void DoDisconnect(void) {
    KillTimer(g_app.hMain, IDT_MODEM_POLL);
    SerialDisconnect();
    g_app.ctsActive = FALSE;
    g_app.dsrActive = FALSE;
    SetWindowTextW(g_app.hBtnSendFile, L"Send File");
    UpdateConnectionButtons();
}

// ---------------------------------------------------------------------------
// Layout & Control Creation
// ---------------------------------------------------------------------------
static void LayoutControls(int w, int h) {
    if (w < 600 || h < 400) return;

    const int margin = 8;
    int statusH = 22;
    if (g_app.hStatus) {
        SendMessageW(g_app.hStatus, WM_SIZE, 0, 0);
        RECT sr;
        GetWindowRect(g_app.hStatus, &sr);
        statusH = sr.bottom - sr.top;

        int ctsW = 76;
        int dsrW = 90; // includes size grip space on far right
        int rightStart = w - ctsW - dsrW;
        int progW = w / 2;
        int leftEnd = rightStart - progW;
        if (leftEnd < 180) leftEnd = 180;

        int parts[5];
        parts[0] = (leftEnd * 58) / 100;         // Connected to COMx
        parts[1] = leftEnd;                       // Baud/Parity/Data/Stop
        parts[2] = leftEnd + progW;               // 50% width File Progress Bar
        parts[3] = parts[2] + ctsW;               // CTS: LOW / CTS:HIGH
        parts[4] = -1;                            // DSR: LOW / DSR:HIGH
        SendMessageW(g_app.hStatus, SB_SETPARTS, 5, reinterpret_cast<LPARAM>(parts));
    }

    // Row 3 & 4: 10 Quick buttons (2 rows of 5)
    int qbTop = 74;
    int qbH = 26;
    int qbGap = 6;
    int qbW = (w - 2 * margin - 4 * qbGap) / 5;
    for (int i = 0; i < NUM_QUICK_BUTTONS; ++i) {
        int row = i / 5;
        int col = i % 5;
        int x = margin + col * (qbW + qbGap);
        int y = qbTop + row * (qbH + 4);
        MoveWindow(g_app.hQuickBtns[i], x, y, qbW, qbH, TRUE);
    }

    // Row 5: Two big RichEdit boxes side by side
    int paneTop = qbTop + 2 * (qbH + 4) + 8;
    int paneBottom = h - statusH - margin;
    int hdrH = 24;
    int editTop = paneTop + hdrH + 4;
    int editH = paneBottom - editTop;
    if (editH < 80) editH = 80;

    int halfW = (w - 3 * margin) / 2;
    int rightX = margin + halfW + margin;

    // Left (Send)
    MoveWindow(g_app.hLblSend, margin, paneTop + 4, 240, 18, TRUE);
    InvalidateRect(g_app.hLblSend, NULL, TRUE);
    MoveWindow(g_app.hBtnSendClear, margin + halfW - 124, paneTop, 58, hdrH, TRUE);
    MoveWindow(g_app.hBtnSendSave,  margin + halfW - 60,  paneTop, 60, hdrH, TRUE);
    MoveWindow(g_app.hRichSend, margin, editTop, halfW, editH, TRUE);

    // Right (Receive)
    MoveWindow(g_app.hLblRecv, rightX, paneTop + 4, 240, 18, TRUE);
    InvalidateRect(g_app.hLblRecv, NULL, TRUE);
    MoveWindow(g_app.hBtnRecvClear, rightX + halfW - 124, paneTop, 58, hdrH, TRUE);
    MoveWindow(g_app.hBtnRecvSave,  rightX + halfW - 60,  paneTop, 60, hdrH, TRUE);
    MoveWindow(g_app.hRichRecv, rightX, editTop, halfW, editH, TRUE);
}

static void CreateAllControls(HWND hwnd) {
    // --- Row 1: Connection Options (y = 8) ---
    int x = 8, y = 8;
    g_app.hBtnScan = CreateCtrl(hwnd, L"BUTTON", L"Scan", BS_PUSHBUTTON | WS_TABSTOP, 0, x, y, 46, 23, IDC_BTN_SCAN);
    x += 50;

    CreateCtrl(hwnd, L"STATIC", L"COM:", SS_LEFT, 0, x, y + 4, 30, 18, 0);
    x += 32;
    g_app.hComboCom = CreateCtrl(hwnd, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, 0, x, y, 76, 200, IDC_COMBO_COM);
    x += 80;

    CreateCtrl(hwnd, L"STATIC", L"Baud:", SS_LEFT, 0, x, y + 4, 32, 18, 0);
    x += 34;
    g_app.hComboBaud = CreateCtrl(hwnd, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, 0, x, y, 72, 240, IDC_COMBO_BAUD);
    const wchar_t* bauds[] = { L"110", L"300", L"600", L"1200", L"2400", L"4800", L"9600", L"14400", L"19200", L"38400", L"56000", L"57600", L"115200", L"128000", L"256000" };
    for (int i = 0; i < 15; ++i) SendMessageW(g_app.hComboBaud, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(bauds[i]));
    SendMessageW(g_app.hComboBaud, CB_SETCURSEL, 6, 0); // 9600
    x += 76;

    CreateCtrl(hwnd, L"STATIC", L"Parity:", SS_LEFT, 0, x, y + 4, 36, 18, 0);
    x += 38;
    g_app.hComboParity = CreateCtrl(hwnd, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, 0, x, y, 64, 150, IDC_COMBO_PARITY);
    const wchar_t* parities[] = { L"None", L"Odd", L"Even", L"Mark", L"Space" };
    for (int i = 0; i < 5; ++i) SendMessageW(g_app.hComboParity, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(parities[i]));
    SendMessageW(g_app.hComboParity, CB_SETCURSEL, 0, 0);
    x += 68;

    CreateCtrl(hwnd, L"STATIC", L"Data:", SS_LEFT, 0, x, y + 4, 32, 18, 0);
    x += 34;
    g_app.hComboDataBits = CreateCtrl(hwnd, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, 0, x, y, 56, 120, IDC_COMBO_DATABITS);
    SendMessageW(g_app.hComboDataBits, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"7-bit"));
    SendMessageW(g_app.hComboDataBits, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"8-bit"));
    SendMessageW(g_app.hComboDataBits, CB_SETCURSEL, 1, 0); // 8-bit
    x += 60;

    CreateCtrl(hwnd, L"STATIC", L"Stop:", SS_LEFT, 0, x, y + 4, 30, 18, 0);
    x += 32;
    g_app.hComboStopBits = CreateCtrl(hwnd, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, 0, x, y, 48, 120, IDC_COMBO_STOPBITS);
    SendMessageW(g_app.hComboStopBits, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"1"));
    SendMessageW(g_app.hComboStopBits, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"1.5"));
    SendMessageW(g_app.hComboStopBits, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"2"));
    SendMessageW(g_app.hComboStopBits, CB_SETCURSEL, 0, 0);
    x += 52;

    CreateCtrl(hwnd, L"STATIC", L"Flow:", SS_LEFT, 0, x, y + 4, 30, 18, 0);
    x += 32;
    g_app.hComboFlow = CreateCtrl(hwnd, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, 0, x, y, 86, 140, IDC_COMBO_FLOW);
    SendMessageW(g_app.hComboFlow, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"None"));
    SendMessageW(g_app.hComboFlow, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"RTS/CTS"));
    SendMessageW(g_app.hComboFlow, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"XON/XOFF"));
    SendMessageW(g_app.hComboFlow, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"DTR/DSR"));
    SendMessageW(g_app.hComboFlow, CB_SETCURSEL, 0, 0);
    x += 90;

    g_app.hBtnConnect    = CreateCtrl(hwnd, L"BUTTON", L"Connect",    BS_PUSHBUTTON | WS_TABSTOP, 0, x, y, 58, 23, IDC_BTN_CONNECT);    x += 61;
    g_app.hBtnDisconnect = CreateCtrl(hwnd, L"BUTTON", L"Disconnect", BS_PUSHBUTTON | WS_TABSTOP, 0, x, y, 68, 23, IDC_BTN_DISCONNECT); x += 71;
    g_app.hBtnUpdate     = CreateCtrl(hwnd, L"BUTTON", L"Update",     BS_PUSHBUTTON | WS_TABSTOP, 0, x, y, 52, 23, IDC_BTN_UPDATE);     x += 55;

    g_app.hChkAutoConn   = CreateCtrl(hwnd, L"BUTTON", L"Auto-Con/Dis", BS_AUTOCHECKBOX | WS_TABSTOP, 0, x, y + 2, 88, 20, IDC_CHK_AUTOCONN); x += 90;
    g_app.hBtnRts        = CreateCtrl(hwnd, L"BUTTON", L"RTS: LOW", BS_OWNERDRAW | WS_TABSTOP, 0, x, y, 68, 23, IDC_BTN_RTS); x += 71;
    g_app.hBtnDtr        = CreateCtrl(hwnd, L"BUTTON", L"DTR: LOW", BS_OWNERDRAW | WS_TABSTOP, 0, x, y, 68, 23, IDC_BTN_DTR);

    // --- Row 2: File Sending Options (y = 38) ---
    x = 8; y = 38;
    g_app.hBtnSelectFile = CreateCtrl(hwnd, L"BUTTON", L"Select File", BS_PUSHBUTTON | WS_TABSTOP, 0, x, y, 68, 23, IDC_BTN_SELECTFILE); x += 71;
    g_app.hEditFilePath  = CreateCtrl(hwnd, L"EDIT", L"", ES_AUTOHSCROLL | ES_READONLY | WS_TABSTOP, WS_EX_CLIENTEDGE, x, y + 1, 150, 21, IDC_EDIT_FILEPATH); x += 155;
    g_app.hBtnSendFile   = CreateCtrl(hwnd, L"BUTTON", L"Send File", BS_PUSHBUTTON | WS_TABSTOP, 0, x, y, 66, 23, IDC_BTN_SENDFILE); x += 70;

    CreateCtrl(hwnd, L"STATIC", L"Char(ms):", SS_LEFT, 0, x, y + 4, 50, 18, 0); x += 52;
    g_app.hEditCharDelay = CreateCtrl(hwnd, L"EDIT", L"0", ES_NUMBER | ES_RIGHT | WS_TABSTOP, WS_EX_CLIENTEDGE, x, y + 1, 36, 21, IDC_EDIT_CHARDELAY); x += 41;

    CreateCtrl(hwnd, L"STATIC", L"Line(ms):", SS_LEFT, 0, x, y + 4, 48, 18, 0); x += 50;
    g_app.hEditLineDelay = CreateCtrl(hwnd, L"EDIT", L"10", ES_NUMBER | ES_RIGHT | WS_TABSTOP, WS_EX_CLIENTEDGE, x, y + 1, 36, 21, IDC_EDIT_LINEDELAY); x += 41;

    CreateCtrl(hwnd, L"STATIC", L"EndLine:", SS_LEFT, 0, x, y + 4, 46, 18, 0); x += 48;
    g_app.hComboEndLine = CreateCtrl(hwnd, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, 0, x, y, 58, 140, IDC_COMBO_ENDLINE);
    SendMessageW(g_app.hComboEndLine, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"CR"));
    SendMessageW(g_app.hComboEndLine, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"LF"));
    SendMessageW(g_app.hComboEndLine, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"CRLF"));
    SendMessageW(g_app.hComboEndLine, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"LFCR"));
    SendMessageW(g_app.hComboEndLine, CB_SETCURSEL, 2, 0); // CRLF
    x += 63;

    // Integrity group (moved ~2 chars right, enclosed in 3px orange box, labeled "Integrity" on right)
    x += 16;
    g_app.hChkOkay = CreateCtrl(hwnd, L"BUTTON", L"OKAY:", BS_AUTOCHECKBOX | WS_TABSTOP, 0, x, y + 2, 52, 20, IDC_CHK_OKAY); x += 54;
    g_app.hEditOkay = CreateCtrl(hwnd, L"EDIT", L"OK", ES_AUTOHSCROLL | WS_TABSTOP, WS_EX_CLIENTEDGE, x, y + 1, 56, 21, IDC_EDIT_OKAY); x += 61;

    g_app.hChkError = CreateCtrl(hwnd, L"BUTTON", L"ERROR:", BS_AUTOCHECKBOX | WS_TABSTOP, 0, x, y + 2, 58, 20, IDC_CHK_ERROR); x += 60;
    g_app.hEditError = CreateCtrl(hwnd, L"EDIT", L"ERROR", ES_AUTOHSCROLL | WS_TABSTOP, WS_EX_CLIENTEDGE, x, y + 1, 56, 21, IDC_EDIT_ERROR); x += 61;

    g_app.hChkVerifyLine = CreateCtrl(hwnd, L"BUTTON", L"Verify Line", BS_AUTOCHECKBOX | WS_TABSTOP, 0, x, y + 2, 76, 20, IDC_CHK_VERIFYLINE); x += 86;
    CreateCtrl(hwnd, L"STATIC", L"Integrity", SS_LEFT, 0, x, y + 4, 52, 18, 0);

    // --- Row 3 & 4: 10 Quick Buttons ---
    ConfigLoadQuickButtons();
    for (int i = 0; i < NUM_QUICK_BUTTONS; ++i) {
        g_app.hQuickBtns[i] = CreateCtrl(
            hwnd, L"BUTTON", g_app.quickDefs[i].label,
            BS_PUSHBUTTON | WS_TABSTOP, 0, 0, 0, 100, 26, IDC_BTN_QUICK_BASE + i
        );
    }

    // --- Row 5: Side-by-side RichEdits ---
    ConfigLoadSyntaxColors();

    g_app.hLblSend      = CreateCtrl(hwnd, L"STATIC", L"Send (Live) / Char-Count=0", SS_LEFT, 0, 0, 0, 240, 18, 0);
    g_app.hBtnSendClear = CreateCtrl(hwnd, L"BUTTON", L"Clear", BS_PUSHBUTTON | WS_TABSTOP, 0, 0, 0, 58, 24, IDC_BTN_SEND_CLEAR);
    g_app.hBtnSendSave  = CreateCtrl(hwnd, L"BUTTON", L"Save",  BS_PUSHBUTTON | WS_TABSTOP, 0, 0, 0, 60, 24, IDC_BTN_SEND_SAVE);

    g_app.hRichSend = CreateWindowExW(
        WS_EX_CLIENTEDGE, g_app.richEditClass, L"",
        WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_HSCROLL | WS_TABSTOP |
        ES_MULTILINE | ES_AUTOVSCROLL | ES_AUTOHSCROLL | ES_WANTRETURN,
        0, 0, 100, 100, hwnd,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_RICH_SEND)),
        GetModuleHandleW(NULL), NULL
    );
    TerminalConfigureRichEdit(g_app.hRichSend, FALSE);
    g_app.origSendProc = reinterpret_cast<WNDPROC>(
        SetWindowLongPtrW(g_app.hRichSend, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(SendEditSubclassProc))
    );

    g_app.hLblRecv      = CreateCtrl(hwnd, L"STATIC", L"Received / Char-Count=0", SS_LEFT, 0, 0, 0, 240, 18, 0);
    g_app.hBtnRecvClear = CreateCtrl(hwnd, L"BUTTON", L"Clear", BS_PUSHBUTTON | WS_TABSTOP, 0, 0, 0, 58, 24, IDC_BTN_RECV_CLEAR);
    g_app.hBtnRecvSave  = CreateCtrl(hwnd, L"BUTTON", L"Save",  BS_PUSHBUTTON | WS_TABSTOP, 0, 0, 0, 60, 24, IDC_BTN_RECV_SAVE);

    g_app.hRichRecv = CreateWindowExW(
        WS_EX_CLIENTEDGE, g_app.richEditClass, L"",
        WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_HSCROLL | WS_TABSTOP |
        ES_MULTILINE | ES_AUTOVSCROLL | ES_AUTOHSCROLL | ES_READONLY,
        0, 0, 100, 100, hwnd,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_RICH_RECV)),
        GetModuleHandleW(NULL), NULL
    );
    TerminalConfigureRichEdit(g_app.hRichRecv, TRUE);
    g_app.origRecvProc = reinterpret_cast<WNDPROC>(
        SetWindowLongPtrW(g_app.hRichRecv, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(RecvEditSubclassProc))
    );

    // --- Bottom Status Bar ---
    g_app.hStatus = CreateWindowExW(
        0, STATUSCLASSNAMEW, NULL, WS_CHILD | WS_VISIBLE | SBARS_SIZEGRIP,
        0, 0, 0, 0, hwnd,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_STATUSBAR)),
        GetModuleHandleW(NULL), NULL
    );
    if (g_app.hStatus && g_app.hFont) {
        SendMessageW(g_app.hStatus, WM_SETFONT, reinterpret_cast<WPARAM>(g_app.hFont), TRUE);
    }

    ConfigLoadAppConfig();
    UpdateConnectionButtons();
}

// ---------------------------------------------------------------------------
// File Selection & Sending
// ---------------------------------------------------------------------------
static void HandleSelectFile(HWND hwnd) {
    wchar_t filePath[MAX_PATH] = L"";
    OPENFILENAMEW ofn;
    ZeroMemory(&ofn, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd;
    ofn.lpstrFilter = L"All Files (*.*)\0*.*\0Text Files (*.txt)\0*.txt\0";
    ofn.lpstrFile = filePath;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;

    if (GetOpenFileNameW(&ofn)) {
        wcsncpy(g_app.selectedFile, filePath, MAX_PATH - 1);
        g_app.selectedFile[MAX_PATH - 1] = L'\0';
        SetWindowTextW(g_app.hEditFilePath, g_app.selectedFile);
    }
}

static void HandleSendFile(HWND hwnd) {
    if (g_app.fileSending) {
        SerialStopFileSend();
        SetWindowTextW(g_app.hBtnSendFile, L"Send File");
        return;
    }

    if (!g_app.isConnected) {
        MessageBoxW(hwnd, L"Please connect to a COM port first.", L"Not Connected", MB_OK | MB_ICONWARNING);
        return;
    }

    GetWindowTextW(g_app.hEditFilePath, g_app.selectedFile, MAX_PATH);
    if (g_app.selectedFile[0] == L'\0') {
        MessageBoxW(hwnd, L"Please select a file first.", L"No File", MB_OK | MB_ICONWARNING);
        return;
    }

    FileSendParams params;
    ZeroMemory(&params, sizeof(params));
    wcsncpy(params.filePath, g_app.selectedFile, MAX_PATH - 1);

    wchar_t numBuf[32];
    GetWindowTextW(g_app.hEditCharDelay, numBuf, 32);
    params.charDelayMs = static_cast<DWORD>(_wtoi(numBuf));
    GetWindowTextW(g_app.hEditLineDelay, numBuf, 32);
    params.lineDelayMs = static_cast<DWORD>(_wtoi(numBuf));

    params.endLineMode = static_cast<int>(SendMessageW(g_app.hComboEndLine, CB_GETCURSEL, 0, 0));
    params.checkOkay   = (SendMessageW(g_app.hChkOkay, BM_GETCHECK, 0, 0) == BST_CHECKED);
    params.checkError  = (SendMessageW(g_app.hChkError, BM_GETCHECK, 0, 0) == BST_CHECKED);
    params.verifyLine  = (SendMessageW(g_app.hChkVerifyLine, BM_GETCHECK, 0, 0) == BST_CHECKED);

    wchar_t wCode[128] = L"";
    GetWindowTextW(g_app.hEditOkay, wCode, 128);
    WideCharToMultiByte(CP_ACP, 0, wCode, -1, params.okayCode, 128, NULL, NULL);

    GetWindowTextW(g_app.hEditError, wCode, 128);
    WideCharToMultiByte(CP_ACP, 0, wCode, -1, params.errorCode, 128, NULL, NULL);

    g_app.lastFileError[0] = L'\0';
    if (SerialStartFileSend(&params)) {
        SetWindowTextW(g_app.hBtnSendFile, L"Stop Send");
    }
}

// ---------------------------------------------------------------------------
// Embedded PNG Logo Loader (Dynamic GDI+ for XP SP3 to Win 11)
// ---------------------------------------------------------------------------
static void LoadPngLogoFromResource(void) {
    HINSTANCE hInst = GetModuleHandleW(NULL);
    HRSRC hRes = FindResourceW(hInst, MAKEINTRESOURCEW(101), RT_RCDATA);
    if (!hRes) return;
    DWORD sz = SizeofResource(hInst, hRes);
    HGLOBAL hResData = LoadResource(hInst, hRes);
    if (!hResData || sz == 0) return;
    const void* pData = LockResource(hResData);
    if (!pData) return;

    HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, sz);
    if (!hMem) return;
    void* pMem = GlobalLock(hMem);
    if (!pMem) { GlobalFree(hMem); return; }
    memcpy(pMem, pData, sz);
    GlobalUnlock(hMem);

    HMODULE hOle32 = LoadLibraryW(L"ole32.dll");
    HMODULE hGdip  = LoadLibraryW(L"gdiplus.dll");
    if (!hOle32 || !hGdip) {
        if (hOle32) FreeLibrary(hOle32);
        if (hGdip)  FreeLibrary(hGdip);
        GlobalFree(hMem);
        return;
    }

    typedef HRESULT (WINAPI *PFN_CreateStreamOnHGlobal)(HGLOBAL, BOOL, void**);
    struct GdiplusStartupInput { UINT32 GdiplusVersion; void* DebugEventCallback; BOOL SuppressBackgroundThread; BOOL SuppressExternalCodecs; };
    typedef int (WINAPI *PFN_GdiplusStartup)(ULONG_PTR*, const GdiplusStartupInput*, void*);
    typedef void (WINAPI *PFN_GdiplusShutdown)(ULONG_PTR);
    typedef int (WINAPI *PFN_GdipCreateBitmapFromStream)(void*, void**);
    typedef int (WINAPI *PFN_GdipGetImageWidth)(void*, UINT*);
    typedef int (WINAPI *PFN_GdipGetImageHeight)(void*, UINT*);
    typedef int (WINAPI *PFN_GdipCreateHBITMAPFromBitmap)(void*, HBITMAP*, DWORD);
    typedef int (WINAPI *PFN_GdipDisposeImage)(void*);

    PFN_CreateStreamOnHGlobal pCreateStream = reinterpret_cast<PFN_CreateStreamOnHGlobal>(GetProcAddress(hOle32, "CreateStreamOnHGlobal"));
    PFN_GdiplusStartup pStartup = reinterpret_cast<PFN_GdiplusStartup>(GetProcAddress(hGdip, "GdiplusStartup"));
    PFN_GdiplusShutdown pShutdown = reinterpret_cast<PFN_GdiplusShutdown>(GetProcAddress(hGdip, "GdiplusShutdown"));
    PFN_GdipCreateBitmapFromStream pFromStream = reinterpret_cast<PFN_GdipCreateBitmapFromStream>(GetProcAddress(hGdip, "GdipCreateBitmapFromStream"));
    PFN_GdipGetImageWidth pGetW = reinterpret_cast<PFN_GdipGetImageWidth>(GetProcAddress(hGdip, "GdipGetImageWidth"));
    PFN_GdipGetImageHeight pGetH = reinterpret_cast<PFN_GdipGetImageHeight>(GetProcAddress(hGdip, "GdipGetImageHeight"));
    PFN_GdipCreateHBITMAPFromBitmap pToHBitmap = reinterpret_cast<PFN_GdipCreateHBITMAPFromBitmap>(GetProcAddress(hGdip, "GdipCreateHBITMAPFromBitmap"));
    PFN_GdipDisposeImage pDispose = reinterpret_cast<PFN_GdipDisposeImage>(GetProcAddress(hGdip, "GdipDisposeImage"));

    void* pStream = NULL;
    if (pCreateStream && pStartup && pShutdown && pFromStream && pGetW && pGetH && pToHBitmap && pDispose &&
        SUCCEEDED(pCreateStream(hMem, TRUE, &pStream)) && pStream) {
        GdiplusStartupInput gsi = { 1, NULL, FALSE, FALSE };
        ULONG_PTR token = 0;
        if (pStartup(&token, &gsi, NULL) == 0) {
            void* gpBmp = NULL;
            if (pFromStream(pStream, &gpBmp) == 0 && gpBmp) {
                UINT w = 0, h = 0;
                pGetW(gpBmp, &w);
                pGetH(gpBmp, &h);
                DWORD bg = GetSysColor(COLOR_BTNFACE);
                DWORD argbBg = 0xFF000000u | (GetRValue(bg) << 16) | (GetGValue(bg) << 8) | GetBValue(bg);
                HBITMAP hBmp = NULL;
                if (pToHBitmap(gpBmp, &hBmp, argbBg) == 0 && hBmp) {
                    g_app.hLogoBmp = hBmp;
                    g_app.logoW = static_cast<int>(w);
                    g_app.logoH = static_cast<int>(h);
                }
                pDispose(gpBmp);
            }
            pShutdown(token);
        }
        // IStream::Release()
        typedef ULONG (WINAPI *PFN_Release)(void*);
        PFN_Release pRel = reinterpret_cast<PFN_Release>((*reinterpret_cast<void***>(pStream))[2]);
        pRel(pStream);
    } else {
        GlobalFree(hMem);
    }

    FreeLibrary(hGdip);
    FreeLibrary(hOle32);
}

// ---------------------------------------------------------------------------
// Main Window Procedure
// ---------------------------------------------------------------------------
static void DoScanComPorts(HWND hwnd) {
    EnableWindow(hwnd, FALSE);
    HCURSOR hOldCursor = SetCursor(LoadCursorW(NULL, IDC_WAIT));
    SerialScanPorts(g_app.hComboCom);
    wchar_t iniPath[MAX_PATH];
    GetAppDirPath(L"config.ini", iniPath, MAX_PATH);
    wchar_t port[32] = L"";
    GetPrivateProfileStringW(L"Serial", L"Port", L"", port, 32, iniPath);
    if (port[0] != L'\0') {
        LRESULT idx = SendMessageW(g_app.hComboCom, CB_FINDSTRINGEXACT, static_cast<WPARAM>(-1), reinterpret_cast<LPARAM>(port));
        if (idx != CB_ERR) {
            SendMessageW(g_app.hComboCom, CB_SETCURSEL, static_cast<WPARAM>(idx), 0);
        }
    }
    UpdateStatusBar();
    EnableWindow(hwnd, TRUE);
    SetCursor(hOldCursor);
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_CREATE:
            g_app.hMain = hwnd;
            g_app.hFont = static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
            HistoryInit(&g_app.sendHistory);
            HistoryInit(&g_app.recvHistory);
            SerialInit();
            IpcStart();
            LoadPngLogoFromResource();
            CreateAllControls(hwnd);
            SetTimer(hwnd, IDT_STARTUP_SCAN, 30, NULL);
            SetFocus(g_app.hRichSend);
            return 0;

        case WM_GETMINMAXINFO: {
            MINMAXINFO* mmi = reinterpret_cast<MINMAXINFO*>(lParam);
            mmi->ptMinTrackSize.x = 1160;
            mmi->ptMinTrackSize.y = 540;
            return 0;
        }

        case WM_SIZE: {
            LayoutControls(LOWORD(lParam), HIWORD(lParam));
            RECT logoStrip = { 990, 30, LOWORD(lParam), 74 };
            InvalidateRect(hwnd, &logoStrip, TRUE);
            return 0;
        }

        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            // Draw 3px Orange box around Integrity group (OKAY, ERROR, Verify Line)
            HBRUSH brOrange = CreateSolidBrush(RGB(255, 140, 0));
            RECT topBar    = { 610, 34, 933, 37 };
            RECT bottomBar = { 610, 62, 933, 65 };
            RECT leftBar   = { 610, 34, 613, 65 };
            RECT rightBar  = { 930, 34, 933, 65 };
            FillRect(hdc, &topBar, brOrange);
            FillRect(hdc, &bottomBar, brOrange);
            FillRect(hdc, &leftBar, brOrange);
            FillRect(hdc, &rightBar, brOrange);
            DeleteObject(brOrange);

            // Draw clogo_Trans150_40.png at top-right (end of second row)
            if (g_app.hLogoBmp && g_app.logoW > 0 && g_app.logoH > 0) {
                RECT rcClient;
                GetClientRect(hwnd, &rcClient);
                int logoX = rcClient.right - g_app.logoW - 8;
                int logoY = 32;
                if (logoX > 990) {
                    HDC memDC = CreateCompatibleDC(hdc);
                    HGDIOBJ oldBmp = SelectObject(memDC, g_app.hLogoBmp);
                    BitBlt(hdc, logoX, logoY, g_app.logoW, g_app.logoH, memDC, 0, 0, SRCCOPY);
                    SelectObject(memDC, oldBmp);
                    DeleteDC(memDC);
                }
            }

            EndPaint(hwnd, &ps);
            return 0;
        }

        case WM_ACTIVATEAPP: {
            BOOL activated = static_cast<BOOL>(wParam);
            BOOL autoCon = (SendMessageW(g_app.hChkAutoConn, BM_GETCHECK, 0, 0) == BST_CHECKED);
            if (!activated) {
                if (autoCon && g_app.isConnected) {
                    DoDisconnect();
                    g_app.autoDisconnectedOnBlur = TRUE;
                }
            } else {
                if (autoCon && g_app.autoDisconnectedOnBlur) {
                    g_app.autoDisconnectedOnBlur = FALSE;
                    DoConnect(FALSE);
                }
                if (g_app.hRichSend) {
                    SetFocus(g_app.hRichSend);
                }
            }
            return 0;
        }

        case WM_TIMER:
            if (wParam == IDT_STARTUP_SCAN) {
                KillTimer(hwnd, IDT_STARTUP_SCAN);
                DoScanComPorts(hwnd);
                return 0;
            }
            if (wParam == IDT_MODEM_POLL) {
                BOOL cts = FALSE, dsr = FALSE;
                SerialPollModemStatus(&cts, &dsr);
                if (cts != g_app.ctsActive || dsr != g_app.dsrActive) {
                    g_app.ctsActive = cts;
                    g_app.dsrActive = dsr;
                    InvalidateRect(g_app.hStatus, NULL, FALSE);
                }
                UpdateStatusBar();
            }
            return 0;

        case WM_DRAWITEM: {
            DRAWITEMSTRUCT* dis = reinterpret_cast<DRAWITEMSTRUCT*>(lParam);
            if (!dis) break;

            if (dis->CtlID == IDC_BTN_RTS || dis->CtlID == IDC_BTN_DTR) {
                BOOL isPressed = (dis->CtlID == IDC_BTN_RTS) ? g_app.activeCfg.rtsState : g_app.activeCfg.dtrState;
                BOOL enabled = IsWindowEnabled(dis->hwndItem);
                // Reversed front-end display: Released/UP = HIGH (Red bg), Pressed/Down = LOW (Black bg)
                COLORREF bgCol = isPressed ? RGB(0, 0, 0) : RGB(220, 0, 0);
                COLORREF fgCol = enabled ? RGB(255, 255, 0) : RGB(140, 140, 90);
                const wchar_t* label = (dis->CtlID == IDC_BTN_RTS)
                    ? (isPressed ? L"RTS: LOW" : L"RTS:HIGH")
                    : (isPressed ? L"DTR: LOW" : L"DTR:HIGH");

                HBRUSH br = CreateSolidBrush(bgCol);
                FillRect(dis->hDC, &dis->rcItem, br);
                DeleteObject(br);

                DrawEdge(dis->hDC, &dis->rcItem, isPressed ? EDGE_SUNKEN : EDGE_RAISED, BF_RECT);
                SetBkMode(dis->hDC, TRANSPARENT);
                SetTextColor(dis->hDC, fgCol);
                DrawTextW(dis->hDC, label, -1, &dis->rcItem, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                return TRUE;
            }

            if (dis->hwndItem == g_app.hStatus) {
                if (dis->itemID == 2) {
                    // 50% width File Transfer Progress Bar
                    FillRect(dis->hDC, &dis->rcItem, reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1));

                    wchar_t progText[96] = L"File Transfer: Idle";
                    if (g_app.fileSending) {
                        LONG total = g_app.fileTotalBytes;
                        LONG sent  = g_app.fileSentBytes;
                        if (total < 1) total = 1;
                        if (sent > total) sent = total;

                        DWORD pctDone = static_cast<DWORD>((sent * 100) / total);
                        DWORD pctRem  = 100 - pctDone;

                        int fullW = dis->rcItem.right - dis->rcItem.left;
                        int barW  = (fullW * static_cast<int>(pctDone)) / 100;
                        if (barW > 0) {
                            RECT barRc = dis->rcItem;
                            barRc.right = barRc.left + barW;
                            HBRUSH brGreen = CreateSolidBrush(RGB(144, 238, 144)); // Light Green
                            FillRect(dis->hDC, &barRc, brGreen);
                            DeleteObject(brGreen);
                        }

                        DWORD elapsedMs = GetTickCount() - g_app.fileStartTick;
                        DWORD etaSec = 0;
                        if (sent > 0 && elapsedMs > 0) {
                            // Scale down to avoid 32-bit overflow
                            DWORD sSent = static_cast<DWORD>(sent);
                            DWORD sRem  = static_cast<DWORD>(total - sent);
                            DWORD elSec = elapsedMs / 1000;
                            if (elSec > 0) {
                                etaSec = (elSec * sRem) / sSent;
                            } else {
                                etaSec = ((elapsedMs * sRem) / sSent) / 1000;
                            }
                        }
                        _snwprintf(progText, 95, L"Sending: %lu%% | Rem: %lu%% | ETA: %lus", pctDone, pctRem, etaSec);
                        progText[95] = L'\0';
                    }

                    SetBkMode(dis->hDC, TRANSPARENT);
                    SetTextColor(dis->hDC, RGB(0, 0, 200)); // Blue text
                    DrawTextW(dis->hDC, progText, -1, &dis->rcItem, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                    return TRUE;
                }

                if (dis->itemID == 3 || dis->itemID == 4) {
                    BOOL isActive = (dis->itemID == 3) ? g_app.ctsActive : g_app.dsrActive;
                    // Reversed front-end display: Initial/Inactive = HIGH (Red bg), Active = LOW (Black bg)
                    const wchar_t* text = (dis->itemID == 3)
                        ? (isActive ? L"CTS: LOW" : L"CTS:HIGH")
                        : (isActive ? L"DSR: LOW" : L"DSR:HIGH");
                    COLORREF bgCol = isActive ? RGB(0, 0, 0) : RGB(220, 0, 0);
                    COLORREF fgCol = RGB(255, 255, 0);

                    HBRUSH br = CreateSolidBrush(bgCol);
                    FillRect(dis->hDC, &dis->rcItem, br);
                    DeleteObject(br);

                    SetBkMode(dis->hDC, TRANSPARENT);
                    SetTextColor(dis->hDC, fgCol);
                    DrawTextW(dis->hDC, text, -1, &dis->rcItem, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                    return TRUE;
                }
            }
            break;
        }

        case WM_APP_SERIAL_RX: {
            size_t len = static_cast<size_t>(wParam);
            char* data = reinterpret_cast<char*>(lParam);
            if (data) {
                TerminalAppendBytes(g_app.hRichRecv, &g_app.recvHistory, data, len);
                free(data);
                UpdateStatusBar();
            }
            return 0;
        }

        case WM_APP_FILE_PROGRESS: {
            size_t len = static_cast<size_t>(wParam);
            char* data = reinterpret_cast<char*>(lParam);
            if (data) {
                TerminalAppendBytes(g_app.hRichSend, &g_app.sendHistory, data, len);
                free(data);
                UpdateStatusBar();
                InvalidateRect(g_app.hStatus, NULL, FALSE);
            }
            return 0;
        }

        case WM_APP_SERIAL_ERR:
            DoDisconnect();
            MessageBoxW(hwnd, L"Serial port connection lost or read error occurred.", L"Serial Error", MB_OK | MB_ICONERROR);
            return 0;

        case WM_APP_FILE_DONE:
            SetWindowTextW(g_app.hBtnSendFile, L"Send File");
            UpdateStatusBar();
            InvalidateRect(g_app.hStatus, NULL, FALSE);
            MessageBoxW(hwnd, L"File sent successfully.", L"File Transfer", MB_OK | MB_ICONINFORMATION);
            return 0;

        case WM_APP_FILE_ERROR: {
            SetWindowTextW(g_app.hBtnSendFile, L"Send File");
            UpdateStatusBar();
            InvalidateRect(g_app.hStatus, NULL, FALSE);
            wchar_t* msgText = reinterpret_cast<wchar_t*>(lParam);
            if (msgText) {
                wcsncpy(g_app.lastFileError, msgText, 255);
                g_app.lastFileError[255] = L'\0';
                MessageBoxW(hwnd, msgText, L"File Transfer Error", MB_OK | MB_ICONERROR);
                free(msgText);
            }
            return 0;
        }

        case WM_APP_IPC_CMD: {
            IpcCommand* cmd = reinterpret_cast<IpcCommand*>(lParam);
            if (cmd) {
                IpcHandleOnUiThread(cmd);
            }
            return 0;
        }

        case WM_COMMAND: {
            int id = LOWORD(wParam);
            int code = HIWORD(wParam);

            if (id >= IDC_BTN_QUICK_BASE && id < IDC_BTN_QUICK_BASE + NUM_QUICK_BUTTONS) {
                int idx = id - IDC_BTN_QUICK_BASE;
                const QuickButtonDef* qb = &g_app.quickDefs[idx];
                if (qb->rawPayload && qb->rawLen > 0) {
                    if (g_app.isConnected) {
                        SerialWriteBytes(qb->rawPayload, qb->rawLen);
                    }
                    TerminalAppendBytes(g_app.hRichSend, &g_app.sendHistory, qb->rawPayload, qb->rawLen);
                    UpdateStatusBar();
                }
                SetFocus(g_app.hRichSend);
                return 0;
            }

            switch (id) {
                case IDC_BTN_SCAN:
                    DoScanComPorts(hwnd);
                    return 0;

                case IDC_BTN_CONNECT:
                    g_app.autoDisconnectedOnBlur = FALSE;
                    ConfigSaveAppConfig();
                    DoConnect(TRUE);
                    SetFocus(g_app.hRichSend);
                    return 0;

                case IDC_BTN_DISCONNECT:
                    g_app.autoDisconnectedOnBlur = FALSE;
                    DoDisconnect();
                    return 0;

                case IDC_BTN_UPDATE: {
                    if (!g_app.isConnected) return 0;
                    ConfigSaveAppConfig();
                    DoDisconnect();
                    DoConnect(TRUE);
                    SetFocus(g_app.hRichSend);
                    return 0;
                }

                case IDC_BTN_RTS: {
                    BOOL on = !g_app.activeCfg.rtsState;
                    SerialSetRts(on);
                    InvalidateRect(g_app.hBtnRts, NULL, FALSE);
                    SetFocus(g_app.hRichSend);
                    return 0;
                }

                case IDC_BTN_DTR: {
                    BOOL on = !g_app.activeCfg.dtrState;
                    SerialSetDtr(on);
                    InvalidateRect(g_app.hBtnDtr, NULL, FALSE);
                    SetFocus(g_app.hRichSend);
                    return 0;
                }

                case IDC_BTN_SELECTFILE:
                    HandleSelectFile(hwnd);
                    return 0;

                case IDC_BTN_SENDFILE:
                    HandleSendFile(hwnd);
                    return 0;

                case IDC_BTN_SEND_CLEAR:
                    TerminalClearPane(g_app.hRichSend, &g_app.sendHistory);
                    InterlockedExchange(&g_app.charsSent, 0);
                    UpdateCharCountLabels();
                    SetFocus(g_app.hRichSend);
                    return 0;

                case IDC_BTN_SEND_SAVE:
                    TerminalSavePane(hwnd, &g_app.sendHistory, L"send_buffer.txt");
                    return 0;

                case IDC_BTN_RECV_CLEAR:
                    TerminalClearPane(g_app.hRichRecv, &g_app.recvHistory);
                    InterlockedExchange(&g_app.charsRecv, 0);
                    UpdateCharCountLabels();
                    return 0;

                case IDC_BTN_RECV_SAVE:
                    TerminalSavePane(hwnd, &g_app.recvHistory, L"receive_buffer.txt");
                    return 0;

                case IDC_COMBO_BAUD:
                case IDC_COMBO_PARITY:
                case IDC_COMBO_DATABITS:
                case IDC_COMBO_STOPBITS:
                    if (code == CBN_SELCHANGE && !g_app.isConnected) {
                        UpdateStatusBar();
                    }
                    return 0;
            }
            break;
        }

        case WM_DESTROY:
            KillTimer(hwnd, IDT_MODEM_POLL);
            IpcStop();
            SerialShutdown();
            ConfigFreeQuickButtons();
            ConfigFreeSyntaxColors();
            HistoryFree(&g_app.sendHistory);
            HistoryFree(&g_app.recvHistory);
            if (g_app.hLogoBmp) {
                DeleteObject(g_app.hLogoBmp);
                g_app.hLogoBmp = NULL;
            }
            if (g_app.hRichEditDll) {
                FreeLibrary(g_app.hRichEditDll);
                g_app.hRichEditDll = NULL;
            }
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

// ---------------------------------------------------------------------------
// Named Pipe IPC Command Dispatcher (UI Thread)
// ---------------------------------------------------------------------------
static int SelectComboByTextA(HWND hCombo, const char* text) {
    wchar_t wbuf[128];
    MultiByteToWideChar(CP_ACP, 0, text, -1, wbuf, 128);
    LRESULT idx = SendMessageW(hCombo, CB_FINDSTRINGEXACT, static_cast<WPARAM>(-1), reinterpret_cast<LPARAM>(wbuf));
    if (idx != CB_ERR) {
        SendMessageW(hCombo, CB_SETCURSEL, static_cast<WPARAM>(idx), 0);
        return static_cast<int>(idx);
    }
    return -1;
}

static void EscapeBufferForIpc(const ByteHistory* hist, char* out, size_t outCap) {
    size_t pos = 0;
    if (outCap < 8) return;
    memcpy(out, "OK DATA=", 8);
    pos = 8;

    for (size_t i = 0; i < hist->len && pos + 5 < outCap; ++i) {
        unsigned char c = static_cast<unsigned char>(hist->data[i]);
        if (c == '\\') {
            out[pos++] = '\\'; out[pos++] = '\\';
        } else if (c == '\r') {
            out[pos++] = '\\'; out[pos++] = 'r';
        } else if (c == '\n') {
            out[pos++] = '\\'; out[pos++] = 'n';
        } else if (c == '\t') {
            out[pos++] = '\\'; out[pos++] = 't';
        } else if (c >= 0x20 && c <= 0x7E) {
            out[pos++] = static_cast<char>(c);
        } else {
            static const char hex[] = "0123456789ABCDEF";
            out[pos++] = '\\'; out[pos++] = 'x';
            out[pos++] = hex[(c >> 4) & 0xF];
            out[pos++] = hex[c & 0xF];
        }
    }
    out[pos] = '\0';
}

static int HexDigit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

void IpcHandleOnUiThread(IpcCommand* cmd) {
    const char* req = cmd->request;
    char* resp = cmd->response;
    size_t cap = cmd->responseCap;

    while (*req == ' ' || *req == '\t') req++;

    if (_stricmp(req, "PING") == 0) {
        _snprintf(resp, cap - 1, "OK PONG");
        return;
    }

    if (_stricmp(req, "SCAN") == 0) {
        int count = SerialScanPorts(g_app.hComboCom);
        UpdateStatusBar();
        int pos = _snprintf(resp, cap - 1, "OK PORTS=");
        for (int i = 0; i < count && pos + 36 < static_cast<int>(cap); ++i) {
            wchar_t wport[32];
            SendMessageW(g_app.hComboCom, CB_GETLBTEXT, static_cast<WPARAM>(i), reinterpret_cast<LPARAM>(wport));
            char aport[32];
            WideCharToMultiByte(CP_ACP, 0, wport, -1, aport, 32, NULL, NULL);
            pos += _snprintf(resp + pos, cap - 1 - pos, "%s%s", (i > 0 ? "," : ""), aport);
        }
        return;
    }

    if (_stricmp(req, "STATUS") == 0) {
        SerialConfig cur;
        if (g_app.isConnected) cur = g_app.activeCfg;
        else ReadConfigFromUI(&cur);

        char aport[32];
        WideCharToMultiByte(CP_ACP, 0, cur.portName, -1, aport, 32, NULL, NULL);

        LONG total = g_app.fileTotalBytes > 0 ? g_app.fileTotalBytes : 1;
        LONG sent  = g_app.fileSentBytes > total ? total : g_app.fileSentBytes;
        DWORD pct  = g_app.fileSending ? static_cast<DWORD>((sent * 100) / total) : 0;
        DWORD rem  = g_app.fileSending ? (100 - pct) : 0;

        char aerr[256] = "NONE";
        if (g_app.lastFileError[0] != L'\0') {
            WideCharToMultiByte(CP_ACP, 0, g_app.lastFileError, -1, aerr, 256, NULL, NULL);
        }

        _snprintf(resp, cap - 1,
            "OK CONNECTED=%d PORT=%s BAUD=%lu DATA=%u RTS=%s DTR=%s CTS=%s DSR=%s SENT=%ld RECV=%ld FILE_SENDING=%ld FILE_PCT=%lu FILE_REM=%lu FILE_ERR=%s",
            g_app.isConnected ? 1 : 0,
            aport[0] ? aport : "NONE",
            cur.baudRate,
            static_cast<unsigned>(cur.dataBits),
            cur.rtsState ? "LOW" : "HIGH",
            cur.dtrState ? "LOW" : "HIGH",
            g_app.ctsActive ? "LOW" : "HIGH",
            g_app.dsrActive ? "LOW" : "HIGH",
            g_app.charsSent,
            g_app.charsRecv,
            g_app.fileSending,
            pct, rem, aerr
        );
        return;
    }

    if (_strnicmp(req, "SET_PORT ", 9) == 0) {
        if (SelectComboByTextA(g_app.hComboCom, req + 9) >= 0) {
            UpdateStatusBar();
            _snprintf(resp, cap - 1, "OK PORT=%s", req + 9);
        } else {
            _snprintf(resp, cap - 1, "ERR Port not found: %s", req + 9);
        }
        return;
    }

    if (_strnicmp(req, "SET_BAUD ", 9) == 0) {
        if (SelectComboByTextA(g_app.hComboBaud, req + 9) >= 0) {
            UpdateStatusBar();
            _snprintf(resp, cap - 1, "OK BAUD=%s", req + 9);
        } else {
            _snprintf(resp, cap - 1, "ERR Unsupported baud: %s", req + 9);
        }
        return;
    }

    if (_strnicmp(req, "SET_PARITY ", 11) == 0) {
        if (SelectComboByTextA(g_app.hComboParity, req + 11) >= 0) {
            UpdateStatusBar();
            _snprintf(resp, cap - 1, "OK PARITY=%s", req + 11);
        } else {
            _snprintf(resp, cap - 1, "ERR Invalid parity: %s", req + 11);
        }
        return;
    }

    if (_strnicmp(req, "SET_DATABITS ", 13) == 0) {
        const char* arg = req + 13;
        const char* mapped = (_stricmp(arg, "7") == 0 || _stricmp(arg, "7-bit") == 0) ? "7-bit" :
                             (_stricmp(arg, "8") == 0 || _stricmp(arg, "8-bit") == 0) ? "8-bit" : NULL;
        if (mapped && SelectComboByTextA(g_app.hComboDataBits, mapped) >= 0) {
            UpdateStatusBar();
            _snprintf(resp, cap - 1, "OK DATABITS=%s", mapped);
        } else {
            _snprintf(resp, cap - 1, "ERR Invalid databits: %s", arg);
        }
        return;
    }

    if (_strnicmp(req, "SET_STOPBITS ", 13) == 0) {
        if (SelectComboByTextA(g_app.hComboStopBits, req + 13) >= 0) {
            UpdateStatusBar();
            _snprintf(resp, cap - 1, "OK STOPBITS=%s", req + 13);
        } else {
            _snprintf(resp, cap - 1, "ERR Invalid stopbits: %s", req + 13);
        }
        return;
    }

    if (_strnicmp(req, "SET_FLOW ", 9) == 0) {
        if (SelectComboByTextA(g_app.hComboFlow, req + 9) >= 0) {
            UpdateStatusBar();
            _snprintf(resp, cap - 1, "OK FLOW=%s", req + 9);
        } else {
            _snprintf(resp, cap - 1, "ERR Invalid flow control: %s", req + 9);
        }
        return;
    }

    if (_strnicmp(req, "SET_AUTOCONN ", 13) == 0) {
        int val = atoi(req + 13);
        SendMessageW(g_app.hChkAutoConn, BM_SETCHECK, val ? BST_CHECKED : BST_UNCHECKED, 0);
        _snprintf(resp, cap - 1, "OK AUTOCONN=%d", val ? 1 : 0);
        return;
    }

    if (_stricmp(req, "CONNECT") == 0) {
        g_app.autoDisconnectedOnBlur = FALSE;
        ConfigSaveAppConfig();
        DoConnect(FALSE);
        if (g_app.isConnected) {
            _snprintf(resp, cap - 1, "OK CONNECTED");
        } else {
            _snprintf(resp, cap - 1, "ERR Failed to connect");
        }
        return;
    }

    if (_stricmp(req, "DISCONNECT") == 0) {
        g_app.autoDisconnectedOnBlur = FALSE;
        DoDisconnect();
        _snprintf(resp, cap - 1, "OK DISCONNECTED");
        return;
    }

    if (_stricmp(req, "UPDATE") == 0) {
        ConfigSaveAppConfig();
        if (g_app.isConnected) {
            DoDisconnect();
            DoConnect(FALSE);
            _snprintf(resp, cap - 1, g_app.isConnected ? "OK UPDATED" : "ERR Reconnect failed");
        } else {
            _snprintf(resp, cap - 1, "OK SAVED");
        }
        return;
    }

    if (_strnicmp(req, "SET_RTS ", 8) == 0) {
        const char* arg = req + 8;
        BOOL pressedLow = (_stricmp(arg, "LOW") == 0 || _stricmp(arg, "0") == 0);
        SerialSetRts(pressedLow);
        InvalidateRect(g_app.hBtnRts, NULL, FALSE);
        _snprintf(resp, cap - 1, "OK RTS=%s", pressedLow ? "LOW" : "HIGH");
        return;
    }

    if (_strnicmp(req, "SET_DTR ", 8) == 0) {
        const char* arg = req + 8;
        BOOL pressedLow = (_stricmp(arg, "LOW") == 0 || _stricmp(arg, "0") == 0);
        SerialSetDtr(pressedLow);
        InvalidateRect(g_app.hBtnDtr, NULL, FALSE);
        _snprintf(resp, cap - 1, "OK DTR=%s", pressedLow ? "LOW" : "HIGH");
        return;
    }

    if (_stricmp(req, "GET_CTS") == 0) {
        BOOL cts = FALSE, dsr = FALSE;
        SerialPollModemStatus(&cts, &dsr);
        g_app.ctsActive = cts;
        _snprintf(resp, cap - 1, "OK CTS=%s", cts ? "LOW" : "HIGH");
        return;
    }

    if (_stricmp(req, "GET_DSR") == 0) {
        BOOL cts = FALSE, dsr = FALSE;
        SerialPollModemStatus(&cts, &dsr);
        g_app.dsrActive = dsr;
        _snprintf(resp, cap - 1, "OK DSR=%s", dsr ? "LOW" : "HIGH");
        return;
    }

    if (_strnicmp(req, "SEND_TEXT ", 10) == 0) {
        if (!g_app.isConnected) { _snprintf(resp, cap - 1, "ERR Not connected"); return; }
        const char* txt = req + 10;
        size_t len = strlen(txt);
        if (len > 0) {
            SerialWriteBytes(txt, len);
            TerminalAppendBytes(g_app.hRichSend, &g_app.sendHistory, txt, len);
        }
        int endMode = static_cast<int>(SendMessageW(g_app.hComboEndLine, CB_GETCURSEL, 0, 0));
        const char* seq = "\r\n"; size_t seqLen = 2;
        switch (endMode) {
            case ENDLINE_CR: seq = "\r"; seqLen = 1; break;
            case ENDLINE_LF: seq = "\n"; seqLen = 1; break;
            case ENDLINE_CRLF: seq = "\r\n"; seqLen = 2; break;
            case ENDLINE_LFCR: seq = "\n\r"; seqLen = 2; break;
        }
        SerialWriteBytes(seq, seqLen);
        TerminalAppendBytes(g_app.hRichSend, &g_app.sendHistory, seq, seqLen);
        UpdateStatusBar();
        _snprintf(resp, cap - 1, "OK SENT=%u", static_cast<unsigned>(len + seqLen));
        return;
    }

    if (_strnicmp(req, "SEND_RAW ", 9) == 0) {
        if (!g_app.isConnected) { _snprintf(resp, cap - 1, "ERR Not connected"); return; }
        const char* s = req + 9;
        size_t slen = strlen(s);
        char* raw = static_cast<char*>(malloc(slen + 1));
        if (!raw) { _snprintf(resp, cap - 1, "ERR OOM"); return; }
        size_t rlen = 0;
        for (size_t i = 0; i < slen; ++i) {
            if (s[i] == '\\' && i + 1 < slen) {
                char n = s[i + 1];
                if (n == 'r') { raw[rlen++] = '\r'; i++; continue; }
                if (n == 'n') { raw[rlen++] = '\n'; i++; continue; }
                if (n == 't') { raw[rlen++] = '\t'; i++; continue; }
                if (n == '\\') { raw[rlen++] = '\\'; i++; continue; }
                if ((n == 'x' || n == 'X') && i + 3 < slen) {
                    int hi = HexDigit(s[i + 2]), lo = HexDigit(s[i + 3]);
                    if (hi >= 0 && lo >= 0) {
                        raw[rlen++] = static_cast<char>((hi << 4) | lo);
                        i += 3;
                        continue;
                    }
                }
            }
            raw[rlen++] = s[i];
        }
        if (rlen > 0) {
            SerialWriteBytes(raw, rlen);
            TerminalAppendBytes(g_app.hRichSend, &g_app.sendHistory, raw, rlen);
            UpdateStatusBar();
        }
        free(raw);
        _snprintf(resp, cap - 1, "OK SENT=%u", static_cast<unsigned>(rlen));
        return;
    }

    if (_strnicmp(req, "QUICK_BUTTON ", 13) == 0) {
        if (!g_app.isConnected) { _snprintf(resp, cap - 1, "ERR Not connected"); return; }
        int idx = atoi(req + 13) - 1;
        if (idx < 0 || idx >= NUM_QUICK_BUTTONS) { _snprintf(resp, cap - 1, "ERR Invalid button 1..10"); return; }
        SendMessageW(g_app.hMain, WM_COMMAND, MAKEWPARAM(IDC_BTN_QUICK_BASE + idx, BN_CLICKED), 0);
        _snprintf(resp, cap - 1, "OK QUICK_BUTTON=%d", idx + 1);
        return;
    }

    if (_strnicmp(req, "SET_FILE ", 9) == 0) {
        wchar_t wpath[MAX_PATH];
        MultiByteToWideChar(CP_ACP, 0, req + 9, -1, wpath, MAX_PATH);
        wcsncpy(g_app.selectedFile, wpath, MAX_PATH - 1);
        g_app.selectedFile[MAX_PATH - 1] = L'\0';
        SetWindowTextW(g_app.hEditFilePath, g_app.selectedFile);
        _snprintf(resp, cap - 1, "OK FILE=%s", req + 9);
        return;
    }

    if (_strnicmp(req, "SET_CHAR_DELAY ", 15) == 0) {
        wchar_t wbuf[32];
        MultiByteToWideChar(CP_ACP, 0, req + 15, -1, wbuf, 32);
        SetWindowTextW(g_app.hEditCharDelay, wbuf);
        _snprintf(resp, cap - 1, "OK CHAR_DELAY=%s", req + 15);
        return;
    }

    if (_strnicmp(req, "SET_LINE_DELAY ", 15) == 0) {
        wchar_t wbuf[32];
        MultiByteToWideChar(CP_ACP, 0, req + 15, -1, wbuf, 32);
        SetWindowTextW(g_app.hEditLineDelay, wbuf);
        _snprintf(resp, cap - 1, "OK LINE_DELAY=%s", req + 15);
        return;
    }

    if (_strnicmp(req, "SET_ENDLINE ", 12) == 0) {
        if (SelectComboByTextA(g_app.hComboEndLine, req + 12) >= 0) {
            _snprintf(resp, cap - 1, "OK ENDLINE=%s", req + 12);
        } else {
            _snprintf(resp, cap - 1, "ERR Invalid EndLine: %s", req + 12);
        }
        return;
    }

    if (_strnicmp(req, "SET_OKAY ", 9) == 0) {
        int en = atoi(req + 9);
        SendMessageW(g_app.hChkOkay, BM_SETCHECK, en ? BST_CHECKED : BST_UNCHECKED, 0);
        const char* sp = strchr(req + 9, ' ');
        if (sp && sp[1] != '\0') {
            wchar_t wcode[128];
            MultiByteToWideChar(CP_ACP, 0, sp + 1, -1, wcode, 128);
            SetWindowTextW(g_app.hEditOkay, wcode);
        }
        _snprintf(resp, cap - 1, "OK OKAY=%d", en ? 1 : 0);
        return;
    }

    if (_strnicmp(req, "SET_ERROR ", 10) == 0) {
        int en = atoi(req + 10);
        SendMessageW(g_app.hChkError, BM_SETCHECK, en ? BST_CHECKED : BST_UNCHECKED, 0);
        const char* sp = strchr(req + 10, ' ');
        if (sp && sp[1] != '\0') {
            wchar_t wcode[128];
            MultiByteToWideChar(CP_ACP, 0, sp + 1, -1, wcode, 128);
            SetWindowTextW(g_app.hEditError, wcode);
        }
        _snprintf(resp, cap - 1, "OK ERROR=%d", en ? 1 : 0);
        return;
    }

    if (_strnicmp(req, "SET_VERIFY_LINE ", 16) == 0) {
        int en = atoi(req + 16);
        SendMessageW(g_app.hChkVerifyLine, BM_SETCHECK, en ? BST_CHECKED : BST_UNCHECKED, 0);
        _snprintf(resp, cap - 1, "OK VERIFY_LINE=%d", en ? 1 : 0);
        return;
    }

    if (_stricmp(req, "SEND_FILE") == 0) {
        if (!g_app.isConnected) { _snprintf(resp, cap - 1, "ERR Not connected"); return; }
        if (g_app.fileSending) { _snprintf(resp, cap - 1, "ERR Already sending"); return; }
        HandleSendFile(g_app.hMain);
        _snprintf(resp, cap - 1, g_app.fileSending ? "OK SENDING" : "ERR Failed to start send");
        return;
    }

    if (_stricmp(req, "STOP_FILE") == 0) {
        SerialStopFileSend();
        SetWindowTextW(g_app.hBtnSendFile, L"Send File");
        InvalidateRect(g_app.hStatus, NULL, FALSE);
        _snprintf(resp, cap - 1, "OK STOPPED");
        return;
    }

    if (_stricmp(req, "FILE_STATUS") == 0) {
        LONG total = g_app.fileTotalBytes > 0 ? g_app.fileTotalBytes : 1;
        LONG sent  = g_app.fileSentBytes > total ? total : g_app.fileSentBytes;
        DWORD pct  = static_cast<DWORD>((sent * 100) / total);
        DWORD rem  = 100 - pct;
        DWORD etaSec = 0;
        if (g_app.fileSending && sent > 0) {
            DWORD elapsedMs = GetTickCount() - g_app.fileStartTick;
            DWORD elSec = elapsedMs / 1000;
            if (elSec > 0) etaSec = (elSec * static_cast<DWORD>(total - sent)) / static_cast<DWORD>(sent);
            else etaSec = ((elapsedMs * static_cast<DWORD>(total - sent)) / static_cast<DWORD>(sent)) / 1000;
        }
        char aerr[256] = "NONE";
        if (g_app.lastFileError[0] != L'\0') {
            WideCharToMultiByte(CP_ACP, 0, g_app.lastFileError, -1, aerr, 256, NULL, NULL);
        }
        _snprintf(resp, cap - 1, "OK SENDING=%ld PCT=%lu REM=%lu ETA=%lu ERROR=%s",
                  g_app.fileSending, pct, rem, etaSec, aerr);
        return;
    }

    if (_stricmp(req, "CLEAR_SEND") == 0) {
        TerminalClearPane(g_app.hRichSend, &g_app.sendHistory);
        InterlockedExchange(&g_app.charsSent, 0);
        UpdateCharCountLabels();
        _snprintf(resp, cap - 1, "OK CLEARED_SEND");
        return;
    }

    if (_stricmp(req, "CLEAR_RECV") == 0) {
        TerminalClearPane(g_app.hRichRecv, &g_app.recvHistory);
        InterlockedExchange(&g_app.charsRecv, 0);
        UpdateCharCountLabels();
        _snprintf(resp, cap - 1, "OK CLEARED_RECV");
        return;
    }

    if (_stricmp(req, "CLEAR_ALL") == 0) {
        TerminalClearPane(g_app.hRichSend, &g_app.sendHistory);
        TerminalClearPane(g_app.hRichRecv, &g_app.recvHistory);
        InterlockedExchange(&g_app.charsSent, 0);
        InterlockedExchange(&g_app.charsRecv, 0);
        UpdateCharCountLabels();
        _snprintf(resp, cap - 1, "OK CLEARED_ALL");
        return;
    }

    if (_strnicmp(req, "SAVE_SEND ", 10) == 0) {
        wchar_t wpath[MAX_PATH];
        MultiByteToWideChar(CP_ACP, 0, req + 10, -1, wpath, MAX_PATH);
        BOOL ok = HistorySaveToFile(&g_app.sendHistory, wpath);
        _snprintf(resp, cap - 1, ok ? "OK SAVED_SEND" : "ERR Failed to save");
        return;
    }

    if (_strnicmp(req, "SAVE_RECV ", 10) == 0) {
        wchar_t wpath[MAX_PATH];
        MultiByteToWideChar(CP_ACP, 0, req + 10, -1, wpath, MAX_PATH);
        BOOL ok = HistorySaveToFile(&g_app.recvHistory, wpath);
        _snprintf(resp, cap - 1, ok ? "OK SAVED_RECV" : "ERR Failed to save");
        return;
    }

    if (_stricmp(req, "GET_SEND_BUF") == 0) {
        EscapeBufferForIpc(&g_app.sendHistory, resp, cap);
        return;
    }

    if (_stricmp(req, "GET_RECV_BUF") == 0) {
        EscapeBufferForIpc(&g_app.recvHistory, resp, cap);
        return;
    }

    _snprintf(resp, cap - 1, "ERR Unknown command: %s", req);
}

// ---------------------------------------------------------------------------
// Entry Point (XP SP3 to Win 11, Pentium 1 -nostdlib)
// ---------------------------------------------------------------------------
extern "C" void WINAPI wWinMainCRTStartup(void) {
    INITCOMMONCONTROLSEX icc;
    icc.dwSize = sizeof(icc);
    icc.dwICC = ICC_STANDARD_CLASSES | ICC_WIN95_CLASSES | ICC_BAR_CLASSES;
    InitCommonControlsEx(&icc);

    if (!TerminalInitRichEditLib()) {
        MessageBoxW(NULL, L"Failed to load RichEdit library (msftedit.dll / riched20.dll).",
                    L"Startup Error", MB_OK | MB_ICONERROR);
        ExitProcess(1);
    }

    HINSTANCE hInstance = GetModuleHandleW(NULL);

    WNDCLASSEXW wc;
    ZeroMemory(&wc, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInstance;
    wc.hIcon = LoadIconW(hInstance, MAKEINTRESOURCEW(1));
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
    wc.lpszClassName = L"AgenticTerminalXP11Class";
    wc.hIconSm = static_cast<HICON>(LoadImageW(hInstance, MAKEINTRESOURCEW(1), IMAGE_ICON, 16, 16, 0));

    if (!RegisterClassExW(&wc)) {
        ExitProcess(1);
    }

    DWORD style = WS_OVERLAPPEDWINDOW;
    RECT rc = { 0, 0, 1180, 660 };
    AdjustWindowRectEx(&rc, style, FALSE, 0);

    HWND hwnd = CreateWindowExW(
        0,
        L"AgenticTerminalXP11Class",
        L"AgenticTerminal",
        style,
        CW_USEDEFAULT, CW_USEDEFAULT,
        rc.right - rc.left, rc.bottom - rc.top,
        NULL, NULL, hInstance, NULL
    );

    if (!hwnd) {
        ExitProcess(1);
    }

    ShowWindow(hwnd, SW_SHOWDEFAULT);
    UpdateWindow(hwnd);

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        if (IsDialogMessageW(hwnd, &msg)) {
            continue;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    ExitProcess(static_cast<UINT>(msg.wParam));
}
