# HSM Safe — Hardware Security Module on Raspberry Pi 5

Standalone embedded Hardware Security Module (HSM) running on a custom Buildroot Linux image for Raspberry Pi 5. Protects an ephemeral AES-256-GCM key held exclusively in locked RAM (`mlock`), gated by physical PIN authentication and real-time physical tamper sensors that zeroize the key on breach.

## Hardware & Interfaces

| Component | Bus / Pin | Purpose |
| :--- | :--- | :--- |
| **Waveshare SSD1306 OLED** | `SPI0` (`/dev/spidev0.0`) | Live safe status, PIN prompts, tamper alerts |
| **LIS3DHTR Accelerometer** | `I2C1` (`0x19`) | Motion / tilt tamper detection (auto-calibrated baseline) |
| **TSL2561 Light Sensor** | `I2C1` (`0x29`) | Enclosure light-breach detection |
| **Magnetic Reed Switch** | `GPIO17` (`gpiochip0`) | Lid-open tamper detection |
| **Grove ATtiny1616 Keypad** | `UART2` (`/dev/ttyAMA2`, 9600 8N1) | Local PIN entry, TCP request approval, autonomous maintenance |
| **3 Status LEDs** | `GPIO22` (Armed), `GPIO23` (Wait PIN), `GPIO24` (Alarm) | Visual state feedback |

## Software Architecture

* **Process Supervision:** BusyBox SysVinit (`/etc/init.d/S99vault`) launches `supervisor`, which monitors `vault_daemon`, restarts it within 500 ms on crash, and handles autonomous keypad commands via dedicated exit codes (`42` = re-arm restart, `43` = `sync && poweroff`).
* **TCP Protocol (`port 9000`):** Fixed 12-byte Big-Endian header (`magic=0x4853`, `type`, `payload_len`, IEEE 802.3 `CRC-32`) supporting `STATUS`, `ENCRYPT`, and `DECRYPT`.
* **Security Model:** Ephemeral 256-bit key in `mlock`-pinned memory; constant-time PIN comparison; 3-strike lockout (30 s); immediate `explicit_bzero` key wipe on lid, motion, or light tamper.
* **Autonomous Keypad Codes (default):**
  * `1234#` — Standard PIN (local AES-256-GCM self-test or approve remote `vault_cli` request)
  * `999999#` — Re-arm / restart `vault_daemon` after tamper (blocked if lid or light breach is still active)
  * `000000#` — Safe shutdown (`sync` + `/sbin/poweroff`)

## Repository Structure

* [`src/`](src/README.md) — Core C11 source files (`vault_daemon`, `supervisor`, `vault_cli`, HAL, crypto, protocol)
* [`include/`](include/README.md) — Public C headers (`hal.h`, `crypto_mgr.h`, `protocol.h`)
* [`tests/`](tests/README.md) — Unit, CLI, supervisor, and end-to-end test suites (host `hal_mock`)
* [`buildroot_overlay/`](buildroot_overlay/README.md) — Rootfs overlay (`S99vault` init script and kernel module autoload config)
* [`buildroot/`](buildroot/README.md) — Buildroot patch against the course base package

## Buildroot Patch Source & Application

* **Base Buildroot Package:** `rpi-buildroot-2026.08.tar.gz` (provided in the bootcamp).
* **Patch File:** [`buildroot/hsm-safe-buildroot.patch`](buildroot/hsm-safe-buildroot.patch) — contains only `board/` and `configs/` changes (no `output/` or `dl/`).

```sh
# 1. Apply patch inside extracted rpi-buildroot-2026.08/
cd /path/to/rpi-buildroot-2026.08
patch -p1 < /path/to/hsm-safe/buildroot/hsm-safe-buildroot.patch
chmod +x board/raspberrypi/hsm-safe-overlay/etc/init.d/S99vault

# 2. Cross-compile HSM binaries and place them in the overlay
cd /path/to/hsm-safe
make cross-rpi BR_DIR=/path/to/rpi-buildroot-2026.08
mkdir -p /path/to/rpi-buildroot-2026.08/board/raspberrypi/hsm-safe-overlay/usr/bin
cp buildroot_overlay/usr/bin/* /path/to/rpi-buildroot-2026.08/board/raspberrypi/hsm-safe-overlay/usr/bin/

# 3. Build Raspberry Pi 5 image
cd /path/to/rpi-buildroot-2026.08
make trn_raspberrypi5_defconfig && make
```

## Building & Testing on Host (x86_64)

```sh
make all
make test-all       # Runs all 7 automated test suites
make valgrind-all   # Runs all 5 Valgrind memory-leak checks
```

## Remote Client Usage

```sh
./vault_cli <rpi-ip> 9000 status
./vault_cli <rpi-ip> 9000 encrypt "hello-hsm"
./vault_cli <rpi-ip> 9000 decrypt <hex_bundle>
```
