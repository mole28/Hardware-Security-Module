CC      ?= gcc
CFLAGS  := -std=c11 -D_DEFAULT_SOURCE -Wall -Wextra -Werror -Iinclude -g
LDFLAGS := -lcrypto

all: test_crypto supervisor dummy_daemon test_protocol test_hal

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

clean:
	rm -f test_crypto supervisor dummy_daemon test_protocol test_hal

.PHONY: all run-crypto valgrind-crypto run-supervisor run-protocol valgrind-protocol run-hal valgrind-hal clean
