#pragma once

#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0501
#endif
#ifndef WINVER
#define WINVER 0x0501
#endif
#ifndef NTDDI_VERSION
#define NTDDI_VERSION 0x05010300
#endif
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif

#include <winsock2.h>
#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <richedit.h>
#include <wchar.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Custom application messages (worker thread -> UI thread)
#define WM_APP_SERIAL_RX        (WM_APP + 10)
#define WM_APP_SERIAL_ERR       (WM_APP + 11)
#define WM_APP_FILE_DONE        (WM_APP + 12)
#define WM_APP_FILE_ERROR       (WM_APP + 13)
#define WM_APP_FILE_PROGRESS    (WM_APP + 14)
#define WM_APP_IPC_CMD          (WM_APP + 15)

// Timer IDs
#define IDT_MODEM_POLL          1
#define IDT_STARTUP_SCAN        2

// Control IDs
enum {
    // Row 1: Connection Options
    IDC_BTN_SCAN        = 2001,
    IDC_COMBO_COM       = 2002,
    IDC_COMBO_BAUD      = 2003,
    IDC_COMBO_PARITY    = 2004,
    IDC_COMBO_DATABITS  = 2005,
    IDC_COMBO_STOPBITS  = 2006,
    IDC_COMBO_FLOW      = 2007,
    IDC_BTN_CONNECT     = 2008,
    IDC_BTN_DISCONNECT  = 2009,
    IDC_BTN_UPDATE      = 2010,
    IDC_CHK_AUTOCONN    = 2011,
    IDC_BTN_RTS         = 2012,
    IDC_BTN_DTR         = 2013,

    // Row 2: File Sending Options
    IDC_BTN_SELECTFILE  = 2020,
    IDC_EDIT_FILEPATH   = 2021,
    IDC_BTN_SENDFILE    = 2022,
    IDC_EDIT_CHARDELAY  = 2023,
    IDC_EDIT_LINEDELAY  = 2024,
    IDC_COMBO_ENDLINE   = 2025,
    IDC_CHK_OKAY        = 2026,
    IDC_EDIT_OKAY       = 2027,
    IDC_CHK_ERROR       = 2028,
    IDC_EDIT_ERROR      = 2029,
    IDC_CHK_VERIFYLINE  = 2030,

    // Row 3 & 4: 10 Quick Buttons
    IDC_BTN_QUICK_BASE  = 2040, // 2040..2049

    // Row 5: Send & Receive RichEdits + Clear/Save buttons
    IDC_RICH_SEND       = 2060,
    IDC_BTN_SEND_CLEAR  = 2061,
    IDC_BTN_SEND_SAVE   = 2062,
    IDC_RICH_RECV       = 2063,
    IDC_BTN_RECV_CLEAR  = 2064,
    IDC_BTN_RECV_SAVE   = 2065,

    // Bottom Status Bar
    IDC_STATUSBAR       = 2080
};

#define NUM_QUICK_BUTTONS   10
#define HISTORY_MIN_CAP     65536

// End-line options
enum EndLineMode {
    ENDLINE_CR   = 0,
    ENDLINE_LF   = 1,
    ENDLINE_CRLF = 2,
    ENDLINE_LFCR = 3
};

// Flow control options
enum FlowControlMode {
    FLOW_NONE     = 0,
    FLOW_RTS_CTS  = 1,
    FLOW_XON_XOFF = 2,
    FLOW_DTR_DSR  = 3
};

struct SerialConfig {
    wchar_t portName[32];
    DWORD   baudRate;
    BYTE    parity;     // NOPARITY, ODDPARITY, EVENPARITY, MARKPARITY, SPACEPARITY
    BYTE    dataBits;   // 7 or 8
    BYTE    stopBits;   // ONESTOPBIT, ONE5STOPBITS, TWOSTOPBITS
    int     flowControl;// FlowControlMode
    BOOL    rtsState;
    BOOL    dtrState;
};

struct ByteHistory {
    char*  data;
    size_t len;
    size_t cap;
};

struct QuickButtonDef {
    wchar_t label[64];
    char*   rawPayload; // Resolved bytes (special keys, non-printable ASCII, CRLF)
    size_t  rawLen;
    BOOL    defined;
};

struct SyntaxRule {
    COLORREF color;
    BOOL     isNonPrintable;
    BOOL     isStringLiteral;
    wchar_t  keyword[64];
};

struct SyntaxConfig {
    SyntaxRule* rules;
    size_t      count;
    size_t      cap;
    COLORREF    nonPrintableColor;
    COLORREF    stringColor;
    BOOL        hasStringRule;
};

struct AppState {
    HWND hMain;
    HFONT hFont;
    HFONT hMonoFont;
    HMODULE hRichEditDll;
    const wchar_t* richEditClass;
    HBITMAP hLogoBmp;
    int     logoW;
    int     logoH;

    // Connection controls
    HWND hBtnScan;
    HWND hComboCom;
    HWND hComboBaud;
    HWND hComboParity;
    HWND hComboDataBits;
    HWND hComboStopBits;
    HWND hComboFlow;
    HWND hBtnConnect;
    HWND hBtnDisconnect;
    HWND hBtnUpdate;
    HWND hChkAutoConn;
    HWND hBtnRts;
    HWND hBtnDtr;

    // File send controls
    HWND hBtnSelectFile;
    HWND hEditFilePath;
    HWND hBtnSendFile;
    HWND hEditCharDelay;
    HWND hEditLineDelay;
    HWND hComboEndLine;
    HWND hChkOkay;
    HWND hEditOkay;
    HWND hChkError;
    HWND hEditError;
    HWND hChkVerifyLine;

    // Quick buttons
    HWND hQuickBtns[NUM_QUICK_BUTTONS];
    QuickButtonDef quickDefs[NUM_QUICK_BUTTONS];

    // Send / Receive RichEdit + labels + Clear/Save
    HWND hLblSend;
    HWND hLblRecv;
    HWND hRichSend;
    HWND hBtnSendClear;
    HWND hBtnSendSave;
    HWND hRichRecv;
    HWND hBtnRecvClear;
    HWND hBtnRecvSave;
    WNDPROC origSendProc;
    WNDPROC origRecvProc;

    // Status Bar
    HWND hStatus;

    // Serial State
    CRITICAL_SECTION csSerial;
    HANDLE hCom;
    BOOL   isConnected;
    BOOL   autoDisconnectedOnBlur;
    SerialConfig activeCfg;
    HANDLE hRxThread;
    HANDLE hRxStopEvent;

    // File Transfer State
    HANDLE hFileThread;
    HANDLE hFileStopEvent;
    volatile LONG fileSending;
    volatile LONG fileTotalBytes;
    volatile LONG fileSentBytes;
    DWORD  fileStartTick;
    wchar_t lastFileError[256];

    // IPC Named Pipe Server
    HANDLE hIpcThread;
    HANDLE hIpcStopEvent;
    HANDLE hIpcPipe;

    // Reply matching buffer for file send
    CRITICAL_SECTION csReply;
    char*  replyBuf;
    size_t replyLen;
    size_t replyCap;
    HANDLE hReplyEvent;

    // Stats & Modem lines
    volatile LONG charsSent;
    volatile LONG charsRecv;
    BOOL ctsActive;
    BOOL dsrActive;

    // 1024+ character history buffers
    ByteHistory sendHistory;
    ByteHistory recvHistory;

    // Syntax coloring rules
    SyntaxConfig syntax;

    // Selected file path
    wchar_t selectedFile[MAX_PATH];
};

extern AppState g_app;

// Helper functions
void HistoryInit(ByteHistory* h);
void HistoryFree(ByteHistory* h);
void HistoryClear(ByteHistory* h);
void HistoryAppend(ByteHistory* h, const char* bytes, size_t count);
BOOL HistorySaveToFile(const ByteHistory* h, const wchar_t* path);
void GetAppDirPath(const wchar_t* fileName, wchar_t* outPath, size_t maxChars);
