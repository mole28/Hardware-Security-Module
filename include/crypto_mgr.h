#ifndef CRYPTO_MGR_H
#define CRYPTO_MGR_H

#include <stddef.h>
#include <stdint.h>

#define CRYPTO_KEY_LEN 32  /* AES-256 = 256 bits = 32 bytes */
#define CRYPTO_IV_LEN  12  /* GCM standard IV = 12 bytes */
#define CRYPTO_TAG_LEN 16  /* GCM auth tag = 16 bytes */

typedef struct {
    uint8_t key[CRYPTO_KEY_LEN];
    int     key_loaded;   /* 1 = key active in RAM, 0 = wiped */
    int     is_mlocked;   /* 1 = memory locked in RAM via mlock() */
} crypto_ctx_t;

/* Generate a new random AES-256 key in RAM and lock its memory page */
int crypto_init(crypto_ctx_t *ctx);

/* Securely wipe (zeroize) the key from RAM */
void crypto_wipe(crypto_ctx_t *ctx);

/* Encrypt plaintext -> returns ciphertext length, or -1 on error */
int crypto_encrypt(const crypto_ctx_t *ctx,
                   const uint8_t *plaintext, size_t pt_len,
                   uint8_t *iv_out,
                   uint8_t *ciphertext_out,
                   uint8_t *tag_out);

/* Decrypt ciphertext & verify tag -> returns plaintext length, or -1 on error */
int crypto_decrypt(const crypto_ctx_t *ctx,
                   const uint8_t *iv,
                   const uint8_t *ciphertext, size_t ct_len,
                   const uint8_t *tag,
                   uint8_t *plaintext_out);

#endif /* CRYPTO_MGR_H */
