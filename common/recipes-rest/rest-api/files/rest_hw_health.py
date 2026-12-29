#!/usr/bin/env python3
#
# Copyright (c) Meta Platforms, Inc. and affiliates.
#
# This program file is free software; you can redistribute it and/or modify it
# under the terms of the GNU General Public License as published by the
# Free Software Foundation; version 2 of the License.
#
# This program is distributed in the hope that it will be useful, but WITHOUT
# ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
# FITNESS FOR A PARTICULAR PURPOSE.  See the GNU General Public License
# for more details.
#
# You should have received a copy of the GNU General Public License
# along with this program in a file named COPYING; if not, write to the
# Free Software Foundation, Inc.,
# 51 Franklin Street, Fifth Floor,
# Boston, MA 02110-1301 USA
#

import os
import re
import struct
import threading
import time

from aiohttp import web
from common_utils import async_in_common_executor, dumps_bytestr


SCHEMA_VERSION = 1

VMSTAT = "/proc/vmstat"
MOUNTS = "/proc/self/mounts"
DATA_MOUNT = "/mnt/data"
WATCHDOG_BOOTSTATUS = "/sys/class/watchdog/watchdog0/bootstatus"
DT_BASE = "/sys/firmware/devicetree/base"
EDAC_MC = "/sys/devices/system/edac/mc/mc0"
UBI_CLASS = "/sys/class/ubi"
MTD_CLASS = "/sys/class/mtd"

# Values are counters read from sysfs. Anything outside this range is treated
# as unreadable rather than reported.
MAX_COUNTER = 2**63 - 1
# Bounds the response size regardless of how many devices the kernel exposes.
MAX_DEVICES = 32

CACHE_TTL_SECONDS = 30.0

# Whole devices only: "ubi0" but not the volume "ubi0_0", "mtd3" but not the
# read-only alias "mtd3ro".
_UBI_DEV_RE = re.compile(r"^ubi\d+$")
_MTD_DEV_RE = re.compile(r"^mtd\d+$")

_cache_lock = threading.Lock()
_cache = {"expires": 0.0, "result": None}


def _read_int(path):
    try:
        with open(path, "r") as f:
            value = int(f.read().strip())
    except (OSError, ValueError):
        return None
    return value if 0 <= value <= MAX_COUNTER else None


def _dt_cell_format(prop):
    # Device tree addresses and sizes use one or two big-endian 32-bit cells.
    with open(os.path.join(DT_BASE, prop), "rb") as f:
        (cells,) = struct.unpack(">I", f.read())
    return {1: "I", 2: "Q"}[cells]


def _dt_memory_bytes():
    total = 0
    try:
        fmt = ">" + _dt_cell_format("#address-cells") + _dt_cell_format("#size-cells")
        for node in os.listdir(DT_BASE):
            if not re.fullmatch(r"memory(?:@[0-9a-fA-F,]+)?", node):
                continue
            with open(os.path.join(DT_BASE, node, "reg"), "rb") as f:
                reg = f.read()
            if not reg:
                return None
            for _, size in struct.iter_unpack(fmt, reg):
                if not size or size > MAX_COUNTER - total:
                    return None
                total += size
    except (OSError, KeyError, struct.error):
        # A partial sum would look like an undersized DRAM part.
        return None
    return total or None


def _ecc():
    # The aspeed EDAC driver only registers mc0 when u-boot enabled ECC, so a
    # missing directory means "not supported", never "zero errors".
    if not os.path.isdir(EDAC_MC):
        return {"supported": False, "ce_count": None, "ue_count": None}
    return {
        "supported": True,
        "ce_count": _read_int(os.path.join(EDAC_MC, "ce_count")),
        "ue_count": _read_int(os.path.join(EDAC_MC, "ue_count")),
    }


def _devices(class_dir, name_re, attrs):
    devices = []
    try:
        names = sorted(os.listdir(class_dir))
    except OSError:
        return devices
    for name in names:
        if not name_re.match(name):
            continue
        entry = {"dev": name}
        for attr in attrs:
            entry[attr] = _read_int(os.path.join(class_dir, name, attr))
        devices.append(entry)
        if len(devices) >= MAX_DEVICES:
            break
    return devices


def _oom_kills():
    """Cumulative kernel OOM kills since boot, if the kernel exports them."""
    try:
        with open(VMSTAT) as f:
            for line in f:
                fields = line.split()
                if len(fields) == 2 and fields[0] == "oom_kill":
                    count = int(fields[1])
                    return count if 0 <= count <= MAX_COUNTER else None
    except (OSError, ValueError):
        pass
    return None


def _data_health():
    # An unmounted directory would report the root filesystem's free space.
    result = {
        "mounted": None,
        "read_only": None,
        "available_bytes": None,
        "total_bytes": None,
    }
    try:
        with open(MOUNTS) as mounts:
            for line in mounts:
                fields = line.split()
                if len(fields) < 4 or fields[1] != DATA_MOUNT:
                    continue
                result["mounted"] = True
                options = fields[3].split(",")
                if ("ro" in options) != ("rw" in options):
                    result["read_only"] = "ro" in options
                break
            else:
                result["mounted"] = False
                return result
        stats = os.statvfs(DATA_MOUNT)
        total = stats.f_blocks * stats.f_frsize
        available = stats.f_bavail * stats.f_frsize
        if 0 < total <= MAX_COUNTER and 0 <= available <= total:
            result.update(total_bytes=total, available_bytes=available)
    except (OSError, ValueError):
        pass
    return result


def get_hw_health():
    return {
        "Information": {
            "schema_version": SCHEMA_VERSION,
            "dram": {"dt_size_bytes": _dt_memory_bytes()},
            "ecc": _ecc(),
            "data_partition": _data_health(),
            "oom_kill_count": _oom_kills(),
            # Raw driver flags. Zero alone cannot establish a clean reboot.
            "watchdog_bootstatus": _read_int(WATCHDOG_BOOTSTATUS),
            "flash": {
                "ubi": _devices(UBI_CLASS, _UBI_DEV_RE, ("bad_peb_count", "max_ec")),
                "mtd": _devices(
                    MTD_CLASS,
                    _MTD_DEV_RE,
                    ("bad_blocks", "ecc_failures", "corrected_bits"),
                ),
            },
        },
        "Actions": [],
        "Resources": [],
    }


def get_hw_health_cached():
    # Serialize refreshes so concurrent requests share one sysfs walk.
    with _cache_lock:
        now = time.monotonic()
        if _cache["result"] is None or now >= _cache["expires"]:
            _cache["result"] = get_hw_health()
            _cache["expires"] = now + CACHE_TTL_SECONDS
        return _cache["result"]


def _bad_request(reason):
    return web.json_response(
        {"Information": {"reason": reason}, "Actions": [], "Resources": []},
        dumps=dumps_bytestr,
        status=400,
    )


async def post_hw_health(request: web.Request) -> web.Response:
    # The endpoint takes no arguments. An absent body or "{}" is accepted so
    # JSON clients can POST an empty object; anything else is rejected.
    if request.query_string:
        return _bad_request("query parameters are not supported")
    if not request.content.at_eof():
        try:
            payload = await request.json()
        except Exception:
            return _bad_request("body must be empty")
        if payload != {}:
            return _bad_request("body must be empty")

    result = await async_in_common_executor(get_hw_health_cached)()
    return web.json_response(result, dumps=dumps_bytestr, status=200)
