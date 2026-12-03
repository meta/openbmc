#!/usr/bin/env python3
#
# Copyright 2014-present Facebook. All Rights Reserved.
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

import asyncio
import datetime
import unittest
from unittest import mock

import common_auth
import common_middlewares
from aiohttp import web
from aiohttp.web_exceptions import HTTPForbidden


EXAMPLE_VALID_CERT = {
    "notAfter": "Jan  2 00:00:00 2030 GMT",
    "notBefore": "Jan  1 00:00:00 2020 GMT",
    "subject": ((("commonName", "host:test_host/example.com"),),),
}

EXAMPLE_EXPIRED_CERT = {
    "notAfter": "Jan  1 00:00:00 1970 GMT",
    "notBefore": "Jan  1 00:00:00 1969 GMT",
    "subject": ((("commonName", "host:test_host/example.com"),),),
}


class MockTransport:
    def __init__(self, extra=None):
        self._extra = extra or {}

    def get_extra_info(self, name, default=None):
        return self._extra.get(name, default)


class MockRequest(dict):
    def __init__(self, method="GET", path="/", transport=None):
        super().__init__()
        self.method = method
        self.path = path
        self.transport = transport
        self.headers = {}


class TestVlanRedfishSecurity(unittest.TestCase):
    def setUp(self):
        self.patches = [
            mock.patch(
                "common_auth.now",
                return_value=datetime.datetime(2025, 1, 1, 0, 0, 0),
            )
        ]
        for p in self.patches:
            p.start()
            self.addCleanup(p.stop)

    def test_is_redfish_path(self):
        self.assertTrue(common_auth.is_redfish_path("/redfish/v1"))
        self.assertTrue(common_auth.is_redfish_path("/redfish/v1/"))
        self.assertTrue(common_auth.is_redfish_path("/redfish/v1/Chassis"))
        self.assertTrue(common_auth.is_redfish_path("/redfish/v1/Systems/1/Bios"))
        self.assertTrue(common_auth.is_redfish_path("/redfish"))
        self.assertTrue(common_auth.is_redfish_path("/redfish/"))
        self.assertFalse(common_auth.is_redfish_path("/api/sys/ntp"))
        self.assertFalse(common_auth.is_redfish_path("/api/bmc"))
        self.assertFalse(common_auth.is_redfish_path("/"))
        self.assertFalse(common_auth.is_redfish_path(""))

    def test_get_request_port(self):
        req_test = MockRequest()
        req_test["_test_port"] = 443
        self.assertEqual(common_auth.get_request_port(req_test), 443)

        t443 = MockTransport({"sockname": ("192.168.1.10", 443)})
        req443 = MockRequest(transport=t443)
        self.assertEqual(common_auth.get_request_port(req443), 443)

        t8080 = MockTransport({"sockname": ("192.168.1.10", 8080)})
        req8080 = MockRequest(transport=t8080)
        self.assertEqual(common_auth.get_request_port(req8080), 8080)

        req_none = MockRequest(transport=None)
        self.assertIsNone(common_auth.get_request_port(req_none))

    def test_get_incoming_interface(self):
        req_override = MockRequest()
        req_override["_test_interface"] = "eth0.4092"
        self.assertEqual(
            common_auth.get_incoming_interface(req_override), "eth0.4092"
        )

        t_lo = MockTransport({"sockname": ("127.0.0.1", 8080)})
        self.assertEqual(
            common_auth.get_incoming_interface(MockRequest(transport=t_lo)), "lo"
        )

        t_lo6 = MockTransport({"sockname": ("::1", 8080)})
        self.assertEqual(
            common_auth.get_incoming_interface(MockRequest(transport=t_lo6)), "lo"
        )

        with mock.patch(
            "common_auth.get_interface_addrs", return_value={"2401:db00::1"}
        ):
            t_vlan = MockTransport({"sockname": ("2401:db00::1", 443)})
            self.assertEqual(
                common_auth.get_incoming_interface(MockRequest(transport=t_vlan)),
                "eth0.4092",
            )

        with mock.patch("common_auth.get_interface_addrs", return_value=set()):
            t_other = MockTransport({"sockname": ("10.0.0.1", 443)})
            self.assertIsNone(
                common_auth.get_incoming_interface(MockRequest(transport=t_other))
            )

    def test_is_valid_mtls_request(self):
        req_override = MockRequest()
        req_override["_test_mtls_valid"] = True
        self.assertTrue(common_auth.is_valid_mtls_request(req_override))

        req_override_false = MockRequest()
        req_override_false["_test_mtls_valid"] = False
        self.assertFalse(common_auth.is_valid_mtls_request(req_override_false))

        # Plain HTTP (no sslcontext, no peercert)
        t_plain = MockTransport({"sockname": ("192.168.1.1", 443)})
        self.assertFalse(
            common_auth.is_valid_mtls_request(MockRequest(transport=t_plain))
        )

        # TLS but no peercert
        t_no_peercert = MockTransport(
            {"sslcontext": object(), "sockname": ("192.168.1.1", 443)}
        )
        self.assertFalse(
            common_auth.is_valid_mtls_request(MockRequest(transport=t_no_peercert))
        )

        # TLS with expired peercert
        t_expired = MockTransport(
            {
                "sslcontext": object(),
                "peercert": EXAMPLE_EXPIRED_CERT,
                "sockname": ("192.168.1.1", 443),
            }
        )
        self.assertFalse(
            common_auth.is_valid_mtls_request(MockRequest(transport=t_expired))
        )

        # TLS with valid peercert
        t_valid = MockTransport(
            {
                "sslcontext": object(),
                "peercert": EXAMPLE_VALID_CERT,
                "sockname": ("192.168.1.1", 443),
            }
        )
        self.assertTrue(
            common_auth.is_valid_mtls_request(MockRequest(transport=t_valid))
        )

    def test_enforce_vlan_channel_restrictions_allowed(self):
        # Accessing redfish/v1/ from eth0.4092 on port 443 with mTLS -> ALLOWED
        req = MockRequest(path="/redfish/v1/Chassis")
        req["_test_interface"] = "eth0.4092"
        req["_test_port"] = 443
        req["_test_mtls_valid"] = True

        common_auth.enforce_vlan_channel_restrictions(req)
        self.assertTrue(req.get("_vlan_channel_checked"))

    def test_enforce_vlan_channel_restrictions_non_4092_allowed(self):
        # 1. Non-eth0.4092 accessing redfish on allowed port without mTLS -> ALLOWED
        req1 = MockRequest(path="/redfish/v1/Chassis")
        req1["_test_interface"] = "eth0"
        req1["_test_port"] = 8080
        req1["_test_mtls_valid"] = False
        common_auth.enforce_vlan_channel_restrictions(req1)
        self.assertTrue(req1.get("_vlan_channel_checked"))

        # 2. Localhost accessing redfish on allowed port without mTLS -> ALLOWED
        req2 = MockRequest(path="/redfish/v1/")
        req2["_test_interface"] = "lo"
        req2["_test_port"] = 8080
        req2["_test_mtls_valid"] = False
        common_auth.enforce_vlan_channel_restrictions(req2)
        self.assertTrue(req2.get("_vlan_channel_checked"))

        # 3. Non-eth0.4092 accessing redfish on port 8443 without mTLS -> ALLOWED
        req3 = MockRequest(path="/redfish/v1/Systems")
        req3["_test_interface"] = "eth0"
        req3["_test_port"] = 8443
        req3["_test_mtls_valid"] = False
        common_auth.enforce_vlan_channel_restrictions(req3)
        self.assertTrue(req3.get("_vlan_channel_checked"))

        # 4. Unknown incoming interface accessing redfish on port 8080 -> ALLOWED
        req4 = MockRequest(path="/redfish/v1/Managers")
        req4["_test_port"] = 8080
        req4["_test_mtls_valid"] = False
        common_auth.enforce_vlan_channel_restrictions(req4)
        self.assertTrue(req4.get("_vlan_channel_checked"))

    def test_enforce_vlan_channel_restrictions_eth0_4092_denied_cases(self):
        # 1. eth0.4092 attempting to access non-redfish API -> 403
        req1 = MockRequest(path="/api/sys/ntp")
        req1["_test_interface"] = "eth0.4092"
        req1["_test_port"] = 443
        req1["_test_mtls_valid"] = True
        with self.assertRaises(HTTPForbidden):
            common_auth.enforce_vlan_channel_restrictions(req1)

        # 2. eth0.4092 attempting to access /api/bmc on port 8080 -> 403
        req2 = MockRequest(path="/api/bmc")
        req2["_test_interface"] = "eth0.4092"
        req2["_test_port"] = 8080
        req2["_test_mtls_valid"] = False
        with self.assertRaises(HTTPForbidden):
            common_auth.enforce_vlan_channel_restrictions(req2)

        # 3. eth0.4092 accessing redfish on wrong port (8443 instead of 443) -> 403
        req3 = MockRequest(path="/redfish/v1/Managers")
        req3["_test_interface"] = "eth0.4092"
        req3["_test_port"] = 8443
        req3["_test_mtls_valid"] = True
        with self.assertRaises(HTTPForbidden):
            common_auth.enforce_vlan_channel_restrictions(req3)

        # 4. eth0.4092 accessing redfish without valid mTLS -> 403
        req4 = MockRequest(path="/redfish/v1/Systems")
        req4["_test_interface"] = "eth0.4092"
        req4["_test_port"] = 443
        req4["_test_mtls_valid"] = False
        with self.assertRaises(HTTPForbidden):
            common_auth.enforce_vlan_channel_restrictions(req4)

    def test_enforce_vlan_channel_restrictions_port443_non_4092_allowed(self):
        # Port 443 accessed from eth0 (not eth0.4092) for non-Redfish -> ALLOWED without mTLS
        req1 = MockRequest(path="/api/sys/ntp")
        req1["_test_interface"] = "eth0"
        req1["_test_port"] = 443
        req1["_test_mtls_valid"] = False
        common_auth.enforce_vlan_channel_restrictions(req1)
        self.assertTrue(req1.get("_vlan_channel_checked"))

        # Port 443 accessed from eth0 for Redfish -> ALLOWED without mTLS
        req2 = MockRequest(path="/redfish/v1/Chassis")
        req2["_test_interface"] = "eth0"
        req2["_test_port"] = 443
        req2["_test_mtls_valid"] = False
        common_auth.enforce_vlan_channel_restrictions(req2)
        self.assertTrue(req2.get("_vlan_channel_checked"))

        # Port 443 accessed from usb0 for non-Redfish -> ALLOWED without mTLS
        req3 = MockRequest(path="/api/bmc")
        req3["_test_interface"] = "usb0"
        req3["_test_port"] = 443
        req3["_test_mtls_valid"] = False
        common_auth.enforce_vlan_channel_restrictions(req3)
        self.assertTrue(req3.get("_vlan_channel_checked"))

        # Port 443 accessed from lo for Redfish -> ALLOWED without mTLS
        req4 = MockRequest(path="/redfish/v1/Systems")
        req4["_test_interface"] = "lo"
        req4["_test_port"] = 443
        req4["_test_mtls_valid"] = False
        common_auth.enforce_vlan_channel_restrictions(req4)
        self.assertTrue(req4.get("_vlan_channel_checked"))

    def test_enforce_vlan_channel_restrictions_normal_traffic_unaffected(self):
        # Normal traffic from eth0 or lo to /api/... on 8080/8443/443 is not blocked
        req_eth0 = MockRequest(path="/api/sys/ntp")
        req_eth0["_test_interface"] = "eth0"
        req_eth0["_test_port"] = 8080
        req_eth0["_test_mtls_valid"] = False
        common_auth.enforce_vlan_channel_restrictions(req_eth0)

        req_lo = MockRequest(path="/api/bmc")
        req_lo["_test_interface"] = "lo"
        req_lo["_test_port"] = 8080
        req_lo["_test_mtls_valid"] = False
        common_auth.enforce_vlan_channel_restrictions(req_lo)

        req_usb0 = MockRequest(path="/api/sys/ntp")
        req_usb0["_test_interface"] = "usb0"
        req_usb0["_test_port"] = 443
        req_usb0["_test_mtls_valid"] = False
        common_auth.enforce_vlan_channel_restrictions(req_usb0)


class TestVlanMiddlewareAsync(unittest.TestCase):
    def test_vlan_channel_enforcer_middleware(self):
        async def run_test():
            async def dummy_handler(request):
                return web.Response(text="ok")

            middleware = await common_middlewares.vlan_channel_enforcer(
                None, dummy_handler
            )

            # eth0.4092 on 443 with mTLS -> allowed
            req_allowed = MockRequest(path="/redfish/v1/Chassis")
            req_allowed["_test_interface"] = "eth0.4092"
            req_allowed["_test_port"] = 443
            req_allowed["_test_mtls_valid"] = True
            res = await middleware(req_allowed)
            self.assertEqual(res.text, "ok")

            # eth0 on 8080 without mTLS -> allowed
            req_eth0_8080 = MockRequest(path="/redfish/v1/Chassis")
            req_eth0_8080["_test_interface"] = "eth0"
            req_eth0_8080["_test_port"] = 8080
            req_eth0_8080["_test_mtls_valid"] = False
            res = await middleware(req_eth0_8080)
            self.assertEqual(res.text, "ok")

            # eth0 on 443 accessing Redfish without mTLS -> allowed
            req_eth0_443 = MockRequest(path="/redfish/v1/Chassis")
            req_eth0_443["_test_interface"] = "eth0"
            req_eth0_443["_test_port"] = 443
            req_eth0_443["_test_mtls_valid"] = False
            res = await middleware(req_eth0_443)
            self.assertEqual(res.text, "ok")

            # eth0 on 443 accessing non-Redfish (/api/...) without mTLS -> allowed
            req_eth0_api = MockRequest(path="/api/sys/ntp")
            req_eth0_api["_test_interface"] = "eth0"
            req_eth0_api["_test_port"] = 443
            req_eth0_api["_test_mtls_valid"] = False
            res = await middleware(req_eth0_api)
            self.assertEqual(res.text, "ok")

            # eth0.4092 on 443 without mTLS -> denied (403)
            req_denied_nomtls = MockRequest(path="/redfish/v1/Chassis")
            req_denied_nomtls["_test_interface"] = "eth0.4092"
            req_denied_nomtls["_test_port"] = 443
            req_denied_nomtls["_test_mtls_valid"] = False
            with self.assertRaises(HTTPForbidden):
                await middleware(req_denied_nomtls)

            # eth0.4092 on 443 accessing non-Redfish -> denied (403)
            req_denied_api = MockRequest(path="/api/sys/ntp")
            req_denied_api["_test_interface"] = "eth0.4092"
            req_denied_api["_test_port"] = 443
            req_denied_api["_test_mtls_valid"] = True
            with self.assertRaises(HTTPForbidden):
                await middleware(req_denied_api)

        asyncio.run(run_test())

    def test_auth_enforcer_middleware_redfish(self):
        async def run_test():
            async def dummy_handler(request):
                return web.Response(text="ok")

            middleware = await common_middlewares.auth_enforcer(
                None, dummy_handler
            )

            # Non-eth0.4092 accessing Redfish on 8080 without auth -> directly allowed
            req_eth0 = MockRequest(path="/redfish/v1/Chassis")
            req_eth0["_test_interface"] = "eth0"
            req_eth0["_test_port"] = 8080
            req_eth0["_test_mtls_valid"] = False
            res = await middleware(req_eth0)
            self.assertEqual(res.text, "ok")

            # Non-eth0.4092 accessing Redfish on 443 without auth -> directly allowed
            req_eth0_443 = MockRequest(path="/redfish/v1/Chassis")
            req_eth0_443["_test_interface"] = "eth0"
            req_eth0_443["_test_port"] = 443
            req_eth0_443["_test_mtls_valid"] = False
            res = await middleware(req_eth0_443)
            self.assertEqual(res.text, "ok")

            # lo accessing Redfish on 443 without auth -> directly allowed
            req_lo = MockRequest(path="/redfish/v1/")
            req_lo["_test_interface"] = "lo"
            req_lo["_test_port"] = 443
            req_lo["_test_mtls_valid"] = False
            res = await middleware(req_lo)
            self.assertEqual(res.text, "ok")

        asyncio.run(run_test())


if __name__ == "__main__":
    unittest.main()
