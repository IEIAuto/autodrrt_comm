#!/usr/bin/env bash
set -euo pipefail
COMMON="$(ros2 pkg prefix autodrrt_bench_common)"
exec python3 "$COMMON/share/autodrrt_bench_common/tools/run_ros2.py" lidar "$@"
