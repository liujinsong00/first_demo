# AI Memory SystemC / TLM Scaffold

Accellera SystemC + TLM-2.0 model for the Mars AI-memory emulator:

`host/traffic_gen (+ N channel streams) → qos_arbiter → ucie_mem_if → dram_controller → stacked_dram_die`

plus `perf_monitor` and `power_monitor`.

## Locked geometry (HBM4-like)

See `include/config/hbm4_geometry.hpp`:

| Parameter | Value |
|-----------|------:|
| Channels | 32 |
| Pseudo-channels | 64 |
| Banks / PC | 16 |
| Stack height | 16 |
| SID | 4 |
| Channels / die | 8 |
| Capacity | 64 GB |

UCIe v1 opcodes (`include/config/ucie_opcodes.hpp`): `READ`, `WRITE`, `WRITE_WITH_BE`, with `kCustomBase+` reserved for future custom/atomics.

The UCIe mem IF (`include/modules/ucie_mem_if.hpp`) implements credit-based flow control, outstanding-txn tracking, opcode decode, and protocol checks (length, byte-enable, duplicate txn id). Custom opcodes go through an optional handler hook.

The DRAM controller (`include/modules/dram_controller.hpp`) is cycle-approximate for the locked HBM4-like geometry: per-bank state, FR-FCFS-style row-buffer hits, refresh (`tREFI`/`tRFC`), per-channel access counters, and relative energy hooks into `PowerMonitor`. Timing knobs live in `include/config/dram_timing.hpp`. Page policy knob: `open` (keep row) vs `close` (precharge after CAS).

### Multi-channel traffic + QoS

- `MultiChannelTraffic` / `ChannelStream` drive **configurable N** concurrent streams (default 8, max 32), each pinned to a distinct DRAM channel via `ChannelLineAddress`.
- `QosArbiter` muxes N+1 initiators (directed `TrafficGen` + channel streams) with policies: **fifo**, **strict_priority**, **weighted_fair** (`include/config/qos.hpp`).
- Smoke CLI: `./build/ai_mem_smoke --channels=N`

### Power / absolute calibration

`PerfMonitor` reports throughput (GB/s) and latency p50/p99. `PowerMonitor` uses `EnergyTable` (`include/config/energy_table.hpp`):

| Mode | How | Absolute output |
|------|-----|-----------------|
| Relative-only (default) | `e_*` weights only | off |
| Scale | `joules_per_relative_unit > 0` | `energy_J` / `power_mW` from relative × scale |
| Absolute pJ | `pj_*` per event | `Σ(count × pJ) × 1e-12` → J, then mW |

API: `set_absolute_scale`, `load_energy_table(path)`, `apply_placeholder_hbm_ish()`, `power_mw()`, `energy_joules()`.

#### Supplying calibration data

1. Copy `data/energy_placeholder_hbm.table` (or start from `data/energy_scale_example.table`).
2. Replace PLACEHOLDER `pj_*` (picojoules/event) or `joules_per_relative_unit` with vendor / JEDEC-derived numbers.
3. Set `placeholder = 0` when the table is silicon-calibrated.
4. Run:

```bash
./build/ai_mem_smoke --energy-table=/path/to/your.table
./build/ai_mem_calib --energy-table=/path/to/your.table
```

File format: one `key = value` per line; `#` comments. Keys: `e_*`, `pj_*`, `joules_per_relative_unit`, `placeholder`, `mode`.

**Important:** Bundled tables and `PlaceholderHbmIsh()` are **PLACEHOLDER HBM-ish ballparks for bring-up only** — not silicon measurements and not a JEDEC IDD characterization. Absolute mW numbers from them are for ranking / plumbing checks until real data is supplied.

## Layout

```
systemc/
  CMakeLists.txt
  cmake/FindSystemC.cmake
  data/                    # reference + PLACEHOLDER energy tables
  include/config/          # geometry, UCIe, QoS, energy table
  include/modules/         # SC_MODULE headers
  include/tlm/             # lightweight request/response types
  src/                     # module implementations
  sim/smoke_main.cpp       # TC1–TC18 smoke + sweeps + calib
  sim/calib_main.cpp       # focused absolute power demo
```

## Install SystemC (Accellera)

### Linux (apt / from source)

```bash
sudo apt-get update
sudo apt-get install -y build-essential cmake wget

wget https://github.com/accellera-official/systemc/archive/refs/tags/3.0.1.tar.gz
tar xf 3.0.1.tar.gz
cd systemc-3.0.1
mkdir build && cd build
cmake .. -DCMAKE_INSTALL_PREFIX=$HOME/systemc-3.0.1 \
         -DCMAKE_CXX_STANDARD=17 -DCMAKE_CXX_COMPILER=g++
cmake --build . -j"$(nproc)"
cmake --install .
export SYSTEMC_HOME=$HOME/systemc-3.0.1
```

### macOS (Homebrew)

```bash
brew install systemc cmake
export SYSTEMC_HOME="$(brew --prefix systemc)"
```

## Build & run

From this directory (`systemc/`):

```bash
export SYSTEMC_HOME=/path/to/systemc
cmake -S . -B build -DSYSTEMC_HOME="$SYSTEMC_HOME" -DCMAKE_CXX_COMPILER=g++
cmake --build build -j"$(nproc)"
export LD_LIBRARY_PATH="$SYSTEMC_HOME/lib:${LD_LIBRARY_PATH:-}"

./build/ai_mem_smoke
./build/ai_mem_smoke --channels=16
./build/ai_mem_smoke --energy-table=data/energy_placeholder_hbm.table

./build/ai_mem_calib
./build/ai_mem_calib --energy-table=data/energy_scale_example.table
```

Expected: smoke prints TC1–TC18 then `[smoke] PASS`; calib prints absolute `energy_J` / `power_mW` then `[calib] PASS`.

## Notes

- Controllers/dies are cycle-approximate functional models, not JEDEC-accurate RTL.
- Absolute power without a real calibration table is intentionally labeled PLACEHOLDER.
