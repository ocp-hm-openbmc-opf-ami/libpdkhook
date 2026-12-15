// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace pdk
{

/*
 * A single OEM condition, decoupled from phosphor-pid-control's config types.
 * `actionFunc` selects the handler to run (function-pointer style dispatch);
 * `params` carries the numeric parameters for that handler.
 */
struct OemCondition
{
    std::string actionFunc;
    std::string name;
    std::map<std::string, double> params;
};

/*
 * Per-fan-sensor context passed from the thermal core to the hook.
 * `readFailureCnt` points at a counter shared across a single zone pass so a
 * platform can count how many fans in the zone have failed.
 */
struct FanContext
{
    int64_t zoneId = 0;
    std::string sensorName;
    double reading = 0;
    bool powerStatus = false;
    uint8_t* readFailureCnt = nullptr;
};

/*
 * Evaluate all fan-type OEM conditions for one fan sensor. Returns a PWM
 * setpoint (>0 to apply, 0 = no action).
 */
double processFanOem(const FanContext& ctx,
                     const std::vector<OemCondition>& conditions);

/*
 * Evaluate all thermal-type OEM conditions for one thermal sensor. Returns a
 * PWM setpoint (>0 to apply, 0 = no action). Sets `floor` true when the
 * returned setpoint must act as a minimum (ceiling-immune) value.
 */
double processThermalOem(int64_t zoneId, const std::string& sensorName,
                         bool powerStatus,
                         const std::vector<OemCondition>& conditions,
                         bool& floor);

} // namespace pdk
