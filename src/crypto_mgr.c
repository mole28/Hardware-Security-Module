#include "crypto_mgr.h"

#include <limits.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/mman.h>
#include <openssl/evp.h>
#include <openssl/rand.h>

int crypto_init(crypto_ctx_t *ctx)
{
    if (!ctx) {
        return -1;
    }

    memset(ctx, 0, sizeof(*ctx));

    /* Lock the key memory in RAM so the OS won't swap it to disk */
    if (mlock(ctx->key, CRYPTO_KEY_LEN) == 0) {
        ctx->is_mlocked = 1;
    } else {
        perror("[crypto] warning: mlock failed");
    }

    /* Generate 32 cryptographically strong random bytes for AES-256 */
    if (RAND_bytes(ctx->key, CRYPTO_KEY_LEN) != 1) {
        crypto_wipe(ctx);
        return -1;
    }

    ctx->key_loaded = 1;
    return 0;
}

void crypto_wipe(crypto_ctx_t *ctx)
{
    if (!ctx) {
        return;
    }

    /* explicit_bzero cannot be removed by compiler optimization (-O2) */
    explicit_bzero(ctx->key, CRYPTO_KEY_LEN);
    ctx->key_loaded = 0;

    if (ctx->is_mlocked) {
        munlock(ctx->key, CRYPTO_KEY_LEN);
        ctx->is_mlocked = 0;
    }
}

int crypto_encrypt(const crypto_ctx_t *ctx,
                   const uint8_t *plaintext, size_t pt_len,
                   uint8_t *iv_out,
                   uint8_t *ciphertext_out,
                   uint8_t *tag_out)
{
    EVP_CIPHER_CTX *evp = NULL;
    int len = 0;
    int total_len = 0;
    int ret = -1;

    if (!ctx || !ctx->key_loaded || !iv_out || !tag_out || pt_len > INT_MAX) {
        return -1;
    }
    if (pt_len > 0 && (!plaintext || !ciphertext_out)) {
        return -1;
    }

    /* Fresh random IV for every encryption */
    if (RAND_bytes(iv_out, CRYPTO_IV_LEN) != 1) {
        return -1;
    }

    evp = EVP_CIPHER_CTX_new();
    if (!evp) {
        return -1;
    }

    if (EVP_EncryptInit_ex(evp, EVP_aes_256_gcm(), NULL, NULL, NULL) != 1) {
        goto cleanup;
    }
    if (EVP_CIPHER_CTX_ctrl(evp, EVP_CTRL_GCM_SET_IVLEN, CRYPTO_IV_LEN, NULL) != 1) {
        goto cleanup;
    }
    if (EVP_EncryptInit_ex(evp, NULL, NULL, ctx->key, iv_out) != 1) {
        goto cleanup;
    }

    if (pt_len > 0) {
        if (EVP_EncryptUpdate(evp, ciphertext_out, &len, plaintext, (int)pt_len) != 1) {
            goto cleanup;
        }
        total_len = len;
    }

    if (EVP_EncryptFinal_ex(evp, ciphertext_out + total_len, &len) != 1) {
        goto cleanup;
    }
    total_len += len;

    /* Extract 16-byte authentication tag */
    if (EVP_CIPHER_CTX_ctrl(evp, EVP_CTRL_GCM_GET_TAG, CRYPTO_TAG_LEN, tag_out) != 1) {
        goto cleanup;
    }

    ret = total_len;

cleanup:
    EVP_CIPHER_CTX_free(evp);
    return ret;
}

int crypto_decrypt(const crypto_ctx_t *ctx,
                   const uint8_t *iv,
                   const uint8_t *ciphertext, size_t ct_len,
                   const uint8_t *tag,
                   uint8_t *plaintext_out)
{
    EVP_CIPHER_CTX *evp = NULL;
    uint8_t tag_copy[CRYPTO_TAG_LEN];
    int len = 0;
    int total_len = 0;
    int ret = -1;

    if (!ctx || !ctx->key_loaded || !iv || !tag || ct_len > INT_MAX) {
        return -1;
    }
    if (ct_len > 0 && (!ciphertext || !plaintext_out)) {
        return -1;
    }

    memcpy(tag_copy, tag, CRYPTO_TAG_LEN);

    evp = EVP_CIPHER_CTX_new();
    if (!evp) {
        return -1;
    }

    if (EVP_DecryptInit_ex(evp, EVP_aes_256_gcm(), NULL, NULL, NULL) != 1) {
        goto cleanup;
    }
    if (EVP_CIPHER_CTX_ctrl(evp, EVP_CTRL_GCM_SET_IVLEN, CRYPTO_IV_LEN, NULL) != 1) {
        goto cleanup;
    }
    if (EVP_DecryptInit_ex(evp, NULL, NULL, ctx->key, iv) != 1) {
        goto cleanup;
    }

    if (ct_len > 0) {
        if (EVP_DecryptUpdate(evp, plaintext_out, &len, ciphertext, (int)ct_len) != 1) {
            goto cleanup;
        }
        total_len = len;
    }

    /* Provide expected auth tag before finalizing */
    if (EVP_CIPHER_CTX_ctrl(evp, EVP_CTRL_GCM_SET_TAG, CRYPTO_TAG_LEN, tag_copy) != 1) {
        goto cleanup;
    }

    /* Returns <= 0 if ciphertext or tag was tampered with! */
    if (EVP_DecryptFinal_ex(evp, plaintext_out + total_len, &len) <= 0) {
        if (ct_len > 0) {
            explicit_bzero(plaintext_out, ct_len);
        }
        goto cleanup;
    }
    total_len += len;

    ret = total_len;

cleanup:
    EVP_CIPHER_CTX_free(evp);
    return ret;
}
