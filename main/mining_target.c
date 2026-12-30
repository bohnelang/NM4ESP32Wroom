#include "mining_engine.h"
#include <math.h>
#include <string.h>

/* Bitcoin difficulty-1 target, represented big-endian for division. */
static const uint8_t s_diff1_target_be[32] = {
    0x00, 0x00, 0x00, 0x00, 0xff, 0xff,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00
};

esp_err_t mining_target_from_difficulty(double difficulty, uint8_t target[32])
{
    if (!target || !isfinite(difficulty) || difficulty <= 0.0)
        return ESP_ERR_INVALID_ARG;

    /*
     * Long-double byte-wise division avoids overflowing a 256-bit integer.
     * Each step divides (remainder * 256 + next_byte) by difficulty.
     */
    uint8_t target_be[32];
    long double remainder = 0.0L;
    for (size_t i = 0; i < sizeof(target_be); ++i) {
        long double dividend = remainder * 256.0L +
                               (long double)s_diff1_target_be[i];
        long double quotient = floorl(dividend / (long double)difficulty);
        if (quotient > 255.0L) quotient = 255.0L;
        if (quotient < 0.0L) quotient = 0.0L;
        target_be[i] = (uint8_t)quotient;
        remainder = dividend - quotient * (long double)difficulty;
        if (remainder < 0.0L) remainder = 0.0L;
    }

    /* A difficulty above the representable range has a zero target. */
    for (size_t i = 0; i < 32; ++i)
        target[i] = target_be[31 - i];
    return ESP_OK;
}
