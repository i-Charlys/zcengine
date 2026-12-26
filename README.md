# ZCEngine

**Zero-malloc, anti-OOP, AI-native game engine written in [ZC](https://github.com/i-Charlys/ZC) with a Vulkan 1.3 dynamic loader, fixed-PSO Visibility Buffer, `.zcpack` FlatTape asset container, and deterministic Q16.16 simulation.**

> **Honest status (Milestone 1 PoC):** The runtime renders via a deterministic zero-malloc C11/Q16.16 **Visibility Buffer reference backend** (`CPU_VISBUF_Q16_16`) while probing `libvulkan.so.1` / `libMoltenVK.dylib` / `vulkan-1.dll` dynamically at runtime (no Vulkan SDK link dependency). Full hardware Vulkan 1.3 draw submission, SDL3 windowing, and mobile Wi-Fi hot-reload belong to Milestones 2–3.

## 4 Core Pillars

1. **Anti-OOP ZC Core ([src/zcengine.zc](src/zcengine.zc))**
   - State-partitioned SoA `table Entities [cap 256]` (`Active` / `Sleeping` / `Dead`) — zero classes, zero inheritance, zero vtables.
   - `incremental view ActiveTeamHp` (O(|Δ|) DBSP aggregation).
   - `phase SimTick` with statically declared `reads(...)` / `writes(...)` footprints.
   - `#[wire(magic = 0x5A43504B, version = 1, endian = "le")]` zero-UB packet header.
   - One-call Time-Travel `.snapshot()` / `.restore()` verified bit-exact by pixel FNV-1a hash.

2. **Zero-Stutter Render Graph & Real Quality Scaling**
   - [runtime/zc_eng_rendergraph.h](runtime/zc_eng_rendergraph.h): Granite-inspired declarative Render Graph with **hard 12-PSO cap** and pre-submit barrier/layout validator emitting structured JSON diagnostics.
   - [runtime/zc_eng_visbuf.h](runtime/zc_eng_visbuf.h): Visibility Buffer + 8×8 tile material resolve + directional shadow map + SSAO/fog + Runara-style 2D HUD.
   - Lowering quality physically **culls passes**, lowers meshlet/triangle LOD, raises `.zcpack` mip bias, and reduces resolution (`ultra` 6 passes → `potato` 2 passes).

3. **Instant Boot `.zcpack` & Zero Hot-Loop Allocation**
   - [runtime/zc_eng_arena.h](runtime/zc_eng_arena.h): Single-boot OS `mmap` arena using dynamic `sysconf(_SC_PAGESIZE)` (16 KiB ARM64 / 4 KiB x86-64), 128-byte aligned carving, and `seal()` to reject any post-boot allocation attempt.
   - [runtime/zc_eng_pack.h](runtime/zc_eng_pack.h): Single-file page-aligned FlatTape `.zcpack` container with `< 4 MiB` resident **Boot-Slice** and Morton-tiled RGB8 textures (mip `16×16` / `64×64` / `256×256`).

4. **AI-Native Error, Vision & Optimization Loop**
   - Structured diagnostics (`--verify-diag`, `--doctor`, `--describe-api`).
   - 6 debug views (`final`, `depth`, `normals`, `albedo`, `overdraw`, `ui_bounds`), `filmstrip.ppm` (2×4), spatial bounding boxes, and automatic anomaly detection (`solid_color_frame`, `ui_overlap`, `clipped_offscreen`, `nan_pixel_count`).
   - Per-pass profiling (`--profile-json`), deterministic 5-tier scaling gate (`--verify-tiers`), A/B visual-diff benchmark (`--ab-bench` with `max_delta_rgb` and PSNR), and auto `.zcrepro` dump/verify (`--verify-repro`).
   - [runtime/zc_eng_mcp.h](runtime/zc_eng_mcp.h): In-process zero-dependency HTTP MCP server (`127.0.0.1:8765/mcp` + `GET /health`).

## Quick Start (Linux ARM64 / CachyOS x86-64)

```bash
export ZC_ROOT=/path/to/ZC
chmod +x scripts/verify.sh
bash scripts/verify.sh
```

Run individual commands:

```bash
./build/zcengine --doctor
./build/zcengine --verify-tiers
./build/zcengine --ab-bench
./build/zcengine --verify-timetravel
./build/zcengine --run-headless --tier ultra --ticks 24 --capture /tmp/zc_cap --filmstrip /tmp/zc_cap/filmstrip.ppm --profile-json
./build/zcengine --mcp-server --port 8765
```

On a desktop GPU system (e.g., CachyOS + NVIDIA TITAN RTX), `--doctor` automatically loads `libvulkan.so.1` via `dlopen` and reports the physical GPU, Vulkan API version, and `timestampPeriod`.

## Included Game PoC: City Defense 2.5D ([src/city_defense.zc](src/city_defense.zc))

- **Two-Part Gameplay (`Ville × Muraille`)**:
  - **Left (Inside the Wall — Economy & 5 Buildable Plots)**: select plots with `[A/D]` (or `←/→`) and build/upgrade **Ferme** (`[1]`: Gold + POP), **Scierie** (`[2]`: Wood), **Carrière** (`[3]`: Stone), **Caserne** (`[4]`: POP + troop training speed), and **Forge** (`[5]`: Soldier/Archer ATK & HP bonus).
  - **Center & Right (Wall & Active Defense)**: train melee **Soldats** (`[6]`: Gold + Wood), post **Archers** on the wall battlements (`[7]`: Gold + Wood), reinforce the **Muraille** (`[8]`: Stone + Wood), and toggle auto-recruit (`[T]`). Infinite scaling waves (normal + elites) march right → left; breaching the wall stabilizes on `max(1, W-1)` to farm resources until upgrades break the equilibrium.
- **HD-2D Modern Pipeline ([runtime/zc_city_25d.h](runtime/zc_city_25d.h))**: G-Buffer (Albedo, Normal Maps, Roughness/Metallic, HDR Emissive), dynamic flickering torches, glowing Forge hearth & flaming arrow point lights, animated mirror water reflections, atmospheric fog, particles, 1/4-res separable Bloom, ACES filmic tone mapping, and live **`[S]` `HD2D ↔ VOXEL` (Minecraft)** switch.
- **Vulkan 1.3 Shaders & glTF 2.0**: GLSL 450 shaders in [shaders/](shaders/) (`3` fixed PSOs ≤ 12 cap) probed via [runtime/zc_hd2d_vulkan.h](runtime/zc_hd2d_vulkan.h), plus a zero-malloc `.glb` validator in [runtime/zc_eng_gltf.h](runtime/zc_eng_gltf.h).
- Opens a live interactive SDL2 window automatically via `dlopen` when `libSDL2-2.0.so.0` is available (falls back cleanly to `--verify-equilibrium` on headless hosts):

```bash
./build/city_defense --play                 # Interactive 2.5D window (CachyOS/Desktop)
./build/city_defense --verify-equilibrium   # Deterministic headless balance proof + PPM captures
```

## License

MIT
