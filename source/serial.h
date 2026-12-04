#pragma once

#include "common.h"

struct FileSendParams {
    wchar_t filePath[MAX_PATH];
    DWORD   charDelayMs;
    DWORD   lineDelayMs;
    int     endLineMode; // EndLineMode
    BOOL    checkOkay;
    char    okayCode[128];
    BOOL    checkError;
    char    errorCode[128];
    BOOL    verifyLine;
};

void SerialInit(void);
void SerialShutdown(void);

int  SerialScanPorts(HWND hComboCom);
BOOL SerialConnect(const SerialConfig* cfg, wchar_t* errBuf, size_t errMax);
void SerialDisconnect(void);
BOOL SerialApplyConfig(const SerialConfig* cfg, wchar_t* errBuf, size_t errMax);

BOOL SerialWriteBytes(const char* data, size_t len);
void SerialSetRts(BOOL on);
void SerialSetDtr(BOOL on);
void SerialPollModemStatus(BOOL* outCts, BOOL* outDsr);

BOOL SerialStartFileSend(const FileSendParams* params);
void SerialStopFileSend(void);
