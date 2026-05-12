#!/bin/bash
# Smoke test: builds the project, runs server, sends files, checks responses and stats

set -e

PORT=9090
BUILD_DIR="build"
CONFIG="input/config.txt"
TEST_FILE="input/test.txt"

RED='\033[0;31m'
GREEN='\033[0;32m'
NC='\033[0m'

pass() { echo -e "${GREEN}[PASS]${NC} $1"; }
fail() { echo -e "${RED}[FAIL]${NC} $1"; exit 1; }

# --- build ---
echo "=== Build ==="
mkdir -p "$BUILD_DIR"
cd "$BUILD_DIR"
cmake .. -DCMAKE_BUILD_TYPE=Debug > /dev/null 2>&1
cmake --build . > /dev/null 2>&1
cd ..
pass "Build successful"

# --- clean up old FIFOs ---
rm -f /tmp/request_fifo /tmp/response_fifo

# --- start server ---
echo ""
echo "=== Tests ==="
"$BUILD_DIR/server/server" "$CONFIG" "$PORT" &
SERVER_PID=$!
sleep 0.5

cleanup() {
    kill "$SERVER_PID" 2>/dev/null
    wait "$SERVER_PID" 2>/dev/null
    rm -f /tmp/request_fifo /tmp/response_fifo /tmp/clean_test.txt /tmp/empty_test.txt
}
trap cleanup EXIT

# test 1: file with patterns — expect FOUND
RESPONSE=$("$BUILD_DIR/client/client" "$TEST_FILE" "$PORT")
if echo "$RESPONSE" | grep -q "FOUND"; then
    pass "Client 1: patterns detected ($RESPONSE)"
else
    fail "Client 1: expected FOUND, got: $RESPONSE"
fi

# test 2: clean file — expect OK
echo "hello world nothing suspicious here" > /tmp/clean_test.txt
RESPONSE=$("$BUILD_DIR/client/client" /tmp/clean_test.txt "$PORT")
if echo "$RESPONSE" | grep -q "OK"; then
    pass "Client 2: clean file ($RESPONSE)"
else
    fail "Client 2: expected OK, got: $RESPONSE"
fi

# test 3: empty file — expect OK
echo "" > /tmp/empty_test.txt
RESPONSE=$("$BUILD_DIR/client/client" /tmp/empty_test.txt "$PORT")
if echo "$RESPONSE" | grep -q "OK"; then
    pass "Client 3: empty file ($RESPONSE)"
else
    fail "Client 3: expected OK, got: $RESPONSE"
fi

# test 4: parallel clients
"$BUILD_DIR/client/client" "$TEST_FILE" "$PORT" &
PID1=$!
"$BUILD_DIR/client/client" "$TEST_FILE" "$PORT" &
PID2=$!
"$BUILD_DIR/client/client" /tmp/clean_test.txt "$PORT" &
PID3=$!
wait $PID1 $PID2 $PID3
pass "Client 4: 3 parallel clients completed"

sleep 0.3

# test 5: stats
STATS=$("$BUILD_DIR/server/stats_util")
if echo "$STATS" | grep -q "Total files processed: 6"; then
    pass "Stats: 6 files processed"
else
    fail "Stats: expected 6 files, got:\n$STATS"
fi

echo ""
echo "All tests passed."
