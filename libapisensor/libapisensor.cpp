#include "libapisensor.hpp"

#include "ipmi_sensor_offsets.hpp"
#include "libhelper/common.hpp"
#include "libhelper/dbus_utils.hpp"
#include "libhelper/gpio_utils.hpp"
#include "libhelper/sysfs_utils.hpp"

#include <sysfs_utils.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <unordered_map>
#include <variant>
#include <vector>

static constexpr bool debug = false;

// extern "C" all functions exported by this library.
// This ensures no C++ name mangling occurs when the
// functions are called using dlopen/dlsym from the
// dbus-sensors reactor.
extern "C"
{
double getFruStatus([[maybe_unused]] const std::string& sensorName)
{
    double reading = 0;
    bool fruAccessible = isFRUAccessible();
    if (fruAccessible)
    {
        setOffset(reading, ipmi::sensor::discrete::eventState4Offset);
    }
    else
    {
        setOffset(reading, ipmi::sensor::discrete::eventState1Offset);
    }

    return reading;
}

double getSensorvalue(const std::string& sensorName)
{
    return getPLDMSensorValue(sensorName);
}

double getBatteryStatus([[maybe_unused]] const std::string& sensorname)
{
    double reading = 0;
    bool warningLow = false;
    bool criticalLow = false;
    if (getSensorThreshold("P3V3_AUX", warningLow, criticalLow))
    {
        if (warningLow)
        {
            setOffset(reading, ipmi::sensor::discrete::eventState0Offset);
        }
        if (criticalLow)
        {
            setOffset(reading, ipmi::sensor::discrete::eventState1Offset);
        }
        setOffset(reading, ipmi::sensor::discrete::eventState2Offset);
    }

    return reading;
}

double getPowerUnitStatus([[maybe_unused]] const std::string& sensorName)
{
    double reading = 0;
    bool powerDown = false;
    bool powerCycle = false;
    if (getPowerState(powerDown, powerCycle))
    {
        if (powerDown)
        {
            setOffset(reading, ipmi::sensor::discrete::eventState0Offset);
        }
        if (powerCycle)
        {
            setOffset(reading, ipmi::sensor::discrete::eventState1Offset);
        }
    }

    return reading;
}

double getBmcFirmwareHealthStatus(
    [[maybe_unused]] const std::string& sensorName)
{
    double reading = 0;
    bool sensorUnavailable = false;
    bool sensorFailure = false;
    bool controllerAccessUnavailable = false;
    bool managementControllerOffline = false;

    if (getBmcFirmwareHealthState(sensorUnavailable, sensorFailure,
                                  controllerAccessUnavailable,
                                  managementControllerOffline))
    {
        if (sensorUnavailable)
        {
            setOffset(reading, ipmi::sensor::discrete::eventState0Offset);
        }
        if (controllerAccessUnavailable)
        {
            setOffset(reading, ipmi::sensor::discrete::eventState1Offset);
        }
        if (managementControllerOffline)
        {
            setOffset(reading, ipmi::sensor::discrete::eventState2Offset);
        }
        if (sensorFailure)
        {
            setOffset(reading, ipmi::sensor::discrete::eventState4Offset);
        }
    }

    return reading;
}

double getACPISystemStatus([[maybe_unused]] const std::string& sensorName)
{
    std::string hostState;
    dbus::getProperty(getSdBus(), hostService, hostObjectPath, hostIntf,
                      "CurrentHostState", hostState);
    double reading = 0;
    if (hostState == running)
    {
        setOffset(reading, ipmi::sensor::discrete::eventState0Offset);
    }
    else if (hostState == off)
    {
        setOffset(reading, ipmi::sensor::discrete::eventState6Offset);
    }
    else
    {
        setOffset(reading, ipmi::sensor::discrete::eventState13Offset);
    }
    return reading;
}

double getACPIDevice1Status([[maybe_unused]] const std::string& sensorName)
{
    namespace fs = std::filesystem;
    const fs::path hwmonRoot = fs::path(libapisensor::psu1hwmonpath) / "hwmon";
    std::error_code error;
    for (fs::directory_iterator it(hwmonRoot, error), end; !error && it != end;
         it.increment(error))
    {
        const std::string path = (it->path() / "power1_input").string();
        const double powerInput =
            sysfs::readAttributeValue(path.c_str(), __func__);
        int offset = ipmi::sensor::discrete::eventState3Offset;
        if (powerInput > 0)
        {
            offset = ipmi::sensor::discrete::eventState0Offset;
        }
        else if (powerInput == 0)
        {
            offset = ipmi::sensor::discrete::eventState1Offset;
        }
        double reading = 0;
        setOffset(reading, offset);
        return reading;
    }
    return std::numeric_limits<double>::quiet_NaN();
}

double getACPIDevice2Status([[maybe_unused]] const std::string& sensorName)
{
    namespace fs = std::filesystem;
    const fs::path hwmonRoot = fs::path(libapisensor::psu2hwmonpath) / "hwmon";
    std::error_code error;
    for (fs::directory_iterator it(hwmonRoot, error), end; !error && it != end;
         it.increment(error))
    {
        const std::string path = (it->path() / "power1_input").string();
        const double powerInput =
            sysfs::readAttributeValue(path.c_str(), __func__);
        int offset = ipmi::sensor::discrete::eventState3Offset;
        if (powerInput > 0)
        {
            offset = ipmi::sensor::discrete::eventState0Offset;
        }
        else if (powerInput == 0)
        {
            offset = ipmi::sensor::discrete::eventState1Offset;
        }
        double reading = 0;
        setOffset(reading, offset);
        return reading;
    }
    return std::numeric_limits<double>::quiet_NaN();
}

double getPSU1Status([[maybe_unused]] const std::string& sensorName)
{
    const char* devicePath = libapisensor::psu1hwmonpath;

    namespace fs = std::filesystem;
    const fs::path hwmonRoot = fs::path(devicePath) / "hwmon";
    std::error_code error;
    for (fs::directory_iterator it(hwmonRoot, error), end; !error && it != end;
         it.increment(error))
    {
        double reading = 0;
        setOffset(reading, ipmi::sensor::discrete::eventState0Offset);

        const std::string powerAlarmPath =
            (it->path() / "power1_alarm").string();
        if (sysfs::readAttributeValue(powerAlarmPath.c_str(), __func__) > 0)
        {
            setOffset(reading, ipmi::sensor::discrete::eventState2Offset);
        }

        const std::string inputBeepPath = (it->path() / "in1_beep").string();
        if (sysfs::readAttributeValue(inputBeepPath.c_str(), __func__) > 0)
        {
            setOffset(reading, ipmi::sensor::discrete::eventState3Offset);
        }
        return reading;
    }

    return 0;
}

double getPSU2Status([[maybe_unused]] const std::string& sensorName)
{
    const char* devicePath = libapisensor::psu2hwmonpath;

    namespace fs = std::filesystem;
    const fs::path hwmonRoot = fs::path(devicePath) / "hwmon";
    std::error_code error;
    for (fs::directory_iterator it(hwmonRoot, error), end; !error && it != end;
         it.increment(error))
    {
        double reading = 0;
        setOffset(reading, ipmi::sensor::discrete::eventState0Offset);

        const std::string powerAlarmPath =
            (it->path() / "power1_alarm").string();
        if (sysfs::readAttributeValue(powerAlarmPath.c_str(), __func__) > 0)
        {
            setOffset(reading, ipmi::sensor::discrete::eventState2Offset);
        }

        const std::string inputBeepPath = (it->path() / "in1_beep").string();
        if (sysfs::readAttributeValue(inputBeepPath.c_str(), __func__) > 0)
        {
            setOffset(reading, ipmi::sensor::discrete::eventState3Offset);
        }
        return reading;
    }

    return 0;
}

double getSystemEventLogStatus([[maybe_unused]] const std::string& sensorName)
{
    uint16_t entryCount = 0;
    if (!dbus::getProperty(getSdBus(), loggingSettingService,
                           loggingSettingObjPath, loggingSettingIntf,
                           "ipmiEntryCount", entryCount))
    {
        return std::numeric_limits<double>::quiet_NaN();
    }

    double reading = 0;
    if (entryCount == 0)
    {
        setOffset(reading, ipmi::sensor::discrete::eventState2Offset);
    }
    else
    {
        std::string policy;
        dbus::getProperty(getSdBus(), loggingSettingService,
                          loggingSettingObjPath, loggingSettingIntf,
                          "SelPolicy", policy);
        if (policy != selPolicyLinear)
        {
            constexpr uint16_t maxEntries = 1250;
            if (entryCount >= maxEntries - 1)
            {
                setOffset(reading, ipmi::sensor::discrete::eventState4Offset);
            }
            else if (entryCount >= maxEntries * 0.7)
            {
                setOffset(reading, ipmi::sensor::discrete::eventState5Offset);
            }
        }
    }

    return reading;
}

double getOSStatus(const std::string& sensorName)
{
    const std::string objectPath = libapisensor::sensorPathPrefix + sensorName;
    const auto connection = getSdBus();
    std::map<std::string, std::vector<std::string>> owners;
    if (!dbus::callMethodWithReply(
            connection, mapperService, mapperPath, mapperIntf, "GetObject",
            owners, objectPath,
            std::vector<std::string>{libapisensor::sensorStateInterface}) ||
        owners.empty())
    {
        return 0;
    }

    uint16_t state = 0;
    if (!dbus::getProperty(connection, owners.begin()->first, objectPath,
                           libapisensor::sensorStateInterface, "State", state))
    {
        return 0;
    }
    return state;
}

double getProcessor1Status([[maybe_unused]] const std::string& sensorName)
{
    const auto connection = getSdBus();
    double reading = 0;
    bool inputRead = false;
    const auto readAsserted = [&](const std::string& path,
                                  const std::string& interface, int offset) {
        std::map<std::string, std::vector<std::string>> owners;
        bool asserted = false;
        if (dbus::callMethodWithReply(connection, mapperService, mapperPath,
                                      mapperIntf, "GetObject", owners, path,
                                      std::vector<std::string>{interface}) &&
            !owners.empty() &&
            dbus::getProperty(connection, owners.begin()->first, path,
                              interface, "Asserted", asserted))
        {
            inputRead = true;
            if (asserted)
            {
                setOffset(reading, offset);
            }
        }
    };
    readAsserted(
        "/xyz/openbmc_project/host_error_monitor/processor/CPU1_CATERR_IERR",
        "xyz.openbmc_project.HostErrorMonitor.Processor.IERR",
        ipmi::sensor::discrete::eventState0Offset);
    readAsserted(
        "/xyz/openbmc_project/host_error_monitor/processor/CPU1_THERMTRIP",
        "xyz.openbmc_project.HostErrorMonitor.Processor.ThermalTrip",
        ipmi::sensor::discrete::eventState1Offset);

    const int presence = readGpioValue("/dev/gpiochip2", "CPU1_PRESENCE");
    inputRead |= presence >= 0;
    if (presence == 0)
    {
        setOffset(reading, ipmi::sensor::discrete::eventState7Offset);
    }
    return inputRead ? reading : std::numeric_limits<double>::quiet_NaN();
}

double getProcessor2Status([[maybe_unused]] const std::string& sensorName)
{
    const auto connection = getSdBus();
    double reading = 0;
    bool inputRead = false;
    const auto readAsserted = [&](const std::string& path,
                                  const std::string& interface, int offset) {
        std::map<std::string, std::vector<std::string>> owners;
        bool asserted = false;
        if (dbus::callMethodWithReply(connection, mapperService, mapperPath,
                                      mapperIntf, "GetObject", owners, path,
                                      std::vector<std::string>{interface}) &&
            !owners.empty() &&
            dbus::getProperty(connection, owners.begin()->first, path,
                              interface, "Asserted", asserted))
        {
            inputRead = true;
            if (asserted)
            {
                setOffset(reading, offset);
            }
        }
    };
    readAsserted(
        "/xyz/openbmc_project/host_error_monitor/processor/CPU1_CATERR_IERR",
        "xyz.openbmc_project.HostErrorMonitor.Processor.IERR",
        ipmi::sensor::discrete::eventState0Offset);
    readAsserted(
        "/xyz/openbmc_project/host_error_monitor/processor/CPU2_THERMTRIP",
        "xyz.openbmc_project.HostErrorMonitor.Processor.ThermalTrip",
        ipmi::sensor::discrete::eventState1Offset);

    const int presence = readGpioValue("/dev/gpiochip2", "CPU2_PRESENCE");
    inputRead |= presence >= 0;
    if (presence == 0)
    {
        setOffset(reading, ipmi::sensor::discrete::eventState7Offset);
    }
    return inputRead ? reading : std::numeric_limits<double>::quiet_NaN();
}

double getWatchdogStatus(const std::string& actionName)
{
    std::string action = actionName;
    if (actionName == "Watchdog2" ||
        actionName == "/xyz/openbmc_project/watchdog/host0")
    {
        const std::string watchdogPath = "/xyz/openbmc_project/watchdog/host0";
        const auto connection = getSdBus();
        std::map<std::string, std::vector<std::string>> owners;
        if (!dbus::callMethodWithReply(
                connection, mapperService, mapperPath, mapperIntf, "GetObject",
                owners, watchdogPath,
                std::vector<std::string>{libapisensor::watchdogIntf}) ||
            owners.empty() ||
            !dbus::getProperty(connection, owners.begin()->first, watchdogPath,
                               libapisensor::watchdogIntf, "ExpireAction",
                               action))
        {
            return 0;
        }
    }

    const auto separator = action.rfind('.');
    if (separator != std::string::npos)
    {
        action = action.substr(separator + 1);
    }

    const auto event = libapisensor::eventTypes.find(action);
    if (event == libapisensor::eventTypes.end())
    {
        return std::numeric_limits<double>::quiet_NaN();
    }
    double reading = 0;
    setOffset(reading, event->second);
    return reading;
}

} /* extern "C" */
