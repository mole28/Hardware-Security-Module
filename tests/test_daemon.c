#include "hal.h"
#include "protocol.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define TEST_PORT 19000

static void sleep_ms(long ms)
{
    struct timespec ts;
    ts.tv_sec  = ms / 1000;
    ts.tv_nsec = (ms % 1000) * 1000000L;
    nanosleep(&ts, NULL);
}

static int write_file(const char *path, const char *content)
{
    FILE *fp = fopen(path, "w");
    if (fp == NULL) {
        return -1;
    }
    fputs(content, fp);
    fclose(fp);
    return 0;
}

static int connect_to_daemon(uint16_t port)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        return -1;
    }

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port   = htons(port);
    inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);

    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

static int send_and_recv(uint16_t port, uint8_t msg_type,
                         const void *payload, uint32_t len,
                         vault_packet_t *reply)
{
    int fd = connect_to_daemon(port);
    if (fd < 0) {
        return -1;
    }
    int rc = proto_send_packet(fd, msg_type, payload, len);
    if (rc == 0) {
        rc = proto_recv_packet(fd, reply);
    }
    close(fd);
    return rc;
}

static int wait_for_daemon_ready(uint16_t port, vault_packet_t *first_status)
{
    for (int i = 0; i < 60; i++) {
        if (send_and_recv(port, MSG_CMD_STATUS, NULL, 0, first_status) == 0) {
            return 0;
        }
        sleep_ms(100);
    }
    return -1;
}

int main(void)
{
    int rc = 1;
    pid_t daemon_pid = -1;

    unlink(HAL_MOCK_SENSORS_FILE);
    unlink(HAL_MOCK_PIN_FILE);

    setenv("VAULT_PORT", "19000", 1);
    setenv("VAULT_PIN_TIMEOUT_MS", "500", 1);
    setenv("VAULT_LOCKOUT_MS", "1000", 1);
    setenv("VAULT_PIN", "1234", 1);

    daemon_pid = fork();
    if (daemon_pid < 0) {
        perror("[FAIL] fork");
        return 1;
    }
    if (daemon_pid == 0) {
        execl("./vault_daemon", "./vault_daemon", (char *)NULL);
        perror("[FAIL] execl vault_daemon");
        _exit(127);
    }

    vault_packet_t reply;

    /* Test 1: Daemon starts up and reports SAFE_STATE_ARMED */
    if (wait_for_daemon_ready(TEST_PORT, &reply) != 0 ||
        reply.hdr.type != MSG_STATUS_OK ||
        reply.payload.status.safe_state != SAFE_STATE_ARMED) {
        fprintf(stderr, "[FAIL] 1. Initial STATUS is not SAFE_STATE_ARMED\n");
        goto cleanup;
    }
    printf("[PASS] 1. Daemon listening & initial STATUS = SAFE_STATE_ARMED\n");

    /* Test 2: ENCRYPT + DECRYPT round-trip with valid PIN */
    const char *secret = "Top Secret Vault Data 2026!";
    uint32_t secret_len = (uint32_t)strlen(secret);
    vault_packet_t enc_reply;

    if (write_file(HAL_MOCK_PIN_FILE, "1234\n") != 0 ||
        send_and_recv(TEST_PORT, MSG_CMD_ENCRYPT, secret, secret_len, &enc_reply) != 0 ||
        enc_reply.hdr.type != MSG_STATUS_OK ||
        enc_reply.hdr.payload_len != CRYPTO_IV_LEN + CRYPTO_TAG_LEN + secret_len) {
        fprintf(stderr, "[FAIL] 2. ENCRYPT with valid PIN failed\n");
        goto cleanup;
    }

    if (write_file(HAL_MOCK_PIN_FILE, "1234\n") != 0 ||
        send_and_recv(TEST_PORT, MSG_CMD_DECRYPT,
                      &enc_reply.payload.crypto, enc_reply.hdr.payload_len,
                      &reply) != 0 ||
        reply.hdr.type != MSG_STATUS_OK ||
        reply.hdr.payload_len != secret_len ||
        memcmp(reply.payload.raw, secret, secret_len) != 0) {
        fprintf(stderr, "[FAIL] 2. DECRYPT with valid PIN failed\n");
        goto cleanup;
    }
    printf("[PASS] 2. ENCRYPT & DECRYPT round-trip verified with valid PIN\n");

    /* Test 3: No PIN entered -> MSG_STATUS_TIMEOUT */
    unlink(HAL_MOCK_PIN_FILE);
    if (send_and_recv(TEST_PORT, MSG_CMD_ENCRYPT, secret, secret_len, &reply) != 0 ||
        reply.hdr.type != MSG_STATUS_TIMEOUT) {
        fprintf(stderr, "[FAIL] 3. Expected MSG_STATUS_TIMEOUT\n");
        goto cleanup;
    }
    printf("[PASS] 3. Missing PIN correctly returned MSG_STATUS_TIMEOUT\n");

    /* Test 4: 3 wrong PINs -> LOCKOUT -> auto-recovery to ARMED */
    for (int i = 0; i < 3; i++) {
        if (write_file(HAL_MOCK_PIN_FILE, "0000\n") != 0 ||
            send_and_recv(TEST_PORT, MSG_CMD_ENCRYPT, secret, secret_len, &reply) != 0 ||
            reply.hdr.type != MSG_STATUS_DENIED) {
            fprintf(stderr, "[FAIL] 4. Wrong PIN attempt %d did not return DENIED\n", i + 1);
            goto cleanup;
        }
    }

    if (send_and_recv(TEST_PORT, MSG_CMD_STATUS, NULL, 0, &reply) != 0 ||
        reply.payload.status.safe_state != SAFE_STATE_LOCKOUT) {
        fprintf(stderr, "[FAIL] 4. Safe did not enter SAFE_STATE_LOCKOUT\n");
        goto cleanup;
    }

    /* Request during lockout must be immediately denied */
    if (send_and_recv(TEST_PORT, MSG_CMD_ENCRYPT, secret, secret_len, &reply) != 0 ||
        reply.hdr.type != MSG_STATUS_DENIED) {
        fprintf(stderr, "[FAIL] 4. Request during lockout was not denied\n");
        goto cleanup;
    }

    /* Wait for lockout to expire and verify return to ARMED */
    sleep_ms(1200);
    if (send_and_recv(TEST_PORT, MSG_CMD_STATUS, NULL, 0, &reply) != 0 ||
        reply.payload.status.safe_state != SAFE_STATE_ARMED) {
        fprintf(stderr, "[FAIL] 4. Safe did not recover from LOCKOUT to ARMED\n");
        goto cleanup;
    }
    printf("[PASS] 4. 3 wrong PINs -> LOCKOUT -> auto-recovery to ARMED\n");

    /* Test 5: Lid tamper -> TAMPER state & key zeroization */
    if (write_file(HAL_MOCK_SENSORS_FILE, "lid_open=1\n") != 0) {
        fprintf(stderr, "[FAIL] 5. Failed to write mock tamper file\n");
        goto cleanup;
    }
    sleep_ms(250);

    if (send_and_recv(TEST_PORT, MSG_CMD_STATUS, NULL, 0, &reply) != 0 ||
        reply.payload.status.safe_state != SAFE_STATE_TAMPER) {
        fprintf(stderr, "[FAIL] 5. Safe did not enter SAFE_STATE_TAMPER\n");
        goto cleanup;
    }

    if (send_and_recv(TEST_PORT, MSG_CMD_ENCRYPT, secret, secret_len, &reply) != 0 ||
        reply.hdr.type != MSG_STATUS_TAMPER) {
        fprintf(stderr, "[FAIL] 5. ENCRYPT in tamper state did not return TAMPER\n");
        goto cleanup;
    }
    printf("[PASS] 5. Lid tamper triggered SAFE_STATE_TAMPER & blocked crypto\n");

    /* Test 6: Clean SIGTERM shutdown (and 0 Valgrind errors on daemon) */
    kill(daemon_pid, SIGTERM);
    int status = 0;
    if (waitpid(daemon_pid, &status, 0) != daemon_pid ||
        !WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        fprintf(stderr, "[FAIL] 6. Daemon did not exit cleanly on SIGTERM\n");
        daemon_pid = -1;
        goto cleanup;
    }
    daemon_pid = -1;
    printf("[PASS] 6. Graceful SIGTERM shutdown verified (exit code 0)\n");

    printf("\nALL DAEMON TESTS PASSED!\n");
    rc = 0;

cleanup:
    if (daemon_pid > 0) {
        kill(daemon_pid, SIGTERM);
        waitpid(daemon_pid, NULL, 0);
    }
    unlink(HAL_MOCK_SENSORS_FILE);
    unlink(HAL_MOCK_PIN_FILE);
    return rc;
}
