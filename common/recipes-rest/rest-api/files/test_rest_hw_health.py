import os
import tempfile
import unittest
from unittest import mock

import acl_config
import rest_hw_health
from aiohttp import web
from aiohttp.test_utils import AioHTTPTestCase, unittest_run_loop
from common_middlewares import auth_enforcer


def _write(path, content, mode="w"):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, mode) as f:
        f.write(content)


def _cells(*values):
    return b"".join(v.to_bytes(4, "big") for v in values)


class _FakeSysfs:
    def __init__(self, testcase):
        tmpdir = tempfile.TemporaryDirectory()
        testcase.addCleanup(tmpdir.cleanup)
        self.root = tmpdir.name
        self.mounts = os.path.join(self.root, "mounts")
        self.vmstat = os.path.join(self.root, "vmstat")
        self.bootstatus = os.path.join(self.root, "bootstatus")
        self.dt = os.path.join(self.root, "dt")
        self.edac = os.path.join(self.root, "edac", "mc0")
        self.ubi = os.path.join(self.root, "ubi")
        self.mtd = os.path.join(self.root, "mtd")
        patch = mock.patch.multiple(
            rest_hw_health,
            MOUNTS=self.mounts,
            VMSTAT=self.vmstat,
            WATCHDOG_BOOTSTATUS=self.bootstatus,
            DT_BASE=self.dt,
            EDAC_MC=self.edac,
            UBI_CLASS=self.ubi,
            MTD_CLASS=self.mtd,
        )
        patch.start()
        testcase.addCleanup(patch.stop)

    def memory(self, *reg_cells, address_cells=1, size_cells=1):
        _write(os.path.join(self.dt, "#address-cells"), _cells(address_cells), "wb")
        _write(os.path.join(self.dt, "#size-cells"), _cells(size_cells), "wb")
        _write(
            os.path.join(self.dt, "memory@80000000", "reg"), _cells(*reg_cells), "wb"
        )

    def edac_counts(self, ce, ue):
        _write(os.path.join(self.edac, "ce_count"), "%s\n" % ce)
        _write(os.path.join(self.edac, "ue_count"), "%s\n" % ue)

    def device(self, class_dir, name, **attrs):
        for attr, value in attrs.items():
            _write(os.path.join(class_dir, name, attr), "%s\n" % value)


class TestGetHwHealth(unittest.TestCase):
    def setUp(self):
        self.fs = _FakeSysfs(self)

    def _info(self):
        return rest_hw_health.get_hw_health()["Information"]

    def test_empty_sysfs_reports_unknowns_not_zeros(self):
        info = self._info()
        self.assertEqual(info["schema_version"], rest_hw_health.SCHEMA_VERSION)
        self.assertEqual(info["dram"], {"dt_size_bytes": None})
        self.assertEqual(
            info["ecc"], {"supported": False, "ce_count": None, "ue_count": None}
        )
        self.assertEqual(info["flash"], {"ubi": [], "mtd": []})
        self.assertIsNone(info["oom_kill_count"])
        self.assertIsNone(info["watchdog_bootstatus"])
        self.assertTrue(all(v is None for v in info["data_partition"].values()))

    def test_kernel_counters(self):
        for vmstat, status, oom, watchdog in (
            ("pgfree 999\noom_kill 5\n", "32", 5, 32),
            ("pgfree 999\n", "32", None, 32),
            ("oom_kill -1\n", "bad", None, None),
        ):
            with self.subTest(vmstat=vmstat, status=status):
                _write(self.fs.vmstat, vmstat)
                _write(self.fs.bootstatus, status)
                info = self._info()
                self.assertEqual(info["oom_kill_count"], oom)
                self.assertEqual(info["watchdog_bootstatus"], watchdog)

    def test_data_space_and_mode(self):
        for mode, available in (("ro", 3), ("rw", 0)):
            _write(self.fs.mounts, "ubi0 /mnt/data ubifs %s,relatime 0 0\n" % mode)
            stats = mock.Mock(f_blocks=20, f_frsize=4096, f_bavail=available)
            with mock.patch("os.statvfs", return_value=stats) as stat:
                data = self._info()["data_partition"]
                stat.assert_called_once_with("/mnt/data")
            self.assertIs(data["mounted"], True)
            self.assertIs(data["read_only"], mode == "ro")
            self.assertEqual(data["available_bytes"], available * 4096)
            self.assertEqual(data["total_bytes"], 20 * 4096)

    def test_missing_mount_or_unavailable_space(self):
        _write(self.fs.mounts, "root / tmpfs rw 0 0\nmmc /mnt/data1 ext4 ro 0 0\n")
        with mock.patch("os.statvfs") as stat:
            data = self._info()["data_partition"]
            stat.assert_not_called()
        self.assertIs(data["mounted"], False)
        self.assertIsNone(data["read_only"])
        self.assertIsNone(data["available_bytes"])

        _write(self.fs.mounts, "ubi0 /mnt/data ubifs ro 0 0\n")
        invalid = mock.Mock(f_blocks=0, f_frsize=4096, f_bavail=0)
        for result in (OSError(), invalid):
            with mock.patch("os.statvfs", side_effect=[result]):
                data = self._info()["data_partition"]
            self.assertIs(data["read_only"], True)
            self.assertIsNone(data["available_bytes"])
            self.assertIsNone(data["total_bytes"])

    def test_dram_sizes(self):
        # A 2 GiB part can expose less RAM when in-band ECC is enabled.
        self.fs.memory(0x80000000, 0x71C00000)
        self.assertEqual(self._info()["dram"], {"dt_size_bytes": 0x71C00000})
        self.fs.memory(0, 0x80000000, 1, 0, address_cells=2, size_cells=2)
        self.assertEqual(self._info()["dram"]["dt_size_bytes"], 1 << 32)

    def test_invalid_dram_is_unknown(self):
        self.fs.memory(0x80000000, 0)
        self.assertEqual(self._info()["dram"], {"dt_size_bytes": None})
        self.fs.memory(0x80000000, size_cells=0)
        self.assertIsNone(self._info()["dram"]["dt_size_bytes"])
        self.fs.memory(0x80000000, 0x40000000)
        _write(os.path.join(self.fs.dt, "memory@c0000000", "reg"), b"bad", "wb")
        self.assertIsNone(self._info()["dram"]["dt_size_bytes"])

    def test_ecc_counts(self):
        self.fs.edac_counts(3, 0)
        self.assertEqual(
            self._info()["ecc"], {"supported": True, "ce_count": 3, "ue_count": 0}
        )
        self.fs.edac_counts("garbage", -1)
        self.assertEqual(
            self._info()["ecc"], {"supported": True, "ce_count": None, "ue_count": None}
        )

    def test_flash_devices(self):
        self.fs.device(self.fs.ubi, "ubi0", bad_peb_count=2, max_ec=150)
        self.fs.device(self.fs.ubi, "ubi0_0", bad_peb_count=9)
        self.fs.device(self.fs.mtd, "mtd3", bad_blocks=1, ecc_failures=0)
        self.fs.device(self.fs.mtd, "mtd3ro", bad_blocks=9)
        flash = self._info()["flash"]
        self.assertEqual(
            flash["ubi"], [{"dev": "ubi0", "bad_peb_count": 2, "max_ec": 150}]
        )
        self.assertEqual(
            flash["mtd"],
            [
                {
                    "dev": "mtd3",
                    "bad_blocks": 1,
                    "ecc_failures": 0,
                    "corrected_bits": None,
                }
            ],
        )

    @mock.patch.object(rest_hw_health, "MAX_DEVICES", 2)
    def test_device_count_is_capped(self):
        for i in range(3):
            self.fs.device(self.fs.mtd, "mtd%d" % i, bad_blocks=0)
        self.assertEqual(len(self._info()["flash"]["mtd"]), 2)

    @mock.patch.dict(rest_hw_health._cache, expires=0, result=None)
    @mock.patch("rest_hw_health.time.monotonic")
    def test_cache_expiry(self, clock):
        clock.side_effect = [0, 1, rest_hw_health.CACHE_TTL_SECONDS]
        self.fs.edac_counts(1, 0)
        first = rest_hw_health.get_hw_health_cached()
        self.fs.edac_counts(2, 0)
        self.assertIs(rest_hw_health.get_hw_health_cached(), first)
        refreshed = rest_hw_health.get_hw_health_cached()
        self.assertEqual(refreshed["Information"]["ecc"]["ce_count"], 2)


class TestPostHwHealth(AioHTTPTestCase):
    PATH = "/api/sys/bmc/hw_health"

    async def get_application(self):
        app = web.Application(middlewares=[auth_enforcer])
        app.router.add_post(self.PATH, rest_hw_health.post_hw_health)
        return app

    @unittest_run_loop
    @mock.patch.dict(rest_hw_health._cache, expires=0, result=None)
    async def test_empty_post_returns_health(self):
        self.fs = _FakeSysfs(self)
        self.fs.edac_counts(0, 0)
        _write(self.fs.vmstat, "oom_kill 0\n")
        _write(self.fs.bootstatus, "0\n")
        for kwargs in ({}, {"json": {}}):
            resp = await self.client.request("POST", self.PATH, **kwargs)
            self.assertEqual(resp.status, 200)
            info = (await resp.json())["Information"]
            self.assertIs(info["ecc"]["supported"], True)
            self.assertEqual(info["oom_kill_count"], 0)
            self.assertEqual(info["watchdog_bootstatus"], 0)

    @unittest_run_loop
    async def test_rejects_arguments_and_invalid_json(self):
        for kwargs in (
            {"params": {"device": "0"}},
            {"json": {"path": "x"}},
            {"json": []},
            {"data": "garbage"},
        ):
            with self.subTest(request=kwargs):
                resp = await self.client.request("POST", self.PATH, **kwargs)
                self.assertEqual(resp.status, 400)

    @unittest_run_loop
    @mock.patch("common_middlewares._is_request_from_localhost", return_value=False)
    @mock.patch("rest_hw_health.get_hw_health_cached")
    async def test_remote_post_denied_before_acl_sync(self, collect, localhost):
        with mock.patch.multiple(acl_config, RULES={}, RULES_REGEXP={}):
            resp = await self.client.request("POST", self.PATH, json={})
            self.assertEqual(resp.status, 403)
            collect.assert_not_called()


if __name__ == "__main__":
    unittest.main()
