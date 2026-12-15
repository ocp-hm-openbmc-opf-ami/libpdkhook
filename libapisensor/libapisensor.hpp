// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "ipmi_sensor_offsets.hpp"
#include "libhelper/common.hpp"
#include "libhelper/dbus_utils.hpp"
#include "libhelper/gpio_utils.hpp"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace libapisensor
{
inline constexpr auto sensorPathPrefix = "/xyz/openbmc_project/sensors/os/";
inline constexpr auto sensorStateInterface = "xyz.openbmc_project.Sensor.State";
inline constexpr auto watchdogIntf = "xyz.openbmc_project.State.Watchdog";
inline constexpr auto psu1hwmonpath = "/sys/bus/i2c/devices/7-0058";
inline constexpr auto psu2hwmonpath = "/sys/bus/i2c/devices/7-0059";

static const std::map<std::string, int> eventTypes = {
    {"None", ipmi::sensor::discrete::eventState0Offset},
    {"HardReset", ipmi::sensor::discrete::eventState1Offset},
    {"PowerOff", ipmi::sensor::discrete::eventState2Offset},
    {"PowerCycle", ipmi::sensor::discrete::eventState3Offset}};

} // namespace libapisensor
