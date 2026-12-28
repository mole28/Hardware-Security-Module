# `buildroot/` — Buildroot Integration Patch

* `hsm-safe-buildroot.patch` — Unified diff (`-p1`) against the bootcamp base archive **`rpi-buildroot-2026.08.tar.gz`**.

## Included Changes (No `output/` or `dl/`)

1. `board/raspberrypi/config_5.txt` — Enables `I2C1` (`i2c1-pi5`), `SPI0` (`dtparam=spi=on`), and `UART2` (`uart2-pi5`) on Raspberry Pi 5.
2. `configs/trn_raspberrypi5_defconfig` — Adds `board/raspberrypi/hsm-safe-overlay` to `BR2_ROOTFS_OVERLAY` and enables `BR2_PACKAGE_DROPBEAR` and `BR2_PACKAGE_GESFTPSERVER`.
3. `board/raspberrypi/hsm-safe-overlay/etc/init.d/S99vault` — SysVinit auto-start script for the HSM vault supervisor.
4. `board/raspberrypi/hsm-safe-overlay/etc/modules-load.d/spi.conf` — Autoloads `spi-dw-mmio` for `/dev/spidev0.0`.
