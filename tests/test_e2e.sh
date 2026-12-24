#!/usr/bin/env bash
set -euo pipefail

PORT=19002
SENSORS_FILE="/tmp/hsm_mock_sensors"
PIN_FILE="/tmp/hsm_mock_pin"
LOG_FILE="/tmp/e2e_test.log"

rm -f "$SENSORS_FILE" "$PIN_FILE" "$LOG_FILE"

VAULT_PORT="$PORT" VAULT_PIN_TIMEOUT_MS=500 VAULT_LOCKOUT_MS=1000 VAULT_PIN=1234 \
    ./supervisor ./vault_daemon > "$LOG_FILE" 2>&1 &
SUP_PID=$!

cleanup() {
    if kill -0 "$SUP_PID" 2>/dev/null; then
        kill -TERM "$SUP_PID" 2>/dev/null || true
        wait "$SUP_PID" 2>/dev/null || true
    fi
    rm -f "$SENSORS_FILE" "$PIN_FILE"
}
trap cleanup EXIT

wait_armed() {
    for _ in $(seq 1 30); do
        if OUT=$(./vault_cli 127.0.0.1 "$PORT" status 2>/dev/null); then
            if [ "$OUT" = "STATE: ARMED" ]; then
                return 0
            fi
        fi
        sleep 0.1
    done
    return 1
}

if ! wait_armed; then
    echo "[FAIL] 1. System did not reach STATE: ARMED"
    cat "$LOG_FILE"
    exit 1
fi
DAEMON1=$(ps -o pid= --ppid "$SUP_PID" | tr -d ' ')
echo "[PASS] 1. Supervisor (PID=$SUP_PID) launched vault_daemon (PID=$DAEMON1) -> ARMED"

SECRET="End-To-End HSM Secret!"
printf '1234\n' > "$PIN_FILE"
HEX_BEFORE=$(./vault_cli 127.0.0.1 "$PORT" encrypt "$SECRET")
printf '1234\n' > "$PIN_FILE"
PLAIN_OUT=$(./vault_cli 127.0.0.1 "$PORT" decrypt "$HEX_BEFORE")
if [ "$PLAIN_OUT" != "$SECRET" ]; then
    echo "[FAIL] 2. E2E decrypt mismatch"
    exit 1
fi
echo "[PASS] 2. E2E encrypt & decrypt succeeded via supervisor-managed daemon"

kill -9 "$DAEMON1"
sleep 1
if ! wait_armed; then
    echo "[FAIL] 3. Daemon did not recover after kill -9"
    cat "$LOG_FILE"
    exit 1
fi
DAEMON2=$(ps -o pid= --ppid "$SUP_PID" | tr -d ' ')
if [ -z "$DAEMON2" ] || [ "$DAEMON2" = "$DAEMON1" ]; then
    echo "[FAIL] 3. Expected new daemon PID after restart"
    exit 1
fi

printf '1234\n' > "$PIN_FILE"
set +e
ERR_OUT=$(./vault_cli 127.0.0.1 "$PORT" decrypt "$HEX_BEFORE" 2>&1)
RC=$?
set -e
if [ "$RC" -ne 2 ] || ! echo "$ERR_OUT" | grep -q "ERROR"; then
    echo "[FAIL] 3. Old ciphertext should fail with new RAM key (rc=$RC, out='$ERR_OUT')"
    exit 1
fi
echo "[PASS] 3. Crash recovery (new PID=$DAEMON2) & ephemeral RAM key rotated"

printf 'light_lux=100\n' > "$SENSORS_FILE"
sleep 0.25
STATE_OUT=$(./vault_cli 127.0.0.1 "$PORT" status)
if [ "$STATE_OUT" != "STATE: TAMPER" ]; then
    echo "[FAIL] 4. Light breach did not trigger TAMPER (got '$STATE_OUT')"
    exit 1
fi
echo "[PASS] 4. Light sensor breach triggered TAMPER state"

kill -TERM "$SUP_PID"
wait "$SUP_PID"
if ! grep -q "Shutting down cleanly -> wiping RAM keys" "$LOG_FILE" || \
   ! grep -q "Clean shutdown complete." "$LOG_FILE"; then
    echo "[FAIL] 5. Graceful shutdown chain incomplete"
    cat "$LOG_FILE"
    exit 1
fi
echo "[PASS] 5. Graceful SIGTERM chain (supervisor -> vault_daemon -> key wipe)"

echo ""
echo "ALL E2E INTEGRATION TESTS PASSED!"
