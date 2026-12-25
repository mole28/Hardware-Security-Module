#ifndef HAL_H
#define HAL_H

#include <stddef.h>
#include <stdint.h>

/* Tamper detection thresholds */
#define HAL_ACCEL_THRESHOLD_G    1.5
#define HAL_LIGHT_THRESHOLD_LUX  50U

/* Mock control files (used by hal_mock.c on the VM) */
#define HAL_MOCK_SENSORS_FILE    "/tmp/hsm_mock_sensors"
#define HAL_MOCK_PIN_FILE        "/tmp/hsm_mock_pin"
#define HAL_MOCK_LOCAL_PIN_FILE  "/tmp/hsm_mock_local_pin"

typedef enum {
    LED_OFF             = 0,
    LED_GREEN_ARMED     = 1,
    LED_YELLOW_WAIT_PIN = 2,
    LED_RED_ALERT       = 3
} hal_led_state_t;

typedef enum {
    TAMPER_NONE     = 0,
    TAMPER_LID_OPEN = 1,
    TAMPER_LIGHT    = 2,
    TAMPER_MOTION   = 3
} hal_tamper_reason_t;

typedef struct {
    int      lid_open;      /* GPIO magnetic reed switch: 1 = open, 0 = closed */
    uint32_t light_lux;     /* I2C light sensor reading in lux */
    double   accel_delta_g; /* I2C accelerometer movement delta in g */
} hal_sensors_t;

/* Evaluate sensor readings against tamper thresholds */
static inline hal_tamper_reason_t hal_evaluate_tamper(const hal_sensors_t *s)
{
    if (s == NULL) {
        return TAMPER_NONE;
    }
    if (s->lid_open) {
        return TAMPER_LID_OPEN;
    }
    if (s->light_lux >= HAL_LIGHT_THRESHOLD_LUX) {
        return TAMPER_LIGHT;
    }
    if (s->accel_delta_g >= HAL_ACCEL_THRESHOLD_G ||
        s->accel_delta_g <= -HAL_ACCEL_THRESHOLD_G) {
        return TAMPER_MOTION;
    }
    return TAMPER_NONE;
}

/* Initialize and release hardware peripherals */
int  hal_init(void);
void hal_cleanup(void);

/* Read all tamper sensors; returns 0 on success, -1 on error */
int  hal_read_sensors(hal_sensors_t *out);

/* Wait up to timeout_ms for a PIN entry from keypad.
 * Returns PIN length (>0) on input, 0 on timeout, -1 on error. */
int  hal_read_pin(char *out_buf, size_t buf_size, int timeout_ms);

/* Non-blocking poll for a completed local PIN entry (standalone keypad mode).
 * Returns PIN length (>0) when submitted, 0 if no complete PIN yet, -1 on error. */
int  hal_poll_local_pin(char *out_buf, size_t buf_size);

/* Display up to two text lines on the OLED screen; returns 0 on success */
int  hal_oled_display(const char *line1, const char *line2);

/* Set and query status LED state */
int             hal_set_led(hal_led_state_t state);
hal_led_state_t hal_get_led(void);

#endif
