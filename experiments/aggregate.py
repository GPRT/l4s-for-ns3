#!/usr/bin/env python3
"""
aggregate.py  –  Converte ficheiros brutos para CSVs com janela de 1s.

Para cada run e cenário, agrega os valores em janelas de 1 segundo
(média dentro da janela). O seaborn usa os timestamps comuns entre
runs para calcular a média entre runs e o IC 95%.

Formato do CSV: link,rtt,run,time,value

Arquivos esperados por run (dctcp-cubic-test.cc):
    l4s-cwnd.dat          (time, cwnd_segments)       espaço
    cubic-cwnd.dat        (time, cwnd_segments)       espaço
    l4s-rtt.dat           (time, rtt_ms)              espaço
    cubic-rtt.dat         (time, rtt_ms)              espaço
    classic-sojourn.dat   (time, sojourn_ms)          espaço
    l4s-sojourn.dat       (time, sojourn_ms)          espaço
    prob-classic.dat      (time, prob)                espaço
    prob-l4s.dat          (time, prob)                espaço
    throughput.dat        (time, l4s_mbps, cubic_mbps) espaço
    l4s-retx.dat          (time, 1)                   espaço
    cubic-retx.dat        (time, 1)                   espaço

Uso:
    python3 aggregate.py --results results-dualpi-nodelack --out ./agg --runs 30
"""

import argparse
import gc
from pathlib import Path

import numpy as np

# ---------------------------------------------------------------------------
# Configuração
# ---------------------------------------------------------------------------
LINKS = [4, 12, 40, 120, 200]
RTTS  = [5, 10, 20, 50, 100]
WARM  = 0.0

# Métricas simples: arquivo com 2 colunas (time, value), separador espaço
METRICS = [
    {"name": "cwnd_l4s",        "file": "l4s-cwnd.dat",        "yscale": 1.0},
    {"name": "cwnd_cubic",      "file": "cubic-cwnd.dat",      "yscale": 1.0},
    {"name": "rtt_l4s",         "file": "l4s-rtt.dat",         "yscale": 1.0},
    {"name": "rtt_cubic",       "file": "cubic-rtt.dat",       "yscale": 1.0},
    {"name": "sojourn_classic", "file": "classic-sojourn.dat",  "yscale": 1.0},
    {"name": "sojourn_l4s",     "file": "l4s-sojourn.dat",      "yscale": 1.0},
    {"name": "prob_classic",    "file": "prob-classic.dat",     "yscale": 1.0},
    {"name": "prob_l4s",        "file": "prob-l4s.dat",         "yscale": 1.0},
    {"name": "qdelay",          "file": "queue-depth.dat",      "yscale": 1.0},
]

# Throughput: 3 colunas (time, l4s_mbps, cubic_mbps)
TPUT_METRICS = [
    {"name": "throughput_l4s",   "col": 1},
    {"name": "throughput_cubic", "col": 2},
]

# Contagem de eventos por janela (retx, drops)
COUNT_METRICS = [
    {"name": "retx_l4s",   "file": "l4s-retx.dat"},
    {"name": "retx_cubic", "file": "cubic-retx.dat"},
    {"name": "drops",      "file": "drops.dat"},
]

# Marcações ECN (parsed do marks.dat, filtrado por tipo)
MARK_METRICS = [
    {"name": "marks_classic", "filter": "classic"},
    {"name": "marks_l4s",     "filter": "l4s"},
    {"name": "marks_all",     "filter": None},  # todas as marcações
]


# ---------------------------------------------------------------------------
# Leitura
# ---------------------------------------------------------------------------

def load_timeseries(path: Path, yscale: float) -> tuple:
    """Carrega arquivo de 2 colunas e já faz binning de 1s durante a leitura.
    Nunca acumula mais que os dados de 1 segundo na memória."""
    bins = {}  # bin_index -> (soma, count)
    with open(path, "r") as fh:
        for line in fh:
            line = line.strip()
            if not line or line.startswith('#'):
                continue
            parts = line.split()
            if len(parts) < 2:
                continue
            try:
                t = float(parts[0])
                v = float(parts[1])
            except ValueError:
                continue
            if t >= WARM:
                t_rel = t - WARM
                b = int(t_rel)  # bin index (0, 1, 2, ...)
                v_scaled = v * yscale
                if b in bins:
                    bins[b] = (bins[b][0] + v_scaled, bins[b][1] + 1)
                else:
                    bins[b] = (v_scaled, 1)

    if not bins:
        return np.array([]), np.array([])

    sorted_bins = sorted(bins.keys())
    t_out = np.array([b + 0.5 for b in sorted_bins], dtype=np.float32)
    v_out = np.array([bins[b][0] / bins[b][1] for b in sorted_bins], dtype=np.float32)
    return t_out, v_out


def load_throughput(path: Path) -> tuple:
    """Carrega throughput.dat: time l4s_mbps cubic_mbps (espaço)."""
    times, l4s, cubic = [], [], []
    with open(path, "r") as fh:
        for line in fh:
            line = line.strip()
            if not line or line.startswith('#'):
                continue
            parts = line.split()
            if len(parts) < 3:
                continue
            try:
                t = float(parts[0])
                v1 = float(parts[1])
                v2 = float(parts[2])
            except ValueError:
                continue
            if t >= WARM:
                times.append(t - WARM)
                l4s.append(v1)
                cubic.append(v2)
    return (np.array(times, dtype=np.float64),
            np.array(l4s, dtype=np.float64),
            np.array(cubic, dtype=np.float64))


def load_events(path: Path) -> np.ndarray:
    """Carrega timestamps de eventos (retx)."""
    times = []
    with open(path, "r") as fh:
        for line in fh:
            line = line.strip()
            if not line or line.startswith('#'):
                continue
            parts = line.split()
            if not parts:
                continue
            try:
                t = float(parts[0])
            except ValueError:
                continue
            if t >= WARM:
                times.append(t - WARM)
    return np.array(times, dtype=np.float64)


def load_marks_filtered(path: Path, filter_str: str = None) -> np.ndarray:
    """Carrega timestamps de marks.dat, opcionalmente filtrado por tipo.
    Formato: time hash reason (ex: '0.528 839357a5 Unforced classic mark')
    filter_str: 'classic', 'l4s', ou None (todas)."""
    times = []
    with open(path, "r") as fh:
        for line in fh:
            line = line.strip()
            if not line or line.startswith('#'):
                continue
            parts = line.split(None, 2)  # split em 3: time, hash, reason
            if len(parts) < 3:
                continue
            try:
                t = float(parts[0])
            except ValueError:
                continue
            if t < WARM:
                continue
            reason = parts[2].lower()
            if filter_str is None or filter_str in reason:
                times.append(t - WARM)
    return np.array(times, dtype=np.float64)


# ---------------------------------------------------------------------------
# Binning
# ---------------------------------------------------------------------------

def bin_by_second(t: np.ndarray, v: np.ndarray) -> tuple:
    """Agrega valores em janelas de 1 segundo (média)."""
    if len(t) == 0:
        return np.array([]), np.array([])

    t_max = int(np.floor(t.max())) + 1
    bins = np.arange(0, t_max + 1, 1.0)

    t_out, v_out = [], []
    for i in range(len(bins) - 1):
        mask = (t >= bins[i]) & (t < bins[i + 1])
        if mask.sum() == 0:
            continue
        t_out.append(bins[i] + 0.5)
        v_out.append(v[mask].mean())

    return np.array(t_out, dtype=np.float32), np.array(v_out, dtype=np.float32)


def bin_counts_by_second(t: np.ndarray, duration: float) -> tuple:
    """Conta eventos por janela de 1 segundo."""
    n_bins = max(1, int(duration))
    t_out = np.arange(0.5, n_bins + 0.5, 1.0, dtype=np.float32)
    v_out = np.zeros(n_bins, dtype=np.float32)

    if len(t) > 0:
        for i in range(n_bins):
            v_out[i] = float(np.sum((t >= i) & (t < i + 1)))

    return t_out, v_out


# ---------------------------------------------------------------------------
# Escrita
# ---------------------------------------------------------------------------

def write_rows(fout, link, rtt, run, t_bin, v_bin):
    for ti, vi in zip(t_bin, v_bin):
        fout.write(f"{link},{rtt},{run},{ti:.1f},{vi:.6f}\n")
    return len(t_bin)


# ---------------------------------------------------------------------------
# Main
# ---------------------------------------------------------------------------

def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--results", required=True, help="Diretório raiz dos resultados")
    parser.add_argument("--out", default="./agg", help="Diretório de saída para CSVs")
    parser.add_argument("--runs", type=int, default=30, help="Número máximo de runs")
    parser.add_argument("--warm", type=float, default=5.0, help="Warm-up a ignorar (s)")
    parser.add_argument("--duration", type=float, default=60.0, help="Duração da simulação (s)")
    args = parser.parse_args()

    global WARM
    WARM = args.warm

    results_root = Path(args.results)
    out_dir = Path(args.out)
    out_dir.mkdir(parents=True, exist_ok=True)

    sim_duration = args.duration - WARM

    # ── Métricas simples (2 colunas) ─────────────────────
    for metric in METRICS:
        mname = metric["name"]
        fname = metric["file"]
        yscale = metric["yscale"]
        out_csv = out_dir / f"{mname}.csv"

        print(f"Processando {mname} ...", flush=True)
        total_rows = 0

        with open(out_csv, "w") as fout:
            fout.write("link,rtt,run,time,value\n")

            for link in LINKS:
                for rtt in RTTS:
                    for run in range(1, args.runs + 1):
                        fpath = results_root / f"{link}Mbps" / f"{rtt}ms" / f"run{run}" / fname
                        if not fpath.exists():
                            continue

                        # load_timeseries já retorna dados binned por 1s
                        t_bin, v_bin = load_timeseries(fpath, yscale)

                        if len(t_bin) == 0:
                            continue

                        total_rows += write_rows(fout, link, rtt, run, t_bin, v_bin)
                        del t_bin, v_bin
                        gc.collect()

        print(f"  → {out_csv.name} ({total_rows} linhas)")

    # ── Throughput (3 colunas) ───────────────────────────
    for tmet in TPUT_METRICS:
        mname = tmet["name"]
        col = tmet["col"]
        out_csv = out_dir / f"{mname}.csv"

        print(f"Processando {mname} ...", flush=True)
        total_rows = 0

        with open(out_csv, "w") as fout:
            fout.write("link,rtt,run,time,value\n")

            for link in LINKS:
                for rtt in RTTS:
                    for run in range(1, args.runs + 1):
                        fpath = results_root / f"{link}Mbps" / f"{rtt}ms" / f"run{run}" / "throughput.dat"
                        if not fpath.exists():
                            continue

                        t_arr, l4s_arr, cubic_arr = load_throughput(fpath)
                        if len(t_arr) == 0:
                            continue

                        v = l4s_arr if col == 1 else cubic_arr

                        t_bin, v_bin = bin_by_second(t_arr, v)
                        del t_arr, l4s_arr, cubic_arr, v
                        gc.collect()

                        if len(t_bin) == 0:
                            continue

                        total_rows += write_rows(fout, link, rtt, run, t_bin, v_bin)
                        del t_bin, v_bin
                        gc.collect()

        print(f"  → {out_csv.name} ({total_rows} linhas)")

    # ── Contagens (retx) ─────────────────────────────────
    for cmet in COUNT_METRICS:
        mname = cmet["name"]
        fname = cmet["file"]
        out_csv = out_dir / f"{mname}.csv"

        print(f"Processando {mname} ...", flush=True)
        total_rows = 0

        with open(out_csv, "w") as fout:
            fout.write("link,rtt,run,time,value\n")

            for link in LINKS:
                for rtt in RTTS:
                    for run in range(1, args.runs + 1):
                        fpath = results_root / f"{link}Mbps" / f"{rtt}ms" / f"run{run}" / fname

                        t_events = load_events(fpath) if fpath.exists() else np.array([])

                        t_bin, v_bin = bin_counts_by_second(t_events, sim_duration)
                        del t_events
                        gc.collect()

                        if len(t_bin) == 0:
                            continue

                        total_rows += write_rows(fout, link, rtt, run, t_bin, v_bin)
                        del t_bin, v_bin
                        gc.collect()

        print(f"  → {out_csv.name} ({total_rows} linhas)")

    # ── Marcações ECN (marks.dat) ────────────────────────
    for mmet in MARK_METRICS:
        mname = mmet["name"]
        filter_str = mmet["filter"]
        out_csv = out_dir / f"{mname}.csv"

        print(f"Processando {mname} ...", flush=True)
        total_rows = 0

        with open(out_csv, "w") as fout:
            fout.write("link,rtt,run,time,value\n")

            for link in LINKS:
                for rtt in RTTS:
                    for run in range(1, args.runs + 1):
                        fpath = results_root / f"{link}Mbps" / f"{rtt}ms" / f"run{run}" / "marks.dat"

                        t_events = load_marks_filtered(fpath, filter_str) if fpath.exists() else np.array([])

                        t_bin, v_bin = bin_counts_by_second(t_events, sim_duration)
                        del t_events
                        gc.collect()

                        if len(t_bin) == 0:
                            continue

                        total_rows += write_rows(fout, link, rtt, run, t_bin, v_bin)
                        del t_bin, v_bin
                        gc.collect()

        print(f"  → {out_csv.name} ({total_rows} linhas)")

    print(f"\nConcluído! CSVs em {out_dir}/")


if __name__ == "__main__":
    main()