# l4s-for-ns3

This repository implements the L4S architecture (RFCs 9330-9332) for the
ns-3 simulator. Currently, this `main` branch has the complete
implementation of the DualPI2 AQM along with a mixed-traffic evaluation
scenario (DCTCP + TCP Cubic).

Our previous preprint from [arXiv](https://arxiv.org/abs/2603.20166)
provides our TCP Prague implementation for ns-3 along with a
brief/simple experimentation. The code for that paper is on our `dev`
branch. However, that code is currently outdated since we are updating
Prague’s codebase to fix some bugs that were reported in the paper
(e.g., the congestion window mismatch on low BDP links). But the code is
there for an early release.

This branch is intended for the “official” codes, the ones we have
extensively experimented with and consider appropriate for deployment.
We wrote a paper that is currently under submission (we will post here
if accepted), but the results from that paper are in the
[results](#results) section (along with the codes used to plot them).
Once we finish TCP Prague we will merge it here as well.

Currently, there is already an application called
[stratum](https://apps.nsnam.org/app/stratum/) that uses our DualPI2
code. The authors have also performed some interesting
[evaluations](https://github.com/digitalities/stratum-ns3/blob/main/handbook/II-06-l4s-client.md)
on their scenarios. We thank the authors for their experiments
contributions.

## Repository structure

    l4s-for-ns3/
    ├── patches/
    │   └── dualpi2.patch              # DualPI2 qdisc + TcpSocketBase tweaks for L4S
    ├── experiments/
    │   ├── dctcp-cubic-test.cc        # Mixed L4S + classic simulation scenario
    │   ├── run_exps.sh                # Batch runner (bandwidth × RTT × seed)
    │   ├── l4s-for-ns3.md             # Code used to plot graphs for our paper
    │   └── aggregate.py               # Aggregates per-run .dat files into CSVs
    └── README.md

## Requirements

-   ns-3.47
-   CMake 3.10+
-   C++17 compiler (GCC 9+, Clang 10+)

## Installation

### 1. Clone ns-3.47

``` bash
git clone https://gitlab.com/nsnam/ns-3-dev.git ns-3.47
cd ns-3.47
git checkout ns-3.47
```

### 2. Apply the patch

``` bash
git apply /path/to/l4s-for-ns3/patches/dualpi2.patch
```

The patch adds: - `src/traffic-control/model/dualpi2-queue-disc.{cc,h}`
— DualPI2 qdisc -
`src/traffic-control/test/dualpi2-queue-disc-test-suite.cc` — test
suite - `src/traffic-control/doc/dualpi2.rst` — documentation - Edits in
`src/internet/model/tcp-socket-base.cc` to notify congestion-state
transitions (`CA_CWR`, `CA_OPEN`) to the congestion control module -
Wiring in `src/traffic-control/CMakeLists.txt`

### 3. Copy the simulation scenario

``` bash
cp /path/to/l4s-for-ns3/experiments/dctcp-cubic-test.cc scratch/
```

### 4. Build

``` bash
./ns3 configure --enable-examples --enable-tests
./ns3 build
```

## Running experiments

``` bash
cp /path/to/l4s-for-ns3/experiments/run_exps.sh .
chmod +x run_exps.sh
./run_exps.sh                           # with DelAck (default)
./run_exps.sh --disableDelAck=true      # without DelAck
```

The runner sweeps every combination of bandwidth × RTT × seed,
alternating scenarios per pass (so coverage grows uniformly if
interrupted). A `.done` marker is created on success; re-running the
script resumes from where it stopped.

### Scenarios

-   Bottleneck rates: **4, 12, 40, 120, 200 Mbps**
-   Base RTTs: **5, 10, 20, 50, 100 ms**
-   Seeds (RngRun): **1..30**

Total: 750 runs (~14 GB with pcap disabled — the default in
`run_exps.sh`).

### Output

Each run writes `results-dualpi2/<link>Mbps/<rtt>ms/run<N>/` with:

| File                                     | Description                        |
|------------------------------------------|------------------------------------|
| `l4s-cwnd.dat`, `cubic-cwnd.dat`         | Congestion window over time        |
| `l4s-rtt.dat`, `cubic-rtt.dat`           | RTT samples                        |
| `classic-sojourn.dat`, `l4s-sojourn.dat` | Per-queue sojourn time             |
| `queue-depth.dat`                        | Bottleneck queue depth             |
| `throughput.dat`                         | Per-flow throughput (L4S, Cubic)   |
| `marks.dat`                              | ECN marking events (classic / L4S) |
| `drops.dat`, `*-retx.dat`                | Drops and retransmissions          |
| `prob-classic.dat`, `prob-l4s.dat`       | DualPI2 marking probabilities      |
| `l4s-alpha.dat`                          | DCTCP/Prague alpha estimate        |
| `ns3.log`                                | stdout/stderr of the ns-3 run      |

### Aggregating results

After the runs finish, consolidate the per-run `.dat` files into CSVs
(one row per `link, rtt, run, time, value`, with 1-second binning):

``` bash
python3 /path/to/l4s-for-ns3/experiments/aggregate.py \
    --results results-dualpi2 \
    --out ./agg \
    --runs 30 \
    --warm 5
```

This produces one CSV per metric in `./agg/` (e.g. `cwnd_l4s.csv`,
`throughput_cubic.csv`, `qdelay.csv`, `marks_l4s.csv`, …).

## Topology

       1Gbps, 0ms                              1Gbps, 0ms
    n0 (L4S)  ---|                          |--- n4 (L4S sink)
                 |   bottleneck (rate,RTT)  |
                n2 ---------------------- n3 (DualPI2 AQM)
                 |                          |
    n1 (Cubic) --|                          |--- n5 (Cubic sink)
       1Gbps, 0ms                              1Gbps, 0ms

The bottleneck (n2→n3) uses DualPI2 with separate L4S and classic queues
and coupled marking probability between them.

# Results

In this section, we provide a Rmarkdown file converted to markdown that
contains the code we used to plot the graphs we used in our paper to
evaluate our DualPI2 code. The final results are in the all graphs
[section](#combination-of-all-graphs)

## Import

``` r
library(tidyverse, warn.conflicts = FALSE)
library(ggthemes)
library(scales)
library(ggrepel)
library(corrplot)
library(RColorBrewer)
library(patchwork)
library(dplyr, warn.conflicts = FALSE)
library(gmodels)
library(Hmisc)
library(readr)
```

## Datasets

The `tb` prefixes before dataframes or variable names stands for
`testbed` and `ns` stands for ns-3.

First, let’s import the datasets.

``` r
base_path <- "/media/eduardo/dados/datasets/testbed_baseline/normal/"
tb_exp_path <- paste0(base_path, "dctcp-baseline/df/")
ns_exp_path <- paste0(base_path, "ns-3-eduarda/softcom/agg-nodelack/")

tb_tcpdf <- read.csv(paste0(tb_exp_path, "tcp-baseline-dctcp.csv"))
tb_aqmdf <- read.csv(paste0(tb_exp_path, "aqm-baseline-dctcp.csv"))

ns_truput_dctcp <- read.csv(paste0(ns_exp_path, "throughput_l4s.csv"))
ns_truput_cubic <- read.csv(paste0(ns_exp_path, "throughput_cubic.csv"))
ns_cwnd_dctcp <- read.csv(paste0(ns_exp_path, "cwnd_l4s.csv"))
ns_cwnd_cubic <- read.csv(paste0(ns_exp_path, "cwnd_cubic.csv"))
ns_qdelay_dctcp <- read.csv(paste0(ns_exp_path, "sojourn_l4s.csv"))
ns_qdelay_cubic <- read.csv(paste0(ns_exp_path, "sojourn_classic.csv"))
ns_retry_dctcp <- read.csv(paste0(ns_exp_path, "retx_l4s.csv"))
ns_retry_cubic <- read.csv(paste0(ns_exp_path, "retx_cubic.csv"))
```

### Data organization

Organize the columns and value names to improve plotting.

#### Testbed datasets

``` r
tb_tcpdf <- tb_tcpdf |>
  mutate(Protocol = recode(Protocol,
                           "dctcp.txt" = "DCTCP", "cubic.txt" = "Cubic",
                           "cubic.noecn.txt" = "Cubic")) |>
  mutate(scenario = recode(scenario, "dctcp-cubic-none-none" = "DCTCP Baseline")) |>
  mutate(Server = recode(Server,
                         "srv1" = "Server 1", "srv2" = "Server 2",
                         "srv3" = "Server 3", "srv4" = "Server 4")) |>
  mutate(bw.limit = recode(bw.limit,
                           "200Mbit" = "200 Mbit/s", "100Mbit" = "100 Mbit/s",
                           "12Mbit" = "12 Mbit/s", "40Mbit" = "40 Mbit/s",
                           "4Mbit" = "4 Mbit/s", "120Mbit" = "120 Mbit/s")) |>
  mutate(rtt.limit = recode(rtt.limit,
                            "10ms" = "10", "20ms" = "20", "50ms" = "50",
                            "100ms" = "100", "5ms" = "5")) |>
  mutate(AQM = recode(AQM,
                      "PIE" = "PIE", "FQCoDel" = "FQ-Codel", "DualPI2" = "DualPI2"))

tb_tcpdf$rtt.limit_f <- factor(tb_tcpdf$rtt.limit,
                               level = c("5", "10", "20", "50", "100"))
tb_tcpdf$bw.limit_f <- factor(tb_tcpdf$bw.limit,
                              level = c("4 Mbit/s", "12 Mbit/s", "40 Mbit/s",
                                        "120 Mbit/s", "200 Mbit/s"))

tb_aqmdf <- tb_aqmdf |>
  mutate(Delay.type = recode(Delay.type,
                             "classic" = "Classic",
                             "l4s" = "L4S")) |>
  mutate(scenario = recode(scenario,
                           'dctcp-cubic-none-none' = "DCTCP Baseline")) |>
  mutate(bw.limit = recode(bw.limit,
                           "200Mbit" = "200 Mbit/s", "12Mbit" = "12 Mbit/s",
                           "40Mbit" = "40 Mbit/s", "4Mbit" = "4 Mbit/s",
                           "120Mbit" = "120 Mbit/s")) |>
  mutate(rtt.limit = recode(rtt.limit,
                            "10ms" = "10", "20ms" = "20", "50ms" = "50",
                            "100ms" = "100", "5ms" = "5")) |>
  mutate(AQM = recode(AQM,
                      "PIE" = "PIE", "FQCoDel" = "FQ-Codel", "DualPI2" = "DualPI2"))
tb_aqmdf$rtt.limit_f = factor(tb_aqmdf$rtt.limit,
                              level = c("5", "10", "20", "50", "100"))
tb_aqmdf$bw.limit_f = factor(tb_aqmdf$bw.limit,
                             level=c("4 Mbit/s", "12 Mbit/s", "40 Mbit/s",
                                     "120 Mbit/s", "200 Mbit/s"))
```

#### ns-3 datasets

``` r
ns_truput_dctcp <- ns_truput_dctcp |>
  mutate(link = recode(link,
                       "200" = "200 Mbit/s", "12" = "12 Mbit/s", "40" = "40 Mbit/s",
                       "4" = "4 Mbit/s", "120" = "120 Mbit/s"))

ns_truput_cubic <- ns_truput_cubic |>
  mutate(link = recode(link,
                       "200" = "200 Mbit/s", "12" = "12 Mbit/s", "40" = "40 Mbit/s",
                       "4" = "4 Mbit/s", "120" = "120 Mbit/s"))

ns_cwnd_dctcp <- ns_cwnd_dctcp |>
  mutate(link = recode(link,
                       "200" = "200 Mbit/s", "12" = "12 Mbit/s", "40" = "40 Mbit/s",
                       "4" = "4 Mbit/s", "120" = "120 Mbit/s"))

ns_cwnd_cubic <- ns_cwnd_cubic |>
  mutate(link = recode(link,
                       "200" = "200 Mbit/s", "12" = "12 Mbit/s", "40" = "40 Mbit/s",
                       "4" = "4 Mbit/s", "120" = "120 Mbit/s"))

ns_qdelay_dctcp <- ns_qdelay_dctcp |>
  mutate(link = recode(link,
                       "200" = "200 Mbit/s", "12" = "12 Mbit/s", "40" = "40 Mbit/s",
                       "4" = "4 Mbit/s", "120" = "120 Mbit/s"))

ns_qdelay_cubic <- ns_qdelay_cubic |>
  mutate(link = recode(link,
                       "200" = "200 Mbit/s", "12" = "12 Mbit/s", "40" = "40 Mbit/s",
                       "4" = "4 Mbit/s", "120" = "120 Mbit/s"))

ns_retry_dctcp <- ns_retry_dctcp |>
  mutate(link = recode(link,
                       "200" = "200 Mbit/s", "12" = "12 Mbit/s", "40" = "40 Mbit/s",
                       "4" = "4 Mbit/s", "120" = "120 Mbit/s"))

ns_retry_cubic <- ns_retry_cubic |>
  mutate(link = recode(link,
                       "200" = "200 Mbit/s", "12" = "12 Mbit/s", "40" = "40 Mbit/s",
                       "4" = "4 Mbit/s", "120" = "120 Mbit/s"))

ns_truput_dctcp$rtt_f <- factor(ns_truput_dctcp$rtt,
                                level=c(5, 10, 20, 50, 100))
ns_truput_dctcp$link_f <- factor(ns_truput_dctcp$link,
                                  level = c("4 Mbit/s", "12 Mbit/s", "40 Mbit/s",
                                            "120 Mbit/s", "200 Mbit/s"))

ns_truput_cubic$rtt_f <- factor(ns_truput_cubic$rtt,
                                level=c(5, 10, 20, 50, 100))
ns_truput_cubic$link_f <- factor(ns_truput_cubic$link,
                                 level = c("4 Mbit/s", "12 Mbit/s", "40 Mbit/s",
                                           "120 Mbit/s", "200 Mbit/s"))

ns_qdelay_dctcp$rtt_f <- factor(ns_qdelay_dctcp$rtt,
                                level=c(5, 10, 20, 50, 100))
ns_qdelay_dctcp$link_f <- factor(ns_qdelay_dctcp$link,
                                 level = c("4 Mbit/s", "12 Mbit/s", "40 Mbit/s",
                                           "120 Mbit/s", "200 Mbit/s"))

ns_qdelay_cubic$rtt_f <- factor(ns_qdelay_cubic$rtt,
                                level=c(5, 10, 20, 50, 100))
ns_qdelay_cubic$link_f <- factor(ns_qdelay_cubic$link,
                                 level = c("4 Mbit/s", "12 Mbit/s", "40 Mbit/s",
                                           "120 Mbit/s", "200 Mbit/s"))

ns_cwnd_dctcp$rtt_f = factor(ns_cwnd_dctcp$rtt,
                             level=c(5, 10, 20, 50, 100))
ns_cwnd_dctcp$link_f = factor(ns_cwnd_dctcp$link,
                              level=c("4 Mbit/s", "12 Mbit/s", "40 Mbit/s",
                                      "120 Mbit/s", "200 Mbit/s"))

ns_cwnd_cubic$rtt_f = factor(ns_cwnd_cubic$rtt,
                             level=c(5, 10, 20, 50, 100))
ns_cwnd_cubic$link_f = factor(ns_cwnd_cubic$link,
                              level=c("4 Mbit/s", "12 Mbit/s", "40 Mbit/s",
                                      "120 Mbit/s", "200 Mbit/s"))

ns_retry_dctcp$rtt_f = factor(ns_retry_dctcp$rtt,
                             level=c(5, 10, 20, 50, 100))
ns_retry_dctcp$link_f = factor(ns_retry_dctcp$link,
                              level=c("4 Mbit/s", "12 Mbit/s", "40 Mbit/s",
                                      "120 Mbit/s", "200 Mbit/s"))

ns_retry_cubic$rtt_f = factor(ns_retry_cubic$rtt,
                             level=c(5, 10, 20, 50, 100))
ns_retry_cubic$link_f = factor(ns_retry_cubic$link,
                              level=c("4 Mbit/s", "12 Mbit/s", "40 Mbit/s",
                                      "120 Mbit/s", "200 Mbit/s"))
```

## Statistical summarize

Here, we calculate the statistical variables for all scenarios. For now,
we use standard deviation, mean and confidence intervals.

### ns-3 data summarize

``` r
ns_truput_dctcp_mean <- ns_truput_dctcp |>
  group_by(link_f, rtt_f) |>
  dplyr::summarize(mean = mean(value),
                   sd = sd(value),
                   ciLow = ci(value)[2],
                   ciUpp = ci(value)[3],
                   .groups = "drop") |>
  collect()
```

    ## Warning: There were 50 warnings in `dplyr::summarize()`.
    ## The first warning was:
    ## ℹ In argument: `ciLow = ci(value)[2]`.
    ## ℹ In group 1: `link_f = 4 Mbit/s` `rtt_f = 5`.
    ## Caused by warning in `ci.numeric()`:
    ## ! No class or unkown class.  Using default calcuation.
    ## ℹ Run `dplyr::last_dplyr_warnings()` to see the 49 remaining warnings.

``` r
ns_truput_cubic_mean <- ns_truput_cubic |>
  group_by(link_f, rtt_f) |>
  dplyr::summarize(mean = mean(value),
                   sd = sd(value),
                   ciLow = ci(value)[2],
                   ciUpp = ci(value)[3],
                   .groups = "drop") |>
  collect()
```

    ## Warning: There were 50 warnings in `dplyr::summarize()`.
    ## The first warning was:
    ## ℹ In argument: `ciLow = ci(value)[2]`.
    ## ℹ In group 1: `link_f = 4 Mbit/s` `rtt_f = 5`.
    ## Caused by warning in `ci.numeric()`:
    ## ! No class or unkown class.  Using default calcuation.
    ## ℹ Run `dplyr::last_dplyr_warnings()` to see the 49 remaining warnings.

``` r
ns_cwnd_dctcp_mean = ns_cwnd_dctcp |>
  group_by(link_f, rtt_f) |>
  dplyr::summarize(mean = mean(value),
                   sd   = sd(value),
                   .groups = 'drop') |>
  collect()

ns_cwnd_cubic_mean = ns_cwnd_cubic |>
  group_by(link_f, rtt_f) |>
  dplyr::summarize(mean = mean(value),
                   sd   = sd(value),
                   .groups = 'drop') |>
  collect()

ns_qdelay_dctcp_mean = ns_qdelay_dctcp |>
  group_by(link_f, rtt_f) |>
  dplyr::summarize(mean = mean(value),
                   sd   = sd(value),
                   .groups = 'drop') |>
  collect()

ns_qdelay_cubic_mean = ns_qdelay_cubic |>
  group_by(link_f, rtt_f) |>
  dplyr::summarize(mean = mean(value),
                   sd   = sd(value),
                   .groups = 'drop') |>
  collect()

ns_retry_dctcp_mean = ns_retry_dctcp |>
  group_by(link_f, rtt_f) |>
  dplyr::summarize(mean = mean(value),
                   sd   = sd(value),
                   .groups = 'drop') |>
  collect()

ns_retry_cubic_mean = ns_retry_cubic |>
  group_by(link_f, rtt_f) |>
  dplyr::summarize(mean = mean(value),
                   sd   = sd(value),
                   .groups = 'drop') |>
  collect()
```

### Testbed data summarize

``` r
tb_truput_mean <- tb_tcpdf |>
  group_by(Protocol, bw.limit_f, rtt.limit_f) |>
  dplyr::summarize(mean = mean(truput), sd = sd(truput), .groups = "drop") |>
  collect()

tb_cwnd_mean <- tb_tcpdf |>
  group_by(Protocol, bw.limit_f, rtt.limit_f) |>
  dplyr::summarize(mean = mean(cwnd), sd = sd(cwnd), .groups = "drop") |>
  collect()

tb_retry_mean <- tb_tcpdf |>
  group_by(Protocol, bw.limit_f, rtt.limit_f) |>
  dplyr::summarize(mean = mean(retry), sd = sd(retry), .groups = "drop") |>
  collect()

tb_qdelay_mean <- tb_aqmdf |>
  group_by(Delay.type, bw.limit_f, rtt.limit_f) |>
  dplyr::summarize(mean = mean(Delay), sd = sd(Delay), .groups = "drop") |>
  collect()
```

## Plots

### Throughput

``` r
ns_gtruput <- ggplot() +
  geom_point(data = ns_truput_cubic_mean,
             aes(x = factor(rtt_f), y = mean),
             color = "#FCA636") +
  geom_errorbar(data = ns_truput_cubic_mean,
                aes(x = factor(rtt_f),
                    ymin = mean - sd,
                    ymax = mean + sd),
                width = 0.7,
                position = position_dodge(0.5),
                color = "#FCA636") +
  geom_errorbar(data = ns_truput_dctcp_mean,
                aes(x = factor(rtt_f), ymin = mean - sd, ymax = mean + sd),
                width = 0.7,
                position = position_dodge(0.5),
                color = "#6a00a8") +
  geom_point(data = ns_truput_dctcp_mean,
             aes(x = factor(rtt_f), y = mean),
             color = "#6a00a8") +
  coord_cartesian(ylim = c(0, 175)) +
  facet_grid(. ~ link_f) +
  ggtitle("Our ns-3 implementation", "Link bandwidth") +
  xlab(NULL) +
  ylab("Throughput (Mbit/s)") +
  theme(axis.text.x = element_blank())

tb_gtruput <- ggplot(tb_truput_mean) +
  geom_errorbar(aes(x = factor(rtt.limit_f),
                    ymin = mean - sd,
                    ymax = mean + sd,
                    color = Protocol), width = 0.7) +
  geom_point(aes(x = factor(rtt.limit_f), y = mean, color = Protocol)) +
  facet_grid(. ~ bw.limit_f) +
  coord_cartesian(ylim = c(0, 175)) +
  scale_color_viridis_d(option = "plasma", begin = 0.2, end = 0.8, direction = -1) +
  xlab(NULL) +
  ylab(NULL) +
  ggtitle("Linux testbed") +
  labs(colour = "Protocol", fill = "Protocol") +
  theme(
    axis.text.x = element_blank()
  )

gtruput <- ((ns_gtruput | tb_gtruput)) + plot_layout(guides = 'collect') &
  theme_minimal() +
  theme(
    plot.title   = element_text(size = 14, family = "Carlito",
                                margin = margin(0,0,4,0,"pt")),
    strip.text.x = element_text(size = 10, family = "Carlito", hjust=0),
    strip.background = element_rect(fill = "#f7f7f7", color = "#d9d9d9"),
    strip.text.y = element_text(size = 10, family = "Carlito", hjust=0),
    axis.title.y = element_text(size = 10,
                                family = "Carlito",
                                hjust = 1,
                                margin = margin(0,5,0,0,"pt")),
    axis.title.x = element_text(size = 10, family = "Carlito", hjust=0),
    axis.text.x = element_text(),
    axis.ticks = element_blank(),
    legend.title = element_text(size = 8, family = "Carlito"),
    legend.background = element_rect(fill = "#f7f7f7", color = "#d9d9d9"),
    legend.justification = c(0,1),
    legend.position = "bottom",
    legend.text = element_text(size = 8, family = "Carlito"),
    panel.border = element_rect(color = "#d9d9d9", fill = NA)
  )

ggsave(
  "truput.pdf",
  plot = gtruput,
  height = 3,
  width = 10,
  device = cairo_pdf,
  dpi = 160,
  )
```

### Congestion window

``` r
ns_gcwnd <- ggplot() +
  geom_point(data = ns_cwnd_cubic_mean,
             aes(x = factor(rtt_f), y = mean),
             color = "#FCA636") +
  geom_errorbar(data = ns_cwnd_cubic_mean,
                aes(x = factor(rtt_f),
                    ymin = mean - sd,
                    ymax = mean + sd),
                width = 0.7,
                position = position_dodge(0.5),
                color = "#FCA636") +
  geom_errorbar(data = ns_cwnd_dctcp_mean,
                aes(x = factor(rtt_f), ymin = mean - sd, ymax = mean + sd),
                width = 0.7,
                position = position_dodge(0.5),
                color = "#6a00a8") +
  geom_point(data = ns_cwnd_dctcp_mean,
             aes(x = factor(rtt_f), y = mean),
             color = "#6a00a8") +
  coord_cartesian(ylim = c(0, 1300)) +
  facet_grid(. ~ link_f) +
  #ggtitle("Our ns-3 implementation", "Link bandwidth") +
  xlab(NULL) +
  ylab("Congestion window (MSS)") +
  theme(axis.text.x = element_blank())

tb_gcwnd <- ggplot(tb_cwnd_mean) +
  geom_errorbar(aes(x = factor(rtt.limit_f),
                    ymin = (mean - sd) * 1024 / 1448,
                    ymax = (mean + sd) * 1024 / 1448,
                    color = Protocol), width = 0.7) +
  geom_point(aes(x = factor(rtt.limit_f), y = (mean  * 1024 / 1448), color = Protocol)) +
  facet_grid(. ~ bw.limit_f) +
  coord_cartesian(ylim = c(0, 1300)) +
  scale_color_viridis_d(option = "plasma", begin = 0.2, end = 0.8, direction = -1) +
  xlab(NULL) +
  ylab(NULL) +
  #ggtitle("Linux testbed") +
  labs(colour = "Protocol", fill = "Protocol") +
  theme(
    axis.text.x = element_blank()
  )

gcwnd <- ((ns_gcwnd | tb_gcwnd)) + plot_layout(guides = 'collect') &
  theme_minimal() +
  theme(
    plot.title   = element_text(size = 14, family = "Carlito",
                                margin = margin(0,0,4,0,"pt")),
    strip.text.x = element_text(size = 10, family = "Carlito", hjust=0),
    strip.background = element_rect(fill = "#f7f7f7", color = "#d9d9d9"),
    strip.text.y = element_text(size = 10, family = "Carlito", hjust=0),
    axis.title.y = element_text(size = 10,
                                family = "Carlito",
                                hjust = 1,
                                margin = margin(0,5,0,0,"pt")),
    axis.title.x = element_text(size = 10, family = "Carlito", hjust=0),
    axis.text.x = element_text(),
    axis.ticks = element_blank(),
    legend.title = element_text(size = 8, family = "Carlito"),
    legend.background = element_rect(fill = "#f7f7f7", color = "#d9d9d9"),
    legend.justification = c(0,1),
    legend.position = "bottom",
    legend.text = element_text(size = 8, family = "Carlito"),
    panel.border = element_rect(color = "#d9d9d9", fill = NA)
  )

ggsave(
  "cwnd.pdf",
  plot = gcwnd,
  height = 3,
  width = 10,
  device = cairo_pdf,
  dpi = 160,
  )
```

### Retransmissions

``` r
ns_gretry <- ggplot() +
  geom_errorbar(data = ns_retry_dctcp_mean,
                aes(x = factor(rtt_f), ymin = mean - sd, ymax = mean + sd),
                width = 0.7,
                position = position_dodge(0.5),
                color = "#6a00a8") +
  geom_point(data = ns_retry_dctcp_mean,
             aes(x = factor(rtt_f), y = mean),
             color = "#6a00a8") +
  coord_cartesian(ylim = c(0, 1)) +
  facet_grid(. ~ link_f) +
  ## ggtitle("Our ns-3 implementation", "Link bandwidth") +
  xlab(NULL) +
  ylab("TCP retrans. (pkts/s)") +
  theme(axis.text.x = element_blank())

tb_gretry <- ggplot(tb_retry_mean |>
                      filter(Protocol == "DCTCP")) +
  geom_errorbar(aes(x = factor(rtt.limit_f),
                    ymin = mean - sd,
                    ymax = mean + sd,
                    color = Protocol), width = 0.7) +
  geom_point(aes(x = factor(rtt.limit_f), y = mean, color = Protocol)) +
  facet_grid(. ~ bw.limit_f) +
  coord_cartesian(ylim = c(0, 1)) +
  scale_color_viridis_d(option = "plasma", begin = 0.2, end = 0.8, direction = 1) +
  xlab(NULL) +
  ylab(NULL) +
  # ggtitle("Linux testbed") +
  # labs(colour = "Protocol", fill = "Protocol") + +
  guides(fill = "none", colour = "none") +
  theme(
    axis.text.x = element_blank()
  )

gretry <- ((ns_gretry | tb_gretry)) + plot_layout(guides = 'collect') &
  theme_minimal() +
  theme(
    plot.title   = element_text(size = 14, family = "Carlito",
                                margin = margin(0,0,4,0,"pt")),
    strip.text.x = element_text(size = 10, family = "Carlito", hjust=0),
    strip.background = element_rect(fill = "#f7f7f7", color = "#d9d9d9"),
    strip.text.y = element_text(size = 10, family = "Carlito", hjust=0),
    axis.title.y = element_text(size = 10,
                                family = "Carlito",
                                hjust = 1,
                                margin = margin(0,5,0,0,"pt")),
    axis.title.x = element_text(size = 10, family = "Carlito", hjust=0),
    axis.text.x = element_text(),
    axis.ticks = element_blank(),
    legend.title = element_text(size = 8, family = "Carlito"),
    legend.background = element_rect(fill = "#f7f7f7", color = "#d9d9d9"),
    legend.justification = c(0,1),
    legend.position = "bottom",
    legend.text = element_text(size = 8, family = "Carlito"),
    panel.border = element_rect(color = "#d9d9d9", fill = NA)
  )

ggsave(
  "retry.pdf",
  plot = gretry,
  height = 3,
  width = 10,
  device = cairo_pdf,
  dpi = 160,
  )
```

### Queue delay

``` r
ns_gqdelay <- ggplot() +
  geom_errorbar(data = ns_qdelay_dctcp_mean,
                aes(x = factor(rtt_f), ymin = mean - sd, ymax = mean + sd),
                width = 0.7,
                position = position_dodge(0.5),
                color = "#6a00a8") +
  geom_point(data = ns_qdelay_dctcp_mean,
             aes(x = factor(rtt_f), y = mean),
             color = "#6a00a8") +
  geom_errorbar(data = ns_qdelay_cubic_mean,
                aes(x = factor(rtt_f), ymin = mean - sd, ymax = mean + sd),
                width = 0.7,
                position = position_dodge(0.5),
                color = "#FCA636") +
  geom_point(data = ns_qdelay_cubic_mean,
             aes(x = factor(rtt_f), y = mean),
             color = "#FCA636") +
  coord_cartesian(ylim = c(0, 25)) +
  facet_grid(. ~ link_f) +
  ## ggtitle("Our ns-3 implementation", "Link bandwidth") +
  xlab("Link RTT (ms)") +
  ylab("Queue delay (ms)") +
  theme(
    axis.text.x = element_text(size = 10, family = "Roboto Condensed"),
  )

tb_gqdelay <- ggplot(tb_qdelay_mean) +
  geom_errorbar(aes(x = factor(rtt.limit_f),
                    ymin = mean - sd,
                    ymax = mean + sd,
                    color = Delay.type), width = 0.7) +
  geom_point(aes(x = factor(rtt.limit_f), y = mean, color = Delay.type)) +
  facet_grid(. ~ bw.limit_f) +
  coord_cartesian(ylim = c(0, 25)) +
  scale_color_viridis_d(option = "plasma", begin = 0.2, end = 0.8, direction = -1) +
  xlab(NULL) +
  ylab(NULL) +
  labs(colour = "Queue", fill = "Queue") +
  theme(
    axis.text.x = element_text(size = 10, family = "Roboto Condensed"),
  )

gqdelay <- ((ns_gqdelay | tb_gqdelay)) + plot_layout(guides = 'collect') &
  theme_minimal() +
  theme(
    plot.title   = element_text(size = 14, family = "Carlito",
                                margin = margin(0,0,4,0,"pt")),
    strip.text.x = element_text(size = 10, family = "Carlito", hjust=0),
    strip.background = element_rect(fill = "#f7f7f7", color = "#d9d9d9"),
    strip.text.y = element_text(size = 10, family = "Carlito", hjust=0),
    axis.title.y = element_text(size = 10,
                                family = "Carlito",
                                hjust = 1,
                                margin = margin(0,5,0,0,"pt")),
    axis.title.x = element_text(size = 10, family = "Carlito", hjust=0),
    axis.text.x = element_text(),
    axis.ticks = element_blank(),
    legend.title = element_text(size = 8, family = "Carlito"),
    legend.background = element_rect(fill = "#f7f7f7", color = "#d9d9d9"),
    legend.justification = c(0,1),
    legend.position = "bottom",
    legend.text = element_text(size = 8, family = "Carlito"),
    panel.border = element_rect(color = "#d9d9d9", fill = NA)
  )

ggsave(
  "qdelay.pdf",
  plot = gqdelay,
  height = 3,
  width = 10,
  device = cairo_pdf,
  dpi = 160,
  )
```

### Combination of all graphs

``` r
gfinal <- (((ns_gtruput | tb_gtruput) + plot_layout(axes = "collect")) /
             ((ns_gcwnd | tb_gcwnd) + plot_layout(axes = "collect")) /
             ((ns_gretry | tb_gretry) + plot_layout(axes = "collect")) /
             ((ns_gqdelay | tb_gqdelay) + plot_layout(axes = "collect"))) +
  plot_layout(guides = "collect") &
  theme(
    panel.grid.major = element_line(colour = "#ebebeb"),
    panel.grid.minor = element_line(colour = "#ebebeb"),
    panel.background = element_rect(fill = "#ffffff"),
    panel.border = element_rect(colour = "#d9d9d9", fill = NA),
    plot.title = element_text(
      size = 15.5,
      family = "Roboto Condensed",
      face = "bold",
      margin = margin(0, 0, 4, 0, "pt")
    ),
    strip.text.x = element_text(size = 11, family = "Roboto Condensed", hjust = 0),
    strip.background = element_rect(fill = "#f7f7f7", color = "#d9d9d9"),
    strip.text.y = element_text(size = 11, family = "Roboto Condensed", hjust = 0),
    axis.ticks = element_blank(),
    axis.title.y = element_text(
      size = 8,
      family = "Roboto Condensed",
      face = "bold",
      hjust = 1,
      margin = margin(0, 1, 0, 0, "pt")
    ),
    axis.title.x = element_text(
      size = 8,
      family = "Roboto Condensed",
      face = "bold",
      hjust = 0,
      margin = margin(7, 0, 0, 0, "pt")
    ),
    legend.margin = margin(1.5, 3, 1.5, 3, "pt"),
    legend.title = element_text(size = 9.5, family = "Carlito"),
    legend.background = element_rect(fill = "#f7f7f7", color = "#d9d9d9"),
    legend.justification = c(0, 1),
    legend.position = "bottom",
    legend.text = element_text(size = 9.5, family = "Carlito"),
    plot.margin = margin(1.5, 3, 1.5, 3, "pt"),
    )

ggsave(
  "todos.pdf",
  plot = gfinal,
  height = 7.5,
  width = 10,
  device = cairo_pdf,
  dpi = 160,
)
```

We choose the main variables regarding L4S to evaluate our DualPI2
implementation: queue delay (low latency), TCP retransmissions (low
loss), and TCP throughput with congestion window (scalable throughput).

<figure>
<img src="figure/unnamed-chunk-12-1.png"
alt="plot of chunk unnamed-chunk-12" />
<figcaption aria-hidden="true">Results</figcaption>
</figure>

The first graph on the top shows the throughput, which is a direct way
of analyzing bandwidth utilization fairness. We can see that DualPI2
enables fair utilization in the lower bandwidth scenarios of 4, 12, and
40 Mbit/s with near-identical results from our implementation and the
Linux testbed. DCTCP and Cubic share the same throughput with small
variation. In the higher capacity scenarios of 120 and 200 Mbit/s, we
can see a slight difference on how the two protocols behave. In the
first three link RTT values, DCTCP uses more bandwidth than Cubic, as
expected, since DCTCP tends to be more aggressive as DualPI2 prioritizes
it. This behavior happens also in the Linux testbed.

However, we see a different pattern on the higher bandwidth and RTT
values, especially 100 ms. While DCTCP remains with 25 Mbit/s and Cubic
75 Mbit/s throughput in Linux, on ns-3 both flows were tightly together
with around 50 Mbit/s each on the 120 Mbit/s bandwidth scenario. The
main reason this happened, however, is due to an observed increased
aggressiveness on DCTCP on the ns-3 implementation. In the Linux
testbed, DCTCP remains in additive increase during almost all 60 seconds
of the experiment, trying to achieve maximum bandwidth utilization,
which explains why the mean is much lower. This mainly happens because
DCTCP is forced to exit slow-start early, due to the frequent ECN marks
on the L4S queue, as we can see in the second line in the graph,
displaying the congestion window. However, in ns-3, DCTCP could achieve
the maximum throughput much quicker independently of our AQM
implementation.

We will increase this report with further experiments we performed to
validate our assumptions.
