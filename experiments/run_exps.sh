#!/bin/bash
# =============================================================================
#
#   chmod +x run_experiments.sh
#   ./run_experiments.sh
# =============================================================================

set -e

# --- Config ---
NS3_DIR="${NS3_DIR:-$(pwd)}"
SCRIPT_NAME="dctcp-cubic-test"
BASE_OUT="results-dualpi2"
N_RUNS=30
TCP_TYPE="TcpDctcp"
STOP_TIME="60s"

LINKS=(4 12 40 120 200)
RTTS=(5 10 20 50 100)

declare -A THRESHOLD_MS
THRESHOLD_MS[4]=6
THRESHOLD_MS[12]=4
THRESHOLD_MS[40]=1
THRESHOLD_MS[120]=1
THRESHOLD_MS[200]=1

EXTRA_ARGS="$*"

# =============================================================================
echo "=============================================="
echo " L4S Experiment Runner — ${TCP_TYPE} + Cubic"
echo " Links : ${LINKS[*]} Mbps"
echo " RTTs  : ${RTTS[*]} ms"
echo " Runs  : $N_RUNS "
echo " Extra : ${EXTRA_ARGS:-nenhum}"
echo " Output: $BASE_OUT"
echo "=============================================="

total=$(( ${#LINKS[@]} * ${#RTTS[@]} * N_RUNS ))
count=0

for run in $(seq 1 $N_RUNS); do
    echo ""
    echo "####################"

    for link in "${LINKS[@]}"; do
        thresh=${THRESHOLD_MS[$link]}

        for rtt in "${RTTS[@]}"; do
            count=$(( count + 1 ))

            out_dir="${BASE_OUT}/${link}Mbps/${rtt}ms/run${run}"

            if [ -f "${out_dir}/.done" ]; then
                echo "[$count/$total] ${link}Mbps | RTT=${rtt}ms | run=${run}  (skipping)"
                continue
            fi

            mkdir -p "$out_dir"

            echo "[$count/$total] ${link}Mbps | RTT=${rtt}ms | run=${run}"

            cd "$NS3_DIR"

            set +e
            ./ns3 run "$SCRIPT_NAME" -- \
                --tcpTypeId="$TCP_TYPE" \
                --queueType=DualPI2 \
                --bottleneckRate="${link}Mbps" \
                --baseRtt="${rtt}ms" \
                --l4sThreshold="${thresh}ms" \
                --stopTime="$STOP_TIME" \
                --outputDir="$out_dir" \
                --enablePcap=false \
                --RngRun=$run \
                $EXTRA_ARGS \
                > "${out_dir}/ns3.log" 2>&1
            rc=$?
            set -e

            if [ $rc -eq 0 ]; then
                touch "${out_dir}/.done"
                echo "  ✓ Done"
            else
                echo "  ✗ FAILED (exit=$rc) — see ${out_dir}/ns3.log"
                tail -3 "${out_dir}/ns3.log"
            fi
        done
    done
done

echo ""
echo "=============================================="
echo " All $total runs completed!"
echo " Results in: $BASE_OUT"
echo "=============================================="