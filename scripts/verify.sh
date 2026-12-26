#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
ZC_ROOT="${ZC_ROOT:-/home/kylian/workspace/ZC}"
PYTHON="${PYTHON:-python3}"
CAP_DIR="/tmp/zcengine_verify"

cd "$ROOT_DIR"
rm -rf "$CAP_DIR"
mkdir -p "$CAP_DIR" build

echo "=== [1/7] Zero-malloc audit on runtime/ ==="
if grep -En '\b(malloc|calloc|realloc|free)\s*\(' runtime/zc_*.h runtime/zc_*_shim.c | grep -vE ':[0-9]+:[[:space:]]*(\*|//)'; then
    echo "[FAIL] Forbidden heap allocation call detected in runtime/"
    exit 1
fi
echo "[PASS] 0 heap allocation calls in runtime/"

echo "=== [2/7] Strict C11 -O3 + UBSan build ==="
cc -std=c11 -O3 -Wall -Wextra -Werror -Wpedantic -c runtime/zc_eng_shim.c -o build/zc_eng_shim.o
cc -std=c11 -O1 -g -Wall -Wextra -Werror -Wpedantic -fsanitize=undefined -fno-sanitize-recover=all \
    -c runtime/zc_eng_shim.c -o build/zc_eng_shim_ubsan.o
echo "[PASS] runtime/zc_eng_shim.c clean under -O3 and UBSan (-Wall -Wextra -Werror -Wpedantic)"

echo "=== [3/7] ZC strict-syntax + compile (O3) ==="
PYTHONPATH="$ZC_ROOT" "$PYTHON" -m zclang --strict-syntax --opt O3 \
    src/zcengine.zc runtime/zc_eng_shim.c -o build/zcengine
echo "[PASS] build/zcengine compiled cleanly"

echo "=== [4/7] ZC canonical formatter check ==="
PYTHONPATH="$ZC_ROOT" "$PYTHON" -m zclang fmt --check src/zcengine.zc
echo "[PASS] src/zcengine.zc formatted cleanly"

echo "=== [5/7] Core AI-native & engine self-checks ==="
./build/zcengine --doctor
./build/zcengine --describe-api
./build/zcengine --cook "$CAP_DIR/scene.zcpack"
./build/zcengine --selftest
./build/zcengine --verify-diag
./build/zcengine --verify-timetravel
./build/zcengine --verify-repro

echo "=== [6/7] Headless multi-view capture, filmstrip, tier scaling & A/B bench ==="
./build/zcengine --run-headless --pack "$CAP_DIR/scene.zcpack" --tier ultra --ticks 24 \
    --capture "$CAP_DIR" --filmstrip "$CAP_DIR/filmstrip.ppm" --profile-json
for f in final.ppm depth.ppm normals.ppm albedo.ppm overdraw.ppm ui_bounds.ppm spatial.json filmstrip.ppm; do
    test -s "$CAP_DIR/$f"
done
./build/zcengine --verify-tiers
./build/zcengine --ab-bench

echo "=== [7/8] Local HTTP MCP server smoke test ==="
MCP_PORT=18765
./build/zcengine --mcp-server --port "$MCP_PORT" --max-requests 4 > "$CAP_DIR/mcp.log" 2>&1 &
MCP_PID=$!
sleep 0.3
"$PYTHON" - <<EOF
import json, urllib.request

base = "http://127.0.0.1:${MCP_PORT}"
h = json.loads(urllib.request.urlopen(f"{base}/health", timeout=3).read())
assert h["status"] == "ok", h

def rpc(method, req_id, params=None):
    payload = {"jsonrpc": "2.0", "id": req_id, "method": method, "params": params or {}}
    req = urllib.request.Request(
        f"{base}/mcp",
        data=json.dumps(payload).encode("utf-8"),
        headers={"Content-Type": "application/json"},
    )
    return json.loads(urllib.request.urlopen(req, timeout=3).read())

r1 = rpc("initialize", 1)
assert r1["result"]["serverInfo"]["name"] == "zcengine-mcp", r1
r2 = rpc("tools/list", 2)
names = [t["name"] for t in r2["result"]["tools"]]
assert "engine_verify_tiers" in names and "engine_capture" in names, names
r3 = rpc("tools/call", 3, {"name": "engine_set_tier", "arguments": {"tier": "potato"}})
assert r3["result"]["structured"]["active_tier"] == "potato", r3
print("[PASS] MCP HTTP server verified:", names)
EOF
wait "$MCP_PID" || true

echo "=== [8/8] City Defense 2.5D build, format, UBSan & equilibrium check ==="
cc -std=c11 -O3 -Wall -Wextra -Werror -Wpedantic -c runtime/zc_city_shim.c -o build/zc_city_shim.o
cc -std=c11 -O1 -g -Wall -Wextra -Werror -Wpedantic -fsanitize=undefined -fno-sanitize-recover=all \
    -c runtime/zc_city_shim.c -o build/zc_city_shim_ubsan.o
PYTHONPATH="$ZC_ROOT" "$PYTHON" -m zclang --strict-syntax --opt O3 \
    src/city_defense.zc runtime/zc_city_shim.c -o build/city_defense
PYTHONPATH="$ZC_ROOT" "$PYTHON" -m zclang fmt --check src/city_defense.zc
./build/city_defense --verify-equilibrium

echo "=== ALL CHECKS PASSED ==="
