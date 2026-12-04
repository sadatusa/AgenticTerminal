#include "serial.h"
#include "terminal_ui.h"

struct PortEntry {
    int num;
    wchar_t name[32];
};

void SerialInit(void) {
    InitializeCriticalSection(&g_app.csSerial);
    InitializeCriticalSection(&g_app.csReply);
    g_app.hCom = INVALID_HANDLE_VALUE;
    g_app.isConnected = FALSE;
    g_app.hRxStopEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
    g_app.hFileStopEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
    g_app.hReplyEvent = CreateEventW(NULL, FALSE, FALSE, NULL);
    g_app.replyCap = 4096;
    g_app.replyBuf = static_cast<char*>(malloc(g_app.replyCap));
    if (g_app.replyBuf) g_app.replyBuf[0] = '\0';
    g_app.replyLen = 0;
}

void SerialShutdown(void) {
    SerialStopFileSend();
    SerialDisconnect();
    if (g_app.hRxStopEvent) { CloseHandle(g_app.hRxStopEvent); g_app.hRxStopEvent = NULL; }
    if (g_app.hFileStopEvent) { CloseHandle(g_app.hFileStopEvent); g_app.hFileStopEvent = NULL; }
    if (g_app.hReplyEvent) { CloseHandle(g_app.hReplyEvent); g_app.hReplyEvent = NULL; }
    if (g_app.replyBuf) { free(g_app.replyBuf); g_app.replyBuf = NULL; }
    DeleteCriticalSection(&g_app.csReply);
    DeleteCriticalSection(&g_app.csSerial);
}

static int ParseComNumber(const wchar_t* name) {
    if (_wcsnicmp(name, L"COM", 3) == 0) {
        return _wtoi(name + 3);
    }
    return 9999;
}

int SerialScanPorts(HWND hComboCom) {
    wchar_t prevSel[32] = L"";
    LRESULT cur = SendMessageW(hComboCom, CB_GETCURSEL, 0, 0);
    if (cur != CB_ERR) {
        SendMessageW(hComboCom, CB_GETLBTEXT, static_cast<WPARAM>(cur), reinterpret_cast<LPARAM>(prevSel));
    }

    SendMessageW(hComboCom, CB_RESETCONTENT, 0, 0);

    PortEntry* ports = static_cast<PortEntry*>(malloc(64 * sizeof(PortEntry)));
    if (!ports) return 0;
    int portCount = 0;

    HKEY hKey = NULL;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"HARDWARE\\DEVICEMAP\\SERIALCOMM", 0, KEY_READ, &hKey) == ERROR_SUCCESS) {
        wchar_t valName[128];
        wchar_t portName[64];
        for (DWORD idx = 0; portCount < 64; ++idx) {
            DWORD valLen = 128;
            DWORD dataLen = sizeof(portName);
            DWORD type = 0;
            LONG rc = RegEnumValueW(hKey, idx, valName, &valLen, NULL, &type,
                                    reinterpret_cast<LPBYTE>(portName), &dataLen);
            if (rc != ERROR_SUCCESS) break;
            if (type != REG_SZ) continue;

            // Check if port is free (or is our currently open port)
            BOOL isOurPort = (g_app.isConnected && _wcsicmp(portName, g_app.activeCfg.portName) == 0);
            BOOL isFree = isOurPort;
            if (!isFree) {
                wchar_t devPath[64];
                _snwprintf(devPath, 63, L"\\\\.\\%ls", portName);
                devPath[63] = L'\0';
                HANDLE hTest = CreateFileW(devPath, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
                if (hTest != INVALID_HANDLE_VALUE) {
                    CloseHandle(hTest);
                    isFree = TRUE;
                }
            }

            if (isFree) {
                wcsncpy(ports[portCount].name, portName, 31);
                ports[portCount].name[31] = L'\0';
                ports[portCount].num = ParseComNumber(portName);
                portCount++;
            }
        }
        RegCloseKey(hKey);
    }

    // Simple insertion sort by COM number
    for (int i = 1; i < portCount; ++i) {
        PortEntry key = ports[i];
        int j = i - 1;
        while (j >= 0 && ports[j].num > key.num) {
            ports[j + 1] = ports[j];
            j--;
        }
        ports[j + 1] = key;
    }

    int selIdx = 0;
    for (int i = 0; i < portCount; ++i) {
        SendMessageW(hComboCom, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(ports[i].name));
        if (prevSel[0] != L'\0' && _wcsicmp(ports[i].name, prevSel) == 0) {
            selIdx = i;
        }
    }

    if (portCount > 0) {
        SendMessageW(hComboCom, CB_SETCURSEL, static_cast<WPARAM>(selIdx), 0);
    }
    free(ports);
    return portCount;
}

static void AppendReplyBuffer(const char* data, size_t len) {
    if (!data || len == 0 || !g_app.replyBuf) return;
    EnterCriticalSection(&g_app.csReply);
    if (g_app.replyLen + len + 1 > g_app.replyCap) {
        // Keep the latest 2048 bytes if full
        size_t keep = (g_app.replyLen > 2048) ? 2048 : g_app.replyLen;
        if (keep > 0) {
            memmove(g_app.replyBuf, g_app.replyBuf + (g_app.replyLen - keep), keep);
        }
        g_app.replyLen = keep;
        if (len + 1 > g_app.replyCap - g_app.replyLen) {
            len = g_app.replyCap - g_app.replyLen - 1;
        }
    }
    memcpy(g_app.replyBuf + g_app.replyLen, data, len);
    g_app.replyLen += len;
    g_app.replyBuf[g_app.replyLen] = '\0';
    LeaveCriticalSection(&g_app.csReply);
    SetEvent(g_app.hReplyEvent);
}

static void ClearReplyBuffer(void) {
    EnterCriticalSection(&g_app.csReply);
    g_app.replyLen = 0;
    if (g_app.replyBuf) g_app.replyBuf[0] = '\0';
    LeaveCriticalSection(&g_app.csReply);
    ResetEvent(g_app.hReplyEvent);
}

static BOOL ReplyContains(const char* needle) {
    if (!needle || needle[0] == '\0') return FALSE;
    BOOL found = FALSE;
    EnterCriticalSection(&g_app.csReply);
    if (g_app.replyBuf && g_app.replyLen > 0) {
        if (strstr(g_app.replyBuf, needle) != NULL) {
            found = TRUE;
        }
    }
    LeaveCriticalSection(&g_app.csReply);
    return found;
}

static BOOL ReplyContainsLineCI(const char* line, DWORD lineLen) {
    if (!line || lineLen == 0) return TRUE;
    BOOL found = FALSE;
    EnterCriticalSection(&g_app.csReply);
    if (g_app.replyBuf && g_app.replyLen >= lineLen) {
        for (size_t i = 0; i + lineLen <= g_app.replyLen; ++i) {
            if (_strnicmp(g_app.replyBuf + i, line, lineLen) == 0) {
                found = TRUE;
                break;
            }
        }
    }
    LeaveCriticalSection(&g_app.csReply);
    return found;
}

static DWORD WINAPI RxThreadProc(LPVOID) {
    OVERLAPPED ov;
    ZeroMemory(&ov, sizeof(ov));
    ov.hEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!ov.hEvent) return 1;

    char buf[512];
    HANDLE waits[2] = { g_app.hRxStopEvent, ov.hEvent };

    while (WaitForSingleObject(g_app.hRxStopEvent, 0) != WAIT_OBJECT_0) {
        DWORD bytesRead = 0;
        ResetEvent(ov.hEvent);

        HANDLE hCom = g_app.hCom;
        if (hCom == INVALID_HANDLE_VALUE) break;

        BOOL ok = ReadFile(hCom, buf, sizeof(buf), &bytesRead, &ov);
        if (!ok) {
            DWORD err = GetLastError();
            if (err == ERROR_IO_PENDING) {
                DWORD w = WaitForMultipleObjects(2, waits, FALSE, INFINITE);
                if (w == WAIT_OBJECT_0) {
                    CancelIo(hCom);
                    break;
                }
                if (!GetOverlappedResult(hCom, &ov, &bytesRead, FALSE)) {
                    DWORD ovErr = GetLastError();
                    if (ovErr == ERROR_OPERATION_ABORTED) break;
                    Sleep(20);
                    continue;
                }
            } else {
                if (g_app.hMain) {
                    PostMessageW(g_app.hMain, WM_APP_SERIAL_ERR, static_cast<WPARAM>(err), 0);
                }
                break;
            }
        }

        if (bytesRead > 0) {
            InterlockedExchangeAdd(&g_app.charsRecv, static_cast<LONG>(bytesRead));
            AppendReplyBuffer(buf, bytesRead);

            char* copy = static_cast<char*>(malloc(bytesRead));
            if (copy) {
                memcpy(copy, buf, bytesRead);
                if (!PostMessageW(g_app.hMain, WM_APP_SERIAL_RX,
                                  static_cast<WPARAM>(bytesRead),
                                  reinterpret_cast<LPARAM>(copy))) {
                    free(copy);
                }
            }
        }
    }

    CloseHandle(ov.hEvent);
    return 0;
}

BOOL SerialApplyConfig(const SerialConfig* cfg, wchar_t* errBuf, size_t errMax) {
    if (!g_app.isConnected || g_app.hCom == INVALID_HANDLE_VALUE) return FALSE;

    DCB dcb;
    ZeroMemory(&dcb, sizeof(dcb));
    dcb.DCBlength = sizeof(dcb);
    if (!GetCommState(g_app.hCom, &dcb)) {
        if (errBuf) _snwprintf(errBuf, errMax - 1, L"GetCommState failed (err=%lu)", GetLastError());
        return FALSE;
    }

    dcb.BaudRate = cfg->baudRate;
    dcb.ByteSize = cfg->dataBits;
    dcb.Parity   = cfg->parity;
    dcb.fParity  = (cfg->parity != NOPARITY) ? TRUE : FALSE;
    dcb.StopBits = cfg->stopBits;
    dcb.fBinary  = TRUE;
    dcb.fAbortOnError = FALSE;

    // Reset flow control flags
    dcb.fOutxCtsFlow = FALSE;
    dcb.fOutxDsrFlow = FALSE;
    dcb.fDsrSensitivity = FALSE;
    dcb.fOutX = FALSE;
    dcb.fInX  = FALSE;
    dcb.fRtsControl = cfg->rtsState ? RTS_CONTROL_ENABLE : RTS_CONTROL_DISABLE;
    dcb.fDtrControl = cfg->dtrState ? DTR_CONTROL_ENABLE : DTR_CONTROL_DISABLE;

    switch (cfg->flowControl) {
        case FLOW_RTS_CTS:
            dcb.fOutxCtsFlow = TRUE;
            dcb.fRtsControl  = RTS_CONTROL_HANDSHAKE;
            break;
        case FLOW_XON_XOFF:
            dcb.fOutX = TRUE;
            dcb.fInX  = TRUE;
            dcb.XonChar  = 0x11;
            dcb.XoffChar = 0x13;
            dcb.XonLim   = 512;
            dcb.XoffLim  = 512;
            break;
        case FLOW_DTR_DSR:
            dcb.fOutxDsrFlow = TRUE;
            dcb.fDtrControl  = DTR_CONTROL_HANDSHAKE;
            break;
        default:
            break;
    }

    if (!SetCommState(g_app.hCom, &dcb)) {
        if (errBuf) _snwprintf(errBuf, errMax - 1, L"SetCommState failed (err=%lu)", GetLastError());
        return FALSE;
    }

    COMMTIMEOUTS to;
    ZeroMemory(&to, sizeof(to));
    to.ReadIntervalTimeout         = 20;
    to.ReadTotalTimeoutMultiplier  = 0;
    to.ReadTotalTimeoutConstant    = 50;
    to.WriteTotalTimeoutMultiplier = 10;
    to.WriteTotalTimeoutConstant   = 2000;
    SetCommTimeouts(g_app.hCom, &to);

    g_app.activeCfg = *cfg;

    if (cfg->flowControl != FLOW_RTS_CTS) {
        EscapeCommFunction(g_app.hCom, cfg->rtsState ? SETRTS : CLRRTS);
    }
    if (cfg->flowControl != FLOW_DTR_DSR) {
        EscapeCommFunction(g_app.hCom, cfg->dtrState ? SETDTR : CLRDTR);
    }
    return TRUE;
}

BOOL SerialConnect(const SerialConfig* cfg, wchar_t* errBuf, size_t errMax) {
    if (g_app.isConnected) {
        SerialDisconnect();
    }

    if (!cfg || cfg->portName[0] == L'\0') {
        if (errBuf) _snwprintf(errBuf, errMax - 1, L"No COM port selected.");
        return FALSE;
    }

    wchar_t devPath[64];
    _snwprintf(devPath, 63, L"\\\\.\\%ls", cfg->portName);
    devPath[63] = L'\0';

    HANDLE h = CreateFileW(
        devPath,
        GENERIC_READ | GENERIC_WRITE,
        0,
        NULL,
        OPEN_EXISTING,
        FILE_FLAG_OVERLAPPED,
        NULL
    );

    if (h == INVALID_HANDLE_VALUE) {
        if (errBuf) _snwprintf(errBuf, errMax - 1, L"Cannot open %ls (err=%lu)", cfg->portName, GetLastError());
        return FALSE;
    }

    SetupComm(h, 4096, 4096);
    PurgeComm(h, PURGE_RXCLEAR | PURGE_TXCLEAR | PURGE_RXABORT | PURGE_TXABORT);

    g_app.hCom = h;
    g_app.isConnected = TRUE;

    if (!SerialApplyConfig(cfg, errBuf, errMax)) {
        g_app.isConnected = FALSE;
        CloseHandle(h);
        g_app.hCom = INVALID_HANDLE_VALUE;
        return FALSE;
    }

    ResetEvent(g_app.hRxStopEvent);
    g_app.hRxThread = CreateThread(NULL, 0, RxThreadProc, NULL, 0, NULL);
    if (!g_app.hRxThread) {
        if (errBuf) _snwprintf(errBuf, errMax - 1, L"CreateThread failed.");
        g_app.isConnected = FALSE;
        CloseHandle(h);
        g_app.hCom = INVALID_HANDLE_VALUE;
        return FALSE;
    }

    return TRUE;
}

void SerialDisconnect(void) {
    SerialStopFileSend();

    if (!g_app.isConnected && g_app.hCom == INVALID_HANDLE_VALUE) return;

    SetEvent(g_app.hRxStopEvent);
    if (g_app.hRxThread) {
        WaitForSingleObject(g_app.hRxThread, 2000);
        CloseHandle(g_app.hRxThread);
        g_app.hRxThread = NULL;
    }

    EnterCriticalSection(&g_app.csSerial);
    if (g_app.hCom != INVALID_HANDLE_VALUE) {
        CloseHandle(g_app.hCom);
        g_app.hCom = INVALID_HANDLE_VALUE;
    }
    g_app.isConnected = FALSE;
    LeaveCriticalSection(&g_app.csSerial);
}

BOOL SerialWriteBytes(const char* data, size_t len) {
    if (!data || len == 0) return TRUE;
    if (!g_app.isConnected || g_app.hCom == INVALID_HANDLE_VALUE) return FALSE;

    OVERLAPPED ov;
    ZeroMemory(&ov, sizeof(ov));
    ov.hEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!ov.hEvent) return FALSE;

    BOOL result = TRUE;
    EnterCriticalSection(&g_app.csSerial);
    if (g_app.hCom == INVALID_HANDLE_VALUE) {
        result = FALSE;
    } else {
        DWORD totalWritten = 0;
        while (totalWritten < len) {
            DWORD chunk = 0;
            ResetEvent(ov.hEvent);
            BOOL ok = WriteFile(g_app.hCom, data + totalWritten,
                                static_cast<DWORD>(len - totalWritten), &chunk, &ov);
            if (!ok) {
                if (GetLastError() == ERROR_IO_PENDING) {
                    if (!GetOverlappedResult(g_app.hCom, &ov, &chunk, TRUE)) {
                        result = FALSE;
                        break;
                    }
                } else {
                    result = FALSE;
                    break;
                }
            }
            if (chunk == 0) {
                result = FALSE;
                break;
            }
            totalWritten += chunk;
        }
        if (totalWritten > 0) {
            InterlockedExchangeAdd(&g_app.charsSent, static_cast<LONG>(totalWritten));
        }
    }
    LeaveCriticalSection(&g_app.csSerial);

    CloseHandle(ov.hEvent);
    return result;
}

void SerialSetRts(BOOL on) {
    g_app.activeCfg.rtsState = on;
    if (g_app.isConnected && g_app.hCom != INVALID_HANDLE_VALUE) {
        if (g_app.activeCfg.flowControl != FLOW_RTS_CTS) {
            EscapeCommFunction(g_app.hCom, on ? SETRTS : CLRRTS);
        }
    }
}

void SerialSetDtr(BOOL on) {
    g_app.activeCfg.dtrState = on;
    if (g_app.isConnected && g_app.hCom != INVALID_HANDLE_VALUE) {
        if (g_app.activeCfg.flowControl != FLOW_DTR_DSR) {
            EscapeCommFunction(g_app.hCom, on ? SETDTR : CLRDTR);
        }
    }
}

void SerialPollModemStatus(BOOL* outCts, BOOL* outDsr) {
    BOOL cts = FALSE;
    BOOL dsr = FALSE;
    if (g_app.isConnected && g_app.hCom != INVALID_HANDLE_VALUE) {
        DWORD st = 0;
        if (GetCommModemStatus(g_app.hCom, &st)) {
            cts = (st & MS_CTS_ON) != 0;
            dsr = (st & MS_DSR_ON) != 0;
        }
    }
    if (outCts) *outCts = cts;
    if (outDsr) *outDsr = dsr;
}

static void PostFileError(const wchar_t* msg) {
    size_t n = wcslen(msg) + 1;
    wchar_t* copy = static_cast<wchar_t*>(malloc(n * sizeof(wchar_t)));
    if (copy) {
        memcpy(copy, msg, n * sizeof(wchar_t));
        if (!PostMessageW(g_app.hMain, WM_APP_FILE_ERROR, 0, reinterpret_cast<LPARAM>(copy))) {
            free(copy);
        }
    }
}

static DWORD WINAPI FileSendThreadProc(LPVOID lpParam) {
    FileSendParams* p = static_cast<FileSendParams*>(lpParam);

    HANDLE hFile = CreateFileW(p->filePath, GENERIC_READ, FILE_SHARE_READ, NULL,
                               OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hFile == INVALID_HANDLE_VALUE) {
        PostFileError(L"Failed to open selected file.");
        free(p);
        InterlockedExchange(&g_app.fileSending, 0);
        return 1;
    }

    DWORD fileSize = GetFileSize(hFile, NULL);
    if (fileSize == INVALID_FILE_SIZE) {
        CloseHandle(hFile);
        PostFileError(L"Failed to get file size.");
        free(p);
        InterlockedExchange(&g_app.fileSending, 0);
        return 1;
    }

    char* fileBuf = static_cast<char*>(malloc(fileSize + 1));
    if (!fileBuf) {
        CloseHandle(hFile);
        PostFileError(L"Out of memory reading file.");
        free(p);
        InterlockedExchange(&g_app.fileSending, 0);
        return 1;
    }

    DWORD bytesRead = 0;
    if (fileSize > 0) {
        if (!ReadFile(hFile, fileBuf, fileSize, &bytesRead, NULL)) {
            free(fileBuf);
            CloseHandle(hFile);
            PostFileError(L"Failed to read file.");
            free(p);
            InterlockedExchange(&g_app.fileSending, 0);
            return 1;
        }
    }
    fileBuf[bytesRead] = '\0';
    CloseHandle(hFile);

    const char* endSeq = "\r\n";
    size_t endLen = 2;
    switch (p->endLineMode) {
        case ENDLINE_CR:   endSeq = "\r";   endLen = 1; break;
        case ENDLINE_LF:   endSeq = "\n";   endLen = 1; break;
        case ENDLINE_CRLF: endSeq = "\r\n"; endLen = 2; break;
        case ENDLINE_LFCR: endSeq = "\n\r"; endLen = 2; break;
    }

    InterlockedExchange(&g_app.fileTotalBytes, static_cast<LONG>(bytesRead > 0 ? bytesRead : 1));
    InterlockedExchange(&g_app.fileSentBytes, 0);
    g_app.fileStartTick = GetTickCount();

    DWORD pos = 0;
    int lineNum = 0;
    BOOL aborted = FALSE;

    while (pos < bytesRead) {
        if (WaitForSingleObject(g_app.hFileStopEvent, 0) == WAIT_OBJECT_0) {
            aborted = TRUE;
            break;
        }
        if (!g_app.isConnected) {
            PostFileError(L"Serial port disconnected during file send.");
            aborted = TRUE;
            break;
        }

        // Extract one line (up to \r or \n)
        DWORD lineStart = pos;
        while (pos < bytesRead && fileBuf[pos] != '\r' && fileBuf[pos] != '\n') {
            pos++;
        }
        DWORD lineLen = pos - lineStart;

        // Skip \r\n, \n\r, \r, or \n
        if (pos < bytesRead) {
            if (fileBuf[pos] == '\r') {
                pos++;
                if (pos < bytesRead && fileBuf[pos] == '\n') pos++;
            } else if (fileBuf[pos] == '\n') {
                pos++;
                if (pos < bytesRead && fileBuf[pos] == '\r') pos++;
            }
        }
        lineNum++;

        ClearReplyBuffer();

        // Send line characters
        for (DWORD i = 0; i < lineLen; ++i) {
            if (WaitForSingleObject(g_app.hFileStopEvent, 0) == WAIT_OBJECT_0) {
                aborted = TRUE;
                break;
            }
            if (!SerialWriteBytes(&fileBuf[lineStart + i], 1)) {
                PostFileError(L"Serial write failed during file send.");
                aborted = TRUE;
                break;
            }
            InterlockedIncrement(&g_app.fileSentBytes);
            // Echo to Send pane
            char* echoCopy = static_cast<char*>(malloc(1));
            if (echoCopy) {
                echoCopy[0] = fileBuf[lineStart + i];
                PostMessageW(g_app.hMain, WM_APP_FILE_PROGRESS, 1, reinterpret_cast<LPARAM>(echoCopy));
            }
            if (p->charDelayMs > 0) {
                if (WaitForSingleObject(g_app.hFileStopEvent, p->charDelayMs) == WAIT_OBJECT_0) {
                    aborted = TRUE;
                    break;
                }
            }
        }
        if (aborted) break;

        // Send configured EndLine
        for (size_t e = 0; e < endLen; ++e) {
            if (!SerialWriteBytes(&endSeq[e], 1)) {
                PostFileError(L"Serial write failed sending end-line.");
                aborted = TRUE;
                break;
            }
            char* echoCopy = static_cast<char*>(malloc(1));
            if (echoCopy) {
                echoCopy[0] = endSeq[e];
                PostMessageW(g_app.hMain, WM_APP_FILE_PROGRESS, 1, reinterpret_cast<LPARAM>(echoCopy));
            }
            if (p->charDelayMs > 0) {
                if (WaitForSingleObject(g_app.hFileStopEvent, p->charDelayMs) == WAIT_OBJECT_0) {
                    aborted = TRUE;
                    break;
                }
            }
        }
        if (aborted) break;

        // Advance fileSentBytes for skipped EOL in original file
        DWORD eolConsumed = pos - (lineStart + lineLen);
        if (eolConsumed > 0) {
            InterlockedExchangeAdd(&g_app.fileSentBytes, static_cast<LONG>(eolConsumed));
        }

        // Check for ERROR / OKAY / Verify Line echo reply
        if (p->checkOkay || p->checkError || p->verifyLine) {
            DWORD startTick = GetTickCount();
            DWORD timeoutMs = (p->checkOkay || p->verifyLine) ? 5000 : (p->lineDelayMs > 100 ? p->lineDelayMs : 200);
            BOOL gotOkay = !p->checkOkay;
            BOOL gotEcho = !p->verifyLine || (lineLen == 0);
            HANDLE waits[2] = { g_app.hFileStopEvent, g_app.hReplyEvent };

            while (TRUE) {
                if (p->checkError && p->errorCode[0] != '\0' && ReplyContains(p->errorCode)) {
                    wchar_t errMsg[256];
                    _snwprintf(errMsg, 255, L"Device returned ERROR code on line %d. File send terminated.", lineNum);
                    errMsg[255] = L'\0';
                    PostFileError(errMsg);
                    aborted = TRUE;
                    break;
                }
                if (p->verifyLine && !gotEcho && ReplyContainsLineCI(&fileBuf[lineStart], lineLen)) {
                    gotEcho = TRUE;
                }
                if (p->checkOkay && !gotOkay && p->okayCode[0] != '\0' && ReplyContains(p->okayCode)) {
                    gotOkay = TRUE;
                }

                if (gotOkay && gotEcho && !p->checkError) break;
                if (gotOkay && gotEcho && p->checkError) {
                    // Brief check already passed; if no OKAY/Verify wait needed, only wait if error-only
                    if (p->checkOkay || p->verifyLine) break;
                }

                DWORD elapsed = GetTickCount() - startTick;
                if (elapsed >= timeoutMs) break;

                DWORD rem = timeoutMs - elapsed;
                DWORD w = WaitForMultipleObjects(2, waits, FALSE, rem);
                if (w == WAIT_OBJECT_0) {
                    aborted = TRUE;
                    break;
                }
            }

            if (aborted) break;

            if (p->verifyLine && !gotEcho) {
                wchar_t errMsg[256];
                _snwprintf(errMsg, 255, L"Echo verification failed on line %d. File send terminated.", lineNum);
                errMsg[255] = L'\0';
                PostFileError(errMsg);
                aborted = TRUE;
                break;
            }

            if (p->checkOkay && !gotOkay) {
                wchar_t errMsg[256];
                _snwprintf(errMsg, 255, L"No OKAY reply received after line %d. File send terminated.", lineNum);
                errMsg[255] = L'\0';
                PostFileError(errMsg);
                aborted = TRUE;
                break;
            }
        }

        if (p->lineDelayMs > 0) {
            if (WaitForSingleObject(g_app.hFileStopEvent, p->lineDelayMs) == WAIT_OBJECT_0) {
                aborted = TRUE;
                break;
            }
        }
    }

    free(fileBuf);
    free(p);
    InterlockedExchange(&g_app.fileSending, 0);
    if (!aborted && g_app.hMain) {
        PostMessageW(g_app.hMain, WM_APP_FILE_DONE, static_cast<WPARAM>(lineNum), 0);
    }
    return 0;
}

BOOL SerialStartFileSend(const FileSendParams* params) {
    if (InterlockedCompareExchange(&g_app.fileSending, 1, 0) != 0) {
        return FALSE;
    }

    FileSendParams* copy = static_cast<FileSendParams*>(malloc(sizeof(FileSendParams)));
    if (!copy) {
        InterlockedExchange(&g_app.fileSending, 0);
        return FALSE;
    }
    *copy = *params;

    ResetEvent(g_app.hFileStopEvent);
    g_app.hFileThread = CreateThread(NULL, 0, FileSendThreadProc, copy, 0, NULL);
    if (!g_app.hFileThread) {
        free(copy);
        InterlockedExchange(&g_app.fileSending, 0);
        return FALSE;
    }
    return TRUE;
}

void SerialStopFileSend(void) {
    if (g_app.hFileThread) {
        SetEvent(g_app.hFileStopEvent);
        WaitForSingleObject(g_app.hFileThread, 3000);
        CloseHandle(g_app.hFileThread);
        g_app.hFileThread = NULL;
    }
    InterlockedExchange(&g_app.fileSending, 0);
}
