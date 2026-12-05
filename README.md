# Mars — AI Memory SystemC Emulation

SystemC / TLM-2.0 model of AI memory (UCIe 4.0 mem commands → QoS arbiter → stacked DRAM controller), with multi-channel traffic (configurable N of 32 channels) and activity-based power (relative + absolute mW via calibratable energy tables).

The simulation scaffold lives under [`systemc/`](systemc/). See [`systemc/README.md`](systemc/README.md) for SystemC install (`SYSTEMC_HOME`), build, smoke (`./build/ai_mem_smoke [--channels=N] [--energy-table=PATH]`), and absolute calib demo (`./build/ai_mem_calib`).
