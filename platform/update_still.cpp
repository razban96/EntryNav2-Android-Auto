// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Whether the car is parked, read over a short vMOST session (see update_still.hpp).
#include "update_still.hpp"

#include <errno.h>
#include <poll.h>
#include <stdio.h>

#include "car_vehicle.hpp"
#include "evo_log.hpp"
#include "vmost_client.hpp"

namespace evo {
namespace {

// Every reading that can decide has come: no need to wait longer.
bool complete(const StillReadings& r) {
    bool applied;
    return r.wheel.seen && r.gearBox >= 0 && parkingBrakeApplied(r.handBrake, r.standstill, applied);
}

void onMessage(void* msg, void* user) {
    StillReadings* r = static_cast<StillReadings*>(user);
    VmostMsgView m;
    if (!r || !parseVmostMsg(msg, m)) {
        return;
    }
    uint16_t speed;
    int value;
    if (decodeCarSpeed(m, speed)) {
        r->wheel = WheelSpeed(speed, monoMs());
    } else if ((value = decodeGearBox(m)) >= 0) {
        r->gearBox = value;
    } else if ((value = decodeReverseGear(m)) >= 0) {
        r->reverseGear = value;
    } else if ((value = decodeHandBrake(m)) >= 0) {
        r->handBrake = value;
    } else if ((value = decodeStandstillParkingBrake(m)) >= 0) {
        r->standstill = value;
    }
}

// The reads, then what vmostd hands over until every reading came or waitMs passed. False once the session broke.
bool readAll(VmostClient& vmost, const StillReadings& readings, unsigned waitMs) {
    static const uint16_t kReads[] = {kCarSpeedFkt, kGearBoxFkt, kReverseGearFkt, kHandBrakeFkt, kStandstillFkt};
    static const uint8_t kNoParameters[1] = {0};
    int fd = -1;
    if (vmost.fileDescriptorGet(&fd) != 0 || fd < 0) {
        return false;
    }
    for (size_t i = 0; i < sizeof(kReads) / sizeof(kReads[0]); ++i) {
        VmostMsgOut m;
        buildVmostGet(m, kVehicleFblock, kVehicleInstance, kReads[i], kNoParameters);
        vmost.send(&m);  // one refused is a reading that does not come
        if (!vmost.linked()) {
            return false;
        }
    }
    const uint32_t end = monoMs() + waitMs;
    for (;;) {
        const int32_t left = static_cast<int32_t>(end - monoMs());
        if (complete(readings) || left <= 0) {
            return true;
        }
        struct pollfd p;
        p.fd = fd;
        p.events = POLLIN;
        p.revents = 0;
        const int n = poll(&p, 1, left > 50 ? 50 : left);
        if (n < 0 && errno != EINTR) {
            return false;
        }
        if (n > 0 && ((p.revents & (POLLERR | POLLHUP | POLLNVAL)) || vmost.processMessages() != 0)) {
            return false;
        }
    }
}

}  // namespace

bool carStandsStill(const StillReadings& r, std::string& why) {
    int32_t gear = 0;
    const bool hasGear = carGear(r.gearBox, r.reverseGear, gear);
    bool brake = false;
    const bool hasBrake = parkingBrakeApplied(r.handBrake, r.standstill, brake);
    if (r.wheel.valid() && r.wheel.raw != 0) {
        char text[40];
        snprintf(text, sizeof(text), "moving at %.1f km/h", r.wheel.kmh());
        why = text;
        return false;
    }
    if (hasGear && gear == aa::kGearReverse) {
        why = "in reverse gear";
        return false;
    }
    if ((hasGear && gear == aa::kGearPark) || (hasBrake && brake)) {
        why = brake ? "parking brake applied" : "in Park";
        return true;
    }
    if (hasGear && gear == aa::kGearDrive) {
        why = "in drive";
        return false;
    }
    if (hasBrake) {
        why = "parking brake released, not in Park";
        return false;
    }
    if (r.wheel.valid()) {
        why = "wheels still, no parking brake to read";
        return true;
    }
    why = "the car did not say whether it is parked";
    return false;
}

bool readCarStandsStill(unsigned waitMs, std::string& why) {
    StillReadings readings;
    VmostClient vmost;
    if (vmost.load() != VmostClient::kLoaded) {
        why = "the car's vMOST bus cannot be read";
        return false;
    }
    if (vmost.connect(onMessage, &readings, 0) != 0) {
        vmost.unload();
        why = "vMOST: vmostd refused the connection";
        return false;
    }
    const bool copied = vmost.shadowRegister(kVehicleFblock, kVehicleInstance) == 0;
    const bool answered = copied && readAll(vmost, readings, waitMs);
    if (answered) {
        vmost.shadowDeregister(kVehicleFblock, kVehicleInstance);
    }
    vmost.disconnect();
    vmost.unload();
    if (!answered) {
        why = copied ? "vMOST: the connection broke while the car was read"
                     : "vMOST: the copy of the Vehicle block was refused";
        return false;
    }
    return carStandsStill(readings, why);
}

}  // namespace evo
