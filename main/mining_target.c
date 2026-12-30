#include "mining_engine.h"
#include <math.h>
#include <stdint.h>
#include <string.h>

/* Bitcoin difficulty-1 target, big-endian: 00000000ffff0000... */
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

    /* Use as much fixed-point precision as the 64-bit divider permits.
       A 1e16 scale still keeps byte*scale+carry below INT64_MAX. */
    const uint64_t preferred_scale = UINT64_C(10000000000000000);
    long double max_scale = (long double)INT64_MAX / (long double)difficulty;
    if (max_scale < 1.0L) {
        memset(target, 0, 32);
        return ESP_OK;
    }
    uint64_t scale = preferred_scale;
    if (max_scale < (long double)preferred_scale)
        scale = (uint64_t)max_scale;
    if (scale == 0) scale = 1;
    long double scaled = (long double)difficulty * (long double)scale;
    if (scaled > (long double)INT64_MAX) scaled = (long double)INT64_MAX;
    uint64_t divisor = (uint64_t)(scaled + 0.5L);
    if (!divisor) divisor = 1;

    uint8_t product[36] = {0};
    uint64_t carry = 0;
    for (int i = 31; i >= 0; --i) {
        uint64_t value = (uint64_t)s_diff1_target_be[i] * scale + carry;
        product[i + 4] = (uint8_t)value;
        carry = value >> 8;
    }
    for (int i = 3; i >= 0; --i) {
        product[i] = (uint8_t)carry;
        carry >>= 8;
    }

    uint8_t quotient[36] = {0};
    uint64_t remainder = 0;
    for (size_t i = 0; i < sizeof(product); ++i) {
        /* Bitwise long division: divisor <= INT64_MAX, so 2*remainder+1
           always fits in uint64_t without compiler-specific 128-bit types. */
        uint8_t q = 0;
        for (int bit = 7; bit >= 0; --bit) {
            remainder = (remainder << 1) | ((product[i] >> bit) & 1u);
            q <<= 1;
            if (remainder >= divisor) {
                remainder -= divisor;
                q |= 1u;
            }
        }
        quotient[i] = q;
    }

    /* Saturate if the quotient needs more than 256 bits. */
    for (size_t i = 0; i < 4; ++i) {
        if (quotient[i] != 0) {
            memset(target, 0xff, 32);
            return ESP_OK;
        }
    }
    for (size_t i = 0; i < 32; ++i)
        target[i] = quotient[35 - i];
    return ESP_OK;
}
