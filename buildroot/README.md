# buildroot

- `hsm-safe-buildroot.patch` - patch against `rpi-buildroot-2026.08.tar.gz`
- `overlay/etc/init.d/S99vault` - SysVinit start/stop script for `supervisor` and `vault_daemon`
- `overlay/etc/modules-load.d/spi.conf` - loads `spi-dw-mmio` at boot

Running `make cross-rpi` builds the `aarch64` binaries into `overlay/usr/bin/` (ignored by git).

Included changes in the patch:
- `board/raspberrypi/config_5.txt` - enables I2C1, SPI0, UART2
- `configs/trn_raspberrypi5_defconfig` - adds overlay path, Dropbear, sftp-server
- `board/raspberrypi/hsm-safe-overlay/etc/init.d/S99vault` - init script
- `board/raspberrypi/hsm-safe-overlay/etc/modules-load.d/spi.conf` - SPI module config
