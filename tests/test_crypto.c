#include "crypto_mgr.h"

#include <stdio.h>
#include <string.h>

int main(void)
{
    crypto_ctx_t ctx;
    const char *secret_msg = "Hello HSM Safe - Top Secret 2026!";
    size_t msg_len = strlen(secret_msg);

    uint8_t iv[CRYPTO_IV_LEN];
    uint8_t tag[CRYPTO_TAG_LEN];
    uint8_t ciphertext[128];
    uint8_t decrypted[128];

    /* Test 1: Init key in RAM */
    if (crypto_init(&ctx) != 0 || !ctx.key_loaded) {
        fprintf(stderr, "[FAIL] crypto_init failed\n");
        return 1;
    }
    printf("[PASS] 1. Key generated in RAM (mlocked=%d)\n", ctx.is_mlocked);

    /* Test 2: Encrypt & Decrypt round-trip */
    int ct_len = crypto_encrypt(&ctx, (const uint8_t *)secret_msg, msg_len,
                                iv, ciphertext, tag);
    if (ct_len != (int)msg_len) {
        fprintf(stderr, "[FAIL] crypto_encrypt failed\n");
        return 1;
    }

    memset(decrypted, 0, sizeof(decrypted));
    int pt_len = crypto_decrypt(&ctx, iv, ciphertext, (size_t)ct_len,
                                tag, decrypted);
    if (pt_len != (int)msg_len || memcmp(decrypted, secret_msg, msg_len) != 0) {
        fprintf(stderr, "[FAIL] Decrypted text mismatch\n");
        return 1;
    }
    printf("[PASS] 2. Encrypt & Decrypt match: \"%.*s\"\n", pt_len, decrypted);

    /* Test 3: Tampered ciphertext must be rejected by GCM tag */
    ciphertext[0] ^= 0xFF; /* Flip bits in byte 0 */
    if (crypto_decrypt(&ctx, iv, ciphertext, (size_t)ct_len, tag, decrypted) != -1) {
        fprintf(stderr, "[FAIL] Tampered ciphertext was NOT rejected!\n");
        return 1;
    }
    printf("[PASS] 3. Tampered ciphertext rejected by GCM Auth Tag\n");

    /* Test 4: Wipe key -> all 32 bytes must be 0x00 and decrypt must fail */
    crypto_wipe(&ctx);
    int all_zero = 1;
    for (int i = 0; i < CRYPTO_KEY_LEN; i++) {
        if (ctx.key[i] != 0x00) {
            all_zero = 0;
        }
    }
    if (!all_zero || ctx.key_loaded != 0) {
        fprintf(stderr, "[FAIL] Key was not completely zeroized!\n");
        return 1;
    }
    if (crypto_decrypt(&ctx, iv, ciphertext, (size_t)ct_len, tag, decrypted) != -1) {
        fprintf(stderr, "[FAIL] Decrypt succeeded after key wipe!\n");
        return 1;
    }
    printf("[PASS] 4. RAM key 100%% zeroized (32x 0x00) and crypto locked\n");

    printf("\nALL CRYPTO TESTS PASSED!\n");
    return 0;
}
