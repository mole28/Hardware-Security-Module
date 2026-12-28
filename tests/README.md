# `tests/` — Automated Verification Suite

Executed on the host against `hal_mock.c` via `make test-all` and verified for zero memory leaks with `make valgrind-all`.

* `test_crypto.c` — Verifies `mlock` key allocation, AES-256-GCM round-trip, tampered ciphertext rejection, and full RAM key zeroization.
* `test_protocol.c` — Verifies IEEE 802.3 CRC-32 test vector (`0xCBF43926`), packet round-trip, corrupted payload rejection, and bounds checks.
* `test_hal.c` — Verifies mock HAL initialization, lid/light/motion tamper evaluation, PIN read/timeout, and LED/OLED state transitions.
* `test_daemon.c` — Verifies full daemon state machine over TCP: `STATUS`, `ENCRYPT`/`DECRYPT`, PIN timeout, 3-strike lockout & expiry, tamper zeroization, and graceful `SIGTERM`.
* `test_supervisor.sh` + `dummy_daemon.c` — Verifies child launch, crash recovery (< 1 s), zero zombies, and `SIGTERM` forwarding.
* `test_cli.sh` — Verifies `vault_cli` exit codes and responses across `status`, `encrypt`, `decrypt`, wrong PIN (`DENIED`), and `TAMPER`.
* `test_e2e.sh` — Full end-to-end integration test (`supervisor` -> `vault_daemon` -> `vault_cli`), including crash recovery with ephemeral key rotation and light-breach tamper.
