#!/usr/bin/env python3
"""Watch host/slave UART for joined SPI OTA milestones (lab gate for finish-slave-idf-port).

Does not flash. Connect the gateway serials, then:

  python3 scripts/lab-slave-ota-watch.py --host /dev/ttyACMx --slave /dev/ttyACMy

Exit 0 if BEGIN ACK + commit patterns appear within --timeout-sec; else 1.
"""

from __future__ import annotations

import argparse
import re
import sys
import threading
import time
from pathlib import Path

try:
    import serial
except ImportError:
    print("pyserial required: pip install pyserial", file=sys.stderr)
    sys.exit(2)


HOST_BEGIN_QUEUED = re.compile(r"Slave firmware begin queued", re.I)
HOST_BEGIN_ACKED = re.compile(r"Slave firmware begin acked", re.I)
HOST_COMMIT_OR_STREAM = re.compile(
    r"Slave firmware (image committed|begin acked, sending image)|Host firmware written",
    re.I,
)
SLAVE_BEGIN_ACCEPTED = re.compile(r"Slave firmware begin accepted", re.I)
SLAVE_BEGIN_READY = re.compile(r"Slave firmware begin ready", re.I)
SLAVE_COMMITTED = re.compile(r"Slave firmware image committed", re.I)


class LineTap:
    def __init__(self, label: str) -> None:
        self.label = label
        self.lines: list[str] = []
        self.lock = threading.Lock()

    def add(self, line: str) -> None:
        with self.lock:
            self.lines.append(line)
            print(f"[{self.label}] {line}", flush=True)

    def snapshot(self) -> str:
        with self.lock:
            return "\n".join(self.lines)


def reader(port: str, baud: int, tap: LineTap, stop: threading.Event) -> None:
    try:
        ser = serial.Serial(port, baud, timeout=0.2)
    except Exception as exc:  # noqa: BLE001 — lab helper surfaces open errors
        tap.add(f"OPEN_FAIL {exc}")
        return
    buf = ""
    try:
        while not stop.is_set():
            chunk = ser.read(512)
            if not chunk:
                continue
            buf += chunk.decode("utf-8", errors="replace")
            while "\n" in buf:
                line, buf = buf.split("\n", 1)
                line = line.strip("\r")
                if line:
                    tap.add(line)
    finally:
        ser.close()


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--host", required=True, help="Host UART device")
    parser.add_argument("--slave", default=None, help="Optional slave UART device")
    parser.add_argument("--baud", type=int, default=921600)
    parser.add_argument("--timeout-sec", type=float, default=300.0)
    args = parser.parse_args()

    stop = threading.Event()
    host_tap = LineTap("host")
    threads = [
        threading.Thread(
            target=reader, args=(args.host, args.baud, host_tap, stop), daemon=True
        )
    ]
    slave_tap = None
    if args.slave:
        slave_tap = LineTap("slave")
        threads.append(
            threading.Thread(
                target=reader, args=(args.slave, args.baud, slave_tap, stop), daemon=True
            )
        )
    for thread in threads:
        thread.start()

    print(
        f"Watching OTA logs for {args.timeout_sec:.0f}s. Start joined update on the device.",
        flush=True,
    )
    deadline = time.time() + args.timeout_sec
    ok = False
    try:
        while time.time() < deadline:
            host_text = host_tap.snapshot()
            slave_text = slave_tap.snapshot() if slave_tap else ""
            begin_acked = bool(HOST_BEGIN_ACKED.search(host_text)) or bool(
                SLAVE_BEGIN_READY.search(slave_text)
            )
            committed = bool(HOST_COMMIT_OR_STREAM.search(host_text)) or bool(
                SLAVE_COMMITTED.search(slave_text)
            )
            if begin_acked and committed:
                ok = True
                break
            # Soft progress: show once begin is seen
            if HOST_BEGIN_QUEUED.search(host_text) or SLAVE_BEGIN_ACCEPTED.search(
                slave_text
            ):
                pass
            time.sleep(0.5)
    finally:
        stop.set()
        for thread in threads:
            thread.join(timeout=1.0)

    if ok:
        print("OK: saw BEGIN ACK and commit/stream progress")
        return 0
    print("FAIL: timed out waiting for BEGIN ACK + commit/stream markers", file=sys.stderr)
    Path("lab-slave-ota-watch.host.log").write_text(host_tap.snapshot(), encoding="utf-8")
    if slave_tap is not None:
        Path("lab-slave-ota-watch.slave.log").write_text(
            slave_tap.snapshot(), encoding="utf-8"
        )
    return 1


if __name__ == "__main__":
    sys.exit(main())
