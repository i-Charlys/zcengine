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

echo "=== [8/9] City Defense 2.5D build, format, UBSan & equilibrium check ==="
cc -std=c11 -O3 -Wall -Wextra -Werror -Wpedantic -c runtime/zc_city_shim.c -o build/zc_city_shim.o
cc -std=c11 -O1 -g -Wall -Wextra -Werror -Wpedantic -fsanitize=undefined -fno-sanitize-recover=all \
    -c runtime/zc_city_shim.c -o build/zc_city_shim_ubsan.o
# Lighting pass on every core (Linux: libgomp).
CITY_OMP=""
[ "$(uname -s)" = Linux ] && CITY_OMP="--cflag=-fopenmp -l gomp"
PYTHONPATH="$ZC_ROOT" "$PYTHON" -m zclang --strict-syntax --opt O3 $CITY_OMP \
    src/city_defense.zc runtime/zc_city_shim.c -o build/city_defense
PYTHONPATH="$ZC_ROOT" "$PYTHON" -m zclang fmt --check src/city_defense.zc
./build/city_defense --verify-equilibrium

echo "=== [9/9] Code-to-Sound & Code-to-Cinema Studio (C11 -O3 + Clang + UBSan + RIFF AVI/WAV audit) ==="
cc -std=c11 -O3 -Wall -Wextra -Werror -Wpedantic tests/test_audio_video_studio.c -lm -ldl -o build/test_av_gcc
./build/test_av_gcc
clang -std=c11 -O3 -Wall -Wextra -Werror -Wpedantic tests/test_audio_video_studio.c -lm -ldl -o build/test_av_clang
./build/test_av_clang
cc -std=c11 -O1 -g -Wall -Wextra -Werror -Wpedantic -fsanitize=undefined -fno-sanitize-recover=all \
    tests/test_audio_video_studio.c -lm -ldl -o build/test_av_ubsan
./build/test_av_ubsan
./build/city_defense --render-video /tmp/zc_city_trailer.avi \
    --wav /tmp/zc_city_trailer.wav \
    --storyboard /tmp/zc_city_storyboard.ppm --frames 90
"$PYTHON" - <<'EOF'
import math, struct

def read_u32(b, off):
    return struct.unpack_from("<I", b, off)[0]

def read_u16(b, off):
    return struct.unpack_from("<H", b, off)[0]

# 1. Strict binary audit of /tmp/zc_city_trailer.avi
with open("/tmp/zc_city_trailer.avi", "rb") as f:
    avi = f.read()
assert avi[:4] == b"RIFF" and avi[8:12] == b"AVI ", avi[:12]
assert read_u32(avi, 4) + 8 == len(avi), (read_u32(avi, 4) + 8, len(avi))

pos = 12
v_chunks = 0
a_chunks = 0
saw_hdrl = False
saw_idx1 = False
saw_avih = False
v_frames_hdr = 0
a_samples_hdr = 0
while pos + 8 <= len(avi):
    cid = avi[pos:pos+4]
    csz = read_u32(avi, pos + 4)
    if cid == b"LIST":
        lt = avi[pos+8:pos+12]
        if lt == b"hdrl":
            saw_hdrl = True
            p2 = pos + 12
            end2 = pos + 8 + csz
            while p2 + 8 <= end2:
                c2 = avi[p2:p2+4]
                s2 = read_u32(avi, p2 + 4)
                if c2 == b"avih":
                    saw_avih = True
                    v_frames_hdr = read_u32(avi, p2 + 8 + 16)
                elif c2 == b"LIST" and avi[p2+8:p2+12] == b"strl":
                    p3 = p2 + 12
                    end3 = p2 + 8 + s2
                    stype = None
                    while p3 + 8 <= end3:
                        c3 = avi[p3:p3+4]
                        s3 = read_u32(avi, p3 + 4)
                        if c3 == b"strh":
                            stype = avi[p3+8:p3+12]
                            if stype == b"auds":
                                a_samples_hdr = read_u32(avi, p3 + 8 + 32)
                        p3 += 8 + s3 + (s3 & 1)
                p2 += 8 + s2 + (s2 & 1)
        elif lt == b"movi":
            p2 = pos + 12
            end2 = pos + 8 + csz
            while p2 + 8 <= end2:
                c2 = avi[p2:p2+4]
                s2 = read_u32(avi, p2 + 4)
                if c2 == b"00dc":
                    assert s2 == 640 * 360 * 3, s2
                    v_chunks += 1
                elif c2 == b"01wb":
                    assert s2 == 1600 * 4, s2
                    a_chunks += 1
                p2 += 8 + s2 + (s2 & 1)
    elif cid == b"idx1":
        saw_idx1 = True
        assert csz == (v_chunks + a_chunks) * 16, (csz, v_chunks, a_chunks)
    pos += 8 + csz + (csz & 1)

assert saw_hdrl and saw_avih and saw_idx1
assert v_chunks == 90 and a_chunks == 90, (v_chunks, a_chunks)
assert v_frames_hdr == 90 and a_samples_hdr == 144000, (v_frames_hdr, a_samples_hdr)
assert a_samples_hdr * 30 == v_chunks * 48000

# 2. Strict binary & acoustic audit of /tmp/zc_city_trailer.wav
with open("/tmp/zc_city_trailer.wav", "rb") as f:
    wav = f.read()
assert wav[:4] == b"RIFF" and wav[8:12] == b"WAVE"
assert read_u32(wav, 4) + 8 == len(wav)
assert wav[12:16] == b"fmt " and read_u16(wav, 20) == 1
ch = read_u16(wav, 22)
sr = read_u32(wav, 24)
bps = read_u16(wav, 34)
assert ch == 2 and sr == 48000 and bps == 16, (ch, sr, bps)
data_sz = read_u32(wav, 40)
assert data_sz == 144000 * 4, data_sz
samples = struct.unpack_from("<" + "h" * (144000 * 2), wav, 44)
ls = samples[0::2]
rs = samples[1::2]
peak = max(abs(x) for x in samples)
rms_l = math.sqrt(sum(x * x for x in ls) / len(ls)) / 32767.0
rms_r = math.sqrt(sum(x * x for x in rs) / len(rs)) / 32767.0
assert peak < 32767, peak
assert rms_l > 0.01 and rms_r > 0.01, (rms_l, rms_r)
print(f"[PASS] RIFF AVI+WAV verified: 90 frames (640x360), 144000 stereo samples @ 48kHz, "
      f"AVI={len(avi)} B, WAV={len(wav)} B, peak={20*math.log10(peak/32767.0):.2f} dBFS, "
      f"rmsL={20*math.log10(rms_l):.2f} dBFS, rmsR={20*math.log10(rms_r):.2f} dBFS")
EOF

echo "=== [10/11] Clean-Room Unreal/Unity/Godot/Blender Pillars + ZCStudio build & MCP ==="
cc -std=c11 -O3 -Wall -Wextra -Werror -Wpedantic tests/test_cleanroom_suite.c -lm -ldl -o build/test_cleanroom_gcc
./build/test_cleanroom_gcc
clang -std=c11 -O3 -Wall -Wextra -Werror -Wpedantic tests/test_cleanroom_suite.c -lm -ldl -o build/test_cleanroom_clang
./build/test_cleanroom_clang
cc -std=c11 -O1 -g -Wall -Wextra -Werror -Wpedantic -fsanitize=undefined -fno-sanitize-recover=all \
    tests/test_cleanroom_suite.c -lm -ldl -o build/test_cleanroom_ubsan
./build/test_cleanroom_ubsan
cc -std=c11 -O3 -Wall -Wextra -Werror -Wpedantic -c runtime/zc_studio_shim.c -o build/zc_studio_shim.o
PYTHONPATH="$ZC_ROOT" "$PYTHON" -m zclang --strict-syntax --opt O3 \
    src/zcstudio.zc runtime/zc_studio_shim.c -o build/zcstudio
PYTHONPATH="$ZC_ROOT" "$PYTHON" -m zclang fmt --check src/zcstudio.zc
./build/zcstudio --selftest

SMCP_PORT=18770
./build/zcstudio --mcp-server --port "$SMCP_PORT" --max-requests 2 > "$CAP_DIR/smcp.log" 2>&1 &
SMCP_PID=$!
sleep 0.3
"$PYTHON" - <<EOF
import json, urllib.request
base = "http://127.0.0.1:${SMCP_PORT}"
h = json.loads(urllib.request.urlopen(f"{base}/health", timeout=3).read())
assert h["status"] == "ok", h
req = urllib.request.Request(
    f"{base}/mcp",
    data=json.dumps({"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"engine_describe_api"}}).encode(),
    headers={"Content-Type":"application/json"},
)
r = json.loads(urllib.request.urlopen(req, timeout=3).read())
assert r["result"]["structured"]["title"] == "ZCStudio_Citadel", r
print("[PASS] ZCStudio MCP verified:", r["result"]["structured"]["title"])
EOF
wait "$SMCP_PID" || true

echo "=== [11/11] ZCStudio Cycles-Style Path Tracer, Studio UI & 3D Orbiting Movie ==="
./build/zcstudio --render-studio /tmp/zc_studio_viewport.ppm --render-pathtrace /tmp/zc_cycles_render.ppm
test -s /tmp/zc_studio_viewport.ppm
test -s /tmp/zc_cycles_render.ppm
./build/zcstudio --render-movie /tmp/zc_studio_movie.avi --wav /tmp/zc_studio_movie.wav --storyboard /tmp/zc_studio_sb.ppm --frames 30
"$PYTHON" - <<'EOF'
import struct
with open("/tmp/zc_studio_movie.avi", "rb") as f:
    avi = f.read()
assert avi[:4] == b"RIFF" and avi[8:12] == b"AVI "
assert struct.unpack_from("<I", avi, 4)[0] + 8 == len(avi)
with open("/tmp/zc_studio_movie.wav", "rb") as f:
    wav = f.read()
assert wav[:4] == b"RIFF" and wav[8:12] == b"WAVE"
assert struct.unpack_from("<I", wav, 40)[0] == 30 * 1600 * 4
print(f"[PASS] ZCStudio 3D movie AVI={len(avi)} B, WAV={len(wav)} B, 30 frames @ 30fps exact sync")
EOF

echo "=== ALL CHECKS PASSED ==="
