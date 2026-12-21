#include "protocol.h"

#include <arpa/inet.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

int main(void)
{
    /* Test 1: Standard IEEE 802.3 CRC-32 test vector ("123456789" -> 0xCBF43926) */
    const char *vec = "123456789";
    uint32_t crc = proto_crc32((const uint8_t *)vec, strlen(vec));
    if (crc != 0xCBF43926U) {
        fprintf(stderr, "[FAIL] 1. CRC-32 mismatch: got 0x%08X\n", crc);
        return 1;
    }
    printf("[PASS] 1. IEEE 802.3 CRC-32 verified (0x%08X)\n", crc);

    /* Create local bidirectional socket pair to simulate TCP link */
    int sv[2];
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) != 0) {
        perror("[FAIL] socketpair");
        return 1;
    }

    /* Test 2: Valid round-trip (with payload + empty STATUS request) */
    const char *msg = "HSM binary protocol test";
    uint32_t msg_len = (uint32_t)strlen(msg);
    vault_packet_t pkt;

    if (proto_send_packet(sv[0], MSG_CMD_ENCRYPT, msg, msg_len) != 0 ||
        proto_recv_packet(sv[1], &pkt) != 0 ||
        pkt.hdr.type != MSG_CMD_ENCRYPT ||
        pkt.hdr.payload_len != msg_len ||
        memcmp(pkt.payload.raw, msg, msg_len) != 0) {
        fprintf(stderr, "[FAIL] 2. Packet round-trip with payload failed\n");
        close(sv[0]);
        close(sv[1]);
        return 1;
    }

    if (proto_send_packet(sv[0], MSG_CMD_STATUS, NULL, 0) != 0 ||
        proto_recv_packet(sv[1], &pkt) != 0 ||
        pkt.hdr.type != MSG_CMD_STATUS ||
        pkt.hdr.payload_len != 0) {
        fprintf(stderr, "[FAIL] 2. Empty STATUS packet round-trip failed\n");
        close(sv[0]);
        close(sv[1]);
        return 1;
    }
    printf("[PASS] 2. Packet send/recv round-trip (payload + empty STATUS)\n");

    /* Test 3: Corrupted payload byte must be rejected by CRC-32 */
    uint8_t bad_data[5] = {'A', 'B', 'C', 'D', 'E'};
    vault_header_t hdr;
    hdr.magic       = htons(VAULT_PROTO_MAGIC);
    hdr.type        = MSG_CMD_ENCRYPT;
    hdr.reserved    = 0;
    hdr.payload_len = htonl(sizeof(bad_data));
    hdr.crc32       = htonl(proto_crc32(bad_data, sizeof(bad_data)));

    bad_data[2] ^= 0xFF; /* Corrupt 1 byte after CRC calculation */

    if (send(sv[0], &hdr, sizeof(hdr), 0) != (ssize_t)sizeof(hdr) ||
        send(sv[0], bad_data, sizeof(bad_data), 0) != (ssize_t)sizeof(bad_data) ||
        proto_recv_packet(sv[1], &pkt) != -1) {
        fprintf(stderr, "[FAIL] 3. Corrupted payload was NOT rejected\n");
        close(sv[0]);
        close(sv[1]);
        return 1;
    }
    printf("[PASS] 3. Corrupted payload rejected by CRC-32 check\n");

    /* Test 4: Bad magic and oversized payload_len must be rejected */
    hdr.magic       = htons(0xBEEFU);
    hdr.payload_len = htonl(0);
    hdr.crc32       = htonl(0);
    if (send(sv[0], &hdr, sizeof(hdr), 0) != (ssize_t)sizeof(hdr) ||
        proto_recv_packet(sv[1], &pkt) != -1) {
        fprintf(stderr, "[FAIL] 4. Invalid magic was NOT rejected\n");
        close(sv[0]);
        close(sv[1]);
        return 1;
    }

    hdr.magic       = htons(VAULT_PROTO_MAGIC);
    hdr.payload_len = htonl(VAULT_MAX_PAYLOAD + 1U);
    if (send(sv[0], &hdr, sizeof(hdr), 0) != (ssize_t)sizeof(hdr) ||
        proto_recv_packet(sv[1], &pkt) != -1) {
        fprintf(stderr, "[FAIL] 4. Oversized payload was NOT rejected\n");
        close(sv[0]);
        close(sv[1]);
        return 1;
    }
    printf("[PASS] 4. Invalid magic & oversized payload rejected\n");

    close(sv[0]);
    close(sv[1]);

    printf("\nALL PROTOCOL TESTS PASSED!\n");
    return 0;
}
