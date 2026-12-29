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
import rest_bmc
import rest_board_revision
import rest_fcpresent
import rest_fruid
import rest_fruid_pim
import rest_fscd_sensor_data
import rest_gpios
import rest_hw_health
import rest_leakage
import rest_logfile
import rest_modbus
import rest_modbus_cmd
import rest_psu_update
import rest_qsfp_thermal
import rest_sensors
import rest_server
from aiohttp import web
from common_utils import (
    RequestContext,
    async_web_handler_in_common_executor,
    dumps_bytestr,
    get_endpoints,
)


class commonApp_Handler:

    # Handler for root resource endpoint
    def helper_rest_api(self, ctx: RequestContext):
        result = {
            "Information": {
                "Description": "Wedge RESTful API Entry",
                "version": "v0.1",
            },
            "Actions": [],
            "Resources": get_endpoints("/api"),
        }
        return web.json_response(result, dumps=dumps_bytestr)

    @async_web_handler_in_common_executor
    def rest_api(self, ctx: RequestContext):
        return self.helper_rest_api(ctx)

    # Handler for root resource endpoint
    def helper_rest_sys(self, ctx: RequestContext):
        result = {
            "Information": {"Description": "Wedge System"},
            "Actions": [],
            "Resources": get_endpoints("/api/sys"),
        }
        return web.json_response(result, dumps=dumps_bytestr)

    @async_web_handler_in_common_executor
    def rest_sys(self, ctx: RequestContext):
        return self.helper_rest_sys(ctx)

    # Handler for sys/mb resource endpoint
    def helper_rest_mb_sys(self, ctx: RequestContext):
        result = {
            "Information": {"Description": "System Motherboard"},
            "Actions": [],
            "Resources": get_endpoints("/api/sys/mb"),
        }
        return web.json_response(result, dumps=dumps_bytestr)

    @async_web_handler_in_common_executor
    def rest_mb_sys(self, ctx: RequestContext):
        return self.helper_rest_mb_sys(ctx)

    # Handler for sys/mb/fruid resource endpoint
    def helper_rest_fruid_hdl(self, ctx: RequestContext):
        return web.json_response(rest_fruid.get_fruid(), dumps=dumps_bytestr)

    @async_web_handler_in_common_executor
    def rest_fruid_hdl(self, ctx: RequestContext):
        return self.helper_rest_fruid_hdl(ctx)

    # Handler for sys/mb/fruid resource endpoint
    def helper_rest_fruid_pim_hdl(self, ctx: RequestContext):
        return web.json_response(
            rest_fruid_pim.get_fruid(), dumps=dumps_bytestr, status=200
        )

    @async_web_handler_in_common_executor
    def rest_fruid_pim_hdl(self, ctx: RequestContext):
        return self.helper_rest_fruid_pim_hdl(ctx)

    async def rest_bmc_hdl(self, request):
        result = await rest_bmc.get_bmc()
        return web.json_response(result, dumps=dumps_bytestr)

    # Handler for sys/mb/leakage resource endpoint
    def helper_rest_leakage_hdl(self, ctx: RequestContext):
        return web.json_response(
            rest_leakage.get_leakage_status(), dumps=dumps_bytestr, status=200
        )

    @async_web_handler_in_common_executor
    def rest_leakage_hdl(self, ctx: RequestContext):
        return self.helper_rest_leakage_hdl(ctx)

    # Handler for sys/server resource endpoint
    def helper_rest_server_hdl(self, ctx: RequestContext):
        return web.json_response(rest_server.get_server(), dumps=dumps_bytestr)

    @async_web_handler_in_common_executor
    def rest_server_hdl(self, ctx: RequestContext):
        return self.helper_rest_server_hdl(ctx)

    # Handler for uServer resource endpoint
    def helper_rest_server_act_hdl(self, ctx: RequestContext):
        return web.json_response(
            rest_server.server_action(ctx.json_data), dumps=dumps_bytestr, status=200
        )

    @async_web_handler_in_common_executor
    def rest_server_act_hdl(self, ctx: RequestContext):
        return self.helper_rest_server_act_hdl(ctx)

    # Handler for sensors resource endpoint
    def helper_rest_sensors_hdl(self, ctx: RequestContext):
        return web.json_response(
            rest_sensors.get_sensors(), dumps=dumps_bytestr, status=200
        )

    @async_web_handler_in_common_executor
    def rest_sensors_hdl(self, ctx: RequestContext):
        return self.helper_rest_sensors_hdl(ctx)

    # Handler for gpios resource endpoint
    def helper_rest_gpios_hdl(self, ctx: RequestContext):
        return web.json_response(
            rest_gpios.get_gpios(), dumps=dumps_bytestr, status=200
        )

    @async_web_handler_in_common_executor
    def rest_gpios_hdl(self, ctx: RequestContext):
        return self.helper_rest_gpios_hdl(ctx)

    # Handler for peer FC presence resource endpoint
    def helper_rest_fcpresent_hdl(self, ctx: RequestContext):
        return web.json_response(
            rest_fcpresent.get_fcpresent(), dumps=dumps_bytestr, status=200
        )

    @async_web_handler_in_common_executor
    def rest_fcpresent_hdl(self, ctx: RequestContext):
        return self.helper_rest_fcpresent_hdl(ctx)

    # Handler for the persistent critical log resource endpoint.
    # POST, not GET: auth_enforcer refuses a request with no matching ACL
    # entry only for non-GET methods, so POST fails closed if the externally
    # managed acl_config is ever absent. Arguments travel in the JSON body.
    @staticmethod
    async def rest_logfile_hdl(request: web.Request) -> web.Response:
        return await rest_logfile.post_logfile(request)

    @staticmethod
    async def rest_hw_health_hdl(request: web.Request) -> web.Response:
        return await rest_hw_health.post_hw_health(request)

    # Handler for psu_update resource endpoint
    def helper_psu_update_hdl(self, ctx: RequestContext):
        return web.json_response(
            rest_psu_update.get_jobs(), dumps=dumps_bytestr, status=200
        )

    @async_web_handler_in_common_executor
    def psu_update_hdl(self, ctx: RequestContext):
        return self.helper_psu_update_hdl(ctx)

    # Handler for psu_update resource action
    def helper_psu_update_hdl_post(self, ctx: RequestContext):
        return web.json_response(
            rest_psu_update.begin_job(ctx.json_data), dumps=dumps_bytestr, status=200
        )

    @async_web_handler_in_common_executor
    def psu_update_hdl_post(self, ctx: RequestContext):
        return self.helper_psu_update_hdl_post(ctx)

    # Handler for additional fscd sensor data
    @staticmethod
    async def rest_fscd_sensor_data_post(request: web.Request) -> web.Response:
        return await rest_fscd_sensor_data.post_fscd_sensor_data(request)

    @staticmethod
    async def rest_qsfp_thermal_post(request: web.Request) -> web.Response:
        return await rest_qsfp_thermal.post_qsfp_thermal_data(request)

    @staticmethod
    async def rest_board_revision_get(request: web.Request) -> web.Response:
        return await rest_board_revision.get_board_revision(request)

    @staticmethod
    async def rest_modbus_get(request: web.Request) -> web.Response:
        return web.json_response(
            {
                "Information": {"Description": "Modbus operations"},
                "Actions": [],
                "Resources": get_endpoints("/api/sys/modbus"),
            }
        )

    @staticmethod
    async def rest_modbus_cmd_post(request: web.Request) -> web.Response:
        return await rest_modbus_cmd.post_modbus_cmd(request)

    @staticmethod
    async def rest_modbus_registers_get(request: web.Request) -> web.Response:
        return web.json_response(
            await rest_modbus.get_modbus_registers_raw(), dumps=dumps_bytestr
        )

    @staticmethod
    async def rest_modbus_register_values_get(request: web.Request) -> web.Response:
        return await rest_modbus.get_modbus_registers(request)

    @staticmethod
    async def rest_modbus_reload_post(request: web.Request) -> web.Response:
        return await rest_modbus.post_modbus_reload(request)

    @staticmethod
    async def rest_modbus_devices_get(request: web.Request) -> web.Response:
        return await rest_modbus.get_modbus_devices()

    @staticmethod
    async def rest_modbus_read_post(request: web.Request) -> web.Response:
        return await rest_modbus_cmd.post_modbus_read(request)

    @staticmethod
    async def rest_modbus_write_post(request: web.Request) -> web.Response:
        return await rest_modbus_cmd.post_modbus_write(request)

    @staticmethod
    async def rest_modbus_read_file_post(request: web.Request) -> web.Response:
        return await rest_modbus_cmd.post_modbus_read_file(request)

    @staticmethod
    async def rest_modbus_control(request: web.Request) -> web.Response:
        return await rest_modbus_cmd.post_modbus_control(request)
