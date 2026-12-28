#!/usr/bin/env python3
"""Run a 1 KB - 16 MB cross-process zero-copy sweep and print a Markdown table."""
import argparse
import os
from pathlib import Path
import secrets
import subprocess
import sys
import time

DEFAULT_SIZES = [
    ("1KB", 1024),
    ("2KB", 2048),
    ("4KB", 4096),
    ("8KB", 8192),
    ("16KB", 16384),
    ("32KB", 32768),
    ("64KB", 65536),
    ("128KB", 131072),
    ("256KB", 262144),
    ("512KB", 524288),
    ("1MB", 1048576),
    ("2MB", 2097152),
    ("4MB", 4194304),
    ("8MB", 8388608),
    ("16MB", 16777216),
]

QUICK_SIZES = [
    ("1KB", 1024),
    ("64KB", 65536),
    ("1MB", 1048576),
    ("4MB", 4194304),
    ("16MB", 16777216),
]


def run_one(binary, payload_bytes, count, hz, warmup, touch):
    ns = "bench_" + secrets.token_hex(4)
    env = os.environ.copy()
    env["AUTODRRT_COMM_NAMESPACE"] = ns

    sub = subprocess.Popen(
        [str(binary), "sub", str(payload_bytes), str(count), str(hz), str(warmup), "8", "1" if touch else "0"],
        stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, env=env,
    )
    try:
        ready = sub.stdout.readline().strip()
        if ready != "READY":
            err = sub.stderr.read()
            raise RuntimeError(f"subscriber failed to start: out={ready!r} err={err!r}")
        pub = subprocess.run(
            [str(binary), "pub", str(payload_bytes), str(count), str(hz), str(warmup), "8", "0"],
            capture_output=True, text=True, env=env, timeout=max(30, int(count / max(hz, 1.0)) + 20),
        )
        if pub.returncode != 0:
            raise RuntimeError(f"publisher failed: {pub.stderr}")
        out, err = sub.communicate(timeout=30)
        if sub.returncode != 0:
            raise RuntimeError(f"subscriber failed: out={out!r} err={err!r}")
        for line in out.splitlines():
            if line.startswith("RESULT "):
                fields = dict(tok.split("=", 1) for tok in line.split()[1:] if "=" in tok)
                return fields
        raise RuntimeError(f"missing RESULT line: {out!r} {err!r}")
    finally:
        if sub.poll() is None:
            sub.kill()
            sub.wait(timeout=5)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--binary", required=True, type=Path, help="Path to bench_latency_sweep executable")
    parser.add_argument("--count", type=int, default=200, help="Measured messages per payload tier")
    parser.add_argument("--hz", type=float, default=100.0, help="Publish rate in Hz")
    parser.add_argument("--warmup", type=int, default=20, help="Warmup messages per tier")
    parser.add_argument("--quick", action="store_true", help="Run 5 representative tiers (1KB..16MB)")
    parser.add_argument("--touch", action="store_true", help="Touch one byte per 4KB page in subscriber")
    args = parser.parse_args()

    tiers = QUICK_SIZES if args.quick else DEFAULT_SIZES
    print(f"# AutoDRRT_comm Cross-Process Zero-Copy Sweep ({args.count} msgs/tier @ {args.hz:.0f} Hz)\n")
    print("| Payload | Mean (us) | P50 (us) | P99 (us) | StdDev (us) | Sub RSS Peak (MiB) | Sub CPU (us/msg) | Corrupted |")
    print("| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |")
    for label, nbytes in tiers:
        res = run_one(args.binary, nbytes, args.count, args.hz, args.warmup, args.touch)
        print(
            f"| {label} | {res['mean_us']} | {res['p50_us']} | {res['p99_us']} | "
            f"{res['std_us']} | {res['sub_rss_mb']} | {res['cpu_us_per_msg']} | {res['bad']} |"
        )
        time.sleep(0.05)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
