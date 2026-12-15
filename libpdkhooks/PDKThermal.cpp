// SPDX-License-Identifier: Apache-2.0
//
// Platform (OEM) thermal policy for phosphor-pid-control, dispatched by the
// `ActionFunc` name carried on each entity-manager Oem condition. This is the
// only place that knows OEM-specific thermal behavior (fan-fail thresholds,
// UNC/UCR handling, power-off). It is maintained per platform in the PDK and
// is intentionally decoupled from phosphor-pid-control's headers.
//

#include "PDKThermal.hpp"

#include <phosphor-logging/lg2.hpp>
#include <sdbusplus/bus.hpp>
#include <sdbusplus/exception.hpp>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <functional>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <variant>
#include <vector>

namespace pdk
{

namespace
{

constexpr auto propInterface = "org.freedesktop.DBus.Properties";
constexpr auto warningInterface =
    "xyz.openbmc_project.Sensor.Threshold.Warning";
constexpr auto criticalInterface =
    "xyz.openbmc_project.Sensor.Threshold.Critical";
constexpr auto sensorObjectPath = "/xyz/openbmc_project/sensors/temperature/";

constexpr auto pwrService = "xyz.openbmc_project.State.Chassis";
constexpr auto pwrObjectPath = "/xyz/openbmc_project/state/chassis0";
constexpr auto pwrInterface = "xyz.openbmc_project.State.Chassis";
constexpr auto pwrTransitionOff =
    "xyz.openbmc_project.State.Chassis.Transition.Off";

// Platform sensor-naming conventions used to classify fan and temperature
// sensors. These live in the platform hook, not in the generic core.
constexpr auto aspeedFanPrefix = "Fan_";
constexpr auto psuFanPrefix = "PSU";
constexpr auto tempSensorTag = "_Temp";

// ---- Handler registry -----------------------------------------------------
//
// Each OEM `ActionFunc` string maps to exactly one handler function. To add a
// new OEM behavior:
//   1. Implement the handler lower in this file with the matching signature
//      (`FanHandler` for a fan-pass action, `ThermalHandler` for a thermal
//      one).
//   2. Register it in the map below under the exact `ActionFunc` name
//      (case-sensitive) that the entity-manager `OemConditions` config uses.
//   3. Reference that same name from the platform's entity-manager config.
//
// Example - add a fan action "RaisePwmOnAspeedFanWarn":
//   a) double raisePwmOnAspeedFanWarn(const OemCondition& c,
//                                     const FanContext& ctx);   // implement
//                                     below
//   b) add {"RaisePwmOnAspeedFanWarn", raisePwmOnAspeedFanWarn} to
//   fanHandlers() c) set "ActionFunc": "RaisePwmOnAspeedFanWarn" in the EM
//   OemConditions entry.

using FanHandler =
    std::function<double(const OemCondition&, const FanContext&)>;
using ThermalHandler =
    std::function<double(const OemCondition&, const std::string&, bool, bool&)>;

// Handlers are defined further down; forward-declared here so the registry can
// sit at the top of the file for discoverability.
double raisePwmOnAspeedFanFail(const OemCondition& c, const FanContext& ctx);
double raisePwmOnPsuFanFail(const OemCondition& c, const FanContext& ctx);
double powerOffOnAspeedMaxFanFail(const OemCondition& c, const FanContext& ctx);
double powerOffOnPsuMaxFanFail(const OemCondition& c, const FanContext& ctx);
double raisePwmOnSensorUnc(const OemCondition& c, const std::string& sensorName,
                           bool powerStatus, bool& floor);
double powerOffOnSensorUcr(const OemCondition& c, const std::string& sensorName,
                           bool powerStatus, bool& floor);

const std::map<std::string, FanHandler>& fanHandlers()
{
    static const std::map<std::string, FanHandler> handlers = {
        {"RaisePwmOnAspeedFanFail", raisePwmOnAspeedFanFail},
        {"RaisePwmOnPsuFanFail", raisePwmOnPsuFanFail},
        {"PowerOffOnAspeedMaxFanFail", powerOffOnAspeedMaxFanFail},
        {"PowerOffOnPsuMaxFanFail", powerOffOnPsuMaxFanFail},
    };
    return handlers;
}

const std::map<std::string, ThermalHandler>& thermalHandlers()
{
    static const std::map<std::string, ThermalHandler> handlers = {
        {"RaisePwmOnSensorUnc", raisePwmOnSensorUnc},
        {"PowerOffOnSensorUcr", powerOffOnSensorUcr},
    };
    return handlers;
}

bool startsWith(const std::string& name, const char* prefix)
{
    return std::strncmp(name.c_str(), prefix, std::strlen(prefix)) == 0;
}

// One system-bus connection reused by this file's D-Bus helpers to avoid the
// per-call connect/handshake cost on the PID control loop. File-local (internal
// linkage): created once on first use, not shared with any other file.
sdbusplus::bus_t& sharedBus()
{
    static sdbusplus::bus_t bus = sdbusplus::bus::new_default_system();
    return bus;
}

// Resolve the D-Bus service that owns an object implementing `intf`.
std::string getService(const std::string& intf, const std::string& path)
{
    auto& bus = sharedBus();
    auto mapper =
        bus.new_method_call("xyz.openbmc_project.ObjectMapper",
                            "/xyz/openbmc_project/object_mapper",
                            "xyz.openbmc_project.ObjectMapper", "GetObject");
    mapper.append(path);
    mapper.append(std::vector<std::string>({intf}));

    std::map<std::string, std::vector<std::string>> response;
    auto responseMsg = bus.call(mapper);
    responseMsg.read(response);
    if (response.empty())
    {
        throw std::runtime_error("Unable to find Object: " + path);
    }
    return response.begin()->first;
}

// Request a chassis power-off (RequestedPowerTransition -> Off).
void powerOff()
{
    try
    {
        auto& bus = sharedBus();
        auto method = bus.new_method_call(pwrService, pwrObjectPath,
                                          propInterface, "Set");
        method.append(pwrInterface, "RequestedPowerTransition",
                      std::variant<std::string>(pwrTransitionOff));
        bus.call(method);
    }
    catch (const std::exception& e)
    {
        lg2::error("Failed to request chassis power off: {ERROR}", "ERROR",
                   e.what());
    }
}

// Read a boolean threshold-alarm property for a temperature sensor.
bool readThresholdAlarm(const std::string& sensorName, const char* interface,
                        const char* alarmProperty)
{
    std::string objectPath = std::string(sensorObjectPath) + sensorName;
    try
    {
        auto service = getService(interface, objectPath);
        auto& bus = sharedBus();
        auto method = bus.new_method_call(service.c_str(), objectPath.c_str(),
                                          propInterface, "Get");
        method.append(interface, alarmProperty);
        auto reply = bus.call(method);
        std::variant<bool> value;
        reply.read(value);
        return std::get<bool>(value);
    }
    catch (const std::exception& e)
    {
        lg2::error("Failed to read {PROP} for {SENSOR}: {ERROR}", "PROP",
                   alarmProperty, "SENSOR", sensorName, "ERROR", e.what());
    }
    return false;
}

// ---- Fan handlers ---------------------------------------------------------

// When at least MinnumberFailedFans Aspeed ("Fan_") fans in the zone have
// failed, raise this zone's PWM to MaxPwm.
double raisePwmOnAspeedFanFail(const OemCondition& c, const FanContext& ctx)
{
    auto minFail = c.params.find("MinnumberFailedFans");
    auto maxPwm = c.params.find("MaxPwm");
    if (minFail == c.params.end() || maxPwm == c.params.end())
    {
        return 0;
    }
    if (*ctx.readFailureCnt >= static_cast<uint8_t>(minFail->second) &&
        startsWith(ctx.sensorName, aspeedFanPrefix))
    {
        return maxPwm->second;
    }
    return 0;
}

// When at least MinnumberFailedFans PSU fans in the zone have failed, raise
// this zone's PWM to MaxPwm.
double raisePwmOnPsuFanFail(const OemCondition& c, const FanContext& ctx)
{
    auto minFail = c.params.find("MinnumberFailedFans");
    auto maxPwm = c.params.find("MaxPwm");
    if (minFail == c.params.end() || maxPwm == c.params.end())
    {
        return 0;
    }
    if (*ctx.readFailureCnt >= static_cast<uint8_t>(minFail->second) &&
        startsWith(ctx.sensorName, psuFanPrefix))
    {
        return maxPwm->second;
    }
    return 0;
}

// When at least MaxnumberFans Aspeed fans have failed, power off the chassis.
double powerOffOnAspeedMaxFanFail(const OemCondition& c, const FanContext& ctx)
{
    auto maxFans = c.params.find("MaxnumberFans");
    if (maxFans == c.params.end())
    {
        return 0;
    }
    if (*ctx.readFailureCnt >= static_cast<uint8_t>(maxFans->second) &&
        startsWith(ctx.sensorName, aspeedFanPrefix) && ctx.powerStatus)
    {
        powerOff();
    }
    return 0;
}

// When at least MaxnumberFans PSU fans have failed, power off the chassis.
double powerOffOnPsuMaxFanFail(const OemCondition& c, const FanContext& ctx)
{
    auto maxFans = c.params.find("MaxnumberFans");
    if (maxFans == c.params.end())
    {
        return 0;
    }
    if (*ctx.readFailureCnt >= static_cast<uint8_t>(maxFans->second) &&
        startsWith(ctx.sensorName, psuFanPrefix) && ctx.powerStatus)
    {
        powerOff();
    }
    return 0;
}

// ---- Thermal handlers -----------------------------------------------------

// When the sensor's upper-non-critical (warning-high) alarm is asserted, raise
// PWM to SetMaxPwm and treat it as a floor (ceiling-immune).
double raisePwmOnSensorUnc(const OemCondition& c, const std::string& sensorName,
                           bool /*powerStatus*/, bool& floor)
{
    auto setMaxPwm = c.params.find("SetMaxPwm");
    if (setMaxPwm == c.params.end())
    {
        return 0;
    }
    if (readThresholdAlarm(sensorName, warningInterface, "WarningAlarmHigh"))
    {
        floor = true;
        return setMaxPwm->second;
    }
    return 0;
}

// When the sensor's upper-critical (critical-high) alarm is asserted, power off
// the chassis.
double powerOffOnSensorUcr(const OemCondition& /*c*/,
                           const std::string& sensorName, bool powerStatus,
                           bool& /*floor*/)
{
    if (readThresholdAlarm(sensorName, criticalInterface,
                           "CriticalAlarmHigh") &&
        powerStatus)
    {
        powerOff();
    }
    return 0;
}

// Warn once per unrecognized ActionFunc so a config typo or missing handler is
// visible during platform bring-up without spamming the control loop.
void warnUnknownActionFunc(const std::string& actionFunc)
{
    static std::set<std::string> warned;
    if (warned.insert(actionFunc).second)
    {
        lg2::warning("OEM ActionFunc '{FUNC}' is not a registered handler; "
                     "condition ignored",
                     "FUNC", actionFunc);
    }
}

} // namespace

double processFanOem(const FanContext& ctx,
                     const std::vector<OemCondition>& conditions)
{
    if (ctx.readFailureCnt == nullptr)
    {
        return 0;
    }

    // Only Aspeed/PSU fan sensors participate in fan-failure counting.
    const bool isFan = startsWith(ctx.sensorName, aspeedFanPrefix) ||
                       startsWith(ctx.sensorName, psuFanPrefix);
    if (!isFan)
    {
        return 0;
    }

    if (!(ctx.reading > 0))
    {
        (*ctx.readFailureCnt)++;
    }

    double setpoint = 0;
    const auto& handlers = fanHandlers();
    for (const auto& condition : conditions)
    {
        auto it = handlers.find(condition.actionFunc);
        if (it != handlers.end())
        {
            setpoint = std::max(setpoint, it->second(condition, ctx));
        }
        else
        {
            warnUnknownActionFunc(condition.actionFunc);
        }
    }
    return setpoint;
}

double processThermalOem(int64_t /*zoneId*/, const std::string& sensorName,
                         bool powerStatus,
                         const std::vector<OemCondition>& conditions,
                         bool& floor)
{
    floor = false;

    // Only temperature sensors participate in thermal OEM monitoring.
    if (sensorName.find(tempSensorTag) == std::string::npos)
    {
        return 0;
    }

    double setpoint = 0;
    const auto& handlers = thermalHandlers();
    for (const auto& condition : conditions)
    {
        auto it = handlers.find(condition.actionFunc);
        if (it != handlers.end())
        {
            bool condFloor = false;
            double result =
                it->second(condition, sensorName, powerStatus, condFloor);
            if (result > setpoint)
            {
                setpoint = result;
            }
            if (condFloor)
            {
                floor = true;
            }
        }
        else
        {
            warnUnknownActionFunc(condition.actionFunc);
        }
    }
    return setpoint;
}

} // namespace pdk
