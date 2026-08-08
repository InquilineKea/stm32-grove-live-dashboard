#!/usr/bin/env python3
import json
import os
import queue
import re
import select
import termios
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

ROOT = Path(__file__).resolve().parent
PORTS = {
    "stm32": "/dev/cu.usbmodem11303",
    "seeeduino": "/dev/cu.usbmodem11201",
}
state = {
    name: {"connected": False, "port": port, "last": "Waiting for serial data…", "lines": []}
    for name, port in PORTS.items()
}
state["stm32"].update({"probe": None, "ambient": None, "minimum": None, "maximum": None,
                        "analog": [], "digital": "", "i2c": []})
state["seeeduino"].update({"air_raw": None, "air_volts": None, "analog": {},
                            "fm": "Scanning…", "heelight": "I²C-only mode", "i2c": [],
                            "digital": "", "piezo_min": None, "piezo_max": None,
                            "piezo_delta": None, "buzzer": "OFF"})
subscribers = []
lock = threading.Lock()


def publish():
    with lock:
        payload = json.dumps(state, separators=(",", ":"))
        dead = []
        for q in subscribers:
            try:
                q.put_nowait(payload)
            except queue.Full:
                dead.append(q)
        for q in dead:
            subscribers.remove(q)


def parse_line(board, line):
    with lock:
        board_state = state[board]
        board_state["last"] = line
        board_state["updated"] = time.time()
        board_state["lines"] = (board_state["lines"] + [line])[-80:]
        if board == "seeeduino":
            match = re.search(r"AIR_QUALITY A0=(\d+) \(([\d.]+)V", line)
            if match:
                board_state["air_raw"] = int(match.group(1))
                board_state["air_volts"] = float(match.group(2))
            for channel, raw, volts in re.findall(r"A([0-3]) raw=(\d+) volts=([\d.]+)", line):
                board_state["analog"][channel] = {"raw": int(raw), "volts": float(volts)}
            if line.startswith("FM_RECEIVER"):
                board_state["fm"] = line.replace("FM_RECEIVER ", "", 1)
            match = re.match(r"I2C_DEVICE address=(0x[0-9A-Fa-f]{2}) name=(.+)", line)
            if match:
                item = f"{match.group(1)} {match.group(2)}"
                if item not in board_state["i2c"]:
                    board_state["i2c"] = (board_state["i2c"] + [item])[-32:]
                if "FM Receiver" in match.group(2):
                    board_state["fm"] = f"detected at {match.group(1)}"
            if line.startswith("HEELIGHT"):
                board_state["heelight"] = line
            match = re.match(r"CLOUD_DIGITAL D4-D12=([01]{9})", line)
            if match:
                board_state["digital"] = match.group(1)
            match = re.match(r"PIEZO A3 min=(\d+) max=(\d+) delta=(\d+)", line)
            if match:
                board_state["piezo_min"] = int(match.group(1))
                board_state["piezo_max"] = int(match.group(2))
                board_state["piezo_delta"] = int(match.group(3))
            match = re.match(r"BUZZER D5=(ON|OFF)", line)
            if match:
                board_state["buzzer"] = match.group(1)
        else:
            match = re.search(r"TEMP probe=([-\d.]+)C ambient=([-\d.]+)C min=([-\d.]+)C max=([-\d.]+).*A0-A3=([\d,]+).*D2-D8=([01]+)", line)
            if match:
                try:
                    board_state["probe"] = float(match.group(1))
                    board_state["ambient"] = float(match.group(2))
                    board_state["minimum"] = float(match.group(3))
                    board_state["maximum"] = float(match.group(4))
                    board_state["analog"] = [int(x) for x in match.group(5).split(",")]
                    board_state["digital"] = match.group(6)
                except ValueError:
                    pass  # Ignore a line corrupted while the USB serial port reconnects.
            match = re.match(r"0x([0-9A-Fa-f]{2})\s+(.+)", line)
            if match:
                item = f"0x{match.group(1).upper()} {match.group(2)}"
                if item not in board_state["i2c"]:
                    board_state["i2c"] = (board_state["i2c"] + [item])[-24:]
    publish()


def configure_serial(fd):
    attrs = termios.tcgetattr(fd)
    attrs[0] = 0
    attrs[1] = 0
    attrs[2] = termios.CS8 | termios.CREAD | termios.CLOCAL
    attrs[3] = 0
    attrs[4] = termios.B115200
    attrs[5] = termios.B115200
    attrs[6][termios.VMIN] = 0
    attrs[6][termios.VTIME] = 1
    termios.tcsetattr(fd, termios.TCSANOW, attrs)


def serial_reader(board, port):
    buffer = b""
    while True:
        fd = None
        try:
            fd = os.open(port, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
            configure_serial(fd)
            with lock:
                state[board]["connected"] = True
            publish()
            while True:
                ready, _, _ = select.select([fd], [], [], 1.0)
                if not ready:
                    continue
                chunk = os.read(fd, 4096)
                if not chunk:
                    raise OSError("serial device closed")
                buffer += chunk
                while b"\n" in buffer:
                    raw, buffer = buffer.split(b"\n", 1)
                    line = raw.decode("utf-8", "replace").strip()
                    if line:
                        parse_line(board, line)
        except (OSError, termios.error):
            with lock:
                state[board]["connected"] = False
            publish()
            time.sleep(1)
        finally:
            if fd is not None:
                os.close(fd)


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *_):
        pass

    def do_GET(self):
        if self.path == "/":
            data = (ROOT / "dashboard.html").read_bytes()
            self.send_response(200)
            self.send_header("Content-Type", "text/html; charset=utf-8")
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)
        elif self.path == "/status.json":
            with lock:
                data = json.dumps(state).encode()
            self.send_response(200)
            self.send_header("Content-Type", "application/json")
            self.send_header("Access-Control-Allow-Origin", "*")
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)
        elif self.path == "/events":
            q = queue.Queue(maxsize=4)
            with lock:
                subscribers.append(q)
                initial = json.dumps(state, separators=(",", ":"))
            self.send_response(200)
            self.send_header("Content-Type", "text/event-stream")
            self.send_header("Cache-Control", "no-cache")
            self.send_header("Connection", "keep-alive")
            self.end_headers()
            try:
                self.wfile.write(f"data:{initial}\n\n".encode())
                self.wfile.flush()
                while True:
                    try:
                        data = q.get(timeout=15)
                        self.wfile.write(f"data:{data}\n\n".encode())
                    except queue.Empty:
                        self.wfile.write(b": keepalive\n\n")
                    self.wfile.flush()
            except (BrokenPipeError, ConnectionResetError):
                pass
            finally:
                with lock:
                    if q in subscribers:
                        subscribers.remove(q)
        else:
            self.send_error(404)


if __name__ == "__main__":
    for board, port in PORTS.items():
        threading.Thread(target=serial_reader, args=(board, port), daemon=True).start()
    print("Live Grove dashboard: http://127.0.0.1:8766", flush=True)
    ThreadingHTTPServer(("127.0.0.1", 8766), Handler).serve_forever()
