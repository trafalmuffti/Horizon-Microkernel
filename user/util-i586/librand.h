/*
 * librand.h - the shared PRNG for Horizon user programs.
 *
 * Header-only: each program that includes this file gets its own
 * generator (the state and the function are static), so programs stay
 * self-contained. The one architecture-specific input, the CPU
 * timestamp counter, is read through time.h in this directory -
 * rdtsc on i586, rdtime on riscv64 - so a program including this
 * header carries no architecture code of its own and builds for
 * every Horizon architecture unchanged.
 *
 * The generator is xorshift32 (Marsaglia), seeded from the timestamp
 * counter and re-stirred with it on every call. It serves TCP
 * initial sequence numbers, ephemeral ports, ICMP echo identifiers
 * (via netd's wolfIP port) and game tile spawns (ai2048).
 *
 * Entropy caveat: Horizon exposes no hardware entropy source, so the
 * TSC is the only varying input available in userspace. On an
 * emulator its low bits are only weakly unpredictable, which makes
 * the sequence more guessable than on a general-purpose OS. That is
 * acceptable for a hobby system on a trusted link, but this is
 * deliberately not a cryptographic RNG and must not be used to
 * generate keys or nonces.
 */

#pragma once

#include <stdint.h>

#include "time.h"   /* tsc_read32() */

static uint32_t librand_state;

/* Next 32-bit value from this program's xorshift32 generator. */
static uint32_t librand32(void)
{
    uint32_t x;

    if (librand_state == 0) {
        /* Golden-ratio constant keeps the first state away from zero
         * even if the TSC reads back as 0 on an unusual platform. */
        librand_state = tsc_read32() ^ 0x9E3779B9U;
        if (librand_state == 0)
            librand_state = 0x9E3779B9U;
    }

    /* Mix in fresh timer jitter so repeated calls do not form a pure,
     * trivially replayable sequence from a single seed. */
    librand_state ^= tsc_read32();

    x = librand_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    librand_state = x;

    return x;
}
