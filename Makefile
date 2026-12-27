CC      ?= gcc
CFLAGS  := -std=c11 -D_DEFAULT_SOURCE -Wall -Wextra -Werror -Iinclude -g
LDFLAGS := -lcrypto -lm
HAL_SRC ?= src/hal_mock.c
BR_DIR      ?= $(HOME)/Downloads/rpi-buildroot-2026.08
CROSS_CC    ?= $(BR_DIR)/output/host/bin/aarch64-linux-gcc
OVERLAY_BIN := buildroot_overlay/usr/bin

all: test_crypto supervisor dummy_daemon test_protocol test_hal vault_daemon test_daemon vault_cli

test_crypto: src/crypto_mgr.c tests/test_crypto.c include/crypto_mgr.h
	$(CC) $(CFLAGS) src/crypto_mgr.c tests/test_crypto.c -o test_crypto $(LDFLAGS)

supervisor: src/supervisor.c
	$(CC) $(CFLAGS) src/supervisor.c -o supervisor

dummy_daemon: tests/dummy_daemon.c
	$(CC) $(CFLAGS) tests/dummy_daemon.c -o dummy_daemon

test_protocol: src/protocol.c tests/test_protocol.c include/protocol.h include/crypto_mgr.h
	$(CC) $(CFLAGS) src/protocol.c tests/test_protocol.c -o test_protocol

test_hal: src/hal_mock.c tests/test_hal.c include/hal.h
	$(CC) $(CFLAGS) src/hal_mock.c tests/test_hal.c -o test_hal

vault_daemon: src/vault_daemon.c src/crypto_mgr.c src/protocol.c src/hal_mock.c include/crypto_mgr.h include/protocol.h include/hal.h
	$(CC) $(CFLAGS) src/vault_daemon.c src/crypto_mgr.c src/protocol.c src/hal_mock.c -o vault_daemon $(LDFLAGS)

test_daemon: tests/test_daemon.c src/protocol.c include/protocol.h include/crypto_mgr.h include/hal.h
	$(CC) $(CFLAGS) tests/test_daemon.c src/protocol.c -o test_daemon

vault_cli: src/vault_cli.c src/protocol.c include/protocol.h include/crypto_mgr.h
	$(CC) $(CFLAGS) src/vault_cli.c src/protocol.c -o vault_cli

run-crypto: test_crypto
	./test_crypto

valgrind-crypto: test_crypto
	OPENSSL_ia32cap=0 valgrind --leak-check=full --error-exitcode=1 ./test_crypto

run-supervisor: supervisor dummy_daemon
	./tests/test_supervisor.sh

run-protocol: test_protocol
	./test_protocol

valgrind-protocol: test_protocol
	valgrind --leak-check=full --error-exitcode=1 ./test_protocol

run-hal: test_hal
	./test_hal

valgrind-hal: test_hal
	valgrind --leak-check=full --error-exitcode=1 ./test_hal

run-daemon: vault_daemon test_daemon
	./test_daemon

valgrind-daemon: vault_daemon test_daemon
	OPENSSL_ia32cap=0 valgrind --leak-check=full --error-exitcode=1 --trace-children=yes ./test_daemon

run-cli: vault_daemon vault_cli
	./tests/test_cli.sh

valgrind-cli: vault_daemon vault_cli
	CLI_RUNNER="valgrind --leak-check=full --error-exitcode=99" ./tests/test_cli.sh

run-e2e: supervisor vault_daemon vault_cli
	./tests/test_e2e.sh

test-all: run-crypto run-supervisor run-protocol run-hal run-daemon run-cli run-e2e
	@echo "=== ALL 7 TEST SUITES PASSED ==="

valgrind-all: valgrind-crypto valgrind-protocol valgrind-hal valgrind-daemon valgrind-cli
	@echo "=== ALL 5 VALGRIND SUITES PASSED ==="

cross:
	mkdir -p $(OVERLAY_BIN)
	$(CROSS_CC) $(CFLAGS) src/supervisor.c -o $(OVERLAY_BIN)/supervisor
	$(CROSS_CC) $(CFLAGS) src/vault_daemon.c src/crypto_mgr.c src/protocol.c $(HAL_SRC) -o $(OVERLAY_BIN)/vault_daemon $(LDFLAGS)
	$(CROSS_CC) $(CFLAGS) src/vault_cli.c src/protocol.c -o $(OVERLAY_BIN)/vault_cli

cross-rpi:
	$(MAKE) cross HAL_SRC=src/hal_rpi.c

clean:
	rm -f test_crypto supervisor dummy_daemon test_protocol test_hal vault_daemon test_daemon vault_cli
	rm -rf buildroot_overlay/usr

.PHONY: all run-crypto valgrind-crypto run-supervisor run-protocol valgrind-protocol run-hal valgrind-hal run-daemon valgrind-daemon run-cli valgrind-cli run-e2e test-all valgrind-all clean
