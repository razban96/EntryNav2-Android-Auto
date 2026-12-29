// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The car stands still before an update writes anything (platform/update_still.hpp): the rule on every reading, and the
// short vMOST session that reads the car, on a stand-in library (tests/fake_vmostclient.c). Runs on the PC and on ARM
// under QEMU.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <string>

#include "evo_log.hpp"
#include "update_still.hpp"
#include "vmost_client.hpp"

#define CHECK(cond)                                                         \
    do {                                                                    \
        if (!(cond)) {                                                      \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            exit(1);                                                        \
        }                                                                   \
    } while (0)

namespace {

const int kNone = -1;

// Raw values as the car sends them; the wheel speed in 1/64 km/h, kNone: no answer.
bool still(int wheel, int gearBox, int reverseGear, int handBrake, int standstill, std::string* why = nullptr) {
    evo::StillReadings r;
    if (wheel != kNone) {
        r.wheel = evo::WheelSpeed(static_cast<uint16_t>(wheel), 1);
    }
    r.gearBox = gearBox;
    r.reverseGear = reverseGear;
    r.handBrake = handBrake;
    r.standstill = standstill;
    std::string text;
    const bool yes = evo::carStandsStill(r, text);
    CHECK(!text.empty());
    if (why) {
        *why = text;
    }
    return yes;
}

void rule() {
    const int park = 3, reverse = 2, neutral = 1, drive = 5, noGear = 15;
    const int applied = 2, released = 1, noBrake = 3;
    // Parked: the gearbox in Park, or the parking brake applied.
    CHECK(still(0, park, 1, released, 0));
    CHECK(still(0, drive, 1, applied, 0));
    CHECK(still(0, noGear, 1, applied, kNone));       // a manual gearbox
    CHECK(still(0, neutral, 1, noBrake, 1));          // the brake as the standstill functions give it
    CHECK(still(kNone, park, kNone, kNone, kNone));   // Park alone is enough while no speed says otherwise
    CHECK(still(0xFFFF, park, kNone, kNone, kNone));  // the car has no speed to give
    // At a red light: the wheels stand still, but the car is being driven.
    std::string why;
    CHECK(!still(0, drive, 1, released, 0, &why) && why.find("drive") != std::string::npos);
    CHECK(!still(0, neutral, 1, released, 0));
    CHECK(!still(0, noGear, 1, released, 0));
    CHECK(!still(0, drive, 1, kNone, kNone));
    // Moving, whatever else is said; the slightest speed counts.
    CHECK(!still(1, park, 1, applied, 1, &why) && why.find("km/h") != std::string::npos);
    CHECK(!still(3200, drive, 1, released, 0));
    // Reverse gear, by either status.
    CHECK(!still(0, reverse, 1, applied, 1, &why) && why.find("reverse") != std::string::npos);
    CHECK(!still(0, noGear, 2, applied, 1));
    // Neither gear nor brake readable: the wheels alone decide.
    CHECK(still(0, noGear, kNone, noBrake, kNone));
    CHECK(still(0, kNone, kNone, kNone, kNone));
    // Nothing known: no.
    CHECK(!still(kNone, kNone, kNone, kNone, kNone, &why) && why.find("did not say") != std::string::npos);
    CHECK(!still(0xFFFF, noGear, 0, 0, kNone));
    CHECK(!still(kNone, drive, 1, kNone, kNone));
    printf("PASS the rule\n");
}

std::string readAll(const std::string& path) {
    std::string text;
    char buf[4096];
    FILE* f = fopen(path.c_str(), "re");
    size_t n;
    while (f && (n = fread(buf, 1, sizeof(buf), f)) > 0) {
        text.append(buf, n);
    }
    if (f) {
        fclose(f);
    }
    return text;
}
bool has(const std::string& text, const char* what) {
    return text.find(what) != std::string::npos;
}
int count(const std::string& text, const std::string& what) {
    int n = 0;
    for (size_t at = text.find(what); at != std::string::npos; at = text.find(what, at + what.size())) {
        ++n;
    }
    return n;
}

void session(const char* library) {
    char dir[] = "/tmp/entry-still-test-XXXXXX";
    CHECK(mkdtemp(dir));
    const std::string sock = std::string(dir) + "/vmost_sockstream", sent = std::string(dir) + "/sent.log";
    setenv("FAKE_VMOST_LOG", sent.c_str(), 1);
    evo::setVmostForTest(sock.c_str(), library);
    std::string why;
    // No vmostd: nothing is known, so no.
    CHECK(!evo::readCarStandsStill(500, why) && has(why, "vMOST") && readAll(sent).empty());

    const int listener = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    strncpy(addr.sun_path, sock.c_str(), sizeof(addr.sun_path) - 1);
    CHECK(listener >= 0 && bind(listener, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0);

    // Parked: five plain reads of the Vehicle block, nothing else sent, everything given back, at once.
    setenv("FAKE_VEHICLE", "621=0000 228=03 22C=01 CB5=02 D01=01", 1);
    uint32_t before = evo::monoMs();
    CHECK(evo::readCarStandsStill(5000, why));
    CHECK(evo::monoMs() - before < 2500);
    std::string log = readAll(sent);
    CHECK(count(log, "send ") == 5 && count(log, " op=1 len=0 :") == 5 && count(log, "send addr=ffff 05.00.") == 5);
    CHECK(count(log, "register 05.00\n") == 2 && has(log, "deregister 05.00\ndisconnect\n"));  // "deregister" too
    CHECK(count(log, "disconnect\n") == 1);

    // Moving, Park or not.
    setenv("FAKE_VEHICLE", "621=0C80 228=05 22C=01 CB5=01 D01=00", 1);
    CHECK(!evo::readCarStandsStill(5000, why) && has(why, "50.0 km/h"));
    // Only some answers: what came decides, once the time is over.
    setenv("FAKE_VEHICLE", "228=03", 1);
    before = evo::monoMs();
    CHECK(evo::readCarStandsStill(300, why));
    CHECK(evo::monoMs() - before >= 300 && evo::monoMs() - before < 2500);
    // The car answers nothing.
    setenv("FAKE_VEHICLE", "", 1);
    CHECK(!evo::readCarStandsStill(300, why) && has(why, "did not say"));
    // vmostd refuses the copy: nothing is read.
    setenv("FAKE_VEHICLE", "621=0000 228=03 22C=01 CB5=02 D01=01", 1);
    setenv("FAKE_VMOST_FAIL_REGISTER", "1", 1);
    unlink(sent.c_str());
    CHECK(!evo::readCarStandsStill(300, why) && has(why, "vMOST"));
    log = readAll(sent);
    CHECK(count(log, "send ") == 0 && !has(log, "deregister") && count(log, "disconnect\n") == 1);
    unsetenv("FAKE_VMOST_FAIL_REGISTER");
    // vmostd leaves meanwhile: a broken session proves nothing, and the library is let go once (vmost_client.hpp).
    const char* const ways[] = {"hangup", "broken", "deaf"};
    for (size_t i = 0; i < sizeof(ways) / sizeof(ways[0]); ++i) {
        unlink(sent.c_str());
        setenv("FAKE_VMOST_GONE_AFTER", "3", 1);
        setenv("FAKE_VMOST_GONE_HOW", ways[i], 1);
        CHECK(!evo::readCarStandsStill(1000, why) && has(why, "vMOST"));
        log = readAll(sent);
        CHECK(!has(log, "deregister") && count(log, "disconnect\n") == 1);
    }
    unsetenv("FAKE_VMOST_GONE_AFTER");
    unsetenv("FAKE_VMOST_GONE_HOW");
    unsetenv("FAKE_VEHICLE");
    close(listener);
    unlink(sock.c_str());
    unlink(sent.c_str());
    rmdir(dir);
    printf("PASS the session\n");
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        fprintf(stderr, "usage: %s <stand-in vMOST library>\n", argv[0]);
        return 2;
    }
    rule();
    session(argv[1]);
    printf("PASS update only when the car stands still\n");
    return 0;
}
