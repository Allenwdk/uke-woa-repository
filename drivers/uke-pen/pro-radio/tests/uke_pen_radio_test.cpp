// SPDX-License-Identifier: MIT
#include "../uke_pen_radio_proto.h"
#include "../uke_pen_radio_power.h"
#include <cassert>
#include <cstdio>

template<typename Operation>
static void ExpectInterruption(Operation operation)
{
    try {
        operation();
    } catch (UkePenRadioInterrupted const &) {
        return;
    }
    assert(false);
}

static void TestDisplayLifetime()
{
    UkePenRadioPower power;
    // No traffic before the first display notification, including a login
    // during disconnected standby. Repeated ON/DIM does not break a session.
    ExpectInterruption([&] { power.Begin(); });
    power.SetDisplay(false);
    ExpectInterruption([&] { power.Begin(); });
    power.SetDisplay(true);
    const auto initial = power.Begin();
    power.SetDisplay(true);
    assert(initial == power.Begin());

    struct Pending {
        UkePenRadioPower &power;
        bool sleep;
        bool wake;
        int get()
        {
            if (sleep) power.SetDisplay(false);
            if (wake) power.SetDisplay(true);
            return 42;
        }
    };
    unsigned requests = 0;
    auto submit = [&](uint64_t generation, bool sleep, bool wake) {
        return power.Await(generation, [&] {
            ++requests;
            return Pending{power, sleep, wake};
        });
    };
    assert(submit(initial, false, false) == 42);
    ExpectInterruption([&] { submit(initial, true, false); });
    // No follow-up discovery, battery read or haptic delivery after OFF.
    ExpectInterruption([&] { submit(initial, false, false); });
    assert(requests == 2);
    power.SetDisplay(true);
    const auto resumed = power.Begin();
    assert(resumed != initial);
    ExpectInterruption([&] { submit(initial, false, false); });
    ExpectInterruption([&] { submit(resumed, true, true); });
    ExpectInterruption([&] { submit(resumed, false, false); });
    assert(requests == 3);
    assert(submit(power.Begin(), false, false) == 42);
    assert(requests == 4);
}

int main()
{
    const uint8_t squeezeAck[] = {0xDC, 0x01, 0x00};
    const uint8_t strengthAck[] = {0xDA, 0x01, 0x00};
    const uint8_t doubleTapAck[] = {0xDF, 0x01, 0x00};
    const uint8_t plainAck[] = {0x5F, 0x01, 0x00};
    const uint8_t slideAck[] = {0xE3, 0x01, 0x00};
    const uint8_t caps[] = {0x81, 0x02, 0x71, 0x03};

    assert(!UkePenFe12Matches(0x5C, doubleTapAck, sizeof(doubleTapAck), 1));
    assert(UkePenFe12Matches(0x5C, squeezeAck, sizeof(squeezeAck), 1));
    assert(!UkePenFe12Matches(0x5A, squeezeAck, sizeof(squeezeAck), 1));
    assert(UkePenFe12Matches(0x5A, strengthAck, sizeof(strengthAck), 1));
    assert(!UkePenFe12Matches(0x5F, strengthAck, sizeof(strengthAck), 1));
    assert(UkePenFe12Matches(0x5F, doubleTapAck, sizeof(doubleTapAck), 1));
    assert(UkePenFe12Matches(0x5F, plainAck, sizeof(plainAck), 1));
    assert(!UkePenFe12Matches(0x63, doubleTapAck, sizeof(doubleTapAck), 1));
    assert(UkePenFe12Matches(0x63, slideAck, sizeof(slideAck), 1));
    assert(!UkePenFe12Matches(0x59, slideAck, sizeof(slideAck), 1));
    assert(!UkePenFe12Matches(0x5F, doubleTapAck, 2, 0));
    assert(UkePenFe12Matches(0x01, caps, sizeof(caps), 2));
    assert(!UkePenFe12Matches(0x01, caps, sizeof(caps), 3));
    assert(UkePenFe11HapticType(0x1003, UKE_PEN_HAPTIC_DOUBLE_TAP) == 3);
    assert(UkePenFe11HapticType(0x1006, 0x14) == 1);
    assert(UkePenFe11HapticType(0x1007, 0x13) == 2);
    assert(UkePenFe11HapticType(0x100B, 0x11) == 4);
    TestDisplayLifetime();
    std::puts("UKE_PEN_RADIO_TEST=PASS (protocol and display lifetime)");
}
