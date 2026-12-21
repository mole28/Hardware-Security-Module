#include "protocol.h"

#include <arpa/inet.h>
#include <errno.h>
#include <string.h>
#include <sys/socket.h>

static int send_all(int fd, const uint8_t *buf, size_t len)
{
    size_t total = 0;
    while (total < len) {
        ssize_t n = send(fd, buf + total, len - total, MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return -1;
        }
        if (n == 0) {
            return -1;
        }
        total += (size_t)n;
    }
    return 0;
}

static int recv_all(int fd, uint8_t *buf, size_t len)
{
    size_t total = 0;
    while (total < len) {
        ssize_t n = recv(fd, buf + total, len - total, 0);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return -1;
        }
        if (n == 0) {
            return -1; /* Connection closed prematurely */
        }
        total += (size_t)n;
    }
    return 0;
}

uint32_t proto_crc32(const uint8_t *data, size_t len)
{
    uint32_t crc = 0xFFFFFFFFU;
    if (data == NULL && len > 0) {
        return 0;
    }
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; bit++) {
            if (crc & 1U) {
                crc = (crc >> 1) ^ 0xEDB88320U;
            } else {
                crc >>= 1;
            }
        }
    }
    return ~crc;
}

int proto_send_packet(int fd, uint8_t msg_type,
                      const void *payload, uint32_t payload_len)
{
    if (fd < 0 || payload_len > VAULT_MAX_PAYLOAD) {
        return -1;
    }
    if (payload_len > 0 && payload == NULL) {
        return -1;
    }

    uint32_t crc = proto_crc32((const uint8_t *)payload, payload_len);

    vault_header_t wire_hdr;
    wire_hdr.magic       = htons(VAULT_PROTO_MAGIC);
    wire_hdr.type        = msg_type;
    wire_hdr.reserved    = 0;
    wire_hdr.payload_len = htonl(payload_len);
    wire_hdr.crc32       = htonl(crc);

    if (send_all(fd, (const uint8_t *)&wire_hdr, sizeof(wire_hdr)) != 0) {
        return -1;
    }
    if (payload_len > 0) {
        if (send_all(fd, (const uint8_t *)payload, payload_len) != 0) {
            return -1;
        }
    }
    return 0;
}

int proto_recv_packet(int fd, vault_packet_t *out_pkt)
{
    if (fd < 0 || out_pkt == NULL) {
        return -1;
    }

    memset(out_pkt, 0, sizeof(*out_pkt));

    vault_header_t wire_hdr;
    if (recv_all(fd, (uint8_t *)&wire_hdr, sizeof(wire_hdr)) != 0) {
        return -1;
    }

    out_pkt->hdr.magic       = ntohs(wire_hdr.magic);
    out_pkt->hdr.type        = wire_hdr.type;
    out_pkt->hdr.reserved    = wire_hdr.reserved;
    out_pkt->hdr.payload_len = ntohl(wire_hdr.payload_len);
    out_pkt->hdr.crc32       = ntohl(wire_hdr.crc32);

    if (out_pkt->hdr.magic != VAULT_PROTO_MAGIC) {
        return -1;
    }
    if (out_pkt->hdr.payload_len > VAULT_MAX_PAYLOAD) {
        return -1;
    }

    if (out_pkt->hdr.payload_len > 0) {
        if (recv_all(fd, out_pkt->payload.raw, out_pkt->hdr.payload_len) != 0) {
            return -1;
        }
    }

    uint32_t calc_crc = proto_crc32(out_pkt->payload.raw,
                                    out_pkt->hdr.payload_len);
    if (calc_crc != out_pkt->hdr.crc32) {
        return -1;
    }

    return 0;
}
