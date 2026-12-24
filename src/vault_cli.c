#include "protocol.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#define CLI_RECV_TIMEOUT_SEC 20
#define CLI_EXIT_OK          0
#define CLI_EXIT_USAGE       1
#define CLI_EXIT_REJECTED    2

static void print_usage(const char *prog)
{
    fprintf(stderr, "Usage:\n");
    fprintf(stderr, "  %s <host> <port> status\n", prog);
    fprintf(stderr, "  %s <host> <port> encrypt <plaintext>\n", prog);
    fprintf(stderr, "  %s <host> <port> decrypt <hex_bundle>\n", prog);
}

static const char *safe_state_name(uint8_t state)
{
    switch (state) {
        case SAFE_STATE_INIT:     return "INIT";
        case SAFE_STATE_ARMED:    return "ARMED";
        case SAFE_STATE_WAIT_PIN: return "WAIT_PIN";
        case SAFE_STATE_LOCKOUT:  return "LOCKOUT";
        case SAFE_STATE_TAMPER:   return "TAMPER";
        default:                  return "UNKNOWN";
    }
}

static const char *reply_status_name(uint8_t type)
{
    switch (type) {
        case MSG_STATUS_OK:      return "OK";
        case MSG_STATUS_DENIED:  return "DENIED";
        case MSG_STATUS_TIMEOUT: return "TIMEOUT";
        case MSG_STATUS_TAMPER:  return "TAMPER";
        case MSG_STATUS_ERROR:   return "ERROR";
        default:                 return "UNKNOWN";
    }
}

static int hex_nibble(char c)
{
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

static int hex_decode(const char *hex, uint8_t *out, size_t max_out)
{
    size_t hex_len = strlen(hex);
    if (hex_len == 0 || (hex_len % 2) != 0) {
        return -1;
    }

    size_t byte_len = hex_len / 2;
    if (byte_len > max_out) {
        return -1;
    }

    for (size_t i = 0; i < byte_len; i++) {
        int hi = hex_nibble(hex[i * 2]);
        int lo = hex_nibble(hex[i * 2 + 1]);
        if (hi < 0 || lo < 0) {
            return -1;
        }
        out[i] = (uint8_t)((hi << 4) | lo);
    }
    return (int)byte_len;
}

static void print_hex(const uint8_t *buf, size_t len)
{
    for (size_t i = 0; i < len; i++) {
        printf("%02X", buf[i]);
    }
    printf("\n");
}

static int connect_tcp(const char *host, uint16_t port)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        return -1;
    }

    struct timeval tv;
    tv.tv_sec  = CLI_RECV_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port   = htons(port);
    if (inet_pton(AF_INET, host, &addr.sin_addr) != 1) {
        close(fd);
        return -1;
    }

    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

int main(int argc, char *argv[])
{
    int fd = -1;
    int exit_code = CLI_EXIT_USAGE;
    uint8_t req_buf[VAULT_MAX_PAYLOAD];
    vault_packet_t reply;

    memset(req_buf, 0, sizeof(req_buf));
    memset(&reply, 0, sizeof(reply));

    if (argc < 4) {
        print_usage(argv[0]);
        goto cleanup;
    }

    const char *host = argv[1];
    char *endptr = NULL;
    long port_val = strtol(argv[2], &endptr, 10);
    if (argv[2][0] == '\0' || *endptr != '\0' || port_val < 1 || port_val > 65535) {
        fprintf(stderr, "[CLI] Invalid port: %s\n", argv[2]);
        goto cleanup;
    }

    const char *cmd = argv[3];
    uint8_t msg_type = 0;
    uint32_t req_len = 0;

    if (strcmp(cmd, "status") == 0) {
        if (argc != 4) {
            print_usage(argv[0]);
            goto cleanup;
        }
        msg_type = MSG_CMD_STATUS;
    } else if (strcmp(cmd, "encrypt") == 0) {
        if (argc != 5) {
            print_usage(argv[0]);
            goto cleanup;
        }
        size_t plain_len = strlen(argv[4]);
        if (plain_len == 0 || plain_len > VAULT_MAX_DATA) {
            fprintf(stderr, "[CLI] Plaintext must be 1..%u bytes\n", VAULT_MAX_DATA);
            goto cleanup;
        }
        memcpy(req_buf, argv[4], plain_len);
        msg_type = MSG_CMD_ENCRYPT;
        req_len  = (uint32_t)plain_len;
    } else if (strcmp(cmd, "decrypt") == 0) {
        if (argc != 5) {
            print_usage(argv[0]);
            goto cleanup;
        }
        int decoded = hex_decode(argv[4], req_buf, VAULT_MAX_PAYLOAD);
        int min_dec = (int)(CRYPTO_IV_LEN + CRYPTO_TAG_LEN + 1U);
        if (decoded < min_dec) {
            fprintf(stderr, "[CLI] Invalid or too short hex bundle\n");
            goto cleanup;
        }
        msg_type = MSG_CMD_DECRYPT;
        req_len  = (uint32_t)decoded;
    } else {
        print_usage(argv[0]);
        goto cleanup;
    }

    fd = connect_tcp(host, (uint16_t)port_val);
    if (fd < 0) {
        perror("[CLI] Connection failed");
        goto cleanup;
    }

    if (proto_send_packet(fd, msg_type, (req_len > 0) ? req_buf : NULL, req_len) != 0) {
        fprintf(stderr, "[CLI] Failed to send request\n");
        goto cleanup;
    }

    if (proto_recv_packet(fd, &reply) != 0) {
        fprintf(stderr, "[CLI] Failed to receive reply\n");
        goto cleanup;
    }

    if (reply.hdr.type != MSG_STATUS_OK) {
        fprintf(stderr, "[CLI] Rejected: %s\n", reply_status_name(reply.hdr.type));
        exit_code = CLI_EXIT_REJECTED;
        goto cleanup;
    }

    if (msg_type == MSG_CMD_STATUS) {
        if (reply.hdr.payload_len != (uint32_t)sizeof(reply.payload.status)) {
            fprintf(stderr, "[CLI] Malformed status reply\n");
            goto cleanup;
        }
        printf("STATE: %s\n", safe_state_name(reply.payload.status.safe_state));
    } else if (msg_type == MSG_CMD_ENCRYPT) {
        print_hex(reply.payload.raw, reply.hdr.payload_len);
    } else {
        printf("%.*s\n", (int)reply.hdr.payload_len, (const char *)reply.payload.raw);
    }

    exit_code = CLI_EXIT_OK;

cleanup:
    if (fd >= 0) {
        close(fd);
    }
    explicit_bzero(req_buf, sizeof(req_buf));
    explicit_bzero(&reply, sizeof(reply));
    return exit_code;
}
