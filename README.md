# HSM Safe (Raspberry Pi 5)

Hardware Security Module on Buildroot Linux for Raspberry Pi 5.
Stores an AES-256-GCM key in RAM (`mlock`), requires PIN authentication on a physical keypad, and wipes the key on tamper.

## Hardware

- OLED SSD1306: SPI0 (`/dev/spidev0.0`), DC on GPIO25, RES on GPIO27
- LIS3DHTR accelerometer: I2C1 (`0x19`)
- TSL2561 light sensor: I2C1 (`0x29`)
- Magnetic reed switch: GPIO17 (pull-up)
- Grove ATtiny1616 keypad: UART2 (`/dev/ttyAMA2`, 9600 8N1)
- LEDs: GPIO22 (armed), GPIO23 (wait PIN), GPIO24 (alert)

## Keypad Codes

- `1234#` - PIN for local self-test or approving TCP requests
- `999999#` - restart `vault_daemon` after tamper (if lid and light are closed)
- `000000#` - sync and poweroff

## Directories

- `src/` - C11 source files
- `include/` - header files
- `tests/` - host unit, CLI, and integration tests
- `buildroot/` - Buildroot patch and target rootfs overlay (`overlay/`)

## Build and Test (Host)

```sh
make all
make test-all
make valgrind-all
```

## Buildroot Patch

Base package: `rpi-buildroot-2026.08.tar.gz` (provided in the course).
Patch: `buildroot/hsm-safe-buildroot.patch` (`board/` and `configs/` only).

```sh
cd /path/to/rpi-buildroot-2026.08
patch -p1 < /path/to/hsm-safe/buildroot/hsm-safe-buildroot.patch
chmod +x board/raspberrypi/hsm-safe-overlay/etc/init.d/S99vault

cd /path/to/hsm-safe
make cross-rpi BR_DIR=/path/to/rpi-buildroot-2026.08
mkdir -p /path/to/rpi-buildroot-2026.08/board/raspberrypi/hsm-safe-overlay/usr/bin
cp buildroot/overlay/usr/bin/* /path/to/rpi-buildroot-2026.08/board/raspberrypi/hsm-safe-overlay/usr/bin/

cd /path/to/rpi-buildroot-2026.08
make trn_raspberrypi5_defconfig && make
```

## Client Usage

```sh
./vault_cli <ip> 9000 status
./vault_cli <ip> 9000 encrypt "hello"
./vault_cli <ip> 9000 decrypt <hex>
```
