# AgenticTerminal External Program Integration Guide

AgenticTerminal includes a built-in **Windows Named Pipe IPC Server** (`\\.\pipe\AgenticTerminalIPC`) so external Windows programs—such as **Antigravity IDE**, **Python scripts**, **PowerShell**, or **C/C++ applications**—can configure, control, and query the running AgenticTerminal instance in real time.

---

## 1. Architecture & Protocol

- **Named Pipe Path:** `\\.\pipe\AgenticTerminalIPC`
- **Transport:** Byte-stream duplex pipe (`PIPE_TYPE_BYTE | PIPE_READMODE_BYTE`), newline-delimited (`\n`) ASCII request/response.
- **Thread Safety:** Commands are received by a background listener thread (`source/ipc.cpp`) and dispatched synchronously onto the Win32 UI thread (`WM_APP_IPC_CMD`), keeping the GUI, RichEdit buffers, and serial port handles thread-safe.
- **Response Format:**
  - Success: `OK` or `OK <KEY>=<VALUE> ...` followed by `\n`
  - Error: `ERR <message>` followed by `\n`

---

## 2. Quick Start with Python (`agenticterminal_client.py`)

A zero-dependency Python 3 client is provided at `builds/exe/agenticterminal_client.py`.

### Command-Line Usage

```powershell
# Check connection & full status
python builds\exe\agenticterminal_client.py PING
python builds\exe\agenticterminal_client.py STATUS

# Scan and configure COM port
python builds\exe\agenticterminal_client.py SCAN
python builds\exe\agenticterminal_client.py "SET_PORT COM3"
python builds\exe\agenticterminal_client.py "SET_BAUD 115200"
python builds\exe\agenticterminal_client.py CONNECT

# Send data & read received buffer
python builds\exe\agenticterminal_client.py "SEND_TEXT AT"
python builds\exe\agenticterminal_client.py GET_RECV_BUF
```

### Python Script Usage

```python
import time
from agenticterminal_client import AgenticTerminalClient

ht = AgenticTerminalClient()

# 1. Configure and connect
print(ht.scan())
print(ht.set_port("COM3"))
print(ht.set_baud(115200))
print(ht.set_parity("None"))
print(ht.set_databits(8))
print(ht.set_stopbits("1"))
print(ht.connect())

# 2. Control RTS / DTR and check CTS / DSR
ht.set_rts("LOW")
ht.set_dtr("HIGH")
print(ht.get_cts(), ht.get_dsr())

# 3. Send a file with integrity checks and poll progress
ht.clear_all()
ht.set_file(r"C:\firmware\commands.txt")
ht.set_char_delay(0)
ht.set_line_delay(20)
ht.set_endline("CRLF")
ht.set_okay(True, "OK")
ht.set_error(True, "ERROR")
ht.set_verify_line(True)
print(ht.send_file())

while True:
    st = ht.file_status()
    print(st)
    if "SENDING=0" in st:
        break
    time.sleep(0.5)

# 4. Save logs
ht.save_recv(r"C:\logs\rx_capture.txt")
```

---

## 3. Complete Command Reference

### Discovery & Status

| Command | Description | Example Response |
|---|---|---|
| `PING` | Health check | `OK PONG` |
| `SCAN` | Re-scan available free COM ports | `OK PORTS=COM3,COM11` |
| `STATUS` | Full serial, modem, counter, and file status | `OK CONNECTED=1 PORT=COM3 BAUD=115200 DATA=8 RTS=HIGH DTR=HIGH CTS=HIGH DSR=HIGH SENT=42 RECV=128 FILE_SENDING=0 FILE_PCT=0 FILE_REM=0 FILE_ERR=NONE` |

### Connection & Serial Settings

| Command | Arguments | Description |
|---|---|---|
| `SET_PORT <port>` | `COM1`, `COM3`, etc. | Select COM port in dropdown |
| `SET_BAUD <rate>` | `110`..`256000` | Select baud rate (`9600`, `115200`, etc.) |
| `SET_PARITY <mode>` | `None`, `Odd`, `Even`, `Mark`, `Space` | Set parity |
| `SET_DATABITS <bits>` | `7`, `8`, `7-bit`, `8-bit` | Set data bits |
| `SET_STOPBITS <stop>` | `1`, `1.5`, `2` | Set stop bits |
| `SET_FLOW <mode>` | `None`, `RTS/CTS`, `XON/XOFF`, `DTR/DSR` | Set flow control |
| `SET_AUTOCONN <0\|1>` | `0` or `1` | Toggle `Auto-Con/Dis` checkbox |
| `CONNECT` | — | Save `config.ini` and connect to selected COM port |
| `DISCONNECT` | — | Disconnect from COM port |
| `UPDATE` | — | Save `config.ini` and reconnect on the fly with updated settings |

### Modem Control & Input Lines

> **Note:** `RTS`, `DTR`, `CTS`, and `DSR` strings match the AgenticTerminal front-end display (`HIGH` = Red / UP, `LOW` = Black / Down).

| Command | Description | Example Response |
|---|---|---|
| `SET_RTS <HIGH\|LOW>` | Set RTS button/line (`HIGH`/`1` or `LOW`/`0`) | `OK RTS=LOW` |
| `SET_DTR <HIGH\|LOW>` | Set DTR button/line (`HIGH`/`1` or `LOW`/`0`) | `OK DTR=HIGH` |
| `GET_CTS` | Poll current CTS input state | `OK CTS=HIGH` or `OK CTS=LOW` |
| `GET_DSR` | Poll current DSR input state | `OK DSR=HIGH` or `OK DSR=LOW` |

### Sending Data & Quick Buttons

| Command | Description | Example Response |
|---|---|---|
| `SEND_TEXT <text>` | Send `<text>` followed by the configured EndLine (`CR`/`LF`/`CRLF`/`LFCR`) | `OK SENT=4` |
| `SEND_RAW <escaped>` | Send raw bytes supporting `\r`, `\n`, `\t`, `\\`, and `\xHH` (e.g., `SEND_RAW \x03` for `Ctrl+C`) | `OK SENT=1` |
| `QUICK_BUTTON <1..10>` | Trigger Quick Button 1–10 from `quickbuttons.ini` | `OK QUICK_BUTTON=1` |

### File Transfer

| Command | Description | Example Response |
|---|---|---|
| `SET_FILE <path>` | Set local file path for sending | `OK FILE=C:\test.txt` |
| `SET_CHAR_DELAY <ms>` | Set inter-character delay in ms | `OK CHAR_DELAY=0` |
| `SET_LINE_DELAY <ms>` | Set inter-line delay in ms | `OK LINE_DELAY=10` |
| `SET_ENDLINE <mode>` | `CR`, `LF`, `CRLF`, or `LFCR` | `OK ENDLINE=CRLF` |
| `SET_OKAY <0\|1> [code]` | Enable/disable OKAY reply check and optional code | `OK OKAY=1` |
| `SET_ERROR <0\|1> [code]` | Enable/disable ERROR reply check and optional code | `OK ERROR=1` |
| `SET_VERIFY_LINE <0\|1>` | Enable/disable case-insensitive echo verification | `OK VERIFY_LINE=1` |
| `SEND_FILE` | Start sending the selected file | `OK SENDING` |
| `STOP_FILE` | Abort an active file transfer | `OK STOPPED` |
| `FILE_STATUS` | Query upload progress (`PCT`, `REM`, `ETA` in seconds, and `ERROR`) | `OK SENDING=1 PCT=45 REM=55 ETA=12 ERROR=NONE` |

### Buffers & Logs

| Command | Description | Example Response |
|---|---|---|
| `CLEAR_SEND` | Clear Send RichEdit, Send buffer, and reset Send `Char-Count=0` | `OK CLEARED_SEND` |
| `CLEAR_RECV` | Clear Receive RichEdit, Receive buffer, and reset Receive `Char-Count=0` | `OK CLEARED_RECV` |
| `CLEAR_ALL` | Clear both Send and Receive panes, buffers, and counters | `OK CLEARED_ALL` |
| `SAVE_SEND <path>` | Save Send history buffer to `<path>` | `OK SAVED_SEND` |
| `SAVE_RECV <path>` | Save Receive history buffer to `<path>` | `OK SAVED_RECV` |
| `GET_SEND_BUF` | Read escaped Send buffer (`\r`, `\n`, `\t`, `\xHH`) | `OK DATA=AT\r\n` |
| `GET_RECV_BUF` | Read escaped Receive buffer (`\r`, `\n`, `\t`, `\xHH`) | `OK DATA=OK\r\n` |

---

## 4. Direct Access from Other Languages

### PowerShell

```powershell
$pipe = New-Object System.IO.Pipes.NamedPipeClientStream(".", "AgenticTerminalIPC", [System.IO.Pipes.PipeDirection]::InOut)
$pipe.Connect(2000)
$writer = New-Object System.IO.StreamWriter($pipe)
$reader = New-Object System.IO.StreamReader($pipe)
$writer.AutoFlush = $true
$writer.WriteLine("STATUS")
$reader.ReadLine()
$pipe.Dispose()
```

### C / C++ (Win32 API, XP SP3 to Windows 11)

```cpp
HANDLE hPipe = CreateFileW(
    L"\\\\.\\pipe\\AgenticTerminalIPC",
    GENERIC_READ | GENERIC_WRITE,
    0, NULL, OPEN_EXISTING, 0, NULL
);
if (hPipe != INVALID_HANDLE_VALUE) {
    const char* cmd = "STATUS\n";
    DWORD bw = 0, br = 0;
    char resp[4096] = {0};
    WriteFile(hPipe, cmd, (DWORD)strlen(cmd), &bw, NULL);
    ReadFile(hPipe, resp, sizeof(resp) - 1, &br, NULL);
    CloseHandle(hPipe);
}
```
