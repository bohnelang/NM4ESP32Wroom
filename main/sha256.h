#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint32_t version;
    unsigned char prev_hash[32];
    unsigned char merkle_root[32];
    uint32_t timestamp;
    uint32_t difficulty;
    uint32_t nonce;
} hash_block;

typedef union {
    uint32_t hash[8];
    unsigned char bytes[32];
} miner_sha256_hash;

#ifdef __cplusplus
extern "C" {
#endif

void sha256_transform3(miner_sha256_hash *ctx, unsigned char *msg);
void sha2563(miner_sha256_hash *ctx, unsigned char *msg, size_t len);
void sha256midstate3(miner_sha256_hash *ctx, hash_block *hb);
bool sha256header3(miner_sha256_hash *midpoint, miner_sha256_hash *ctx,
                   hash_block *hb);

#ifdef __cplusplus
}
#endif
