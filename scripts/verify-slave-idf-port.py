#!/usr/bin/env python3
"""In-repo static gates for finish-slave-idf-port (no hardware required).

Checks CMake role wiring, retired Arduino slave entry, Update shim Arduino-parity,
SPI BEGIN ACK path, and SlaveRuntime health reboot policy.
Exit 0 on success; non-zero with failing check names on stderr.
"""

from __future__ import annotations

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def read(rel: str) -> str:
    return (ROOT / rel).read_text(encoding="utf-8")


def main() -> int:
    fails: list[str] = []

    cmake = read("src/CMakeLists.txt")
    if 'IDF_TARGET STREQUAL "esp32c6"' not in cmake:
        fails.append("cmake: missing esp32c6 role branch")
    if "idf_slave/app_main.cpp" not in cmake or "idf_slave/SlaveRuntime.cpp" not in cmake:
        fails.append("cmake: C6 must link idf_slave sources")
    if re.search(r'esp32c6[\s\S]*?"main\.cpp"', cmake):
        fails.append("cmake: C6 must not link main.cpp")

    main_cpp = read("src/main.cpp")
    if "LEGACY" not in main_cpp.splitlines()[0] and "NOT linked" not in main_cpp[:200]:
        fails.append("main.cpp: missing legacy-not-linked banner")
    if 'Arduino-era slave in main.cpp is retired' not in main_cpp:
        fails.append("main.cpp: missing BOARD_ROLE_SLAVE #error retire")

    update = read("include/idf_compat/Update.h")
    if "SPI_FLASH_SEC_SIZE" not in update or "buffer_" not in update:
        fails.append("Update.h: must sector-buffer writes like Arduino (SPI_FLASH_SEC_SIZE)")
    if "esp_partition_erase_range" not in update or "esp_partition_write" not in update:
        fails.append("Update.h: Sync path must use Arduino partition erase/write (not esp_ota_write)")
    if "esp_ota_begin(" in update or "esp_ota_write(" in update:
        fails.append("Update.h: must not call esp_ota_begin/esp_ota_write (Arduino Updater.cpp)")
    if "ENCRYPTED_BLOCK_SIZE" not in update or "skipBuf_" not in update:
        fails.append("Update.h: must stash first 16 magic bytes like Arduino")
    if "FlushMode" not in update or "Deferred" not in update:
        fails.append("Update.h: must support Sync vs Deferred flush modes")
    if "flushPending_" not in update:
        fails.append("Update.h: deferred master flush needs flushPending_")
    begin_fn = re.search(r"bool begin\([^)]*\)\s*\{([\s\S]*?)\n    \}", update)
    if begin_fn is None:
        fails.append("Update.h: could not parse begin()")
    elif "esp_ota_begin" in begin_fn.group(1):
        fails.append("Update.h: begin() must not call esp_ota_begin (Arduino parity)")
    firmware_ota = read("src/FirmwareOta.cpp")
    if "Update.write(dataBytes, dataLength) != dataLength" not in firmware_ota:
        fails.append("FirmwareOta::handleSlaveFrame must use Arduino-simple Update.write check")
    if "FlushMode::Deferred" not in firmware_ota or "FlushMode::Sync" not in firmware_ota:
        fails.append("FirmwareOta: host apply Deferred, slave begin Sync")
    if "setFlushMode(UpdateClass::FlushMode::Sync)" not in firmware_ota:
        fails.append("FirmwareOta: slave begin must force Sync flush")

    slave_spi = read("src/InterChipSlave.cpp")
    if "queueSlaveBegin(frame)" not in slave_spi or "pumpSlaveBegin()" not in slave_spi:
        fails.append("InterChipSlave: BEGIN must queue then pumpSlaveBegin in same path")
    # Successful queue branch must call pumpSlaveBegin before the BEGIN handler returns.
    begin_ok_branch = re.search(
        r"if\s*\(\s*!FIRMWARE_OTA\.queueSlaveBegin\(frame\)\s*\)\s*\{[\s\S]*?\}\s*else\s*\{([\s\S]*?)\}\s*return;",
        slave_spi,
    )
    if begin_ok_branch is None or "pumpSlaveBegin()" not in begin_ok_branch.group(1):
        fails.append("InterChipSlave: pumpSlaveBegin must run after successful queueSlaveBegin")

    runtime = read("src/idf_slave/SlaveRuntime.cpp")
    if "markZigbeeLost" not in runtime:
        fails.append("SlaveRuntime: Zigbee-lost must markZigbeeLost (Arduino parity)")
    if "consumeZigbeeLostReboot" not in runtime:
        fails.append("SlaveRuntime: loop must consumeZigbeeLostReboot")
    health = re.search(
        r"setZigbeeHealthChecker\(\[\]\(\)\s*\{([\s\S]*?)\}\);",
        runtime,
    )
    if health is None:
        fails.append("SlaveRuntime: missing ZigbeeHealthChecker")
    elif "esp_restart" in health.group(1):
        fails.append("SlaveRuntime: health checker must not esp_restart immediately")

    partitions = read("partitions/zigbee_zczr_16MB.csv")
    if "ota_1" not in partitions or "0x400000" not in partitions:
        fails.append("partitions: C6 ota_* expected 4MB (bulk-erase risk evidence)")

    ota_h = read("include/FirmwareOta.h")
    if "void pumpSlaveBegin();" not in ota_h.split("private:")[0]:
        fails.append("FirmwareOta.h: pumpSlaveBegin must be public for SPI-turn ACK")

    spi = read("include/SpiProtocol.h")
    host = read("include/InterChipHost.h")
    if "SPI_MAX_PAYLOAD = 256" not in spi and "SPI_MAX_PAYLOAD=256" not in spi.replace(" ", ""):
        # Keep flexible if formatted differently.
        if "SPI_MAX_PAYLOAD" not in spi:
            fails.append("SpiProtocol.h: missing SPI_MAX_PAYLOAD")
    if "kOtaChunkReplyTimeoutMs" not in host:
        fails.append("InterChipHost.h: missing kOtaChunkReplyTimeoutMs")
    elif "kOtaChunkReplyTimeoutMs = 250UL" not in host.replace(" ", "") and "kOtaChunkReplyTimeoutMs=250UL" not in host.replace(" ", ""):
        fails.append("InterChipHost.h: kOtaChunkReplyTimeoutMs must be 250UL (Arduino)")
    if "SPI_FLASH_SEC_SIZE" in update:
        print("note: SPI chunks <=255B; Arduino partition erase/write; chunk ACK 250ms")

    if fails:
        for item in fails:
            print(f"FAIL: {item}", file=sys.stderr)
        return 1

    print("OK: slave IDF port static gates passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
