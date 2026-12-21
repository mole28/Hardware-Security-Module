#ifndef PROTOCOL_H
#define PROTOCOL_H

#include "crypto_mgr.h"
#include <stddef.h>
#include <stdint.h>

#define VAULT_PROTO_MAGIC 0x4853U
#define VAULT_MAX_DATA    256U    /* Max plaintext/ciphertext payload in bytes */
#define VAULT_MAX_PAYLOAD (VAULT_MAX_DATA + CRYPTO_IV_LEN + CRYPTO_TAG_LEN)
#define VAULT_TCP_PORT    9000

/* Command types (Client -> Safe) and Reply types (Safe -> Client) */
typedef enum {
    /* Client requests */
    MSG_CMD_ENCRYPT    = 1,
    MSG_CMD_DECRYPT    = 2,
    MSG_CMD_STATUS     = 3,

    /* Safe responses */
    MSG_STATUS_OK      = 10,
    MSG_STATUS_DENIED  = 11,
    MSG_STATUS_TIMEOUT = 12,
    MSG_STATUS_TAMPER  = 13,
    MSG_STATUS_ERROR   = 14
} vault_msg_type_t;

/* Safe operational states (returned inside STATUS reply) */
typedef enum {
    SAFE_STATE_INIT     = 0,
    SAFE_STATE_ARMED    = 1,
    SAFE_STATE_WAIT_PIN = 2,
    SAFE_STATE_LOCKOUT  = 3,
    SAFE_STATE_TAMPER   = 4
} vault_safe_state_t;

/* Fixed 12-byte packet header (transmitted in Network Byte Order / Big-Endian) */
typedef struct {
    uint16_t magic;       /* 2 bytes: VAULT_PROTO_MAGIC (0x4853) */
    uint8_t  type;        /* 1 byte:  vault_msg_type_t */
    uint8_t  reserved;    /* 1 byte:  always 0 */
    uint32_t payload_len; /* 4 bytes: actual payload bytes following header */
    uint32_t crc32;       /* 4 bytes: IEEE 802.3 CRC-32 over payload bytes */
} vault_header_t;

_Static_assert(sizeof(vault_header_t) == 12, "vault_header_t must be 12 bytes");

/* Payload body using a union */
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

/* Standard IEEE 802.3 CRC-32 checksum */
uint32_t proto_crc32(const uint8_t *data, size_t len);

/* Serialize header (Big-Endian + CRC-32) and send full packet over socket fd.
 * Returns 0 on success, -1 on error. */
int proto_send_packet(int fd, uint8_t msg_type,
                      const void *payload, uint32_t payload_len);

/* Receive full packet from socket fd, verify magic, length, and CRC-32.
 * Returns 0 on success, -1 on error or invalid/corrupted packet. */
int proto_recv_packet(int fd, vault_packet_t *out_pkt);

#endif /* PROTOCOL_H */
