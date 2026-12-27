#include "hal.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/gpio.h>
#include <linux/i2c-dev.h>
#include <linux/spi/spidev.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#ifndef GPIOHANDLE_REQUEST_BIAS_PULL_UP
#define GPIOHANDLE_REQUEST_BIAS_PULL_UP (1U << 5)
#endif

/* Raspberry Pi 5 BCM GPIO assignments */
#define RPI_GPIO_LID_REED   17U
#define RPI_GPIO_LED_ARMED  22U
#define RPI_GPIO_LED_WAIT   23U
#define RPI_GPIO_LED_ALERT  24U
#define RPI_GPIO_OLED_DC    25U
#define RPI_GPIO_OLED_RES   27U

/* Bus device paths (overridable via environment variables if needed) */
#define RPI_I2C_DEV_DEFAULT  "/dev/i2c-1"
#define RPI_SPI_DEV_DEFAULT  "/dev/spidev0.0"
#define RPI_UART_DEV_DEFAULT "/dev/ttyAMA2"

/* I2C sensor addresses and registers */
#define LIS3DH_ADDR_PRIMARY    0x19U
#define LIS3DH_ADDR_ALT        0x18U
#define LIS3DH_REG_WHOAMI      0x0FU
#define LIS3DH_WHOAMI_VAL      0x33U
#define LIS3DH_REG_CTRL1       0x20U
#define LIS3DH_REG_CTRL4       0x23U
#define LIS3DH_REG_OUT_X_L     0x28U

#define TSL2561_ADDR_PRIMARY   0x29U
#define TSL2561_ADDR_ALT       0x39U
#define TSL2561_CMD_BIT        0x80U
#define TSL2561_WORD_BIT       0x20U
#define TSL2561_REG_CONTROL    0x00U
#define TSL2561_REG_TIMING     0x01U
#define TSL2561_REG_DATA0LOW   0x0CU
#define TSL2561_REG_DATA1LOW   0x0EU

/* OLED SSD1306 parameters */
#define OLED_WIDTH        128U
#define OLED_PAGES        8U
#define OLED_FB_SIZE      (OLED_WIDTH * OLED_PAGES)
#define OLED_SPI_SPEED_HZ 4000000U

/* Local PIN entry buffer limits */
#define PIN_ACC_MAX_LEN     12U
#define PIN_IDLE_TIMEOUT_MS 15000LL

typedef struct {
    int             gpio_chip_fd;
    int             fd_lid;
    int             fd_led_armed;
    int             fd_led_wait;
    int             fd_led_alert;
    int             fd_oled_dc;
    int             fd_oled_res;

    int             i2c_fd;
    uint8_t         lis3dh_addr;
    uint8_t         tsl2561_addr;
    int             accel_calibrated;
    double          base_gx;
    double          base_gy;
    double          base_gz;

    int             spi_fd;
    uint8_t         oled_fb[OLED_FB_SIZE];

    int             uart_fd;
    char            pin_acc[PIN_ACC_MAX_LEN + 1U];
    size_t          pin_len;
    int64_t         pin_last_key_ms;

    hal_led_state_t led_state;
} rpi_hal_ctx_t;

static rpi_hal_ctx_t g_hal;

static int64_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000LL + (int64_t)(ts.tv_nsec / 1000000L);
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

static void close_fd(int *fd)
{
    if (fd != NULL && *fd >= 0) {
        close(*fd);
        *fd = -1;
    }
}

/* ==================== GPIO (Linux Character Device v1) ==================== */

static int gpio_open_rp1_chip(void)
{
    for (int i = 0; i < 16; i++) {
        char path[32];
        snprintf(path, sizeof(path), "/dev/gpiochip%d", i);
        int fd = open(path, O_RDWR);
        if (fd < 0) {
            continue;
        }
        struct gpiochip_info info;
        memset(&info, 0, sizeof(info));
        if (ioctl(fd, GPIO_GET_CHIPINFO_IOCTL, &info) == 0 &&
            strstr(info.label, "rp1") != NULL) {
            printf("[HAL-RPI] GPIO chip found: %s (%s)\n", path, info.label);
            return fd;
        }
        close(fd);
    }
    return -1;
}

static int gpio_request_line(int chip_fd, uint32_t offset, uint32_t flags)
{
    if (chip_fd < 0) {
        return -1;
    }
    struct gpiohandle_request req;
    memset(&req, 0, sizeof(req));
    req.lineoffsets[0] = offset;
    req.flags          = flags;
    req.lines          = 1;
    snprintf(req.consumer_label, sizeof(req.consumer_label), "hsm-safe");

    if (ioctl(chip_fd, GPIO_GET_LINEHANDLE_IOCTL, &req) < 0) {
        uint32_t pull_up = (uint32_t)GPIOHANDLE_REQUEST_BIAS_PULL_UP;
        if ((flags & pull_up) != 0U) {
            req.flags = flags & ~pull_up;
            if (ioctl(chip_fd, GPIO_GET_LINEHANDLE_IOCTL, &req) == 0) {
                return req.fd;
            }
        }
        return -1;
    }
    return req.fd;
}

static int gpio_write_line(int line_fd, int value)
{
    if (line_fd < 0) {
        return -1;
    }
    struct gpiohandle_data data;
    memset(&data, 0, sizeof(data));
    data.values[0] = value ? 1U : 0U;
    return (ioctl(line_fd, GPIOHANDLE_SET_LINE_VALUES_IOCTL, &data) == 0) ? 0 : -1;
}

static int gpio_read_line(int line_fd)
{
    if (line_fd < 0) {
        return -1;
    }
    struct gpiohandle_data data;
    memset(&data, 0, sizeof(data));
    if (ioctl(line_fd, GPIOHANDLE_GET_LINE_VALUES_IOCTL, &data) != 0) {
        return -1;
    }
    return data.values[0] ? 1 : 0;
}

/* ==================== I2C (LIS3DHTR + TSL2561) ==================== */

static int i2c_select_addr(uint8_t addr)
{
    if (g_hal.i2c_fd < 0) {
        return -1;
    }
    return (ioctl(g_hal.i2c_fd, I2C_SLAVE, addr) == 0) ? 0 : -1;
}

static int i2c_write_reg(uint8_t addr, uint8_t reg, uint8_t val)
{
    if (i2c_select_addr(addr) != 0) {
        return -1;
    }
    uint8_t buf[2] = {reg, val};
    return (write(g_hal.i2c_fd, buf, sizeof(buf)) == (ssize_t)sizeof(buf)) ? 0 : -1;
}

static int i2c_read_regs(uint8_t addr, uint8_t reg, uint8_t *out, size_t len)
{
    if (i2c_select_addr(addr) != 0) {
        return -1;
    }
    if (write(g_hal.i2c_fd, &reg, 1) != 1) {
        return -1;
    }
    return (read(g_hal.i2c_fd, out, len) == (ssize_t)len) ? 0 : -1;
}

static int lis3dh_read_xyz(double *gx, double *gy, double *gz)
{
    if (g_hal.lis3dh_addr == 0) {
        return -1;
    }
    uint8_t raw[6];
    if (i2c_read_regs(g_hal.lis3dh_addr, (uint8_t)(LIS3DH_REG_OUT_X_L | 0x80U),
                      raw, sizeof(raw)) != 0) {
        return -1;
    }
    int16_t rx = (int16_t)((uint16_t)raw[0] | ((uint16_t)raw[1] << 8));
    int16_t ry = (int16_t)((uint16_t)raw[2] | ((uint16_t)raw[3] << 8));
    int16_t rz = (int16_t)((uint16_t)raw[4] | ((uint16_t)raw[5] << 8));

    *gx = (double)rx / 16384.0;
    *gy = (double)ry / 16384.0;
    *gz = (double)rz / 16384.0;
    return 0;
}

static void lis3dh_init(void)
{
    uint8_t candidates[2] = {LIS3DH_ADDR_PRIMARY, LIS3DH_ADDR_ALT};
    for (int i = 0; i < 2; i++) {
        uint8_t who = 0;
        if (i2c_read_regs(candidates[i], LIS3DH_REG_WHOAMI, &who, 1) == 0 &&
            who == LIS3DH_WHOAMI_VAL) {
            g_hal.lis3dh_addr = candidates[i];
            break;
        }
    }
    if (g_hal.lis3dh_addr == 0) {
        printf("[HAL-RPI] LIS3DHTR accelerometer not detected\n");
        return;
    }

    i2c_write_reg(g_hal.lis3dh_addr, LIS3DH_REG_CTRL1, 0x57U);
    i2c_write_reg(g_hal.lis3dh_addr, LIS3DH_REG_CTRL4, 0x80U);
    sleep_ms(30);

    if (lis3dh_read_xyz(&g_hal.base_gx, &g_hal.base_gy, &g_hal.base_gz) == 0) {
        g_hal.accel_calibrated = 1;
        printf("[HAL-RPI] LIS3DHTR OK @ 0x%02X (baseline=%.2f,%.2f,%.2f g)\n",
               g_hal.lis3dh_addr, g_hal.base_gx, g_hal.base_gy, g_hal.base_gz);
    }
}

static void tsl2561_init(void)
{
    uint8_t candidates[2] = {TSL2561_ADDR_PRIMARY, TSL2561_ADDR_ALT};
    for (int i = 0; i < 2; i++) {
        if (i2c_write_reg(candidates[i],
                          (uint8_t)(TSL2561_CMD_BIT | TSL2561_REG_CONTROL),
                          0x03U) == 0) {
            g_hal.tsl2561_addr = candidates[i];
            break;
        }
    }
    if (g_hal.tsl2561_addr == 0) {
        printf("[HAL-RPI] TSL2561 light sensor not detected\n");
        return;
    }

    i2c_write_reg(g_hal.tsl2561_addr,
                  (uint8_t)(TSL2561_CMD_BIT | TSL2561_REG_TIMING),
                  0x01U);
    printf("[HAL-RPI] TSL2561 OK @ 0x%02X\n", g_hal.tsl2561_addr);
}

static int tsl2561_read_lux(uint32_t *out_lux)
{
    if (g_hal.tsl2561_addr == 0) {
        return -1;
    }
    uint8_t d0[2];
    uint8_t d1[2];
    uint8_t reg0 = (uint8_t)(TSL2561_CMD_BIT | TSL2561_WORD_BIT | TSL2561_REG_DATA0LOW);
    uint8_t reg1 = (uint8_t)(TSL2561_CMD_BIT | TSL2561_WORD_BIT | TSL2561_REG_DATA1LOW);

    if (i2c_read_regs(g_hal.tsl2561_addr, reg0, d0, sizeof(d0)) != 0 ||
        i2c_read_regs(g_hal.tsl2561_addr, reg1, d1, sizeof(d1)) != 0) {
        return -1;
    }

    uint16_t ch0 = (uint16_t)d0[0] | ((uint16_t)d0[1] << 8);
    uint16_t ch1 = (uint16_t)d1[0] | ((uint16_t)d1[1] << 8);

    if (ch0 == 0) {
        *out_lux = 0;
        return 0;
    }

    double full = (double)ch0 * 3.98;
    double ir   = (double)ch1 * 3.98;
    double ratio = ir / full;
    double lux = 0.0;

    if (ratio <= 0.50) {
        lux = 0.0304 * full - 0.062 * full * pow(ratio, 1.4);
    } else if (ratio <= 0.61) {
        lux = 0.0224 * full - 0.031 * ir;
    } else if (ratio <= 0.80) {
        lux = 0.0128 * full - 0.0153 * ir;
    } else if (ratio <= 1.30) {
        lux = 0.00146 * full - 0.00112 * ir;
    }

    *out_lux = (lux > 0.0) ? (uint32_t)lux : 0U;
    return 0;
}

/* ==================== OLED SPI (Waveshare 0.96" SSD1306) ==================== */

static int oled_spi_tx(const uint8_t *data, size_t len, int is_data)
{
    if (g_hal.spi_fd < 0 || g_hal.fd_oled_dc < 0) {
        return -1;
    }
    gpio_write_line(g_hal.fd_oled_dc, is_data ? 1 : 0);

    struct spi_ioc_transfer tr;
    memset(&tr, 0, sizeof(tr));
    tr.tx_buf        = (unsigned long)(uintptr_t)data;
    tr.len           = (uint32_t)len;
    tr.speed_hz      = OLED_SPI_SPEED_HZ;
    tr.bits_per_word = 8;

    return (ioctl(g_hal.spi_fd, SPI_IOC_MESSAGE(1), &tr) >= 0) ? 0 : -1;
}

static void oled_get_glyph(char ch, uint8_t cols[5])
{
    int u = toupper((unsigned char)ch);
    uint8_t c0 = 0, c1 = 0, c2 = 0, c3 = 0, c4 = 0;

    switch (u) {
        case '!': c2 = 0x5F; break;
        case '#': c0 = 0x14; c1 = 0x7F; c2 = 0x14; c3 = 0x7F; c4 = 0x14; break;
        case '*': c0 = 0x22; c1 = 0x14; c2 = 0x7F; c3 = 0x14; c4 = 0x22; break;
        case '-': c0 = 0x08; c1 = 0x08; c2 = 0x08; c3 = 0x08; c4 = 0x08; break;
        case '.': c1 = 0x60; c2 = 0x60; break;
        case '/': c0 = 0x20; c1 = 0x10; c2 = 0x08; c3 = 0x04; c4 = 0x02; break;
        case ':': c1 = 0x36; c2 = 0x36; break;
        case '0': c0 = 0x3E; c1 = 0x41; c2 = 0x41; c3 = 0x41; c4 = 0x3E; break;
        case '1': c1 = 0x42; c2 = 0x7F; c3 = 0x40; break;
        case '2': c0 = 0x62; c1 = 0x51; c2 = 0x49; c3 = 0x49; c4 = 0x46; break;
        case '3': c0 = 0x22; c1 = 0x41; c2 = 0x49; c3 = 0x49; c4 = 0x36; break;
        case '4': c0 = 0x18; c1 = 0x14; c2 = 0x12; c3 = 0x7F; c4 = 0x10; break;
        case '5': c0 = 0x27; c1 = 0x45; c2 = 0x45; c3 = 0x45; c4 = 0x39; break;
        case '6': c0 = 0x3C; c1 = 0x4A; c2 = 0x49; c3 = 0x49; c4 = 0x30; break;
        case '7': c0 = 0x01; c1 = 0x71; c2 = 0x09; c3 = 0x05; c4 = 0x03; break;
        case '8': c0 = 0x36; c1 = 0x49; c2 = 0x49; c3 = 0x49; c4 = 0x36; break;
        case '9': c0 = 0x06; c1 = 0x49; c2 = 0x49; c3 = 0x29; c4 = 0x1E; break;
        case 'A': c0 = 0x7E; c1 = 0x09; c2 = 0x09; c3 = 0x09; c4 = 0x7E; break;
        case 'B': c0 = 0x7F; c1 = 0x49; c2 = 0x49; c3 = 0x49; c4 = 0x36; break;
        case 'C': c0 = 0x3E; c1 = 0x41; c2 = 0x41; c3 = 0x41; c4 = 0x22; break;
        case 'D': c0 = 0x7F; c1 = 0x41; c2 = 0x41; c3 = 0x22; c4 = 0x1C; break;
        case 'E': c0 = 0x7F; c1 = 0x49; c2 = 0x49; c3 = 0x49; c4 = 0x41; break;
        case 'F': c0 = 0x7F; c1 = 0x09; c2 = 0x09; c3 = 0x09; c4 = 0x01; break;
        case 'G': c0 = 0x3E; c1 = 0x41; c2 = 0x49; c3 = 0x49; c4 = 0x3A; break;
        case 'H': c0 = 0x7F; c1 = 0x08; c2 = 0x08; c3 = 0x08; c4 = 0x7F; break;
        case 'I': c1 = 0x41; c2 = 0x7F; c3 = 0x41; break;
        case 'J': c0 = 0x20; c1 = 0x40; c2 = 0x41; c3 = 0x3F; c4 = 0x01; break;
        case 'K': c0 = 0x7F; c1 = 0x08; c2 = 0x14; c3 = 0x22; c4 = 0x41; break;
        case 'L': c0 = 0x7F; c1 = 0x40; c2 = 0x40; c3 = 0x40; c4 = 0x40; break;
        case 'M': c0 = 0x7F; c1 = 0x02; c2 = 0x0C; c3 = 0x02; c4 = 0x7F; break;
        case 'N': c0 = 0x7F; c1 = 0x04; c2 = 0x08; c3 = 0x10; c4 = 0x7F; break;
        case 'O': c0 = 0x3E; c1 = 0x41; c2 = 0x41; c3 = 0x41; c4 = 0x3E; break;
        case 'P': c0 = 0x7F; c1 = 0x09; c2 = 0x09; c3 = 0x09; c4 = 0x06; break;
        case 'Q': c0 = 0x3E; c1 = 0x41; c2 = 0x51; c3 = 0x21; c4 = 0x5E; break;
        case 'R': c0 = 0x7F; c1 = 0x09; c2 = 0x19; c3 = 0x29; c4 = 0x46; break;
        case 'S': c0 = 0x26; c1 = 0x49; c2 = 0x49; c3 = 0x49; c4 = 0x32; break;
        case 'T': c0 = 0x01; c1 = 0x01; c2 = 0x7F; c3 = 0x01; c4 = 0x01; break;
        case 'U': c0 = 0x3F; c1 = 0x40; c2 = 0x40; c3 = 0x40; c4 = 0x3F; break;
        case 'V': c0 = 0x1F; c1 = 0x20; c2 = 0x40; c3 = 0x20; c4 = 0x1F; break;
        case 'W': c0 = 0x3F; c1 = 0x40; c2 = 0x30; c3 = 0x40; c4 = 0x3F; break;
        case 'X': c0 = 0x63; c1 = 0x14; c2 = 0x08; c3 = 0x14; c4 = 0x63; break;
        case 'Y': c0 = 0x07; c1 = 0x08; c2 = 0x70; c3 = 0x08; c4 = 0x07; break;
        case 'Z': c0 = 0x61; c1 = 0x51; c2 = 0x49; c3 = 0x45; c4 = 0x43; break;
        default:  break;
    }

    cols[0] = c0;
    cols[1] = c1;
    cols[2] = c2;
    cols[3] = c3;
    cols[4] = c4;
}

static void oled_draw_line(uint8_t page, const char *text)
{
    if (page >= OLED_PAGES || text == NULL) {
        return;
    }
    size_t x = 4;
    for (size_t i = 0; text[i] != '\0' && (x + 5U) < OLED_WIDTH; i++) {
        uint8_t cols[5];
        oled_get_glyph(text[i], cols);
        for (size_t c = 0; c < 5U; c++) {
            g_hal.oled_fb[page * OLED_WIDTH + x + c] = cols[c];
        }
        x += 6U;
    }
}

static void oled_init(const char *spi_dev)
{
    g_hal.spi_fd = open(spi_dev, O_RDWR);
    if (g_hal.spi_fd < 0) {
        printf("[HAL-RPI] SPI OLED open failed (%s)\n", spi_dev);
        return;
    }

    uint8_t mode = SPI_MODE_0;
    uint8_t bits = 8;
    uint32_t speed = OLED_SPI_SPEED_HZ;
    ioctl(g_hal.spi_fd, SPI_IOC_WR_MODE, &mode);
    ioctl(g_hal.spi_fd, SPI_IOC_WR_BITS_PER_WORD, &bits);
    ioctl(g_hal.spi_fd, SPI_IOC_WR_MAX_SPEED_HZ, &speed);

    if (g_hal.fd_oled_res >= 0) {
        gpio_write_line(g_hal.fd_oled_res, 0);
        sleep_ms(15);
        gpio_write_line(g_hal.fd_oled_res, 1);
        sleep_ms(15);
    }

    static const uint8_t init_cmds[] = {
        0xAE, 0xD5, 0x80, 0xA8, 0x3F, 0xD3, 0x00, 0x40,
        0x8D, 0x14, 0x20, 0x00, 0xA1, 0xC8, 0xDA, 0x12,
        0x81, 0xCF, 0xD9, 0xF1, 0xDB, 0x40, 0xA4, 0xA6, 0xAF
    };
    if (oled_spi_tx(init_cmds, sizeof(init_cmds), 0) == 0) {
        printf("[HAL-RPI] OLED SPI OK (%s)\n", spi_dev);
    }
}

/* ==================== UART Keypad (Grove ATtiny1616) ==================== */

static void uart_init(const char *uart_dev)
{
    g_hal.uart_fd = open(uart_dev, O_RDWR | O_NOCTTY | O_NONBLOCK);
    if (g_hal.uart_fd < 0) {
        printf("[HAL-RPI] UART keypad open failed (%s)\n", uart_dev);
        return;
    }

    struct termios tty;
    memset(&tty, 0, sizeof(tty));
    if (tcgetattr(g_hal.uart_fd, &tty) != 0) {
        close_fd(&g_hal.uart_fd);
        return;
    }

    cfmakeraw(&tty);
    cfsetispeed(&tty, B9600);
    cfsetospeed(&tty, B9600);
    tty.c_cflag |= (CLOCAL | CREAD);
    tty.c_cc[VMIN]  = 0;
    tty.c_cc[VTIME] = 0;

    if (tcsetattr(g_hal.uart_fd, TCSANOW, &tty) != 0) {
        close_fd(&g_hal.uart_fd);
        return;
    }
    tcflush(g_hal.uart_fd, TCIFLUSH);
    printf("[HAL-RPI] UART keypad OK (%s @ 9600 8N1)\n", uart_dev);
}

static char decode_attiny_key(uint8_t byte)
{
    if (byte >= 0xE1U && byte <= 0xE9U) {
        return (char)('1' + (byte - 0xE1U));
    }
    if (byte == 0xEAU) {
        return '*';
    }
    if (byte == 0xEBU) {
        return '0';
    }
    if (byte == 0xECU) {
        return '#';
    }
    return '\0';
}

static int uart_poll_keypad(char *out_buf, size_t buf_size, int show_feedback)
{
    if (g_hal.uart_fd < 0) {
        return 0;
    }

    if (g_hal.pin_len > 0 && (now_ms() - g_hal.pin_last_key_ms) > PIN_IDLE_TIMEOUT_MS) {
        explicit_bzero(g_hal.pin_acc, sizeof(g_hal.pin_acc));
        g_hal.pin_len = 0;
        if (show_feedback) {
            hal_set_led(LED_GREEN_ARMED);
            hal_oled_display("HSM SAFE", "ARMED");
        }
    }

    uint8_t raw = 0;
    while (read(g_hal.uart_fd, &raw, 1) == 1) {
        char key = decode_attiny_key(raw);
        if (key == '\0') {
            continue;
        }
        g_hal.pin_last_key_ms = now_ms();

        if (key == '*') {
            explicit_bzero(g_hal.pin_acc, sizeof(g_hal.pin_acc));
            g_hal.pin_len = 0;
            if (show_feedback) {
                hal_oled_display("ENTER PIN", "CLEARED");
            }
            continue;
        }

        if (key == '#') {
            if (g_hal.pin_len == 0) {
                continue;
            }
            size_t copy_len = g_hal.pin_len;
            if (copy_len >= buf_size) {
                copy_len = buf_size - 1U;
            }
            memcpy(out_buf, g_hal.pin_acc, copy_len);
            out_buf[copy_len] = '\0';
            explicit_bzero(g_hal.pin_acc, sizeof(g_hal.pin_acc));
            g_hal.pin_len = 0;
            return (int)copy_len;
        }

        if (g_hal.pin_len < PIN_ACC_MAX_LEN) {
            g_hal.pin_acc[g_hal.pin_len++] = key;
            g_hal.pin_acc[g_hal.pin_len] = '\0';
            if (show_feedback) {
                char stars[PIN_ACC_MAX_LEN + 8U];
                memset(stars, 0, sizeof(stars));
                memcpy(stars, "PIN: ", 5U);
                memset(stars + 5U, '*', g_hal.pin_len);
                hal_set_led(LED_YELLOW_WAIT_PIN);
                hal_oled_display("ENTER PIN (#)", stars);
            }
        }
    }

    return 0;
}

/* ==================== Public HAL API ==================== */

int hal_init(void)
{
    memset(&g_hal, 0, sizeof(g_hal));
    g_hal.gpio_chip_fd = -1;
    g_hal.fd_lid       = -1;
    g_hal.fd_led_armed = -1;
    g_hal.fd_led_wait  = -1;
    g_hal.fd_led_alert = -1;
    g_hal.fd_oled_dc   = -1;
    g_hal.fd_oled_res  = -1;
    g_hal.i2c_fd       = -1;
    g_hal.spi_fd       = -1;
    g_hal.uart_fd      = -1;
    g_hal.led_state    = LED_OFF;

    const char *i2c_dev  = getenv("VAULT_I2C_DEV");
    const char *spi_dev  = getenv("VAULT_SPI_DEV");
    const char *uart_dev = getenv("VAULT_UART_DEV");
    if (i2c_dev == NULL)  { i2c_dev  = RPI_I2C_DEV_DEFAULT; }
    if (spi_dev == NULL)  { spi_dev  = RPI_SPI_DEV_DEFAULT; }
    if (uart_dev == NULL) { uart_dev = RPI_UART_DEV_DEFAULT; }

    g_hal.gpio_chip_fd = gpio_open_rp1_chip();
    if (g_hal.gpio_chip_fd >= 0) {
        g_hal.fd_lid = gpio_request_line(
            g_hal.gpio_chip_fd, RPI_GPIO_LID_REED,
            GPIOHANDLE_REQUEST_INPUT | GPIOHANDLE_REQUEST_BIAS_PULL_UP);
        g_hal.fd_led_armed = gpio_request_line(
            g_hal.gpio_chip_fd, RPI_GPIO_LED_ARMED, GPIOHANDLE_REQUEST_OUTPUT);
        g_hal.fd_led_wait = gpio_request_line(
            g_hal.gpio_chip_fd, RPI_GPIO_LED_WAIT, GPIOHANDLE_REQUEST_OUTPUT);
        g_hal.fd_led_alert = gpio_request_line(
            g_hal.gpio_chip_fd, RPI_GPIO_LED_ALERT, GPIOHANDLE_REQUEST_OUTPUT);
        g_hal.fd_oled_dc = gpio_request_line(
            g_hal.gpio_chip_fd, RPI_GPIO_OLED_DC, GPIOHANDLE_REQUEST_OUTPUT);
        g_hal.fd_oled_res = gpio_request_line(
            g_hal.gpio_chip_fd, RPI_GPIO_OLED_RES, GPIOHANDLE_REQUEST_OUTPUT);
    } else {
        printf("[HAL-RPI] Warning: RP1 GPIO chip not found\n");
    }

    g_hal.i2c_fd = open(i2c_dev, O_RDWR);
    if (g_hal.i2c_fd >= 0) {
        lis3dh_init();
        tsl2561_init();
    } else {
        printf("[HAL-RPI] Warning: I2C open failed (%s)\n", i2c_dev);
    }

    oled_init(spi_dev);
    uart_init(uart_dev);

    fflush(stdout);
    return 0;
}

void hal_cleanup(void)
{
    hal_set_led(LED_OFF);
    explicit_bzero(g_hal.pin_acc, sizeof(g_hal.pin_acc));
    g_hal.pin_len = 0;

    close_fd(&g_hal.uart_fd);
    close_fd(&g_hal.spi_fd);
    close_fd(&g_hal.i2c_fd);
    close_fd(&g_hal.fd_oled_res);
    close_fd(&g_hal.fd_oled_dc);
    close_fd(&g_hal.fd_led_alert);
    close_fd(&g_hal.fd_led_wait);
    close_fd(&g_hal.fd_led_armed);
    close_fd(&g_hal.fd_lid);
    close_fd(&g_hal.gpio_chip_fd);
}

int hal_read_sensors(hal_sensors_t *out)
{
    if (out == NULL) {
        return -1;
    }

    out->lid_open      = 0;
    out->light_lux     = 0;
    out->accel_delta_g = 0.0;

    /* Reed switch wired to GND with internal Pull-Up: closed=0, open=1 */
    int lid_val = gpio_read_line(g_hal.fd_lid);
    if (lid_val >= 0) {
        out->lid_open = lid_val;
    }

    uint32_t lux = 0;
    if (tsl2561_read_lux(&lux) == 0) {
        out->light_lux = lux;
    }

    double gx = 0.0, gy = 0.0, gz = 0.0;
    if (g_hal.accel_calibrated && lis3dh_read_xyz(&gx, &gy, &gz) == 0) {
        double dx = gx - g_hal.base_gx;
        double dy = gy - g_hal.base_gy;
        double dz = gz - g_hal.base_gz;
        out->accel_delta_g = sqrt(dx * dx + dy * dy + dz * dz);
    }

    return 0;
}

int hal_poll_local_pin(char *out_buf, size_t buf_size)
{
    if (out_buf == NULL || buf_size < 2U) {
        return -1;
    }
    return uart_poll_keypad(out_buf, buf_size, 1);
}

int hal_read_pin(char *out_buf, size_t buf_size, int timeout_ms)
{
    if (out_buf == NULL || buf_size < 2U || timeout_ms < 0) {
        return -1;
    }

    int64_t deadline = now_ms() + timeout_ms;
    while (1) {
        int len = uart_poll_keypad(out_buf, buf_size, 1);
        if (len > 0) {
            return len;
        }
        int64_t rem = deadline - now_ms();
        if (rem <= 0) {
            return 0;
        }
        sleep_ms((rem < 20) ? (long)rem : 20L);
    }
}

int hal_oled_display(const char *line1, const char *line2)
{
    printf("[HAL-RPI][OLED] %s | %s\n",
           (line1 != NULL) ? line1 : "",
           (line2 != NULL) ? line2 : "");
    fflush(stdout);

    if (g_hal.spi_fd < 0) {
        return 0;
    }

    memset(g_hal.oled_fb, 0, sizeof(g_hal.oled_fb));
    oled_draw_line(2, line1);
    oled_draw_line(5, line2);

    static const uint8_t window_cmds[] = {0x21, 0x00, 0x7F, 0x22, 0x00, 0x07};
    if (oled_spi_tx(window_cmds, sizeof(window_cmds), 0) != 0) {
        return -1;
    }
    return oled_spi_tx(g_hal.oled_fb, sizeof(g_hal.oled_fb), 1);
}

int hal_set_led(hal_led_state_t state)
{
    g_hal.led_state = state;
    gpio_write_line(g_hal.fd_led_armed, (state == LED_GREEN_ARMED) ? 1 : 0);
    gpio_write_line(g_hal.fd_led_wait,  (state == LED_YELLOW_WAIT_PIN) ? 1 : 0);
    gpio_write_line(g_hal.fd_led_alert, (state == LED_RED_ALERT) ? 1 : 0);
    return 0;
}

hal_led_state_t hal_get_led(void)
{
    return g_hal.led_state;
}
