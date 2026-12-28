# src

- `vault_daemon.c` - TCP server (port 9000), state machine, sensor polling, PIN handling
- `supervisor.c` - runs and restarts `vault_daemon`, handles re-arm (42) and poweroff (43) exit codes
- `crypto_mgr.c` - OpenSSL AES-256-GCM, `mlock`, `explicit_bzero`
- `protocol.c` - 12-byte big-endian header and CRC-32
- `hal_rpi.c` - Raspberry Pi 5 HAL (GPIO char dev, I2C, SPI OLED, UART keypad)
- `hal_mock.c` - file-based mock HAL for host tests
- `vault_cli.c` - TCP client (`status`, `encrypt`, `decrypt`)
