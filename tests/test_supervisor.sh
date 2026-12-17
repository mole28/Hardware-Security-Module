#!/usr/bin/env bash
set -euo pipefail

LOG_FILE="/tmp/supervisor_test.log"
rm -f "$LOG_FILE"

./supervisor ./dummy_daemon > "$LOG_FILE" 2>&1 &
SUP_PID=$!
trap 'kill -9 "$SUP_PID" 2>/dev/null || true' EXIT

sleep 0.3
CHILD1=$(ps -o pid= --ppid "$SUP_PID" | tr -d ' ')
if [ -z "$CHILD1" ]; then
    echo "[FAIL] 1. Supervisor did not launch child"
    cat "$LOG_FILE"
    exit 1
fi
echo "[PASS] 1. Supervisor (PID=$SUP_PID) launched child (PID=$CHILD1)"

# Simulate sudden crash with kill -9
kill -9 "$CHILD1"
sleep 1

CHILD2=$(ps -o pid= --ppid "$SUP_PID" | tr -d ' ')
if [ -z "$CHILD2" ] || [ "$CHILD2" = "$CHILD1" ]; then
    echo "[FAIL] 2. Supervisor did not restart child after kill -9"
    cat "$LOG_FILE"
    exit 1
fi
echo "[PASS] 2. Crash recovery: child restarted within 1s (new PID=$CHILD2)"

# Check for zombie processes
ZOMBIES=$(ps -o stat= --ppid "$SUP_PID" | grep -c '^Z' || true)
if [ "$ZOMBIES" -ne 0 ]; then
    echo "[FAIL] 3. Found $ZOMBIES zombie process(es)"
    exit 1
fi
echo "[PASS] 3. Zero zombie processes"

# Graceful shutdown via SIGTERM
kill -TERM "$SUP_PID"
wait "$SUP_PID"
if ! grep -q "SIGTERM caught -> exiting cleanly" "$LOG_FILE"; then
    echo "[FAIL] 4. Child did not receive graceful SIGTERM"
    cat "$LOG_FILE"
    exit 1
fi
echo "[PASS] 4. Graceful SIGTERM forwarded to child & supervisor exited cleanly"

echo ""
echo "ALL SUPERVISOR TESTS PASSED!"
