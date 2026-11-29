// SPDX-License-Identifier: MIT
#include "uke_ir_proto.h"

UINT16 UkeIrDutyToPulseWord(UINT32 dutyPct, UINT32 negated)
{
    UINT32 bits;
    UINT16 pulse;

    if (dutyPct == 0U || dutyPct >= 100U) {
        dutyPct = UKE_IR_DEFAULT_DUTY_PCT;
    }
    bits = ((dutyPct * 16U) + 50U) / 100U;
    if (bits < 1U) bits = 1U;
    if (bits > 15U) bits = 15U;
    pulse = (UINT16)((1U << bits) - 1U);
    return negated ? (UINT16)(~pulse) : pulse;
}

/* Standard NEC 38 kHz frame: 9000 us mark, 4500 us space, 32 LSB-first bits, 562 us stop mark = 67 intervals */
UINT32 UkeIrBuildNecPulses(UINT8 addr, UINT8 cmd, UINT32 *outUs, UINT32 cap)
{
    UINT32 frame;
    UINT32 n = 0U;
    UINT32 bit;

    if (outUs == 0 || cap < 67U) {
        return 0U;
    }
    frame = ((UINT32)addr) |
            (((UINT32)(UINT8)(~addr)) << 8U) |
            (((UINT32)cmd) << 16U) |
            (((UINT32)(UINT8)(~cmd)) << 24U);

    outUs[n++] = 9000U;
    outUs[n++] = 4500U;
    for (bit = 0U; bit < 32U; ++bit) {
        outUs[n++] = 562U;
        outUs[n++] = ((frame >> bit) & 1U) ? 1688U : 562U;
    }
    outUs[n++] = 562U;
    return n;
}

/* Cumulative edge quantization matching ir-spi-uke.c */
UINT32 UkeIrEncodeSpiWords(
    const UINT32 *pulsesUs,
    UINT32 count,
    UINT32 carrierHz,
    UINT32 dutyPct,
    UINT32 negated,
    UINT16 *outWords,
    UINT32 capWords
)
{
    UINT16 pulseWord, spaceWord;
    UINT64 elapsed = 0ULL, cycles = 0ULL, prev = 0ULL;
    UINT32 i, outIdx = 0U;

    if (pulsesUs == 0 || outWords == 0 || count == 0U || count > UKE_IR_MAX_PULSES) {
        return 0U;
    }
    if (carrierHz < 10000U || carrierHz > 100000U) {
        carrierHz = UKE_IR_DEFAULT_CARRIER_HZ;
    }

    pulseWord = UkeIrDutyToPulseWord(dutyPct, negated);
    spaceWord = negated ? 0xFFFFU : 0x0000U;

    for (i = 0U; i < count; ++i) {
        if (pulsesUs[i] == 0U) {
            return 0U;
        }
        elapsed += (UINT64)pulsesUs[i];
        if (elapsed > 1000000ULL) {
            return 0U;
        }
    }
    cycles = ((elapsed * (UINT64)carrierHz) + 500000ULL) / 1000000ULL;
    if (cycles == 0ULL || (cycles + 1ULL) > (UINT64)capWords) {
        return 0U;
    }

    elapsed = 0ULL;
    for (i = 0U; i < count; ++i) {
        UINT16 val = ((i & 1U) != 0U) ? spaceWord : pulseWord;
        elapsed += (UINT64)pulsesUs[i];
        cycles = ((elapsed * (UINT64)carrierHz) + 500000ULL) / 1000000ULL;
        while (prev < cycles) {
            outWords[outIdx++] = val;
            prev++;
        }
    }
    outWords[outIdx++] = spaceWord;
    return outIdx;
}
