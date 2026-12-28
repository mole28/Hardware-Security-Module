# `include/` — Public Headers & Interfaces

* `crypto_mgr.h` — `crypto_ctx_t` definition, AES-256-GCM constants (`CRYPTO_KEY_LEN`, `CRYPTO_IV_LEN`, `CRYPTO_TAG_LEN`), and key lifecycle API (`crypto_init`, `crypto_encrypt`, `crypto_decrypt`, `crypto_wipe`).
* `hal.h` — Hardware abstraction interface shared between `hal_rpi.c` (target) and `hal_mock.c` (host tests): sensor structures, tamper reason enum, LED states, OLED display, and keypad PIN polling APIs.
* `protocol.h` — Wire protocol definitions: `VAULT_PROTO_MAGIC` (`0x4853`), `vault_msg_type_t`, `vault_safe_state_t`, 12-byte `vault_header_t` (compile-time `_Static_assert`), payload union, and packet I/O prototypes.
