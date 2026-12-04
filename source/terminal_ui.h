#pragma once

#include "common.h"

BOOL TerminalInitRichEditLib(void);
void TerminalConfigureRichEdit(HWND hRich, BOOL readOnly);
void TerminalAppendBytes(HWND hRich, ByteHistory* hist, const char* bytes, size_t len);
void TerminalClearPane(HWND hRich, ByteHistory* hist);
void TerminalSavePane(HWND hwndOwner, const ByteHistory* hist, const wchar_t* defaultName);

LRESULT CALLBACK SendEditSubclassProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
LRESULT CALLBACK RecvEditSubclassProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
