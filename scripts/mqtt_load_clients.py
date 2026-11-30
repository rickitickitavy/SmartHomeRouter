#!/usr/bin/env python3
"""Multi-client MQTT load tool for router payload tests.

Modes:
  1) Count mode (--clients + --topic):
       Opens N concurrent MQTT clients. Each client publishes random ON/OFF
       to --topic every --interval-sec, and also on any message to
       homeassistant/status.
  2) Devices mode (--devices):
       Loads an imported devices JSON list, keeps only transport=mqtt entries
       with a non-empty state topic, ignores --clients/--topic, and opens one
       client per such device. Each client publishes type-appropriate random
       payloads to that device's state topic on the same interval / status
       triggers. On connect, also publishes "online" to availability when set.

Requires paho-mqtt. On Debian/Ubuntu use a venv:

  python3 -m venv scripts/.venv-mqtt-load
  scripts/.venv-mqtt-load/bin/pip install paho-mqtt

Examples:
  scripts/.venv-mqtt-load/bin/python scripts/mqtt_load_clients.py \\
    --host 192.168.4.250 --port 1883 --clients 24 --interval-sec 1 \\
    --topic z2m/loadtest/set

  scripts/.venv-mqtt-load/bin/python scripts/mqtt_load_clients.py \\
    --host 192.168.4.250 --port 1883 --interval-sec 1 \\
    --devices /path/to/devices.json
"""

from __future__ import annotations

import argparse
import json
import random
import re
import signal
import sys
import threading
import time
from dataclasses import dataclass
from typing import Any, Dict, List, Optional

try:
    import paho.mqtt.client as mqtt
except ImportError:
    sys.stderr.write("Missing dependency: pip install paho-mqtt\n")
    raise SystemExit(1)

STATUS_TOPIC = "homeassistant/status"
PAYLOADS_ON_OFF = ("ON", "OFF")


def _make_client(client_id: str) -> mqtt.Client:
    # paho-mqtt 2.x requires CallbackAPIVersion; 1.x does not.
    if hasattr(mqtt, "CallbackAPIVersion"):
        return mqtt.Client(
            callback_api_version=mqtt.CallbackAPIVersion.VERSION2,
            client_id=client_id,
        )
    return mqtt.Client(client_id=client_id)


def _safe_client_id_fragment(text: str, max_len: int = 24) -> str:
    cleaned = re.sub(r"[^A-Za-z0-9_-]+", "-", text.strip())[:max_len].strip("-")
    return cleaned or "dev"


@dataclass(frozen=True)
class EmulatedDevice:
    index: int
    name: str
    device_type: str
    state_topic: str
    availability_topic: str
    channels: int


def load_mqtt_devices(path: str) -> List[EmulatedDevice]:
    with open(path, "r", encoding="utf-8") as handle:
        raw = json.load(handle)
    if not isinstance(raw, list):
        raise ValueError("devices config must be a JSON array of device objects")

    devices: List[EmulatedDevice] = []
    for item in raw:
        if not isinstance(item, dict):
            continue
        transport = str(item.get("transport") or "").strip().lower()
        if transport != "mqtt":
            continue
        state_topic = str(item.get("state") or "").strip()
        if not state_topic:
            continue
        name = str(item.get("name") or state_topic).strip() or state_topic
        device_type = str(item.get("type") or "onOff").strip() or "onOff"
        availability = str(item.get("availability") or "").strip()
        try:
            channels = int(item.get("channels") or 1)
        except (TypeError, ValueError):
            channels = 1
        if channels < 1:
            channels = 1
        devices.append(
            EmulatedDevice(
                index=len(devices),
                name=name,
                device_type=device_type,
                state_topic=state_topic,
                availability_topic=availability,
                channels=channels,
            )
        )
    return devices


def payload_for_device_type(device_type: str) -> str:
    kind = (device_type or "").strip()
    if kind in ("onOff", "binaryInput", "iasZone"):
        return random.choice(PAYLOADS_ON_OFF)
    if kind == "temperatureMeasurement":
        return f"{random.uniform(-20.0, 40.0):.2f}"
    if kind == "pressureMeasurement":
        return f"{random.uniform(0.5, 6.0):.2f}"
    if kind == "userData":
        # Mixed payload shapes keep the router busy without needing field schema.
        if random.random() < 0.5:
            return random.choice(PAYLOADS_ON_OFF)
        return json.dumps({"value": round(random.uniform(0.0, 100.0), 2)})
    # Fallback for unknown MQTT device types: still send traffic.
    return random.choice(PAYLOADS_ON_OFF)


class LoadClient:
    def __init__(
        self,
        index: int,
        host: str,
        port: int,
        publish_topic: str,
        interval_sec: float,
        username: Optional[str],
        password: Optional[str],
        qos: int,
        *,
        client_id: Optional[str] = None,
        device_type: str = "onOff",
        availability_topic: str = "",
        label: str = "",
    ) -> None:
        self.index = index
        self.host = host
        self.port = port
        self.publish_topic = publish_topic
        self.interval_sec = interval_sec
        self.qos = qos
        self.device_type = device_type
        self.availability_topic = availability_topic
        self.label = label or publish_topic
        self.client_id = client_id or f"load-{index}-{int(time.time()) % 100000}"
        self._stop = threading.Event()
        self._publish_lock = threading.Lock()
        self._client = _make_client(self.client_id)
        if username is not None:
            self._client.username_pw_set(username, password or "")
        self._client.on_connect = self._on_connect
        self._client.on_message = self._on_message
        self._client.on_disconnect = self._on_disconnect
        self._thread: Optional[threading.Thread] = None

    def _random_payload(self) -> str:
        return payload_for_device_type(self.device_type)

    def _log_publish_error(self, message: str) -> None:
        sys.stderr.write(f"ERROR [{self.client_id}] {message}\n")
        sys.stderr.flush()

    def _publish(self, topic: str, payload: str, reason: str) -> None:
        with self._publish_lock:
            try:
                if not self._client.is_connected():
                    self._log_publish_error(
                        f"publish failed: not connected "
                        f"topic={topic} reason={reason} label={self.label!r}"
                    )
                    return
                info = self._client.publish(topic, payload, qos=self.qos)
                if info.rc != mqtt.MQTT_ERR_SUCCESS:
                    self._log_publish_error(
                        f"publish failed rc={info.rc} "
                        f"topic={topic} reason={reason} label={self.label!r} "
                        f"payload={payload!r}"
                    )
            except Exception as exc:  # noqa: BLE001 — keep other clients running
                self._log_publish_error(
                    f"publish exception: {exc} "
                    f"topic={topic} reason={reason} label={self.label!r}"
                )

    def _publish_random(self, reason: str) -> None:
        self._publish(self.publish_topic, self._random_payload(), reason)

    def _on_connect(self, client, userdata, flags, reason_code, properties=None):  # noqa: ANN001
        # VERSION1: reason_code is int; VERSION2: ReasonCode-like
        rc = int(getattr(reason_code, "value", reason_code))
        if rc != 0:
            self._log_publish_error(f"connect failed rc={rc} label={self.label!r}")
            return
        client.subscribe(STATUS_TOPIC, qos=self.qos)
        if self.availability_topic:
            self._publish(self.availability_topic, "online", "availability")
        print(
            f"[{self.client_id}] connected; sub={STATUS_TOPIC}; "
            f"state={self.publish_topic}; label={self.label!r}",
            flush=True,
        )

    def _on_message(self, client, userdata, message):  # noqa: ANN001
        # Any payload on homeassistant/status → immediate state publish.
        self._publish_random("status")

    def _on_disconnect(self, client, userdata, flags, reason_code, properties=None):  # noqa: ANN001
        if self._stop.is_set():
            return
        rc = int(getattr(reason_code, "value", reason_code))
        print(f"[{self.client_id}] disconnected rc={rc}", flush=True)

    def _interval_loop(self) -> None:
        # Stagger first publish so N clients do not fire in lockstep.
        jitter = random.uniform(0.0, min(self.interval_sec, 1.0))
        if self._stop.wait(jitter):
            return
        while not self._stop.is_set():
            self._publish_random("interval")
            # ±20% spread around --interval-sec to avoid synchronized net storms.
            delay = self.interval_sec * random.uniform(0.8, 1.2)
            if self._stop.wait(delay):
                break

    def start(self) -> None:
        self._client.connect_async(self.host, self.port, keepalive=60)
        self._client.loop_start()
        self._thread = threading.Thread(
            target=self._interval_loop,
            name=f"interval-{self.index}",
            daemon=True,
        )
        self._thread.start()

    def stop(self) -> None:
        self._stop.set()
        try:
            if self.availability_topic:
                self._publish(self.availability_topic, "offline", "availability-stop")
            self._client.loop_stop()
            self._client.disconnect()
        except Exception:  # noqa: BLE001
            pass
        if self._thread is not None:
            self._thread.join(timeout=2.0)


def parse_args(argv: Optional[List[str]] = None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description=(
            "Open MQTT clients that publish device state for router load tests. "
            "Use --clients/--topic, or --devices to emulate imported MQTT devices."
        )
    )
    parser.add_argument("--host", required=True, help="MQTT broker hostname or IP")
    parser.add_argument("--port", type=int, default=1883, help="MQTT broker port (default 1883)")
    parser.add_argument(
        "--clients",
        type=int,
        default=None,
        metavar="COUNT",
        help="Number of concurrent MQTT clients (ignored when --devices is set)",
    )
    parser.add_argument(
        "--interval-sec",
        type=float,
        required=True,
        help="Seconds between periodic state publishes per client",
    )
    parser.add_argument(
        "--topic",
        default=None,
        help="Publish topic for count mode (ignored when --devices is set)",
    )
    parser.add_argument(
        "--devices",
        default=None,
        metavar="PATH",
        help=(
            "Imported devices JSON list. Emulates only transport=mqtt devices; "
            "ignores --clients and --topic"
        ),
    )
    parser.add_argument("--username", default=None, help="Optional MQTT username")
    parser.add_argument("--password", default=None, help="Optional MQTT password")
    parser.add_argument("--qos", type=int, choices=(0, 1, 2), default=0, help="Publish/subscribe QoS")
    return parser.parse_args(argv)


def _build_clients_from_count(args: argparse.Namespace) -> List[LoadClient]:
    if args.clients is None or args.clients < 1:
        raise ValueError("--clients must be >= 1 when --devices is not set")
    if not args.topic:
        raise ValueError("--topic is required when --devices is not set")
    clients: List[LoadClient] = []
    for index in range(args.clients):
        clients.append(
            LoadClient(
                index=index,
                host=args.host,
                port=args.port,
                publish_topic=args.topic,
                interval_sec=args.interval_sec,
                username=args.username,
                password=args.password,
                qos=args.qos,
                device_type="onOff",
                label=f"count-{index}",
            )
        )
    return clients


def _build_clients_from_devices(args: argparse.Namespace) -> List[LoadClient]:
    devices = load_mqtt_devices(args.devices)
    if not devices:
        raise ValueError(f"no MQTT devices with a state topic in {args.devices}")
    clients: List[LoadClient] = []
    for device in devices:
        fragment = _safe_client_id_fragment(device.state_topic)
        clients.append(
            LoadClient(
                index=device.index,
                host=args.host,
                port=args.port,
                publish_topic=device.state_topic,
                interval_sec=args.interval_sec,
                username=args.username,
                password=args.password,
                qos=args.qos,
                client_id=f"emu-{device.index}-{fragment}-{int(time.time()) % 100000}",
                device_type=device.device_type,
                availability_topic=device.availability_topic,
                label=device.name,
            )
        )
    return clients


def main(argv: Optional[List[str]] = None) -> int:
    args = parse_args(argv)
    if args.interval_sec <= 0:
        sys.stderr.write("--interval-sec must be > 0\n")
        return 2
    if args.port < 1 or args.port > 65535:
        sys.stderr.write("--port out of range\n")
        return 2

    try:
        if args.devices:
            if args.clients is not None:
                print(
                    f"Note: --devices set; ignoring --clients={args.clients}",
                    flush=True,
                )
            if args.topic:
                print(
                    f"Note: --devices set; ignoring --topic={args.topic}",
                    flush=True,
                )
            clients = _build_clients_from_devices(args)
            mode = f"devices={args.devices}"
        else:
            clients = _build_clients_from_count(args)
            mode = f"clients={args.clients} topic={args.topic}"
    except (OSError, ValueError, json.JSONDecodeError) as exc:
        sys.stderr.write(f"{exc}\n")
        return 2

    stop_flag = threading.Event()

    def handle_signal(signum, frame):  # noqa: ANN001, ARG001
        stop_flag.set()

    signal.signal(signal.SIGINT, handle_signal)
    signal.signal(signal.SIGTERM, handle_signal)

    print(
        f"Starting {len(clients)} client(s) → {args.host}:{args.port} "
        f"mode={mode} interval={args.interval_sec}s status_sub={STATUS_TOPIC}",
        flush=True,
    )

    for load_client in clients:
        load_client.start()
        # Small connect stagger to avoid SYN/CONNECT stampede.
        time.sleep(0.02)

    print("Running. Ctrl+C to stop.", flush=True)
    while not stop_flag.wait(1.0):
        pass

    print("Stopping…", flush=True)
    for load_client in clients:
        load_client.stop()
    print("Done.", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
