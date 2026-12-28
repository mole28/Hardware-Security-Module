#include "crypto_mgr.h"
#include "hal.h"
#include "protocol.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#define VAULT_DEFAULT_PIN            "1234"
#define VAULT_DEFAULT_REARM_PIN      "999999"
#define VAULT_DEFAULT_POWEROFF_PIN   "000000"
#define VAULT_EXIT_REARM             42
#define VAULT_EXIT_POWEROFF          43
#define VAULT_DEFAULT_PIN_TIMEOUT_MS 15000
#define VAULT_DEFAULT_LOCKOUT_MS     30000
#define VAULT_MAX_PIN_ATTEMPTS       3
#define VAULT_POLL_TICK_MS           100
#define VAULT_CLIENT_RCV_TIMEOUT_SEC 5

typedef enum {
    PIN_AUTH_OK      = 0,
    PIN_AUTH_DENIED  = 1,
    PIN_AUTH_TIMEOUT = 2,
    PIN_AUTH_TAMPER  = 3,
    PIN_AUTH_ABORT   = 4
} pin_auth_result_t;

typedef struct {
    crypto_ctx_t       crypto;
    vault_safe_state_t state;
    int                failed_attempts;
    int64_t            lockout_until_ms;
    uint16_t           port;
    int                pin_timeout_ms;
    int                lockout_ms;
    char               expected_pin[32];
    char               rearm_pin[32];
    char               poweroff_pin[32];
    int                exit_code;
} daemon_ctx_t;

static volatile sig_atomic_t g_stop_requested = 0;

static void handle_stop_signal(int sig)
{
    (void)sig;
    g_stop_requested = 1;
}

static int install_signals(void)
{
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = handle_stop_signal;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;

    if (sigaction(SIGTERM, &sa, NULL) != 0) {
        return -1;
    }
    if (sigaction(SIGINT, &sa, NULL) != 0) {
        return -1;
    }

    struct sigaction sa_ign;
    memset(&sa_ign, 0, sizeof(sa_ign));
    sa_ign.sa_handler = SIG_IGN;
    sigemptyset(&sa_ign.sa_mask);
    if (sigaction(SIGPIPE, &sa_ign, NULL) != 0) {
        return -1;
    }
    return 0;
}

static int64_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000LL + (int64_t)(ts.tv_nsec / 1000000L);
}

static void load_config(daemon_ctx_t *ctx)
{
    ctx->port           = VAULT_TCP_PORT;
    ctx->pin_timeout_ms = VAULT_DEFAULT_PIN_TIMEOUT_MS;
    ctx->lockout_ms     = VAULT_DEFAULT_LOCKOUT_MS;
    snprintf(ctx->expected_pin, sizeof(ctx->expected_pin), "%s", VAULT_DEFAULT_PIN);
    snprintf(ctx->rearm_pin, sizeof(ctx->rearm_pin), "%s", VAULT_DEFAULT_REARM_PIN);
    snprintf(ctx->poweroff_pin, sizeof(ctx->poweroff_pin), "%s", VAULT_DEFAULT_POWEROFF_PIN);

    const char *env_port = getenv("VAULT_PORT");
    if (env_port != NULL) {
        long p = strtol(env_port, NULL, 10);
        if (p > 0 && p <= 65535) {
            ctx->port = (uint16_t)p;
        }
    }

    const char *env_to = getenv("VAULT_PIN_TIMEOUT_MS");
    if (env_to != NULL) {
        long v = strtol(env_to, NULL, 10);
        if (v > 0) {
            ctx->pin_timeout_ms = (int)v;
        }
    }

    const char *env_lock = getenv("VAULT_LOCKOUT_MS");
    if (env_lock != NULL) {
        long v = strtol(env_lock, NULL, 10);
        if (v > 0) {
            ctx->lockout_ms = (int)v;
        }
    }

    const char *env_pin = getenv("VAULT_PIN");
    if (env_pin != NULL && env_pin[0] != '\0') {
        snprintf(ctx->expected_pin, sizeof(ctx->expected_pin), "%s", env_pin);
    }

    const char *env_rearm = getenv("VAULT_REARM_PIN");
    if (env_rearm != NULL && env_rearm[0] != '\0') {
        snprintf(ctx->rearm_pin, sizeof(ctx->rearm_pin), "%s", env_rearm);
    }

    const char *env_poweroff = getenv("VAULT_POWEROFF_PIN");
    if (env_poweroff != NULL && env_poweroff[0] != '\0') {
        snprintf(ctx->poweroff_pin, sizeof(ctx->poweroff_pin), "%s", env_poweroff);
    }
}

static int verify_pin_const_time(const char *input, size_t input_len,
                                 const char *expected)
{
    size_t exp_len = strlen(expected);
    size_t max_len = (input_len > exp_len) ? input_len : exp_len;
    unsigned char diff = (unsigned char)(input_len != exp_len);

    for (size_t i = 0; i < max_len; i++) {
        unsigned char a = (i < input_len) ? (unsigned char)input[i] : 0U;
        unsigned char b = (i < exp_len)   ? (unsigned char)expected[i] : 0U;
        diff |= (unsigned char)(a ^ b);
    }
    return (diff == 0);
}

static const char *tamper_reason_name(hal_tamper_reason_t reason)
{
    switch (reason) {
        case TAMPER_LID_OPEN: return "LID OPEN";
        case TAMPER_LIGHT:    return "LIGHT BREACH";
        case TAMPER_MOTION:   return "MOTION DETECTED";
        case TAMPER_NONE:
        default:              return "NONE";
    }
}

static void enter_armed_state(daemon_ctx_t *ctx)
{
    ctx->state = SAFE_STATE_ARMED;
    hal_set_led(LED_GREEN_ARMED);
    hal_oled_display("HSM SAFE", "ARMED");
}

static void trigger_tamper(daemon_ctx_t *ctx, hal_tamper_reason_t reason)
{
    if (ctx->state == SAFE_STATE_TAMPER) {
        return;
    }

    crypto_wipe(&ctx->crypto);
    ctx->state = SAFE_STATE_TAMPER;
    hal_set_led(LED_RED_ALERT);
    hal_oled_display("TAMPER ALERT!", tamper_reason_name(reason));
    printf("[vault_daemon] TAMPER (%s) -> RAM key zeroized!\n",
           tamper_reason_name(reason));
    fflush(stdout);
}

static int check_tamper(daemon_ctx_t *ctx)
{
    if (ctx->state == SAFE_STATE_TAMPER) {
        return 1;
    }

    hal_sensors_t sensors;
    if (hal_read_sensors(&sensors) != 0) {
        return 0;
    }

    hal_tamper_reason_t reason = hal_evaluate_tamper(&sensors);
    if (reason != TAMPER_NONE) {
        trigger_tamper(ctx, reason);
        return 1;
    }
    return 0;
}

static void check_lockout_expiry(daemon_ctx_t *ctx)
{
    if (ctx->state != SAFE_STATE_LOCKOUT) {
        return;
    }
    if (now_ms() >= ctx->lockout_until_ms) {
        ctx->failed_attempts = 0;
        enter_armed_state(ctx);
        printf("[vault_daemon] Lockout expired -> ARMED\n");
        fflush(stdout);
    }
}

static pin_auth_result_t authenticate_pin(daemon_ctx_t *ctx)
{
    ctx->state = SAFE_STATE_WAIT_PIN;
    hal_set_led(LED_YELLOW_WAIT_PIN);
    hal_oled_display("AUTH REQUIRED", "ENTER PIN");

    int64_t deadline = now_ms() + ctx->pin_timeout_ms;
    char pin_buf[32];

    while (!g_stop_requested) {
        if (check_tamper(ctx)) {
            return PIN_AUTH_TAMPER;
        }

        int64_t remaining = deadline - now_ms();
        if (remaining <= 0) {
            enter_armed_state(ctx);
            return PIN_AUTH_TIMEOUT;
        }

        int slice = (remaining < VAULT_POLL_TICK_MS)
                        ? (int)remaining
                        : VAULT_POLL_TICK_MS;

        memset(pin_buf, 0, sizeof(pin_buf));
        int len = hal_read_pin(pin_buf, sizeof(pin_buf), slice);

        if (len > 0) {
            int ok = verify_pin_const_time(pin_buf, (size_t)len, ctx->expected_pin);
            explicit_bzero(pin_buf, sizeof(pin_buf));

            if (ok) {
                ctx->failed_attempts = 0;
                enter_armed_state(ctx);
                return PIN_AUTH_OK;
            }

            ctx->failed_attempts++;
            if (ctx->failed_attempts >= VAULT_MAX_PIN_ATTEMPTS) {
                ctx->state = SAFE_STATE_LOCKOUT;
                ctx->lockout_until_ms = now_ms() + ctx->lockout_ms;
                hal_set_led(LED_RED_ALERT);
                hal_oled_display("LOCKED OUT", "TOO MANY TRIES");
                printf("[vault_daemon] %d failed PINs -> LOCKOUT (%d ms)\n",
                       ctx->failed_attempts, ctx->lockout_ms);
                fflush(stdout);
            } else {
                enter_armed_state(ctx);
            }
            return PIN_AUTH_DENIED;
        }
    }

    return PIN_AUTH_ABORT;
}

static void sleep_ms_checked(daemon_ctx_t *ctx, int total_ms)
{
    int64_t end_ms = now_ms() + total_ms;
    while (!g_stop_requested) {
        if (check_tamper(ctx)) {
            return;
        }
        int64_t rem = end_ms - now_ms();
        if (rem <= 0) {
            return;
        }
        long slice = (rem < VAULT_POLL_TICK_MS) ? (long)rem : (long)VAULT_POLL_TICK_MS;
        struct timespec ts;
        ts.tv_sec  = slice / 1000;
        ts.tv_nsec = (slice % 1000) * 1000000L;
        nanosleep(&ts, NULL);
    }
}

static void handle_local_pin(daemon_ctx_t *ctx, const char *pin, size_t pin_len)
{
    check_tamper(ctx);
    check_lockout_expiry(ctx);

    if (ctx->state == SAFE_STATE_LOCKOUT) {
        hal_set_led(LED_RED_ALERT);
        hal_oled_display("LOCKED OUT", "PLEASE WAIT");
        return;
    }

    if (verify_pin_const_time(pin, pin_len, ctx->poweroff_pin)) {
        printf("[vault_daemon] Poweroff code accepted -> shutting down\n");
        fflush(stdout);
        ctx->exit_code = VAULT_EXIT_POWEROFF;
        g_stop_requested = 1;
        return;
    }

    if (verify_pin_const_time(pin, pin_len, ctx->rearm_pin)) {
        hal_sensors_t sensors;
        if (hal_read_sensors(&sensors) == 0) {
            hal_tamper_reason_t reason = hal_evaluate_tamper(&sensors);
            if (reason == TAMPER_LID_OPEN || reason == TAMPER_LIGHT) {
                hal_set_led(LED_RED_ALERT);
                hal_oled_display("CANNOT RE-ARM", tamper_reason_name(reason));
                printf("[vault_daemon] Re-arm blocked (%s still active)\n",
                       tamper_reason_name(reason));
                fflush(stdout);
                return;
            }
        }
        printf("[vault_daemon] Re-arm code accepted -> restarting daemon\n");
        fflush(stdout);
        ctx->exit_code = VAULT_EXIT_REARM;
        g_stop_requested = 1;
        return;
    }

    if (ctx->state == SAFE_STATE_TAMPER) {
        hal_set_led(LED_RED_ALERT);
        hal_oled_display("TAMPER LOCKED!", "KEY DESTROYED");
        return;
    }

    int ok = verify_pin_const_time(pin, pin_len, ctx->expected_pin);
    if (ok) {
        ctx->failed_attempts = 0;

        const uint8_t probe[] = "HSM-LIVE-CHECK";
        size_t probe_len = sizeof(probe) - 1U;
        uint8_t iv[CRYPTO_IV_LEN];
        uint8_t tag[CRYPTO_TAG_LEN];
        uint8_t ct[32];
        uint8_t pt[32];

        int ct_len = crypto_encrypt(&ctx->crypto, probe, probe_len, iv, ct, tag);
        int pt_len = (ct_len > 0)
                         ? crypto_decrypt(&ctx->crypto, iv, ct, (size_t)ct_len, tag, pt)
                         : -1;
        int crypto_ok = (pt_len == (int)probe_len && memcmp(pt, probe, probe_len) == 0);

        explicit_bzero(iv, sizeof(iv));
        explicit_bzero(tag, sizeof(tag));
        explicit_bzero(ct, sizeof(ct));
        explicit_bzero(pt, sizeof(pt));

        if (crypto_ok) {
            hal_set_led(LED_GREEN_ARMED);
            hal_oled_display("ACCESS GRANTED", "AES-256-GCM OK");
            printf("[vault_daemon] Local PIN OK -> AES-256-GCM self-test PASSED\n");
        } else {
            hal_set_led(LED_RED_ALERT);
            hal_oled_display("CRYPTO ERROR", "KEY INVALID");
            printf("[vault_daemon] Local PIN OK -> crypto check FAILED\n");
        }
        fflush(stdout);

        sleep_ms_checked(ctx, 2500);
        if (!g_stop_requested && ctx->state != SAFE_STATE_TAMPER) {
            enter_armed_state(ctx);
        }
        return;
    }

    ctx->failed_attempts++;
    if (ctx->failed_attempts >= VAULT_MAX_PIN_ATTEMPTS) {
        ctx->state = SAFE_STATE_LOCKOUT;
        ctx->lockout_until_ms = now_ms() + ctx->lockout_ms;
        hal_set_led(LED_RED_ALERT);
        hal_oled_display("LOCKED OUT", "TOO MANY TRIES");
        printf("[vault_daemon] Local %d failed PINs -> LOCKOUT (%d ms)\n",
               ctx->failed_attempts, ctx->lockout_ms);
        fflush(stdout);
        return;
    }

    char msg[32];
    snprintf(msg, sizeof(msg), "TRY %d OF %d",
             ctx->failed_attempts, VAULT_MAX_PIN_ATTEMPTS);
    hal_set_led(LED_RED_ALERT);
    hal_oled_display("WRONG PIN", msg);
    printf("[vault_daemon] Local wrong PIN (%s)\n", msg);
    fflush(stdout);

    sleep_ms_checked(ctx, 1500);
    if (!g_stop_requested && ctx->state != SAFE_STATE_TAMPER) {
        enter_armed_state(ctx);
    }
}

static int create_server_socket(uint16_t port)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        return -1;
    }

    int opt = 1;
    if (setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt)) != 0) {
        close(fd);
        return -1;
    }

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family      = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port        = htons(port);

    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        close(fd);
        return -1;
    }

    if (listen(fd, 8) != 0) {
        close(fd);
        return -1;
    }

    return fd;
}

static void handle_client(daemon_ctx_t *ctx, int client_fd)
{
    struct timeval tv;
    tv.tv_sec  = VAULT_CLIENT_RCV_TIMEOUT_SEC;
    tv.tv_usec = 0;
    setsockopt(client_fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    vault_packet_t req;
    if (proto_recv_packet(client_fd, &req) != 0) {
        return;
    }

    check_tamper(ctx);
    check_lockout_expiry(ctx);

    vault_payload_t reply;
    memset(&reply, 0, sizeof(reply));

    if (req.hdr.type == MSG_CMD_STATUS) {
        reply.status.safe_state = (uint8_t)ctx->state;
        proto_send_packet(client_fd, MSG_STATUS_OK,
                          &reply.status, (uint32_t)sizeof(reply.status));
        explicit_bzero(&req, sizeof(req));
        return;
    }

    if (req.hdr.type != MSG_CMD_ENCRYPT && req.hdr.type != MSG_CMD_DECRYPT) {
        proto_send_packet(client_fd, MSG_STATUS_ERROR, NULL, 0);
        explicit_bzero(&req, sizeof(req));
        return;
    }

    if (ctx->state == SAFE_STATE_TAMPER) {
        proto_send_packet(client_fd, MSG_STATUS_TAMPER, NULL, 0);
        explicit_bzero(&req, sizeof(req));
        return;
    }

    if (ctx->state == SAFE_STATE_LOCKOUT) {
        proto_send_packet(client_fd, MSG_STATUS_DENIED, NULL, 0);
        explicit_bzero(&req, sizeof(req));
        return;
    }

    if (req.hdr.type == MSG_CMD_ENCRYPT) {
        if (req.hdr.payload_len == 0 || req.hdr.payload_len > VAULT_MAX_DATA) {
            proto_send_packet(client_fd, MSG_STATUS_ERROR, NULL, 0);
            explicit_bzero(&req, sizeof(req));
            return;
        }
    } else {
        uint32_t min_dec = CRYPTO_IV_LEN + CRYPTO_TAG_LEN + 1U;
        if (req.hdr.payload_len < min_dec || req.hdr.payload_len > VAULT_MAX_PAYLOAD) {
            proto_send_packet(client_fd, MSG_STATUS_ERROR, NULL, 0);
            explicit_bzero(&req, sizeof(req));
            return;
        }
    }

    pin_auth_result_t auth = authenticate_pin(ctx);
    if (auth != PIN_AUTH_OK) {
        uint8_t err_type = MSG_STATUS_ERROR;
        if (auth == PIN_AUTH_DENIED) {
            err_type = MSG_STATUS_DENIED;
        } else if (auth == PIN_AUTH_TIMEOUT) {
            err_type = MSG_STATUS_TIMEOUT;
        } else if (auth == PIN_AUTH_TAMPER) {
            err_type = MSG_STATUS_TAMPER;
        }
        proto_send_packet(client_fd, err_type, NULL, 0);
        explicit_bzero(&req, sizeof(req));
        return;
    }

    if (req.hdr.type == MSG_CMD_ENCRYPT) {
        int ct_len = crypto_encrypt(&ctx->crypto,
                                    req.payload.raw,
                                    req.hdr.payload_len,
                                    reply.crypto.iv,
                                    reply.crypto.ciphertext,
                                    reply.crypto.tag);
        if (ct_len < 0) {
            proto_send_packet(client_fd, MSG_STATUS_ERROR, NULL, 0);
        } else {
            uint32_t out_len = CRYPTO_IV_LEN + CRYPTO_TAG_LEN + (uint32_t)ct_len;
            proto_send_packet(client_fd, MSG_STATUS_OK, &reply.crypto, out_len);
        }
    } else {
        size_t ct_len = req.hdr.payload_len - (CRYPTO_IV_LEN + CRYPTO_TAG_LEN);
        int pt_len = crypto_decrypt(&ctx->crypto,
                                    req.payload.crypto.iv,
                                    req.payload.crypto.ciphertext,
                                    ct_len,
                                    req.payload.crypto.tag,
                                    reply.raw);
        if (pt_len < 0) {
            proto_send_packet(client_fd, MSG_STATUS_ERROR, NULL, 0);
        } else {
            proto_send_packet(client_fd, MSG_STATUS_OK, reply.raw, (uint32_t)pt_len);
        }
    }

    explicit_bzero(&req, sizeof(req));
    explicit_bzero(&reply, sizeof(reply));
}

int main(void)
{
    daemon_ctx_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.state = SAFE_STATE_INIT;

    if (install_signals() != 0) {
        perror("[vault_daemon] install_signals failed");
        return 1;
    }

    load_config(&ctx);

    if (hal_init() != 0) {
        fprintf(stderr, "[vault_daemon] hal_init failed\n");
        return 1;
    }

    if (crypto_init(&ctx.crypto) != 0) {
        fprintf(stderr, "[vault_daemon] crypto_init failed\n");
        hal_cleanup();
        return 1;
    }

    int server_fd = create_server_socket(ctx.port);
    if (server_fd < 0) {
        perror("[vault_daemon] create_server_socket failed");
        crypto_wipe(&ctx.crypto);
        hal_cleanup();
        return 1;
    }

    enter_armed_state(&ctx);
    printf("[vault_daemon] Listening on TCP port %u (PID=%d)\n",
           (unsigned)ctx.port, (int)getpid());
    fflush(stdout);

    while (!g_stop_requested) {
        check_tamper(&ctx);
        check_lockout_expiry(&ctx);

        char local_pin[32];
        memset(local_pin, 0, sizeof(local_pin));
        int local_len = hal_poll_local_pin(local_pin, sizeof(local_pin));
        if (local_len > 0) {
            handle_local_pin(&ctx, local_pin, (size_t)local_len);
            explicit_bzero(local_pin, sizeof(local_pin));
        }

        struct pollfd pfd;
        pfd.fd      = server_fd;
        pfd.events  = POLLIN;
        pfd.revents = 0;

        int ready = poll(&pfd, 1, VAULT_POLL_TICK_MS);
        if (ready < 0) {
            if (errno == EINTR) {
                continue;
            }
            perror("[vault_daemon] poll failed");
            break;
        }

        if (ready > 0 && (pfd.revents & POLLIN)) {
            int client_fd = accept(server_fd, NULL, NULL);
            if (client_fd >= 0) {
                handle_client(&ctx, client_fd);
                close(client_fd);
            }
        }
    }

    printf("[vault_daemon] Shutting down cleanly -> wiping RAM keys\n");
    fflush(stdout);

    close(server_fd);
    crypto_wipe(&ctx.crypto);
    explicit_bzero(ctx.expected_pin, sizeof(ctx.expected_pin));
    explicit_bzero(ctx.rearm_pin, sizeof(ctx.rearm_pin));
    explicit_bzero(ctx.poweroff_pin, sizeof(ctx.poweroff_pin));

    if (ctx.exit_code == VAULT_EXIT_POWEROFF) {
        hal_oled_display("HSM SAFE", "POWERING OFF");
    } else if (ctx.exit_code == VAULT_EXIT_REARM) {
        hal_oled_display("HSM SAFE", "RE-ARMING...");
    } else {
        hal_oled_display("HSM SAFE", "SHUTDOWN");
    }
    hal_set_led(LED_OFF);
    hal_cleanup();

    return ctx.exit_code;
}
