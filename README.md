# Mars — AI Memory SystemC Emulation

SystemC / TLM-2.0 model of AI memory (UCIe 4.0 mem commands → QoS arbiter → stacked DRAM controller), with multi-channel traffic (configurable N of 32 channels) and relative power tables (absolute mW hooks ready).

The simulation scaffold lives under [`systemc/`](systemc/). See [`systemc/README.md`](systemc/README.md) for SystemC install (`SYSTEMC_HOME`), build, and smoke-sim instructions (`./build/ai_mem_smoke [--channels=N]`).
