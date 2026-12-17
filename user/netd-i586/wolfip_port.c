/*
 * wolfip_port.c – Horizon platform hooks required by wolfIP.
 *
 * wolfip.h declares wolfIP_getrandom() under "External requirements": the
 * stack calls it but each port must supply it.  It seeds TCP initial
 * sequence numbers, ephemeral source ports and ICMP echo identifiers.
 * The randomness itself lives in util's librand.h, shared with every
 * other Horizon program that needs a PRNG.
 */

#include <stdint.h>
#include "../util-i586/librand.h"   /* librand32() */

uint32_t wolfIP_getrandom(void)
{
    return librand32();
}
