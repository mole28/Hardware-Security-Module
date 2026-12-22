#include "hal.h"

#include <stdio.h>
#include <string.h>
#include <unistd.h>

static int write_mock_file(const char *path, const char *content)
{
    FILE *fp = fopen(path, "w");
    if (fp == NULL) {
        return -1;
    }
    fputs(content, fp);
    fclose(fp);
    return 0;
}

int main(void)
{
    unlink(HAL_MOCK_SENSORS_FILE);
    unlink(HAL_MOCK_PIN_FILE);

    /* Test 1: Init & default safe sensor readings */
    hal_sensors_t s;
    if (hal_init() != 0 || hal_read_sensors(&s) != 0 ||
        hal_evaluate_tamper(&s) != TAMPER_NONE) {
        fprintf(stderr, "[FAIL] 1. Default safe sensor state failed\n");
        return 1;
    }
    printf("[PASS] 1. HAL initialized & default sensors safe (TAMPER_NONE)\n");

    /* Test 2: Simulated tamper triggers (lid, light, motion) */
    if (write_mock_file(HAL_MOCK_SENSORS_FILE, "lid_open=1\n") != 0 ||
        hal_read_sensors(&s) != 0 ||
        hal_evaluate_tamper(&s) != TAMPER_LID_OPEN) {
        fprintf(stderr, "[FAIL] 2. Lid tamper detection failed\n");
        return 1;
    }

    if (write_mock_file(HAL_MOCK_SENSORS_FILE, "light_lux=120\n") != 0 ||
        hal_read_sensors(&s) != 0 ||
        hal_evaluate_tamper(&s) != TAMPER_LIGHT) {
        fprintf(stderr, "[FAIL] 2. Light tamper detection failed\n");
        return 1;
    }

    if (write_mock_file(HAL_MOCK_SENSORS_FILE, "accel_g=2.4\n") != 0 ||
        hal_read_sensors(&s) != 0 ||
        hal_evaluate_tamper(&s) != TAMPER_MOTION) {
        fprintf(stderr, "[FAIL] 2. Motion tamper detection failed\n");
        return 1;
    }
    unlink(HAL_MOCK_SENSORS_FILE);
    printf("[PASS] 2. All 3 tamper sensors detected (LID_OPEN, LIGHT, MOTION)\n");

    /* Test 3: PIN timeout & PIN entry with automatic file cleanup */
    char pin_buf[16];
    if (hal_read_pin(pin_buf, sizeof(pin_buf), 60) != 0) {
        fprintf(stderr, "[FAIL] 3. Expected PIN timeout (0)\n");
        return 1;
    }

    if (write_mock_file(HAL_MOCK_PIN_FILE, "1234\n") != 0) {
        fprintf(stderr, "[FAIL] 3. Could not write mock PIN file\n");
        return 1;
    }

    int pin_len = hal_read_pin(pin_buf, sizeof(pin_buf), 200);
    if (pin_len != 4 || strcmp(pin_buf, "1234") != 0 ||
        access(HAL_MOCK_PIN_FILE, F_OK) == 0) {
        fprintf(stderr, "[FAIL] 3. PIN read or cleanup failed\n");
        return 1;
    }
    printf("[PASS] 3. PIN timeout & PIN read verified (file auto-deleted)\n");

    /* Test 4: OLED display & LED state transitions */
    if (hal_oled_display("HSM SAFE", "ARMED") != 0 ||
        hal_set_led(LED_GREEN_ARMED) != 0 ||
        hal_get_led() != LED_GREEN_ARMED ||
        hal_set_led(LED_RED_ALERT) != 0 ||
        hal_get_led() != LED_RED_ALERT) {
        fprintf(stderr, "[FAIL] 4. OLED/LED output failed\n");
        return 1;
    }
    hal_cleanup();
    printf("[PASS] 4. OLED display & LED state machine verified\n");

    printf("\nALL HAL TESTS PASSED!\n");
    return 0;
}
