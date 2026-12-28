# `buildroot_overlay/` — Target Rootfs Overlay

Overlay files deployed onto the Raspberry Pi 5 Buildroot root filesystem:

* `etc/init.d/S99vault` — BusyBox SysVinit boot script that loads `i2c-dev` and `spidev` kernel modules and manages `/usr/bin/supervisor /usr/bin/vault_daemon` via `start-stop-daemon` (`start`, `stop`, `restart`, `status`).
* `etc/modules-load.d/spi.conf` — Ensures the Raspberry Pi 5 RP1 SPI controller driver (`spi-dw-mmio`) is loaded at boot.
* `usr/bin/` *(generated, gitignored)* — Populated with cross-compiled `aarch64` binaries (`supervisor`, `vault_daemon`, `vault_cli`) by running `make cross-rpi`.
