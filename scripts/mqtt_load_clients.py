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
       client per such device. Payloads follow the device schema:
         - userDataFields → {v0,v1,...} brace list in field order
         - reportableData → Zigbee-shaped cl/attr/val/ep when zigbeeProtocol,
           else a typed plain value
         - otherwise type defaults (ON/OFF, floats, …)
       On connect, also publishes "online" to availability when set.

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
from dataclasses import dataclass, field
from typing import Any, Dict, List, Optional, Sequence

try:
    import paho.mqtt.client as mqtt
except ImportError:
    sys.stderr.write("Missing dependency: pip install paho-mqtt\n")
    raise SystemExit(1)

STATUS_TOPIC = "homeassistant/status"
PAYLOADS_ON_OFF = ("ON", "OFF")
USER_DATA_STRING_SAMPLES = ("idle", "run", "heat", "ok", "fault")
PARSING_CHANNEL_COUNT = 8

CLUSTER_ON_OFF = 0x0006
CLUSTER_POWER_CONFIG = 0x0001
CLUSTER_WINDOW_COVERING = 0x0102
CLUSTER_TEMPERATURE = 0x0402
CLUSTER_PRESSURE = 0x0403
CLUSTER_HUMIDITY = 0x0405
CLUSTER_IAS_ZONE = 0x0500
ATTR_MEASURED_VALUE = 0x0000
ATTR_BATTERY_PERCENTAGE = 0x0021
ATTR_IAS_ZONE_STATUS = 0x0002
ATTR_POSITION_LIFT_PERCENTAGE = 0x0008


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


def _normalize_fields(raw: Any) -> List[Dict[str, Any]]:
    if not isinstance(raw, list):
        return []
    out: List[Dict[str, Any]] = []
    for item in raw:
        if isinstance(item, dict):
            out.append(item)
    return out


@dataclass(frozen=True)
class EmulatedDevice:
    index: int
    name: str
    device_type: str
    state_topic: str
    availability_topic: str
    channels: int
    zigbee_protocol: bool = False
    user_data_fields: List[Dict[str, Any]] = field(default_factory=list)
    reportable_data: List[Dict[str, Any]] = field(default_factory=list)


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
        raw_channels = item.get("channels")
        try:
            channels = int(raw_channels) if raw_channels not in (None, "") else 1
        except (TypeError, ValueError):
            channels = 1
        if channels < 0:
            channels = 1
        devices.append(
            EmulatedDevice(
                index=len(devices),
                name=name,
                device_type=device_type,
                state_topic=state_topic,
                availability_topic=availability,
                channels=channels,
                zigbee_protocol=bool(item.get("zigbeeProtocol")),
                user_data_fields=_normalize_fields(item.get("userDataFields")),
                reportable_data=_normalize_fields(item.get("reportableData")),
            )
        )
    return devices


def _typed_random_value(value_type: str) -> str:
    kind = (value_type or "").strip().lower()
    if kind == "bool":
        return random.choice(("true", "false", "ON", "OFF"))
    if kind == "int":
        return str(random.randint(0, 1000))
    if kind == "float":
        return f"{random.uniform(-20.0, 100.0):.2f}"
    if kind == "string":
        return random.choice(USER_DATA_STRING_SAMPLES)
    return f"{random.uniform(0.0, 100.0):.2f}"


def payload_from_user_data_fields(fields: Sequence[Dict[str, Any]]) -> str:
    # Spec: {v0,v1,...} in userDataFields order; empty/NULL allowed for null slots.
    parts: List[str] = []
    for field_def in fields:
        if bool(field_def.get("nullable")) and random.random() < 0.1:
            parts.append(random.choice(("", "NULL")))
            continue
        parts.append(_typed_random_value(str(field_def.get("type") or "string")))
    return "{" + ",".join(parts) + "}"


def _parse_id_token(value: Any, default: int = 0) -> int:
    if isinstance(value, int):
        return value & 0xFFFF
    text = str(value or "").strip()
    if not text:
        return default
    try:
        return int(text, 0) & 0xFFFF
    except ValueError:
        match = re.match(r"0x([0-9a-fA-F]+)", text)
        if match:
            return int(match.group(1), 16) & 0xFFFF
    return default


def _random_zcl_reportable_raw(row: Dict[str, Any]) -> str:
    """Return a raw ZCL integer string for a reportable row.

    The router's zigbeeProtocol parser expects raw ZCL values (temperature and
    humidity in hundredths, pressure in tenths, etc.), not human floats.
    """
    cluster = _parse_id_token(row.get("cluster", row.get("cl")), 0)
    attribute = _parse_id_token(
        row.get("attribute", row.get("attr", row.get("attrId"))), 0
    )
    value_type = str(row.get("type") or "float").strip().lower()

    if cluster == CLUSTER_TEMPERATURE and attribute == ATTR_MEASURED_VALUE:
        raw = int(round(random.uniform(-20.0, 40.0) * 100.0))
        return str(raw & 0xFFFF)
    if cluster == CLUSTER_HUMIDITY and attribute == ATTR_MEASURED_VALUE:
        raw = int(round(random.uniform(0.0, 100.0) * 100.0))
        return str(raw & 0xFFFF)
    if cluster == CLUSTER_PRESSURE and attribute == ATTR_MEASURED_VALUE:
        raw = int(round(random.uniform(950.0, 1050.0) * 10.0))
        return str(raw & 0xFFFF)
    if cluster == CLUSTER_ON_OFF and attribute == ATTR_MEASURED_VALUE:
        return random.choice(("0", "1"))
    if cluster == CLUSTER_POWER_CONFIG and attribute == ATTR_BATTERY_PERCENTAGE:
        return str(random.randint(0, 200))
    if cluster == CLUSTER_IAS_ZONE and attribute == ATTR_IAS_ZONE_STATUS:
        return random.choice(("0", "1"))
    if cluster == CLUSTER_WINDOW_COVERING and attribute == ATTR_POSITION_LIFT_PERCENTAGE:
        return str(random.randint(0, 100))
    if value_type == "bool":
        return random.choice(("0", "1"))
    if value_type == "string":
        return f"0x{random.randint(0, 0xFFFF):X}"
    return str(random.randint(0, 10000))


def payload_from_reportable_data(
    rows: Sequence[Dict[str, Any]],
    *,
    zigbee_protocol: bool,
    channel: int = 1,
) -> str:
    row = random.choice(list(rows))
    if not zigbee_protocol:
        return _typed_random_value(str(row.get("type") or "float"))
    cluster = _parse_id_token(row.get("cluster", row.get("cl")), 0)
    attribute = _parse_id_token(
        row.get("attribute", row.get("attr", row.get("attrId"))), 0
    )
    raw_value = _random_zcl_reportable_raw(row)
    return f"cl=0x{cluster:04X},attr=0x{attribute:04X},val={raw_value},ep={channel}"


def _zigbee_protocol_shortcut_payload(device_type: str, channel: int) -> str:
    kind = (device_type or "").strip()
    if kind == "temperatureMeasurement":
        raw = int(round(random.uniform(-20.0, 40.0) * 100.0)) & 0xFFFF
        return f"cl=0x{CLUSTER_TEMPERATURE:04X},attr=0x{ATTR_MEASURED_VALUE:04X},val={raw},ep={channel}"
    if kind == "pressureMeasurement":
        raw = int(round(random.uniform(950.0, 1050.0) * 10.0)) & 0xFFFF
        return f"cl=0x{CLUSTER_PRESSURE:04X},attr=0x{ATTR_MEASURED_VALUE:04X},val={raw},ep={channel}"
    if kind == "relativeHumidity":
        raw = int(round(random.uniform(0.0, 100.0) * 100.0)) & 0xFFFF
        return f"cl=0x{CLUSTER_HUMIDITY:04X},attr=0x{ATTR_MEASURED_VALUE:04X},val={raw},ep={channel}"
    if kind == "iasZone":
        raw = random.choice(("0", "1"))
        return f"cl=0x{CLUSTER_IAS_ZONE:04X},attr=0x{ATTR_IAS_ZONE_STATUS:04X},val={raw},ep={channel}"
    if kind == "windowCovering":
        position = random.randint(0, 100)
        return f"cl=0x{CLUSTER_WINDOW_COVERING:04X},attr=0x{ATTR_POSITION_LIFT_PERCENTAGE:04X},val={position},ep={channel}"
    raw = random.choice(("0x0", "0x1"))
    return f"cl=0x{CLUSTER_ON_OFF:04X},attr=0x{ATTR_MEASURED_VALUE:04X},val={raw},ep={channel}"


def payload_for_device(device: EmulatedDevice, channel: int = 1) -> str:
    if device.user_data_fields:
        payload = payload_from_user_data_fields(device.user_data_fields)
        if device.zigbee_protocol:
            return f"cl=0xFC00,attr=0x0001,val={payload},ep={channel}"
        return payload
    if device.reportable_data:
        return payload_from_reportable_data(
            device.reportable_data,
            zigbee_protocol=device.zigbee_protocol,
            channel=channel,
        )
    if device.zigbee_protocol:
        return _zigbee_protocol_shortcut_payload(device.device_type, channel)
    kind = (device.device_type or "").strip()
    if kind in ("onOff", "binaryInput", "iasZone"):
        return random.choice(PAYLOADS_ON_OFF)
    if kind == "temperatureMeasurement":
        return f"{random.uniform(-20.0, 40.0):.2f}"
    if kind == "pressureMeasurement":
        return f"{random.uniform(0.5, 6.0):.2f}"
    return random.choice(PAYLOADS_ON_OFF)


def payload_for_device_type(device_type: str) -> str:
    # Count-mode helper: no schema available.
    return payload_for_device(
        EmulatedDevice(
            index=0,
            name="count",
            device_type=device_type,
            state_topic="",
            availability_topic="",
            channels=1,
        )
    )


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
        device: Optional[EmulatedDevice] = None,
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
        self.device = device
        self.device_type = device.device_type if device is not None else device_type
        self.availability_topic = (
            device.availability_topic if device is not None else availability_topic
        )
        self.label = label or (device.name if device is not None else publish_topic)
        self.client_id = client_id or f"load-{index}-{int(time.time()) % 100000}"
        self._stop = threading.Event()
        self._publish_lock = threading.Lock()
        self._next_channel = 1
        self._client = _make_client(self.client_id)
        if username is not None:
            self._client.username_pw_set(username, password or "")
        self._client.on_connect = self._on_connect
        self._client.on_message = self._on_message
        self._client.on_disconnect = self._on_disconnect
        self._thread: Optional[threading.Thread] = None

    def _device_channel_count(self) -> int:
        if self.device is None:
            return 1
        if self.device.channels == 0:
            return PARSING_CHANNEL_COUNT
        return max(1, self.device.channels)

    def _pick_channel(self) -> int:
        count = self._device_channel_count()
        if count <= 1:
            return 1
        channel = self._next_channel
        self._next_channel = 1 if channel >= count else channel + 1
        return channel

    def _next_topic_and_payload(self) -> tuple[str, str]:
        if self.device is None:
            return self.publish_topic, payload_for_device_type(self.device_type)
        channel = self._pick_channel()
        payload = payload_for_device(self.device, channel=channel)
        if self.device.channels == 0:
            return self.publish_topic, f"ch-{channel}##{payload}"
        if self.device.zigbee_protocol:
            return self.publish_topic, payload
        if self._device_channel_count() >= 2:
            return f"{self.publish_topic}/{channel}", payload
        return self.publish_topic, payload

    def _random_payload(self) -> str:
        return self._next_topic_and_payload()[1]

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
        topic, payload = self._next_topic_and_payload()
        self._publish(topic, payload, reason)

    def _on_connect(self, client, userdata, flags, reason_code, properties=None):  # noqa: ANN001
        # VERSION1: reason_code is int; VERSION2: ReasonCode-like
        rc = int(getattr(reason_code, "value", reason_code))
        if rc != 0:
            self._log_publish_error(f"connect failed rc={rc} label={self.label!r}")
            return
        client.subscribe(STATUS_TOPIC, qos=self.qos)
        if self.availability_topic:
            self._publish(self.availability_topic, "online", "availability")
        schema = "default"
        if self.device is not None:
            if self.device.user_data_fields:
                schema = f"userDataFields[{len(self.device.user_data_fields)}]"
            elif self.device.reportable_data:
                schema = (
                    f"reportableData[{len(self.device.reportable_data)}] "
                    f"zigbeeProtocol={self.device.zigbee_protocol}"
                )
        channels = self._device_channel_count()
        print(
            f"[{self.client_id}] connected; sub={STATUS_TOPIC}; "
            f"state={self.publish_topic}; channels={channels}; "
            f"label={self.label!r}; schema={schema}",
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
                device=device,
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
