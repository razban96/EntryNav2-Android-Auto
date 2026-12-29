// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// An update from a USB stick writes the system partition and restarts the unit: only while the car is parked. The
// iDrive app only knows reverse gear for sure, so the install asks the car itself before it writes anything
// (UpdateHost::standsStill, update_install.hpp).
//
// The readings are those of car_vehicle.hpp, from the Vehicle block 05.00: one copy of the block's messages and one
// plain read (Get) of the wheel speed, the gear, the reverse gear and the two parking brake statuses, over a short
// vMOST session of its own (Android Auto, which holds the service's, is stopped by then). Nothing is set on the car.
#ifndef ENTRY_AAD_PLATFORM_UPDATE_STILL_HPP
#define ENTRY_AAD_PLATFORM_UPDATE_STILL_HPP

#include <string>

#include "wheel_speed.hpp"

namespace evo {

// The raw statuses, as car_vehicle.hpp decodes them; -1 (or a speed not seen): no answer.
struct StillReadings {
    WheelSpeed wheel;
    int gearBox, reverseGear, handBrake, standstill;
    StillReadings() : gearBox(-1), reverseGear(-1), handBrake(-1), standstill(-1) {}
};

// Parked: not moving, not in reverse, and either in Park or with the parking brake applied. A stop in drive or with the
// brake released is a red light, not a parked car. Without any gear or brake to read, wheels that stand still are
// enough; without those either, no. why: what decided, for the report.
bool carStandsStill(const StillReadings& readings, std::string& why);

const unsigned kStillReadMs = 3000;  // the car answers a read within milliseconds
// Asks the car, for waitMs at most. False too when it cannot be asked, or vmostd leaves before the end.
bool readCarStandsStill(unsigned waitMs, std::string& why);

}  // namespace evo

#endif  // ENTRY_AAD_PLATFORM_UPDATE_STILL_HPP
