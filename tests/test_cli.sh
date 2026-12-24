#!/usr/bin/env bash
set -euo pipefail

PORT=19001
SENSORS_FILE="/tmp/hsm_mock_sensors"
PIN_FILE="/tmp/hsm_mock_pin"
DAEMON_LOG="/tmp/cli_test_daemon.log"

rm -f "$SENSORS_FILE" "$PIN_FILE" "$DAEMON_LOG"

run_cli() {
    if [ -n "${CLI_RUNNER:-}" ]; then
        $CLI_RUNNER ./vault_cli "$@"
    else
        ./vault_cli "$@"
    fi
}

VAULT_PORT="$PORT" VAULT_PIN_TIMEOUT_MS=500 VAULT_LOCKOUT_MS=1000 VAULT_PIN=1234 \
    ./vault_daemon > "$DAEMON_LOG" 2>&1 &
DAEMON_PID=$!

cleanup() {
    if kill -0 "$DAEMON_PID" 2>/dev/null; then
        kill -TERM "$DAEMON_PID" 2>/dev/null || true
        wait "$DAEMON_PID" 2>/dev/null || true
    fi
    rm -f "$SENSORS_FILE" "$PIN_FILE"
}
trap cleanup EXIT

READY=0
for _ in $(seq 1 30); do
    if STATE_OUT=$(run_cli 127.0.0.1 "$PORT" status 2>/dev/null); then
        READY=1
        break
    fi
    sleep 0.1
done

if [ "$READY" -ne 1 ] || [ "$STATE_OUT" != "STATE: ARMED" ]; then
    echo "[FAIL] 1. Initial CLI status failed (got: '${STATE_OUT:-}')"
    cat "$DAEMON_LOG"
    exit 1
fi
echo "[PASS] 1. CLI status verified ($STATE_OUT)"

SECRET="CLI Secret Payload 2026!"
printf '1234\n' > "$PIN_FILE"
HEX_OUT=$(run_cli 127.0.0.1 "$PORT" encrypt "$SECRET")
if [ -z "$HEX_OUT" ]; then
    echo "[FAIL] 2. CLI encrypt returned empty output"
    exit 1
fi

printf '1234\n' > "$PIN_FILE"
PLAIN_OUT=$(run_cli 127.0.0.1 "$PORT" decrypt "$HEX_OUT")
if [ "$PLAIN_OUT" != "$SECRET" ]; then
    echo "[FAIL] 2. CLI decrypt mismatch (got: '$PLAIN_OUT')"
    exit 1
fi
echo "[PASS] 2. CLI encrypt & decrypt round-trip verified"

printf '0000\n' > "$PIN_FILE"
set +e
ERR_OUT=$(run_cli 127.0.0.1 "$PORT" encrypt "$SECRET" 2>&1)
RC=$?
set -e
if [ "$RC" -ne 2 ] || ! echo "$ERR_OUT" | grep -q "DENIED"; then
    echo "[FAIL] 3. Wrong PIN expected exit 2 & DENIED (rc=$RC, out='$ERR_OUT')"
    exit 1
fi
echo "[PASS] 3. Wrong PIN rejected by CLI (DENIED, exit code 2)"

printf 'lid_open=1\n' > "$SENSORS_FILE"
sleep 0.25
STATE_OUT=$(run_cli 127.0.0.1 "$PORT" status)
if [ "$STATE_OUT" != "STATE: TAMPER" ]; then
    echo "[FAIL] 4. Expected STATE: TAMPER (got: '$STATE_OUT')"
    exit 1
fi

set +e
ERR_OUT=$(run_cli 127.0.0.1 "$PORT" encrypt "$SECRET" 2>&1)
RC=$?
set -e
if [ "$RC" -ne 2 ] || ! echo "$ERR_OUT" | grep -q "TAMPER"; then
    echo "[FAIL] 4. Encrypt during tamper expected exit 2 & TAMPER (rc=$RC, out='$ERR_OUT')"
    exit 1
fi
echo "[PASS] 4. Tamper state reported & encrypt blocked by CLI"

echo ""
echo "ALL CLI TESTS PASSED!"
