#ifndef CRYPTO_MGR_H
#define CRYPTO_MGR_H

#include <stddef.h>
#include <stdint.h>

#define CRYPTO_KEY_LEN 32
#define CRYPTO_IV_LEN  12
#define CRYPTO_TAG_LEN 16

typedef struct {
    uint8_t key[CRYPTO_KEY_LEN];
    int     key_loaded;
    int     is_mlocked;
} crypto_ctx_t;

int crypto_init(crypto_ctx_t *ctx);

void crypto_wipe(crypto_ctx_t *ctx);

int crypto_encrypt(const crypto_ctx_t *ctx,
                   const uint8_t *plaintext, size_t pt_len,
                   uint8_t *iv_out,
                   uint8_t *ciphertext_out,
                   uint8_t *tag_out);

int crypto_decrypt(const crypto_ctx_t *ctx,
                   const uint8_t *iv,
                   const uint8_t *ciphertext, size_t ct_len,
                   const uint8_t *tag,
                   uint8_t *plaintext_out);

#endif
