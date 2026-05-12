# l4s-for-ns3

DualPI2 AQM (RFC 9332) implementation and L4S support for the ns-3 simulator,
along with a mixed-traffic evaluation scenario (TCP Prague/DCTCP + TCP Cubic).

## Repository structure

```
l4s-for-ns3/
├── patches/
│   └── dualpi2.patch              # DualPI2 qdisc + TcpSocketBase tweaks for L4S
├── experiments/
│   ├── dctcp-cubic-test.cc        # Mixed L4S + classic simulation scenario
│   ├── run_exps.sh                # Batch runner (bandwidth × RTT × seed)
│   └── aggregate.py               # Aggregates per-run .dat files into CSVs
└── README.md
```

The previous version of this repository (TCP Prague, accurate ECN, plotting
notebooks) is preserved in the
[`dev`](https://github.com/GPRT/l4s-for-ns3/tree/dev) branch.

## Requirements

- ns-3.47
- CMake 3.10+
- C++17 compiler (GCC 9+, Clang 10+)

## Installation

### 1. Clone ns-3.47

```bash
git clone https://gitlab.com/nsnam/ns-3-dev.git ns-3.47
cd ns-3.47
git checkout ns-3.47
```

### 2. Apply the patch

```bash
git apply /path/to/l4s-for-ns3/patches/dualpi2.patch
```

The patch adds:
- `src/traffic-control/model/dualpi2-queue-disc.{cc,h}` — DualPI2 qdisc
- `src/traffic-control/test/dualpi2-queue-disc-test-suite.cc` — test suite
- `src/traffic-control/doc/dualpi2.rst` — documentation
- Edits in `src/internet/model/tcp-socket-base.cc` to notify congestion-state
  transitions (`CA_CWR`, `CA_OPEN`) to the congestion control module
- Wiring in `src/traffic-control/CMakeLists.txt`

### 3. Copy the simulation scenario

```bash
cp /path/to/l4s-for-ns3/experiments/dctcp-cubic-test.cc scratch/
```

### 4. Build

```bash
./ns3 configure --enable-examples --enable-tests
./ns3 build
```

## Running experiments

```bash
cp /path/to/l4s-for-ns3/experiments/run_exps.sh .
chmod +x run_exps.sh
./run_exps.sh                           # with DelAck (default)
./run_exps.sh --disableDelAck=true      # without DelAck
```

The runner sweeps every combination of bandwidth × RTT × seed, alternating
scenarios per pass (so coverage grows uniformly if interrupted). A `.done`
marker is created on success; re-running the script resumes from where it
stopped.

### Scenarios

- Bottleneck rates: **4, 12, 40, 120, 200 Mbps**
- Base RTTs: **5, 10, 20, 50, 100 ms**
- Seeds (RngRun): **1..30**

Total: 750 runs (~14 GB with pcap disabled — the default in `run_exps.sh`).

### Output

Each run writes `results-dualpi2/<link>Mbps/<rtt>ms/run<N>/` with:

| File | Description |
| --- | --- |
| `l4s-cwnd.dat`, `cubic-cwnd.dat` | Congestion window over time |
| `l4s-rtt.dat`, `cubic-rtt.dat` | RTT samples |
| `classic-sojourn.dat`, `l4s-sojourn.dat` | Per-queue sojourn time |
| `queue-depth.dat` | Bottleneck queue depth |
| `throughput.dat` | Per-flow throughput (L4S, Cubic) |
| `marks.dat` | ECN marking events (classic / L4S) |
| `drops.dat`, `*-retx.dat` | Drops and retransmissions |
| `prob-classic.dat`, `prob-l4s.dat` | DualPI2 marking probabilities |
| `l4s-alpha.dat` | DCTCP/Prague alpha estimate |
| `ns3.log` | stdout/stderr of the ns-3 run |

### Aggregating results

After the runs finish, consolidate the per-run `.dat` files into CSVs
(one row per `link, rtt, run, time, value`, with 1-second binning):

```bash
python3 /path/to/l4s-for-ns3/experiments/aggregate.py \
    --results results-dualpi2 \
    --out ./agg \
    --runs 30 \
    --warm 5
```

This produces one CSV per metric in `./agg/` (e.g. `cwnd_l4s.csv`,
`throughput_cubic.csv`, `qdelay.csv`, `marks_l4s.csv`, ...).

## Topology

```
   1Gbps, 0ms                              1Gbps, 0ms
n0 (L4S)  ---|                          |--- n4 (L4S sink)
             |   bottleneck (rate,RTT)  |
            n2 ---------------------- n3 (DualPI2 AQM)
             |                          |
n1 (Cubic) --|                          |--- n5 (Cubic sink)
   1Gbps, 0ms                              1Gbps, 0ms
```

The bottleneck (n2→n3) uses DualPI2 with separate L4S and classic queues
and coupled marking probability between them.
