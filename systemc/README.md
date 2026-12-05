# AI Memory SystemC / TLM Scaffold

Accellera SystemC + TLM-2.0 skeleton for the Mars AI-memory emulator:

`host/traffic_gen → ucie_mem_if → dram_controller → stacked_dram_die`

plus `perf_monitor` and `power_monitor` stubs.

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

The DRAM controller (`include/modules/dram_controller.hpp`) is cycle-approximate for the locked HBM4-like geometry: per-bank state, FR-FCFS-style row-buffer hits, refresh (`tREFI`/`tRFC`), and relative energy hooks into `PowerMonitor`. Timing knobs live in `include/config/dram_timing.hpp`. Page policy knob: `open` (keep row) vs `close` (precharge after CAS).

`PerfMonitor` reports throughput (GB/s) and latency p50/p99. `PowerMonitor` reports relative energy/power from ACT/PRE/RD/WR/REF (+ idle) event rates.

## Layout

```
systemc/
  CMakeLists.txt
  cmake/FindSystemC.cmake
  include/config/          # geometry + UCIe opcodes
  include/modules/         # SC_MODULE headers
  include/tlm/             # lightweight request/response types
  src/                     # module implementations
  sim/smoke_main.cpp       # dummy-traffic smoke sim
```

## Install SystemC (Accellera)

### Linux (apt / from source)

Ubuntu/Debian do not always ship a packaged Accellera SystemC. Recommended:

```bash
# deps
sudo apt-get update
sudo apt-get install -y build-essential cmake wget

# SystemC 3.0.1 (or newer Accellera release)
wget https://github.com/accellera-official/systemc/archive/refs/tags/3.0.1.tar.gz
tar xf 3.0.1.tar.gz
cd systemc-3.0.1
mkdir build && cd build
cmake .. -DCMAKE_INSTALL_PREFIX=$HOME/systemc-3.0.1 \
         -DCMAKE_CXX_STANDARD=17
cmake --build . -j"$(nproc)"
cmake --install .
export SYSTEMC_HOME=$HOME/systemc-3.0.1
```

If your distro provides a `libsystemc-dev` package, install that instead and set `SYSTEMC_HOME` to the prefix that contains `include/systemc` and `lib/libsystemc.so` (often `/usr`).

### macOS (Homebrew)

```bash
brew install systemc cmake
# Homebrew prefix varies by arch:
export SYSTEMC_HOME="$(brew --prefix systemc)"
```

## Build & run smoke sim

From this directory (`systemc/`):

```bash
export SYSTEMC_HOME=/path/to/systemc   # required unless findable under /usr
cmake -S . -B build -DSYSTEMC_HOME="$SYSTEMC_HOME" -DCMAKE_CXX_COMPILER=g++
cmake --build build -j"$(nproc)"
export LD_LIBRARY_PATH="$SYSTEMC_HOME/lib:${LD_LIBRARY_PATH:-}"
./build/ai_mem_smoke
```

Expected: geometry banner, a few `[traffic_gen]` / `[ucie_mem_if]` / `[dram_ctrl]` / `[dram_die]` lines, then `[smoke] PASS`.

## Notes

- Power model is **relative activity** only (`PowerMonitor`); absolute mW deferred.
- Perf collectors are stubs; wire into the TLM path in a later phase.
- Controllers/dies are functional placeholders (fixed delays), not timing-accurate yet.
