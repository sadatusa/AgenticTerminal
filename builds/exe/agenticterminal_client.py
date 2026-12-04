r"""
AgenticTerminal Named Pipe IPC Client (Zero external dependencies, Python 3.x)
Connects to running AgenticTerminal instance at \\.\pipe\AgenticTerminalIPC

Usage from Python:
    from agenticterminal_client import AgenticTerminalClient
    at = AgenticTerminalClient()
    print(at.status())
    at.set_port("COM3")
    at.set_baud(115200)
    at.connect()
    at.send_text("AT")
    print(at.get_recv_buf())

Usage from CLI:
    python agenticterminal_client.py STATUS
    python agenticterminal_client.py "SET_BAUD 115200"
"""

import sys

PIPE_PATH = r"\\.\pipe\AgenticTerminalIPC"


class AgenticTerminalClient:
    def __init__(self, pipe_path: str = PIPE_PATH):
        self.pipe_path = pipe_path

    def send_cmd(self, command: str) -> str:
        with open(self.pipe_path, "r+b", buffering=0) as pipe:
            pipe.write((command.rstrip("\r\n") + "\n").encode("ascii", errors="replace"))
            resp = b""
            while True:
                ch = pipe.read(1)
                if not ch or ch == b"\n":
                    break
                resp += ch
            return resp.decode("ascii", errors="replace").rstrip("\r\n")

    def ping(self) -> str: return self.send_cmd("PING")
    def scan(self) -> str: return self.send_cmd("SCAN")
    def status(self) -> str: return self.send_cmd("STATUS")

    def set_port(self, port: str) -> str: return self.send_cmd(f"SET_PORT {port}")
    def set_baud(self, baud: int) -> str: return self.send_cmd(f"SET_BAUD {baud}")
    def set_parity(self, parity: str) -> str: return self.send_cmd(f"SET_PARITY {parity}")
    def set_databits(self, bits: int) -> str: return self.send_cmd(f"SET_DATABITS {bits}")
    def set_stopbits(self, stop: str) -> str: return self.send_cmd(f"SET_STOPBITS {stop}")
    def set_flow(self, flow: str) -> str: return self.send_cmd(f"SET_FLOW {flow}")
    def set_autoconn(self, enabled: bool) -> str: return self.send_cmd(f"SET_AUTOCONN {1 if enabled else 0}")

    def connect(self) -> str: return self.send_cmd("CONNECT")
    def disconnect(self) -> str: return self.send_cmd("DISCONNECT")
    def update(self) -> str: return self.send_cmd("UPDATE")

    def set_rts(self, state: str) -> str: return self.send_cmd(f"SET_RTS {state}")
    def set_dtr(self, state: str) -> str: return self.send_cmd(f"SET_DTR {state}")
    def get_cts(self) -> str: return self.send_cmd("GET_CTS")
    def get_dsr(self) -> str: return self.send_cmd("GET_DSR")

    def send_text(self, text: str) -> str: return self.send_cmd(f"SEND_TEXT {text}")
    def send_raw(self, escaped: str) -> str: return self.send_cmd(f"SEND_RAW {escaped}")
    def quick_button(self, num: int) -> str: return self.send_cmd(f"QUICK_BUTTON {num}")

    def set_file(self, path: str) -> str: return self.send_cmd(f"SET_FILE {path}")
    def set_char_delay(self, ms: int) -> str: return self.send_cmd(f"SET_CHAR_DELAY {ms}")
    def set_line_delay(self, ms: int) -> str: return self.send_cmd(f"SET_LINE_DELAY {ms}")
    def set_endline(self, mode: str) -> str: return self.send_cmd(f"SET_ENDLINE {mode}")
    def set_okay(self, enabled: bool, code: str = "") -> str:
        return self.send_cmd(f"SET_OKAY {1 if enabled else 0} {code}".strip())
    def set_error(self, enabled: bool, code: str = "") -> str:
        return self.send_cmd(f"SET_ERROR {1 if enabled else 0} {code}".strip())
    def set_verify_line(self, enabled: bool) -> str: return self.send_cmd(f"SET_VERIFY_LINE {1 if enabled else 0}")

    def send_file(self) -> str: return self.send_cmd("SEND_FILE")
    def stop_file(self) -> str: return self.send_cmd("STOP_FILE")
    def file_status(self) -> str: return self.send_cmd("FILE_STATUS")

    def clear_send(self) -> str: return self.send_cmd("CLEAR_SEND")
    def clear_recv(self) -> str: return self.send_cmd("CLEAR_RECV")
    def clear_all(self) -> str: return self.send_cmd("CLEAR_ALL")
    def save_send(self, path: str) -> str: return self.send_cmd(f"SAVE_SEND {path}")
    def save_recv(self, path: str) -> str: return self.send_cmd(f"SAVE_RECV {path}")
    def get_send_buf(self) -> str: return self.send_cmd("GET_SEND_BUF")
    def get_recv_buf(self) -> str: return self.send_cmd("GET_RECV_BUF")


if __name__ == "__main__":
    if len(sys.argv) < 2:
        print("Usage: python agenticterminal_client.py <COMMAND ...>")
        sys.exit(1)
    client = AgenticTerminalClient()
    print(client.send_cmd(" ".join(sys.argv[1:])))
