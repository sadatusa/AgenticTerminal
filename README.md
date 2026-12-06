# AgenticTerminal

**AgenticTerminal** is a standalone, ultra-lightweight (~80 KB) 32-bit Win32 serial terminal built for **human developers and AI coding agents (such as Antigravity IDE) to collaborate on the same hardware device in parallel** — running natively from **Pentium 1 / Windows XP SP3** all the way to **Windows 11 (64-bit)**.
## Support My Work
If you find this project useful, consider buying me a coffee to support ongoing development:

[![Buy Me a Coffee (Guest Checkout)](https://shields.io)](https://www.patreon.com/sadat007)
[![One-Time Tip ($5)](https://shields.io)](https://www.patreon.com/sadat007/posts/support-my-work-176602896)
![AgenticTerminal Architecture](docs/architecture.png)

---

## Why AgenticTerminal? (How It Differs from Traditional Terminals)

| Capability | Traditional Terminals (PuTTY, Tera Term, RealTerm) | **AgenticTerminal** |
|---|---|---|
| **Human + AI Shared Control** | Manual GUI only (or complex macro languages / COM automation) | **Built-in Named Pipe IPC (`\\.\pipe\AgenticTerminalIPC`)** lets AI agents & scripts configure, send, read, and monitor the live GUI session in real time |
| **Zero-Conflict Port Handoff** | Must manually close app before flashing firmware | Agent sends `DISCONNECT` → flashes MCU directly → sends `CONNECT` to restore live GUI monitoring |
| **File Transfer Integrity** | Basic raw send or X/Y/ZMODEM | Per-line **`OKAY`**, **`ERROR`**, and case-insensitive **`Verify Line`** echo verification + 50% StatusBar progress & ETA |
| **Non-Printable & Syntax Highlighting** | Plain text or basic ANSI colors | Dual RichEdit panes with **2-digit HEX (`0D0A`)** in alternating Light/Dark shades + customizable `syntaxcolor.ini` |
| **Legacy & Modern OS Support** | Often drops XP or requires modern runtimes | **Pentium 1 (`i586`) + Windows XP SP3** through **Windows 11 (64-bit WOW64)** in a single ~80 KB `.exe` with zero external DLLs |

---

## How It Helps AI Agentic Coding for Embedded Systems

When developing firmware or scripts for microcontrollers (Arduino, ESP32, STM32, PIC, BlueBasic, AT-command modems, FPGA UARTs), AI coding agents normally hit a wall: **they cannot see what is happening on the physical COM port while you test manually**, and **you cannot share a COM port between two programs**.

AgenticTerminal solves this workflow bottleneck:
1. **Shared Live Visibility:** Everything the AI sends via IPC (`SEND_TEXT`, `SEND_RAW`, `SEND_FILE`, `QUICK_BUTTON`) and everything the hardware replies appears live in your syntax-colored **Send** and **Receive** panes.
2. **Closed-Loop Firmware & Script Testing:** Your AI agent can upload a `.bas` / `.txt` command script with `Verify Line` enabled, poll `FILE_STATUS` for `%` and `ERROR`, read `GET_RECV_BUF` to inspect device output, fix bugs in your code, and re-test—while you watch every byte.
3. **Instant Direct Flashing Handoff:** Need high-speed binary flashing? The agent sends `DISCONNECT`, runs `esptool` / `stm32flash` / `pyserial` directly on the COM port, and sends `CONNECT` when done so your terminal immediately resumes monitoring.
4. **No Python Required (Optional Client Included):** Any tool that can open a Windows Named Pipe—PowerShell, Antigravity IDE, C/C++, C#, or Python (`builds/exe/agenticterminal_client.py`)—can control AgenticTerminal out of the box.

---

## Full Feature List

### 1. Connection & Hardware Line Control
- **Non-Blocking COM Port Scan:** GUI renders immediately on startup (~0.6 s), then disables the window with a busy cursor (`IDC_WAIT`) while scanning free COM ports from `HARDWARE\DEVICEMAP\SERIALCOMM`.
- **Full Serial Configuration:** `COM` port, `Baud` (110–256000), `Parity` (None/Odd/Even/Mark/Space), `DataBits` (7-bit/8-bit), `StopBits` (1/1.5/2), and `FlowControl` (None, RTS/CTS, XON/XOFF, DTR/DSR).
- **Connect / Disconnect / Update:** `Update` saves `config.ini` and applies serial changes on the fly.
- **Auto-Con/Dis:** Automatically disconnects when the app loses focus (`WM_ACTIVATEAPP`) and reconnects when focused again.
- **Owner-Drawn RTS & DTR Toggle Buttons:** `RTS:HIGH` / `DTR:HIGH` (Red background, Yellow text) when released/UP; `RTS: LOW` / `DTR: LOW` (Black background, Yellow text) when pressed/Down. Disabled automatically when disconnected.

### 2. File Sending with Integrity Verification
- **Char & Line Delays:** Configurable inter-character (`ms`) and inter-line (`ms`) delays.
- **EndLine Selection:** `CR`, `LF`, `CRLF`, or `LFCR`.
- **Integrity Group (3 px Orange Box):**
  - **OKAY:** Waits for expected reply string after each line; pops up error and aborts if missing.
  - **ERROR:** Aborts immediately with popup if device returns the error string.
  - **Verify Line:** Cross-checks every sent line against the echoed line from the device (case-insensitive) and aborts on mismatch.
- **50% Status Bar Progress & ETA:** Light-green progress bar with blue text showing sent %, remaining %, and estimated time remaining (`ETA`).

### 3. 10 Customizable Quick Buttons (`quickbuttons.ini`)
- Two rows of 5 buttons loaded from `quickbuttons.ini`.
- Supports single-line and multi-line command sequences, `Ctrl+A`–`Ctrl+Z` (e.g., `Ctrl+C`, `Ctrl+Z`), named non-printable ASCII (`<ESC>`, `<ACK>`, `<CR>`, `<LF>`), and `\xHH` hex escapes.

### 4. Dual RichEdit Terminal Panes (`syntaxcolor.ini`)
- Side-by-side **Send (Live)** and **Receive** RichEdit controls with vertical & horizontal scrollbars, automatic vertical scrolling, and **64 KB (`>= 1024` chars)** rolling history buffers.
- **2-Digit HEX with Alternating Shades:** All non-printable ASCII bytes (including `0D` and `0A`) are displayed as 2-digit uppercase HEX (`0D0A`) with alternating **Light** and **Dark** shades of the configured color so adjacent bytes are easy to distinguish.
- **Syntax Coloring:** Configurable colors for keywords (`IF`, `ELSE`, `DIM`, `GOTO`, `FOR`, `NEXT`, `PRINT`, `GOSUB`, `HWI2C`, `SWI2C`, etc.) and `"String"` literals via `syntaxcolor.ini`.
- **Right-Click Copy:** Selecting text in either Send or Receive and right-clicking copies it to the clipboard.
- **Separate Clear & Save:** `Clear` clears the RichEdit, history buffer, and resets `Char-Count=0`; `Save` exports the raw buffer to a file.

### 5. Status Bar
- Shows connection state (`Connected to COMx` / `Disconnected`), active settings (`9600/N/8/1`), 50% File Transfer Progress Bar, and right-aligned **`CTS`** and **`DSR`** indicators (`HIGH` Red/Yellow, `LOW` Black/Yellow).

### 6. Auto-Created Default Configs
If missing on startup, AgenticTerminal automatically creates:
- `config.ini` (serial & file-send defaults, excluding file path)
- `quickbuttons.ini`
- `syntaxcolor.ini`

---

## Compiler & Legacy Compatibility (Pentium 1 / XP SP3 to Windows 11)

AgenticTerminal is engineered with strict binary compatibility rules so a single executable runs everywhere:

- **Compiler:** 32-bit MSVCRT LLVM-MinGW (`i686-w64-mingw32-clang++.exe`) + `i686-w64-mingw32-windres.exe`
- **Target Architecture & Instruction Set:** `-std=c++17 -O2 -march=pentium -fno-exceptions -fno-rtti -nostdlib`
- **PE Subsystem:** `-Wl,--subsystem,windows:5.01` with custom CRT-free entry point `-Wl,-e,_wWinMainCRTStartup@0`
- **OS-Only Linking:** Links exclusively against standard Windows OS DLLs (`KERNEL32.dll`, `GDI32.dll`, `USER32.dll`, `COMCTL32.dll`, `COMDLG32.DLL`, `ADVAPI32.dll`, `msvcrt.dll`) — **zero** `libstdc++`, `libc++`, `libwinpthread`, or UCRT (`api-ms-win-crt-*`) dependencies.
- **Verified Clean via `llvm-objdump.exe`:**
  - `PE32`, `MajorSubsystemVersion 5`, `MinorSubsystemVersion 1` (**Windows XP SP3 `0x0501`** ceiling; zero Vista+ kernel/user imports)
  - **Zero** post-Pentium instructions (`cmov*`, `xmm*` SSE/SSE2, `ymm*` AVX, `sysenter`)
  - **Tested:** Verified from **Windows XP SP3 (32-bit)** / **Pentium I** compatibility checks up to **Windows 11 (64-bit via WOW64)**.

---

## Quick Start & External IPC Integration

Run `builds/exe/agenticterminal.exe` directly — no installation required.

To control AgenticTerminal from Python or PowerShell, see [externalprogramintegration.md](externalprogramintegration.md).

```powershell
# PowerShell (built-in, no Python required)
$pipe = New-Object System.IO.Pipes.NamedPipeClientStream(".", "AgenticTerminalIPC", [System.IO.Pipes.PipeDirection]::InOut)
$pipe.Connect(3000)
$w = New-Object System.IO.StreamWriter($pipe); $w.AutoFlush = $true
$r = New-Object System.IO.StreamReader($pipe)
$w.WriteLine("STATUS")
$r.ReadLine()
$pipe.Dispose()
```

```powershell
# Python CLI (zero external packages)
python builds\exe\agenticterminal_client.py PING
python builds\exe\agenticterminal_client.py STATUS
python builds\exe\agenticterminal_client.py "SET_BAUD 115200"
python builds\exe\agenticterminal_client.py CONNECT
```

---

## Building from Source

Using VS Code (`Ctrl+Shift+B` with [.vscode/tasks.json](.vscode/tasks.json)) or PowerShell:

```powershell
i686-w64-mingw32-windres.exe -i source\resource.rc -o builds\exe\resource.o -O coff

i686-w64-mingw32-clang++.exe -std=c++17 -O2 -march=pentium -fno-exceptions -fno-rtti -nostdlib `
  -D_WIN32_WINNT=0x0501 -DWINVER=0x0501 -DNTDDI_VERSION=0x05010300 -DUNICODE -D_UNICODE `
  -Wall -Wextra "-Wl,--subsystem,windows:5.01" "-Wl,-e,_wWinMainCRTStartup@0" `
  source\config.cpp source\ipc.cpp source\main.cpp source\serial.cpp source\terminal_ui.cpp `
  builds\exe\resource.o -o builds\exe\agenticterminal.exe `
  -lkernel32 -lgdi32 -luser32 -lcomctl32 -lcomdlg32 -lshell32 -ladvapi32 -lws2_32 -lmsvcrt
```

---

## Repository Structure

```text
├── .vscode/
│   ├── c_cpp_properties.json
│   └── tasks.json
├── builds/
│   └── exe/
│       ├── agenticterminal.exe          # Standalone 32-bit XP-to-11 binary
│       └── agenticterminal_client.py    # Zero-dependency Python IPC client
├── docs/
│   └── architecture.png                 # AI Agent + Human parallel workflow diagram
├── source/
│   ├── common.h
│   ├── config.h / config.cpp            # config.ini, quickbuttons.ini, syntaxcolor.ini
│   ├── ipc.h / ipc.cpp                  # Named Pipe IPC server (\\.\pipe\AgenticTerminalIPC)
│   ├── main.cpp                         # Win32 GUI, layout, owner-draw controls, IPC dispatcher
│   ├── serial.h / serial.cpp            # Overlapped COM I/O & file transfer integrity engine
│   ├── terminal_ui.h / terminal_ui.cpp  # RichEdit panes, shaded HEX, syntax highlighting
│   ├── resource.rc                      # Embedded icon, PNG logo, and VERSIONINFO
│   ├── Terminal_Ai.ico
│   └── clogo_Trans150_40.png
├── externalprogramintegration.md        # Full IPC command & API reference
├── .gitignore
├── LICENSE
└── README.md
```

---

## License & Commercial Use

**Copyright © 2026 Sadat Hussain**

- **Personal, Educational & Non-Commercial Use:** Free to use, study, and modify under the terms of the [LICENSE](LICENSE) file.
- **Commercial Use Not Allowed:** Commercial use, resale, bundling in commercial products, or commercial organizational use is **prohibited** without prior written permission.
- **Commercial Licensing Contact:** Sadat Hussain — `sadat007@yahoo.com`

