# tests

Host tests run with `make test-all` and `make valgrind-all`:

- `test_crypto.c` - AES-256-GCM and key wipe tests
- `test_protocol.c` - CRC-32 and packet framing tests
- `test_hal.c` - mock HAL sensor, PIN, and display tests
- `test_daemon.c` - daemon TCP and state machine tests
- `test_supervisor.sh`, `dummy_daemon.c` - crash restart and SIGTERM tests
- `test_cli.sh` - `vault_cli` tests
- `test_e2e.sh` - end-to-end test (`supervisor` + `vault_daemon` + `vault_cli`)
