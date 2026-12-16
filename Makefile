CC      ?= gcc
CFLAGS  := -std=c11 -D_DEFAULT_SOURCE -Wall -Wextra -Werror -Iinclude -g
LDFLAGS := -lcrypto

all: test_crypto

test_crypto: src/crypto_mgr.c tests/test_crypto.c include/crypto_mgr.h
	$(CC) $(CFLAGS) src/crypto_mgr.c tests/test_crypto.c -o test_crypto $(LDFLAGS)

run-crypto: test_crypto
	./test_crypto

valgrind-crypto: test_crypto
	OPENSSL_ia32cap=0 valgrind --leak-check=full --error-exitcode=1 ./test_crypto

clean:
	rm -f test_crypto

.PHONY: all run-crypto valgrind-crypto clean
