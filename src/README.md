# `src/` — Core Implementation

All C11 source files compiled with `-Wall -Wextra -Werror`.

* `vault_daemon.c` — Main HSM daemon: TCP server (`poll` loop on port 9000), state machine (`ARMED`, `WAIT_PIN`, `LOCKOUT`, `TAMPER`), local & remote PIN authentication, sensor polling, and keypad service codes (`999999#` re-arm, `000000#` poweroff).
* `supervisor.c` — Lightweight process supervisor: forks/monitors `vault_daemon`, restarts on unexpected exit within 500 ms, forwards `SIGTERM`/`SIGINT` cleanly, and executes `sync && poweroff` on exit code `43` or re-arm restart on exit code `42`.
* `crypto_mgr.c` — OpenSSL `libcrypto` AES-256-GCM wrapper with `RAND_bytes` ephemeral key generation, `mlock()` memory pinning, and `explicit_bzero()` key zeroization.
* `protocol.c` — Binary framing layer: Big-Endian 12-byte header serialization/deserialization and IEEE 802.3 CRC-32 verification.
* `hal_rpi.c` — Raspberry Pi 5 hardware abstraction layer using Linux kernel interfaces directly (`gpiochip0` ioctl, `/dev/i2c-1` for `LIS3DHTR` & `TSL2561`, `/dev/spidev0.0` for SSD1306 OLED, `/dev/ttyAMA2` termios for ATtiny1616 keypad).
* `hal_mock.c` — File-backed mock HAL (`/tmp/hsm_mock_sensors`, `/tmp/hsm_mock_pin`) enabling deterministic host-side unit and E2E testing without hardware.
* `vault_cli.c` — Command-line TCP client (`status`, `encrypt`, `decrypt`) with hex encoding/decoding and receive timeout handling.
