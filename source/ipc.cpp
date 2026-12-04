#include "ipc.h"

static DWORD WINAPI IpcThreadProc(LPVOID) {
    OVERLAPPED ov;
    ZeroMemory(&ov, sizeof(ov));
    ov.hEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!ov.hEvent) return 1;

    const size_t kReqCap = 8192;
    const size_t kRespCap = 65536;
    char* reqBuf  = static_cast<char*>(malloc(kReqCap));
    char* respBuf = static_cast<char*>(malloc(kRespCap));
    if (!reqBuf || !respBuf) {
        if (reqBuf) free(reqBuf);
        if (respBuf) free(respBuf);
        CloseHandle(ov.hEvent);
        return 1;
    }

    HANDLE waits[2] = { g_app.hIpcStopEvent, ov.hEvent };

    while (WaitForSingleObject(g_app.hIpcStopEvent, 0) != WAIT_OBJECT_0) {
        HANDLE hPipe = CreateNamedPipeW(
            L"\\\\.\\pipe\\AgenticTerminalIPC",
            PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED,
            PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT,
            PIPE_UNLIMITED_INSTANCES,
            65536,
            8192,
            0,
            NULL
        );

        if (hPipe == INVALID_HANDLE_VALUE) {
            Sleep(100);
            continue;
        }
        g_app.hIpcPipe = hPipe;

        ResetEvent(ov.hEvent);
        BOOL connected = ConnectNamedPipe(hPipe, &ov);
        if (!connected) {
            DWORD err = GetLastError();
            if (err == ERROR_IO_PENDING) {
                DWORD w = WaitForMultipleObjects(2, waits, FALSE, INFINITE);
                if (w == WAIT_OBJECT_0) {
                    CancelIo(hPipe);
                    CloseHandle(hPipe);
                    g_app.hIpcPipe = INVALID_HANDLE_VALUE;
                    break;
                }
                DWORD dummy = 0;
                connected = GetOverlappedResult(hPipe, &ov, &dummy, FALSE);
            } else if (err == ERROR_PIPE_CONNECTED) {
                connected = TRUE;
            }
        }

        if (connected) {
            // Read requests on this client connection until client closes
            while (WaitForSingleObject(g_app.hIpcStopEvent, 0) != WAIT_OBJECT_0) {
                size_t total = 0;
                BOOL gotLine = FALSE;
                while (total < kReqCap - 1) {
                    char ch = 0;
                    DWORD br = 0;
                    ResetEvent(ov.hEvent);
                    BOOL ok = ReadFile(hPipe, &ch, 1, &br, &ov);
                    if (!ok) {
                        DWORD rerr = GetLastError();
                        if (rerr == ERROR_IO_PENDING) {
                            DWORD w = WaitForMultipleObjects(2, waits, FALSE, INFINITE);
                            if (w == WAIT_OBJECT_0) {
                                CancelIo(hPipe);
                                total = 0;
                                break;
                            }
                            if (!GetOverlappedResult(hPipe, &ov, &br, FALSE) || br == 0) {
                                total = 0;
                                break;
                            }
                        } else {
                            total = 0;
                            break;
                        }
                    } else if (br == 0) {
                        total = 0;
                        break;
                    }

                    if (ch == '\n') {
                        gotLine = TRUE;
                        break;
                    }
                    if (ch != '\r') {
                        reqBuf[total++] = ch;
                    }
                }

                if (!gotLine) break;
                reqBuf[total] = '\0';

                respBuf[0] = '\0';
                IpcCommand cmd;
                cmd.request = reqBuf;
                cmd.response = respBuf;
                cmd.responseCap = kRespCap;

                if (g_app.hMain) {
                    SendMessageW(g_app.hMain, WM_APP_IPC_CMD, 0, reinterpret_cast<LPARAM>(&cmd));
                } else {
                    _snprintf(respBuf, kRespCap - 1, "ERR Window not ready\n");
                }

                size_t respLen = strlen(respBuf);
                if (respLen == 0) {
                    _snprintf(respBuf, kRespCap - 1, "OK\n");
                    respLen = strlen(respBuf);
                } else if (respBuf[respLen - 1] != '\n' && respLen + 1 < kRespCap) {
                    respBuf[respLen++] = '\n';
                    respBuf[respLen] = '\0';
                }

                DWORD bw = 0;
                ResetEvent(ov.hEvent);
                BOOL wok = WriteFile(hPipe, respBuf, static_cast<DWORD>(respLen), &bw, &ov);
                if (!wok && GetLastError() == ERROR_IO_PENDING) {
                    GetOverlappedResult(hPipe, &ov, &bw, TRUE);
                }
                FlushFileBuffers(hPipe);
            }
        }

        DisconnectNamedPipe(hPipe);
        CloseHandle(hPipe);
        g_app.hIpcPipe = INVALID_HANDLE_VALUE;
    }

    free(reqBuf);
    free(respBuf);
    CloseHandle(ov.hEvent);
    return 0;
}

void IpcStart(void) {
    g_app.hIpcPipe = INVALID_HANDLE_VALUE;
    g_app.hIpcStopEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (g_app.hIpcStopEvent) {
        g_app.hIpcThread = CreateThread(NULL, 0, IpcThreadProc, NULL, 0, NULL);
    }
}

void IpcStop(void) {
    if (g_app.hIpcStopEvent) {
        SetEvent(g_app.hIpcStopEvent);
    }
    if (g_app.hIpcThread) {
        WaitForSingleObject(g_app.hIpcThread, 2000);
        CloseHandle(g_app.hIpcThread);
        g_app.hIpcThread = NULL;
    }
    if (g_app.hIpcStopEvent) {
        CloseHandle(g_app.hIpcStopEvent);
        g_app.hIpcStopEvent = NULL;
    }
}
