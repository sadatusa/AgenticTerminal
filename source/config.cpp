#include "config.h"

static void TrimWhitespaceA(char* s) {
    if (!s) return;
    size_t len = strlen(s);
    while (len > 0 && (s[len - 1] == '\r' || s[len - 1] == '\n' || s[len - 1] == ' ' || s[len - 1] == '\t')) {
        s[--len] = '\0';
    }
    size_t start = 0;
    while (s[start] == ' ' || s[start] == '\t') start++;
    if (start > 0) {
        memmove(s, s + start, len - start + 1);
    }
}

static char* ReadEntireFileA(const wchar_t* path, DWORD* outSize) {
    HANDLE hFile = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL,
                               OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hFile == INVALID_HANDLE_VALUE) return NULL;

    DWORD sz = GetFileSize(hFile, NULL);
    if (sz == INVALID_FILE_SIZE) {
        CloseHandle(hFile);
        return NULL;
    }

    char* buf = static_cast<char*>(malloc(sz + 1));
    if (!buf) {
        CloseHandle(hFile);
        return NULL;
    }

    DWORD readBytes = 0;
    if (sz > 0) {
        if (!ReadFile(hFile, buf, sz, &readBytes, NULL)) {
            free(buf);
            CloseHandle(hFile);
            return NULL;
        }
    }
    buf[readBytes] = '\0';
    CloseHandle(hFile);
    if (outSize) *outSize = readBytes;
    return buf;
}

static void WriteDefaultFileA(const wchar_t* path, const char* content) {
    HANDLE hFile = CreateFileW(path, GENERIC_WRITE, 0, NULL,
                               CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hFile != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        WriteFile(hFile, content, static_cast<DWORD>(strlen(content)), &written, NULL);
        CloseHandle(hFile);
    }
}

struct DynBuf {
    char*  data;
    size_t len;
    size_t cap;
};

static void DynAppend(DynBuf* b, const char* bytes, size_t n) {
    if (!b || n == 0) return;
    if (b->len + n + 1 > b->cap) {
        size_t newCap = b->cap == 0 ? 128 : b->cap * 2;
        while (newCap < b->len + n + 1) newCap *= 2;
        char* p = static_cast<char*>(realloc(b->data, newCap));
        if (!p) return;
        b->data = p;
        b->cap = newCap;
    }
    memcpy(b->data + b->len, bytes, n);
    b->len += n;
    b->data[b->len] = '\0';
}

static void DynAppendByte(DynBuf* b, char c) {
    DynAppend(b, &c, 1);
}

static int HexVal(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static BOOL TryMatchNamedAscii(const char* tok, size_t len, char* outByte) {
    struct NamedCode { const char* name; char val; };
    static const NamedCode kCodes[] = {
        { "NUL", 0x00 }, { "SOH", 0x01 }, { "STX", 0x02 }, { "ETX", 0x03 },
        { "EOT", 0x04 }, { "ENQ", 0x05 }, { "ACK", 0x06 }, { "BEL", 0x07 },
        { "BS",  0x08 }, { "TAB", 0x09 }, { "HT",  0x09 }, { "LF",  0x0A },
        { "VT",  0x0B }, { "FF",  0x0C }, { "CR",  0x0D }, { "SO",  0x0E },
        { "SI",  0x0F }, { "DLE", 0x10 }, { "DC1", 0x11 }, { "XON", 0x11 },
        { "DC2", 0x12 }, { "DC3", 0x13 }, { "XOFF",0x13 }, { "DC4", 0x14 },
        { "NAK", 0x15 }, { "SYN", 0x16 }, { "ETB", 0x17 }, { "CAN", 0x18 },
        { "EM",  0x19 }, { "SUB", 0x1A }, { "ESC", 0x1B }, { "FS",  0x1C },
        { "GS",  0x1D }, { "RS",  0x1E }, { "US",  0x1F }, { "DEL", 0x7F }
    };
    for (size_t i = 0; i < sizeof(kCodes) / sizeof(kCodes[0]); ++i) {
        if (strlen(kCodes[i].name) == len && _strnicmp(tok, kCodes[i].name, len) == 0) {
            *outByte = kCodes[i].val;
            return TRUE;
        }
    }
    if (len == 4 && (tok[0] == '0') && (tok[1] == 'x' || tok[1] == 'X')) {
        int hi = HexVal(tok[2]);
        int lo = HexVal(tok[3]);
        if (hi >= 0 && lo >= 0) {
            *outByte = static_cast<char>((hi << 4) | lo);
            return TRUE;
        }
    }
    return FALSE;
}

// Parses a command line into raw bytes.
// Supports Ctrl+A..Ctrl+Z, <ESC>, <CR>, <LF>, <0x03>, \x03, \r, \n, \t.
// Pure control-key lines (like "Ctrl+C" or "<ESC>") do NOT auto-append \r\n.
static void ParseCommandLine(const char* line, DynBuf* out) {
    size_t len = strlen(line);
    if (len == 0) return;

    // Check if the entire line is a single "Ctrl+X"
    if (len == 6 && _strnicmp(line, "Ctrl+", 5) == 0) {
        char ch = line[5];
        if (ch >= 'a' && ch <= 'z') ch = ch - 'a' + 'A';
        if (ch >= '@' && ch <= '_') {
            DynAppendByte(out, static_cast<char>(ch - '@'));
            return;
        }
    }

    // Check if entire line is a single <TOKEN>
    if (line[0] == '<' && line[len - 1] == '>' && len >= 3) {
        char b = 0;
        if (TryMatchNamedAscii(line + 1, len - 2, &b)) {
            DynAppendByte(out, b);
            return;
        }
    }

    BOOL hadExplicitEol = FALSE;
    for (size_t i = 0; i < len; ) {
        if (_strnicmp(line + i, "Ctrl+", 5) == 0 && i + 5 < len) {
            char ch = line[i + 5];
            if (ch >= 'a' && ch <= 'z') ch = ch - 'a' + 'A';
            if (ch >= '@' && ch <= '_') {
                DynAppendByte(out, static_cast<char>(ch - '@'));
                i += 6;
                continue;
            }
        }

        if (line[i] == '<') {
            const char* close = strchr(line + i + 1, '>');
            if (close) {
                size_t tokLen = static_cast<size_t>(close - (line + i + 1));
                char b = 0;
                if (TryMatchNamedAscii(line + i + 1, tokLen, &b)) {
                    DynAppendByte(out, b);
                    if (b == '\r' || b == '\n') hadExplicitEol = TRUE;
                    i += tokLen + 2;
                    continue;
                }
            }
        }

        if (line[i] == '\\' && i + 1 < len) {
            char next = line[i + 1];
            if (next == 'r') { DynAppendByte(out, '\r'); hadExplicitEol = TRUE; i += 2; continue; }
            if (next == 'n') { DynAppendByte(out, '\n'); hadExplicitEol = TRUE; i += 2; continue; }
            if (next == 't') { DynAppendByte(out, '\t'); i += 2; continue; }
            if ((next == 'x' || next == 'X') && i + 3 < len) {
                int hi = HexVal(line[i + 2]);
                int lo = HexVal(line[i + 3]);
                if (hi >= 0 && lo >= 0) {
                    DynAppendByte(out, static_cast<char>((hi << 4) | lo));
                    i += 4;
                    continue;
                }
            }
        }

        DynAppendByte(out, line[i]);
        i++;
    }

    if (!hadExplicitEol) {
        DynAppend(out, "\r\n", 2);
    }
}

void ConfigFreeQuickButtons(void) {
    for (int i = 0; i < NUM_QUICK_BUTTONS; ++i) {
        if (g_app.quickDefs[i].rawPayload) {
            free(g_app.quickDefs[i].rawPayload);
            g_app.quickDefs[i].rawPayload = NULL;
        }
        g_app.quickDefs[i].rawLen = 0;
        g_app.quickDefs[i].defined = FALSE;
        g_app.quickDefs[i].label[0] = L'\0';
    }
}

void ConfigLoadQuickButtons(void) {
    ConfigFreeQuickButtons();

    wchar_t iniPath[MAX_PATH];
    GetAppDirPath(L"quickbuttons.ini", iniPath, MAX_PATH);

    static const char* kDefaultQuickIni =
        "Button1: Initialize\r\n"
        "Device-Initialize\r\n"
        "\r\n"
        "Button2: Restart\r\n"
        "Device-Restart\r\n"
        "\r\n"
        "Button3: Clear\r\n"
        "Device-Clear\r\n"
        "\r\n"
        "Button4: RESET\r\n"
        "Device-Clear\r\n"
        "Device-Restart\r\n"
        "Device-Initialize\r\n"
        "\r\n"
        "Button5: Ctrl+C\r\n"
        "Ctrl+C\r\n"
        "\r\n"
        "Button6: Ctrl+Z\r\n"
        "Ctrl+Z\r\n"
        "\r\n"
        "Button7: ESC\r\n"
        "<ESC>\r\n"
        "\r\n"
        "Button8: ACK\r\n"
        "<ACK>\r\n"
        "\r\n"
        "Button9: Ping\r\n"
        "AT\r\n"
        "\r\n"
        "Button10: Status\r\n"
        "STATUS?\r\n";

    WriteDefaultFileA(iniPath, kDefaultQuickIni);

    DWORD sz = 0;
    char* content = ReadEntireFileA(iniPath, &sz);
    if (!content) return;

    int curBtn = -1;
    DynBuf payloads[NUM_QUICK_BUTTONS];
    ZeroMemory(payloads, sizeof(payloads));

    char* cursor = content;
    while (cursor && *cursor) {
        char* nextLine = strpbrk(cursor, "\r\n");
        if (nextLine) {
            *nextLine = '\0';
            nextLine++;
            while (*nextLine == '\r' || *nextLine == '\n') nextLine++;
        }

        TrimWhitespaceA(cursor);
        if (cursor[0] != '\0' && cursor[0] != ';' && cursor[0] != '#') {
            if (_strnicmp(cursor, "Button", 6) == 0) {
                char* colon = strchr(cursor + 6, ':');
                if (colon) {
                    *colon = '\0';
                    int idx = atoi(cursor + 6) - 1;
                    if (idx >= 0 && idx < NUM_QUICK_BUTTONS) {
                        curBtn = idx;
                        char* lbl = colon + 1;
                        TrimWhitespaceA(lbl);
                        MultiByteToWideChar(CP_ACP, 0, lbl, -1, g_app.quickDefs[idx].label, 64);
                        g_app.quickDefs[idx].defined = TRUE;
                    } else {
                        curBtn = -1;
                    }
                    cursor = nextLine;
                    continue;
                }
            }

            if (curBtn >= 0 && curBtn < NUM_QUICK_BUTTONS) {
                ParseCommandLine(cursor, &payloads[curBtn]);
            }
        }
        cursor = nextLine;
    }

    for (int i = 0; i < NUM_QUICK_BUTTONS; ++i) {
        g_app.quickDefs[i].rawPayload = payloads[i].data;
        g_app.quickDefs[i].rawLen = payloads[i].len;
        if (!g_app.quickDefs[i].defined) {
            _snwprintf(g_app.quickDefs[i].label, 63, L"Button %d", i + 1);
            g_app.quickDefs[i].label[63] = L'\0';
        }
    }

    free(content);
}

static BOOL ParseColorTag(const char* line, COLORREF* outColor) {
    size_t len = strlen(line);
    if (len < 3 || line[0] != '<' || line[len - 1] != '>') return FALSE;

    char tag[32];
    size_t tlen = len - 2;
    if (tlen >= sizeof(tag)) return FALSE;
    memcpy(tag, line + 1, tlen);
    tag[tlen] = '\0';

    if (_stricmp(tag, "BLUE") == 0)    { *outColor = RGB(90, 175, 255); return TRUE; }
    if (_stricmp(tag, "RED") == 0)     { *outColor = RGB(255, 95, 95);  return TRUE; }
    if (_stricmp(tag, "YELLOW") == 0)  { *outColor = RGB(255, 225, 85); return TRUE; }
    if (_stricmp(tag, "GREEN") == 0)   { *outColor = RGB(95, 225, 130); return TRUE; }
    if (_stricmp(tag, "CYAN") == 0)    { *outColor = RGB(80, 230, 230); return TRUE; }
    if (_stricmp(tag, "MAGENTA") == 0) { *outColor = RGB(230, 120, 255);return TRUE; }
    if (_stricmp(tag, "ORANGE") == 0)  { *outColor = RGB(255, 165, 70); return TRUE; }
    if (_stricmp(tag, "WHITE") == 0)   { *outColor = RGB(245, 245, 245);return TRUE; }
    if (_stricmp(tag, "GRAY") == 0 || _stricmp(tag, "GREY") == 0) {
        *outColor = RGB(160, 165, 175);
        return TRUE;
    }

    if (tag[0] == '#' && tlen == 7) {
        unsigned long rgb = strtoul(tag + 1, NULL, 16);
        BYTE r = static_cast<BYTE>((rgb >> 16) & 0xFF);
        BYTE g = static_cast<BYTE>((rgb >> 8) & 0xFF);
        BYTE b = static_cast<BYTE>(rgb & 0xFF);
        *outColor = RGB(r, g, b);
        return TRUE;
    }

    return FALSE;
}

static void AddSyntaxRule(COLORREF color, const char* keyword) {
    if (g_app.syntax.count >= g_app.syntax.cap) {
        size_t newCap = g_app.syntax.cap == 0 ? 32 : g_app.syntax.cap * 2;
        SyntaxRule* p = static_cast<SyntaxRule*>(realloc(g_app.syntax.rules, newCap * sizeof(SyntaxRule)));
        if (!p) return;
        g_app.syntax.rules = p;
        g_app.syntax.cap = newCap;
    }

    SyntaxRule* r = &g_app.syntax.rules[g_app.syntax.count++];
    ZeroMemory(r, sizeof(*r));
    r->color = color;
    MultiByteToWideChar(CP_ACP, 0, keyword, -1, r->keyword, 64);
}

void ConfigFreeSyntaxColors(void) {
    if (g_app.syntax.rules) {
        free(g_app.syntax.rules);
        g_app.syntax.rules = NULL;
    }
    g_app.syntax.count = 0;
    g_app.syntax.cap = 0;
    g_app.syntax.nonPrintableColor = RGB(90, 175, 255); // Default BLUE
    g_app.syntax.stringColor = RGB(255, 225, 85);       // Default YELLOW
    g_app.syntax.hasStringRule = TRUE;
}

void ConfigLoadSyntaxColors(void) {
    ConfigFreeSyntaxColors();

    wchar_t iniPath[MAX_PATH];
    GetAppDirPath(L"syntaxcolor.ini", iniPath, MAX_PATH);

    static const char* kDefaultSyntaxIni =
        "<BLUE>\r\n"
        "All None Printable ASCII codes\r\n"
        "\r\n"
        "<RED>\r\n"
        "IF\r\n"
        "ELSE\r\n"
        "DIM\r\n"
        "GOTO\r\n"
        "FOR\r\n"
        "NEXT\r\n"
        "PRINT\r\n"
        "REM\r\n"
        "GOSUB\r\n"
        "HWI2C\r\n"
        "SWI2C\r\n"
        "RETURN\r\n"
        "DELAY\r\n"
        "\r\n"
        "<YELLOW>\r\n"
        "\"String\"\r\n";

    WriteDefaultFileA(iniPath, kDefaultSyntaxIni);

    DWORD sz = 0;
    char* content = ReadEntireFileA(iniPath, &sz);
    if (!content) return;

    COLORREF curColor = RGB(220, 225, 230);
    BOOL hasColor = FALSE;

    char* cursor = content;
    while (cursor && *cursor) {
        char* nextLine = strpbrk(cursor, "\r\n");
        if (nextLine) {
            *nextLine = '\0';
            nextLine++;
            while (*nextLine == '\r' || *nextLine == '\n') nextLine++;
        }

        TrimWhitespaceA(cursor);
        if (cursor[0] != '\0' && cursor[0] != ';') {
            COLORREF parsedColor = 0;
            if (ParseColorTag(cursor, &parsedColor)) {
                curColor = parsedColor;
                hasColor = TRUE;
            } else if (hasColor) {
                if (_stricmp(cursor, "All None Printable ASCII codes") == 0 ||
                    _stricmp(cursor, "All Non Printable ASCII codes") == 0) {
                    g_app.syntax.nonPrintableColor = curColor;
                } else if (_stricmp(cursor, "\"String\"") == 0) {
                    g_app.syntax.stringColor = curColor;
                    g_app.syntax.hasStringRule = TRUE;
                } else {
                    AddSyntaxRule(curColor, cursor);
                }
            }
        }
        cursor = nextLine;
    }

    free(content);
}

static void WriteIntIni(const wchar_t* sec, const wchar_t* key, int val, const wchar_t* path) {
    wchar_t buf[32];
    _snwprintf(buf, 31, L"%d", val);
    buf[31] = L'\0';
    WritePrivateProfileStringW(sec, key, buf, path);
}

void ConfigSaveAppConfig(void) {
    wchar_t iniPath[MAX_PATH];
    GetAppDirPath(L"config.ini", iniPath, MAX_PATH);

    wchar_t buf[MAX_PATH];
    LRESULT comSel = SendMessageW(g_app.hComboCom, CB_GETCURSEL, 0, 0);
    if (comSel != CB_ERR) {
        SendMessageW(g_app.hComboCom, CB_GETLBTEXT, static_cast<WPARAM>(comSel), reinterpret_cast<LPARAM>(buf));
        WritePrivateProfileStringW(L"Serial", L"Port", buf, iniPath);
    }

    WriteIntIni(L"Serial", L"BaudIndex", static_cast<int>(SendMessageW(g_app.hComboBaud, CB_GETCURSEL, 0, 0)), iniPath);
    WriteIntIni(L"Serial", L"ParityIndex", static_cast<int>(SendMessageW(g_app.hComboParity, CB_GETCURSEL, 0, 0)), iniPath);
    WriteIntIni(L"Serial", L"DataBitsIndex", static_cast<int>(SendMessageW(g_app.hComboDataBits, CB_GETCURSEL, 0, 0)), iniPath);
    WriteIntIni(L"Serial", L"StopBitsIndex", static_cast<int>(SendMessageW(g_app.hComboStopBits, CB_GETCURSEL, 0, 0)), iniPath);
    WriteIntIni(L"Serial", L"FlowIndex", static_cast<int>(SendMessageW(g_app.hComboFlow, CB_GETCURSEL, 0, 0)), iniPath);
    WriteIntIni(L"Serial", L"AutoConnect", (SendMessageW(g_app.hChkAutoConn, BM_GETCHECK, 0, 0) == BST_CHECKED) ? 1 : 0, iniPath);
    WriteIntIni(L"Serial", L"RTS", g_app.activeCfg.rtsState ? 1 : 0, iniPath);
    WriteIntIni(L"Serial", L"DTR", g_app.activeCfg.dtrState ? 1 : 0, iniPath);

    GetWindowTextW(g_app.hEditFilePath, buf, MAX_PATH);
    WritePrivateProfileStringW(L"FileSend", L"FilePath", buf, iniPath);

    GetWindowTextW(g_app.hEditCharDelay, buf, 32);
    WritePrivateProfileStringW(L"FileSend", L"CharDelayMs", buf, iniPath);

    GetWindowTextW(g_app.hEditLineDelay, buf, 32);
    WritePrivateProfileStringW(L"FileSend", L"LineDelayMs", buf, iniPath);

    WriteIntIni(L"FileSend", L"EndLineIndex", static_cast<int>(SendMessageW(g_app.hComboEndLine, CB_GETCURSEL, 0, 0)), iniPath);
    WriteIntIni(L"FileSend", L"CheckOkay", (SendMessageW(g_app.hChkOkay, BM_GETCHECK, 0, 0) == BST_CHECKED) ? 1 : 0, iniPath);
    GetWindowTextW(g_app.hEditOkay, buf, 128);
    WritePrivateProfileStringW(L"FileSend", L"OkayCode", buf, iniPath);

    WriteIntIni(L"FileSend", L"CheckError", (SendMessageW(g_app.hChkError, BM_GETCHECK, 0, 0) == BST_CHECKED) ? 1 : 0, iniPath);
    GetWindowTextW(g_app.hEditError, buf, 128);
    WritePrivateProfileStringW(L"FileSend", L"ErrorCode", buf, iniPath);

    WriteIntIni(L"FileSend", L"VerifyLine", (SendMessageW(g_app.hChkVerifyLine, BM_GETCHECK, 0, 0) == BST_CHECKED) ? 1 : 0, iniPath);
}

void ConfigLoadAppConfig(void) {
    wchar_t iniPath[MAX_PATH];
    GetAppDirPath(L"config.ini", iniPath, MAX_PATH);

    static const char* kDefaultConfigIni =
        "[Serial]\r\n"
        "Port=COM11\r\n"
        "BaudIndex=6\r\n"
        "ParityIndex=0\r\n"
        "DataBitsIndex=1\r\n"
        "StopBitsIndex=0\r\n"
        "FlowIndex=0\r\n"
        "AutoConnect=0\r\n"
        "RTS=0\r\n"
        "DTR=0\r\n"
        "[FileSend]\r\n"
        "CharDelayMs=5\r\n"
        "LineDelayMs=10\r\n"
        "EndLineIndex=2\r\n"
        "CheckOkay=0\r\n"
        "OkayCode=OK\r\n"
        "CheckError=0\r\n"
        "ErrorCode=ERROR\r\n"
        "VerifyLine=1\r\n";

    WriteDefaultFileA(iniPath, kDefaultConfigIni);

    if (GetFileAttributesW(iniPath) == INVALID_FILE_ATTRIBUTES) {
        return;
    }

    wchar_t port[32] = L"";
    GetPrivateProfileStringW(L"Serial", L"Port", L"", port, 32, iniPath);
    if (port[0] != L'\0') {
        LRESULT idx = SendMessageW(g_app.hComboCom, CB_FINDSTRINGEXACT, static_cast<WPARAM>(-1), reinterpret_cast<LPARAM>(port));
        if (idx != CB_ERR) {
            SendMessageW(g_app.hComboCom, CB_SETCURSEL, static_cast<WPARAM>(idx), 0);
        }
    }

    int baudIdx = GetPrivateProfileIntW(L"Serial", L"BaudIndex", 6, iniPath);
    SendMessageW(g_app.hComboBaud, CB_SETCURSEL, static_cast<WPARAM>(baudIdx), 0);

    int parIdx = GetPrivateProfileIntW(L"Serial", L"ParityIndex", 0, iniPath);
    SendMessageW(g_app.hComboParity, CB_SETCURSEL, static_cast<WPARAM>(parIdx), 0);

    int dbIdx = GetPrivateProfileIntW(L"Serial", L"DataBitsIndex", 1, iniPath);
    SendMessageW(g_app.hComboDataBits, CB_SETCURSEL, static_cast<WPARAM>(dbIdx), 0);

    int sbIdx = GetPrivateProfileIntW(L"Serial", L"StopBitsIndex", 0, iniPath);
    SendMessageW(g_app.hComboStopBits, CB_SETCURSEL, static_cast<WPARAM>(sbIdx), 0);

    int flIdx = GetPrivateProfileIntW(L"Serial", L"FlowIndex", 0, iniPath);
    SendMessageW(g_app.hComboFlow, CB_SETCURSEL, static_cast<WPARAM>(flIdx), 0);

    int autoCon = GetPrivateProfileIntW(L"Serial", L"AutoConnect", 0, iniPath);
    SendMessageW(g_app.hChkAutoConn, BM_SETCHECK, autoCon ? BST_CHECKED : BST_UNCHECKED, 0);

    g_app.activeCfg.rtsState = GetPrivateProfileIntW(L"Serial", L"RTS", 0, iniPath) ? TRUE : FALSE;
    g_app.activeCfg.dtrState = GetPrivateProfileIntW(L"Serial", L"DTR", 0, iniPath) ? TRUE : FALSE;

    wchar_t buf[MAX_PATH];
    GetPrivateProfileStringW(L"FileSend", L"FilePath", L"", buf, MAX_PATH, iniPath);
    if (buf[0] != L'\0') {
        wcsncpy(g_app.selectedFile, buf, MAX_PATH - 1);
        g_app.selectedFile[MAX_PATH - 1] = L'\0';
        SetWindowTextW(g_app.hEditFilePath, g_app.selectedFile);
    }

    GetPrivateProfileStringW(L"FileSend", L"CharDelayMs", L"0", buf, 32, iniPath);
    SetWindowTextW(g_app.hEditCharDelay, buf);

    GetPrivateProfileStringW(L"FileSend", L"LineDelayMs", L"10", buf, 32, iniPath);
    SetWindowTextW(g_app.hEditLineDelay, buf);

    int elIdx = GetPrivateProfileIntW(L"FileSend", L"EndLineIndex", 2, iniPath);
    SendMessageW(g_app.hComboEndLine, CB_SETCURSEL, static_cast<WPARAM>(elIdx), 0);

    int chkOk = GetPrivateProfileIntW(L"FileSend", L"CheckOkay", 0, iniPath);
    SendMessageW(g_app.hChkOkay, BM_SETCHECK, chkOk ? BST_CHECKED : BST_UNCHECKED, 0);
    GetPrivateProfileStringW(L"FileSend", L"OkayCode", L"OK", buf, 128, iniPath);
    SetWindowTextW(g_app.hEditOkay, buf);

    int chkErr = GetPrivateProfileIntW(L"FileSend", L"CheckError", 0, iniPath);
    SendMessageW(g_app.hChkError, BM_SETCHECK, chkErr ? BST_CHECKED : BST_UNCHECKED, 0);
    GetPrivateProfileStringW(L"FileSend", L"ErrorCode", L"ERROR", buf, 128, iniPath);
    SetWindowTextW(g_app.hEditError, buf);

    int chkVer = GetPrivateProfileIntW(L"FileSend", L"VerifyLine", 0, iniPath);
    SendMessageW(g_app.hChkVerifyLine, BM_SETCHECK, chkVer ? BST_CHECKED : BST_UNCHECKED, 0);
}
