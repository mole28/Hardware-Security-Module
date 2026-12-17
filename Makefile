CC      ?= gcc
CFLAGS  := -std=c11 -D_DEFAULT_SOURCE -Wall -Wextra -Werror -Iinclude -g
LDFLAGS := -lcrypto

all: test_crypto supervisor dummy_daemon

test_crypto: src/crypto_mgr.c tests/test_crypto.c include/crypto_mgr.h
	$(CC) $(CFLAGS) src/crypto_mgr.c tests/test_crypto.c -o test_crypto $(LDFLAGS)

supervisor: src/supervisor.c
	$(CC) $(CFLAGS) src/supervisor.c -o supervisor

dummy_daemon: tests/dummy_daemon.c
	$(CC) $(CFLAGS) tests/dummy_daemon.c -o dummy_daemon

run-crypto: test_crypto
	./test_crypto

valgrind-crypto: test_crypto
	OPENSSL_ia32cap=0 valgrind --leak-check=full --error-exitcode=1 ./test_crypto

run-supervisor: supervisor dummy_daemon
	./tests/test_supervisor.sh

clean:
	rm -f test_crypto supervisor dummy_daemon

.PHONY: all run-crypto valgrind-crypto run-supervisor clean
