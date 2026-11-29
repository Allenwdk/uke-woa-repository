// SPDX-License-Identifier: MIT
#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS
#endif
#include <stdio.h>
#include "uke_ir_proto.h"

static int g_Pass = 0, g_Fail = 0;
#define CHECK(c, m) do { if (!(c)) { printf("FAIL: %s (line %d)\n", m, __LINE__); g_Fail++; } else g_Pass++; } while (0)

int main(void)
{
    UINT32 pulses[128];
    UINT16 words[UKE_IR_MAX_SPI_WORDS];
    UINT32 nPulses, nWords;

    CHECK(UkeIrDutyToPulseWord(50U, 0U) == 0x00FFU, "50% duty active-high");
    CHECK(UkeIrDutyToPulseWord(33U, 0U) == 0x001FU, "33% duty active-high (5/16)");
    CHECK(UkeIrDutyToPulseWord(50U, 1U) == 0xFF00U, "50% duty active-low");

    nPulses = UkeIrBuildNecPulses(0x00U, 0x45U, pulses, 128U);
    CHECK(nPulses == 67U, "NEC pulse count 67");
    CHECK(pulses[0] == 9000U && pulses[1] == 4500U && pulses[66] == 562U, "NEC leader & stop");

    nWords = UkeIrEncodeSpiWords(pulses, nPulses, 38000U, 33U, 0U, words, UKE_IR_MAX_SPI_WORDS);
    /* NEC frame is ~67.5 ms -> ~2565 cycles @ 38 kHz + 1 trailing zero word */
    CHECK(nWords > 2500U && nWords < 2700U, "NEC 38 kHz SPI word count");
    CHECK(words[0] == 0x001FU, "starts with 33% carrier pulse");
    CHECK(words[nWords - 1U] == 0x0000U, "ends with inactive space word");

    /* Reject invalid zero pulse */
    pulses[3] = 0U;
    CHECK(UkeIrEncodeSpiWords(pulses, nPulses, 38000U, 33U, 0U, words, UKE_IR_MAX_SPI_WORDS) == 0U, "reject zero pulse");

    printf("UKE_IR_HOST_TEST=%s (%d assertions passed, %d failed)\n",
           g_Fail == 0 ? "PASS" : "FAIL", g_Pass, g_Fail);
    return g_Fail == 0 ? 0 : 1;
}
