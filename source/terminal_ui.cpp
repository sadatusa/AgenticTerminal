#include "terminal_ui.h"
#include "serial.h"

static COLORREF kTermBgColor   = RGB(20, 24, 30);
static COLORREF kTermTextColor = RGB(220, 225, 230);

BOOL TerminalInitRichEditLib(void) {
    // Try RichEdit 4.1 (msftedit.dll, XP SP1+) first, fallback to RichEdit 2.0 (riched20.dll, XP+)
    g_app.hRichEditDll = LoadLibraryW(L"msftedit.dll");
    if (g_app.hRichEditDll) {
        g_app.richEditClass = L"RICHEDIT50W";
        return TRUE;
    }
    g_app.hRichEditDll = LoadLibraryW(L"riched20.dll");
    if (g_app.hRichEditDll) {
        g_app.richEditClass = L"RichEdit20W";
        return TRUE;
    }
    return FALSE;
}

void TerminalConfigureRichEdit(HWND hRich, BOOL readOnly) {
    if (!hRich) return;

    SendMessageW(hRich, EM_SETBKGNDCOLOR, 0, static_cast<LPARAM>(kTermBgColor));
    SendMessageW(hRich, EM_EXLIMITTEXT, 0, static_cast<LPARAM>(262144));
    if (readOnly) {
        SendMessageW(hRich, EM_SETREADONLY, TRUE, 0);
    }

    CHARFORMAT2W cf;
    ZeroMemory(&cf, sizeof(cf));
    cf.cbSize = sizeof(cf);
    cf.dwMask = CFM_FACE | CFM_SIZE | CFM_COLOR | CFM_CHARSET;
    cf.crTextColor = kTermTextColor;
    cf.yHeight = 190; // 9.5 pt
    cf.bCharSet = DEFAULT_CHARSET;
    wcsncpy(cf.szFaceName, L"Courier New", LF_FACESIZE - 1);

    SendMessageW(hRich, EM_SETCHARFORMAT, SCF_ALL, reinterpret_cast<LPARAM>(&cf));
}

static void SetRangeColor(HWND hRich, LONG start, LONG end, COLORREF color) {
    CHARRANGE cr;
    cr.cpMin = start;
    cr.cpMax = end;
    SendMessageW(hRich, EM_EXSETSEL, 0, reinterpret_cast<LPARAM>(&cr));

    CHARFORMAT2W cf;
    ZeroMemory(&cf, sizeof(cf));
    cf.cbSize = sizeof(cf);
    cf.dwMask = CFM_COLOR;
    cf.crTextColor = color;
    SendMessageW(hRich, EM_SETCHARFORMAT, SCF_SELECTION, reinterpret_cast<LPARAM>(&cf));
}

static BOOL IsWordCharW(wchar_t c) {
    return (c >= L'a' && c <= L'z') ||
           (c >= L'A' && c <= L'Z') ||
           (c >= L'0' && c <= L'9') ||
           (c == L'_') || (c == L'-');
}

static COLORREF MakeLightShade(COLORREF c) {
    int r = GetRValue(c);
    int g = GetGValue(c);
    int b = GetBValue(c);
    r = r + ((255 - r) * 35) / 100;
    g = g + ((255 - g) * 35) / 100;
    b = b + ((255 - b) * 35) / 100;
    return RGB(r, g, b);
}

static COLORREF MakeDarkShade(COLORREF c) {
    int r = (GetRValue(c) * 58) / 100;
    int g = (GetGValue(c) * 58) / 100;
    int b = (GetBValue(c) * 58) / 100;
    return RGB(r, g, b);
}

static void ColorizeRange(HWND hRich, LONG rangeStart, LONG rangeEnd) {
    if (rangeEnd <= rangeStart) return;

    LONG lineStartIdx = static_cast<LONG>(SendMessageW(hRich, EM_LINEFROMCHAR, static_cast<WPARAM>(rangeStart), 0));
    LONG scanStart = static_cast<LONG>(SendMessageW(hRich, EM_LINEINDEX, static_cast<WPARAM>(lineStartIdx), 0));
    if (scanStart < 0) scanStart = rangeStart;

    LONG scanLen = rangeEnd - scanStart;
    if (scanLen <= 0) return;
    if (scanLen > 4096) {
        scanStart = rangeEnd - 4096;
        scanLen = 4096;
    }

    wchar_t* buf = static_cast<wchar_t*>(malloc(static_cast<size_t>(scanLen + 1) * sizeof(wchar_t)));
    if (!buf) return;

    TEXTRANGEW tr;
    tr.chrg.cpMin = scanStart;
    tr.chrg.cpMax = scanStart + scanLen;
    tr.lpstrText = buf;
    LRESULT got = SendMessageW(hRich, EM_GETTEXTRANGE, 0, reinterpret_cast<LPARAM>(&tr));
    if (got <= 0) {
        free(buf);
        return;
    }
    buf[got] = L'\0';

    // 1. Reset only the newly appended range to default color (preserve earlier hex shades on the same line)
    SetRangeColor(hRich, rangeStart, rangeEnd, kTermTextColor);

    // 2. Colorize keywords from Syntxcolor.ini
    for (size_t r = 0; r < g_app.syntax.count; ++r) {
        const SyntaxRule* rule = &g_app.syntax.rules[r];
        size_t kwLen = wcslen(rule->keyword);
        if (kwLen == 0) continue;

        for (LONG i = 0; i <= static_cast<LONG>(got) - static_cast<LONG>(kwLen); ++i) {
            if (_wcsnicmp(&buf[i], rule->keyword, kwLen) == 0) {
                BOOL leftOk  = (i == 0) || !IsWordCharW(buf[i - 1]);
                BOOL rightOk = (i + static_cast<LONG>(kwLen) >= static_cast<LONG>(got)) ||
                               !IsWordCharW(buf[i + kwLen]);
                if (leftOk && rightOk) {
                    SetRangeColor(hRich, scanStart + i, scanStart + i + static_cast<LONG>(kwLen), rule->color);
                }
            }
        }
    }

    // 3. Colorize quoted strings "..." if enabled
    if (g_app.syntax.hasStringRule) {
        LONG i = 0;
        while (i < static_cast<LONG>(got)) {
            if (buf[i] == L'"') {
                LONG endQ = i + 1;
                while (endQ < static_cast<LONG>(got) && buf[endQ] != L'"' && buf[endQ] != L'\r' && buf[endQ] != L'\n') {
                    endQ++;
                }
                if (endQ < static_cast<LONG>(got) && buf[endQ] == L'"') {
                    SetRangeColor(hRich, scanStart + i, scanStart + endQ + 1, g_app.syntax.stringColor);
                    i = endQ + 1;
                    continue;
                }
            }
            i++;
        }
    }

    free(buf);
}

struct HexSpan {
    LONG offset;
    BOOL isDark;
};

void TerminalAppendBytes(HWND hRich, ByteHistory* hist, const char* bytes, size_t len) {
    if (!bytes || len == 0) return;

    if (hist) {
        HistoryAppend(hist, bytes, len);
    }
    if (!hRich) return;

    static BOOL s_sendHexDark = FALSE;
    static BOOL s_recvHexDark = FALSE;
    BOOL* pToggle = (hRich == g_app.hRichSend) ? &s_sendHexDark : &s_recvHexDark;

    // Worst case: every byte becomes "HH\r\n" (4 wchars)
    size_t maxWChars = len * 4 + 4;
    wchar_t* wbuf = static_cast<wchar_t*>(malloc(maxWChars * sizeof(wchar_t)));
    HexSpan* hexSpans = static_cast<HexSpan*>(malloc(len * sizeof(HexSpan)));
    if (!wbuf || !hexSpans) {
        if (wbuf) free(wbuf);
        if (hexSpans) free(hexSpans);
        return;
    }

    size_t wlen = 0;
    size_t hexCount = 0;
    for (size_t i = 0; i < len; ++i) {
        unsigned char c = static_cast<unsigned char>(bytes[i]);
        if (c >= 0x20 && c <= 0x7E) {
            wbuf[wlen++] = static_cast<wchar_t>(c);
        } else {
            // All non-printable ASCII (including CR, LF, TAB, etc.) as 2-digit HEX
            static const wchar_t hexDigits[] = L"0123456789ABCDEF";
            hexSpans[hexCount].offset = static_cast<LONG>(wlen);
            hexSpans[hexCount].isDark = *pToggle;
            hexCount++;
            *pToggle = !(*pToggle);

            wbuf[wlen++] = hexDigits[(c >> 4) & 0xF];
            wbuf[wlen++] = hexDigits[c & 0xF];

            // Break line only after LF (0x0A) so 0D then 0A stays on the same line
            if (c == '\n') {
                wbuf[wlen++] = L'\r';
                wbuf[wlen++] = L'\n';
            }
        }
    }
    wbuf[wlen] = L'\0';

    // Prevent flicker during append & colorize
    SendMessageW(hRich, WM_SETREDRAW, FALSE, 0);

    GETTEXTLENGTHEX gtl;
    gtl.flags = GTL_DEFAULT;
    gtl.codepage = 1200;
    LONG curLen = static_cast<LONG>(SendMessageW(hRich, EM_GETTEXTLENGTHEX, reinterpret_cast<WPARAM>(&gtl), 0));

    // Trim top if display gets very large, keeping plenty of history (> 1024 chars)
    if (curLen > 65536) {
        CHARRANGE trimCr = { 0, 16384 };
        SendMessageW(hRich, EM_EXSETSEL, 0, reinterpret_cast<LPARAM>(&trimCr));
        SendMessageW(hRich, EM_REPLACESEL, FALSE, reinterpret_cast<LPARAM>(L""));
        curLen = static_cast<LONG>(SendMessageW(hRich, EM_GETTEXTLENGTHEX, reinterpret_cast<WPARAM>(&gtl), 0));
    }

    CHARRANGE endCr = { curLen, curLen };
    SendMessageW(hRich, EM_EXSETSEL, 0, reinterpret_cast<LPARAM>(&endCr));
    SendMessageW(hRich, EM_REPLACESEL, FALSE, reinterpret_cast<LPARAM>(wbuf));

    LONG newLen = static_cast<LONG>(SendMessageW(hRich, EM_GETTEXTLENGTHEX, reinterpret_cast<WPARAM>(&gtl), 0));
    ColorizeRange(hRich, curLen, newLen);

    // Apply alternating Light / Dark shades to each 2-digit HEX value
    COLORREF lightCol = MakeLightShade(g_app.syntax.nonPrintableColor);
    COLORREF darkCol  = MakeDarkShade(g_app.syntax.nonPrintableColor);
    for (size_t k = 0; k < hexCount; ++k) {
        LONG s = curLen + hexSpans[k].offset;
        SetRangeColor(hRich, s, s + 2, hexSpans[k].isDark ? darkCol : lightCol);
    }

    CHARRANGE caretCr = { newLen, newLen };
    SendMessageW(hRich, EM_EXSETSEL, 0, reinterpret_cast<LPARAM>(&caretCr));
    SendMessageW(hRich, WM_SETREDRAW, TRUE, 0);
    SendMessageW(hRich, WM_VSCROLL, SB_BOTTOM, 0);
    SendMessageW(hRich, EM_SCROLLCARET, 0, 0);
    InvalidateRect(hRich, NULL, FALSE);

    free(hexSpans);
    free(wbuf);
}

void TerminalClearPane(HWND hRich, ByteHistory* hist) {
    if (hist) {
        HistoryClear(hist);
    }
    if (hRich) {
        SetWindowTextW(hRich, L"");
        TerminalConfigureRichEdit(hRich, hRich == g_app.hRichRecv);
    }
}

void TerminalSavePane(HWND hwndOwner, const ByteHistory* hist, const wchar_t* defaultName) {
    wchar_t filePath[MAX_PATH] = L"";
    if (defaultName) {
        wcsncpy(filePath, defaultName, MAX_PATH - 1);
    }

    OPENFILENAMEW ofn;
    ZeroMemory(&ofn, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwndOwner;
    ofn.lpstrFilter = L"Text Files (*.txt)\0*.txt\0Log Files (*.log)\0*.log\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile = filePath;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrDefExt = L"txt";
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;

    if (GetSaveFileNameW(&ofn)) {
        if (!HistorySaveToFile(hist, filePath)) {
            MessageBoxW(hwndOwner, L"Failed to save buffer to file.", L"Save Error", MB_OK | MB_ICONERROR);
        }
    }
}

LRESULT CALLBACK SendEditSubclassProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_RBUTTONUP) {
        CHARRANGE cr = { 0, 0 };
        SendMessageW(hwnd, EM_EXGETSEL, 0, reinterpret_cast<LPARAM>(&cr));
        if (cr.cpMax > cr.cpMin) {
            SendMessageW(hwnd, WM_COPY, 0, 0);
        }
        return 0;
    }

    if (msg == WM_CHAR) {
        wchar_t wch = static_cast<wchar_t>(wParam);

        // Allow Ctrl+C to copy if text is currently selected
        if (wch == 0x03) {
            CHARRANGE cr = { 0, 0 };
            SendMessageW(hwnd, EM_EXGETSEL, 0, reinterpret_cast<LPARAM>(&cr));
            if (cr.cpMax > cr.cpMin) {
                return CallWindowProcW(g_app.origSendProc, hwnd, msg, wParam, lParam);
            }
        }

        if (wch == L'\r') {
            int endMode = static_cast<int>(SendMessageW(g_app.hComboEndLine, CB_GETCURSEL, 0, 0));
            const char* seq = "\r\n";
            size_t seqLen = 2;
            switch (endMode) {
                case ENDLINE_CR:   seq = "\r";   seqLen = 1; break;
                case ENDLINE_LF:   seq = "\n";   seqLen = 1; break;
                case ENDLINE_CRLF: seq = "\r\n"; seqLen = 2; break;
                case ENDLINE_LFCR: seq = "\n\r"; seqLen = 2; break;
            }
            if (g_app.isConnected) {
                SerialWriteBytes(seq, seqLen);
            }
            TerminalAppendBytes(hwnd, &g_app.sendHistory, seq, seqLen);
            return 0;
        }

        char ch = static_cast<char>(wch & 0xFF);
        if (g_app.isConnected) {
            SerialWriteBytes(&ch, 1);
        }
        TerminalAppendBytes(hwnd, &g_app.sendHistory, &ch, 1);
        return 0;
    }

    if (msg == WM_PASTE) {
        if (OpenClipboard(hwnd)) {
            HANDLE hData = GetClipboardData(CF_UNICODETEXT);
            if (hData) {
                const wchar_t* wtxt = static_cast<const wchar_t*>(GlobalLock(hData));
                if (wtxt) {
                    int n = WideCharToMultiByte(CP_ACP, 0, wtxt, -1, NULL, 0, NULL, NULL);
                    if (n > 1) {
                        char* abuf = static_cast<char*>(malloc(static_cast<size_t>(n)));
                        if (abuf) {
                            WideCharToMultiByte(CP_ACP, 0, wtxt, -1, abuf, n, NULL, NULL);
                            size_t slen = static_cast<size_t>(n - 1);
                            if (g_app.isConnected) {
                                SerialWriteBytes(abuf, slen);
                            }
                            TerminalAppendBytes(hwnd, &g_app.sendHistory, abuf, slen);
                            free(abuf);
                        }
                    }
                    GlobalUnlock(hData);
                }
            }
            CloseClipboard();
        }
        return 0;
    }

    return CallWindowProcW(g_app.origSendProc, hwnd, msg, wParam, lParam);
}

LRESULT CALLBACK RecvEditSubclassProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_RBUTTONUP) {
        CHARRANGE cr = { 0, 0 };
        SendMessageW(hwnd, EM_EXGETSEL, 0, reinterpret_cast<LPARAM>(&cr));
        if (cr.cpMax > cr.cpMin) {
            SendMessageW(hwnd, WM_COPY, 0, 0);
        }
        return 0;
    }
    return CallWindowProcW(g_app.origRecvProc, hwnd, msg, wParam, lParam);
}
