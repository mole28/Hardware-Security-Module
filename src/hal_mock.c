#include "hal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static hal_led_state_t g_led_state = LED_OFF;

static long long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000LL + (long long)(ts.tv_nsec / 1000000L);
}

static void sleep_ms(long ms)
{
    if (ms <= 0) {
        return;
    }
    struct timespec ts;
    ts.tv_sec  = ms / 1000;
    ts.tv_nsec = (ms % 1000) * 1000000L;
    nanosleep(&ts, NULL);
}

static const char *led_state_name(hal_led_state_t state)
{
    switch (state) {
        case LED_GREEN_ARMED:     return "GREEN (ARMED)";
        case LED_YELLOW_WAIT_PIN: return "YELLOW (WAIT_PIN)";
        case LED_RED_ALERT:       return "RED (ALERT)";
        case LED_OFF:
        default:                  return "OFF";
    }
}

int hal_init(void)
{
    g_led_state = LED_OFF;
    printf("[HAL-MOCK] Initialized (sensors=%s, pin=%s)\n",
           HAL_MOCK_SENSORS_FILE, HAL_MOCK_PIN_FILE);
    fflush(stdout);
    return 0;
}

void hal_cleanup(void)
{
    g_led_state = LED_OFF;
    printf("[HAL-MOCK] Cleanup complete\n");
    fflush(stdout);
}

int hal_read_sensors(hal_sensors_t *out)
{
    if (out == NULL) {
        return -1;
    }

    out->lid_open      = 0;
    out->light_lux     = 0;
    out->accel_delta_g = 0.0;

    FILE *fp = fopen(HAL_MOCK_SENSORS_FILE, "r");
    if (fp == NULL) {
        return 0;
    }

    char line[128];
    while (fgets(line, sizeof(line), fp) != NULL) {
        if (strncmp(line, "lid_open=", 9) == 0) {
            out->lid_open = (atoi(line + 9) != 0) ? 1 : 0;
        } else if (strncmp(line, "light_lux=", 10) == 0) {
            out->light_lux = (uint32_t)strtoul(line + 10, NULL, 10);
        } else if (strncmp(line, "accel_g=", 8) == 0) {
            out->accel_delta_g = strtod(line + 8, NULL);
        }
    }

    fclose(fp);
    return 0;
}

int hal_read_pin(char *out_buf, size_t buf_size, int timeout_ms)
{
    if (out_buf == NULL || buf_size < 2 || timeout_ms < 0) {
        return -1;
    }

    long long start = now_ms();

    while (1) {
        FILE *fp = fopen(HAL_MOCK_PIN_FILE, "r");
        if (fp != NULL) {
            char line[64];
            char *res = fgets(line, sizeof(line), fp);
            fclose(fp);
            unlink(HAL_MOCK_PIN_FILE);

            if (res != NULL) {
                line[strcspn(line, "\r\n")] = '\0';
                size_t len = strlen(line);
                if (len > 0) {
                    if (len >= buf_size) {
                        len = buf_size - 1;
                    }
                    memcpy(out_buf, line, len);
                    out_buf[len] = '\0';
                    return (int)len;
                }
            }
        }

        long long elapsed = now_ms() - start;
        if (elapsed >= (long long)timeout_ms) {
            return 0;
        }

        long remaining = (long)((long long)timeout_ms - elapsed);
        sleep_ms((remaining < 20) ? remaining : 20);
    }
}

int hal_poll_local_pin(char *out_buf, size_t buf_size)
{
    if (out_buf == NULL || buf_size < 2) {
        return -1;
    }

    FILE *fp = fopen(HAL_MOCK_LOCAL_PIN_FILE, "r");
    if (fp == NULL) {
        return 0;
    }

    char line[64];
    char *res = fgets(line, sizeof(line), fp);
    fclose(fp);
    unlink(HAL_MOCK_LOCAL_PIN_FILE);

    if (res == NULL) {
        return 0;
    }

    line[strcspn(line, "\r\n")] = '\0';
    size_t len = strlen(line);
    if (len == 0) {
        return 0;
    }
    if (len >= buf_size) {
        len = buf_size - 1;
    }
    memcpy(out_buf, line, len);
    out_buf[len] = '\0';
    return (int)len;
}

int hal_oled_display(const char *line1, const char *line2)
{
    const char *l1 = (line1 != NULL) ? line1 : "";
    const char *l2 = (line2 != NULL) ? line2 : "";
    printf("[HAL-MOCK][OLED] %s | %s\n", l1, l2);
    fflush(stdout);
    return 0;
}

int hal_set_led(hal_led_state_t state)
{
    g_led_state = state;
    printf("[HAL-MOCK][LED]  %s\n", led_state_name(state));
    fflush(stdout);
    return 0;
}

hal_led_state_t hal_get_led(void)
{
    return g_led_state;
}
