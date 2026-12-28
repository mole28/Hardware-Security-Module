#ifndef PROTOCOL_H
#define PROTOCOL_H

#include "crypto_mgr.h"
#include <stddef.h>
#include <stdint.h>

#define VAULT_PROTO_MAGIC 0x4853U
#define VAULT_MAX_DATA    256U
#define VAULT_MAX_PAYLOAD (VAULT_MAX_DATA + CRYPTO_IV_LEN + CRYPTO_TAG_LEN)
#define VAULT_TCP_PORT    9000

typedef enum {
    MSG_CMD_ENCRYPT    = 1,
    MSG_CMD_DECRYPT    = 2,
    MSG_CMD_STATUS     = 3,

    MSG_STATUS_OK      = 10,
    MSG_STATUS_DENIED  = 11,
    MSG_STATUS_TIMEOUT = 12,
    MSG_STATUS_TAMPER  = 13,
    MSG_STATUS_ERROR   = 14
} vault_msg_type_t;

typedef enum {
    SAFE_STATE_INIT     = 0,
    SAFE_STATE_ARMED    = 1,
    SAFE_STATE_WAIT_PIN = 2,
    SAFE_STATE_LOCKOUT  = 3,
    SAFE_STATE_TAMPER   = 4
} vault_safe_state_t;

typedef struct {
    uint16_t magic;
    uint8_t  type;
    uint8_t  reserved;
    uint32_t payload_len;
    uint32_t crc32;
} vault_header_t;

_Static_assert(sizeof(vault_header_t) == 12, "vault_header_t must be 12 bytes");

typedef union {
    uint8_t raw[VAULT_MAX_PAYLOAD];

    struct {
        uint8_t iv[CRYPTO_IV_LEN];
        uint8_t tag[CRYPTO_TAG_LEN];
        uint8_t ciphertext[VAULT_MAX_DATA];
    } crypto;

    struct {
        uint8_t safe_state;
    } status;
} vault_payload_t;

typedef struct {
    vault_header_t  hdr;
    vault_payload_t payload;
} vault_packet_t;

uint32_t proto_crc32(const uint8_t *data, size_t len);

int proto_send_packet(int fd, uint8_t msg_type,
                      const void *payload, uint32_t payload_len);

int proto_recv_packet(int fd, vault_packet_t *out_pkt);

#endif
