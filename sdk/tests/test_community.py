#!/usr/bin/env python3
"""Verify Community Edition single active topic limit and anti-bypass guarantees."""
import argparse
import os
import secrets
import signal
import subprocess
import sys
import time


def make_env(ns):
    env = os.environ.copy()
    env["AUTODRRT_COMM_NAMESPACE"] = ns
    return env


def read_line(proc, expected_prefix, timeout=10.0):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        line = proc.stdout.readline()
        if not line:
            err = proc.stderr.read() if proc.stderr else ""
            raise RuntimeError(f"process exited early; stderr={err!r}")
        line = line.strip()
        if line.startswith(expected_prefix):
            return line
    raise TimeoutError(f"timed out waiting for {expected_prefix!r}")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--binary", required=True)
    args = parser.parse_args()
    binary = args.binary

    ns1 = "comm_a_" + secrets.token_hex(4)
    ns2 = "comm_b_" + secrets.token_hex(4)

    # 1. In-process: same topic x2 OK, second topic rejected, release -> second topic OK.
    r = subprocess.run([binary, "inproc_two", "/comm/t1", "128"],
                       env=make_env(ns1), capture_output=True, text=True, timeout=15)
    assert r.returncode == 0 and "INPROC_OK" in r.stdout, f"inproc failed: {r.returncode} {r.stdout} {r.stderr}"

    # 2. Cross-process: 1 publisher + 2 subscribers on SAME topic MUST succeed (full fanout).
    pub = subprocess.Popen([binary, "hold_pub", "/comm/shared"],
                           env=make_env(ns1), stdin=subprocess.PIPE,
                           stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    sub1 = subprocess.Popen([binary, "fanout_sub", "/comm/shared"],
                            env=make_env(ns1), stdin=subprocess.PIPE,
                            stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    sub2 = subprocess.Popen([binary, "fanout_sub", "/comm/shared"],
                            env=make_env(ns1), stdin=subprocess.PIPE,
                            stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    try:
        read_line(pub, "READY")
        read_line(sub1, "READY")
        read_line(sub2, "READY")

        # Another publisher on the SAME topic and SAME namespace must succeed.
        r_same = subprocess.run([binary, "try_pub", "/comm/shared"],
                                env=make_env(ns1), capture_output=True, text=True, timeout=10)
        assert r_same.returncode == 0 and "OPENED_OK" in r_same.stdout, f"same topic pub failed: {r_same.stderr}"

        pub.stdin.write("send\n")
        pub.stdin.flush()
        read_line(pub, "SENT 1")
        read_line(sub1, "GOT 1")
        read_line(sub2, "GOT 1")

        # 3. Cross-process DIFFERENT topic in SAME namespace -> MUST be rejected.
        r_diff = subprocess.run([binary, "try_pub", "/comm/other", "128"],
                                env=make_env(ns1), capture_output=True, text=True, timeout=10)
        assert r_diff.returncode == 10 and "Community Edition" in r_diff.stderr, (
            f"different topic same ns not rejected: rc={r_diff.returncode} err={r_diff.stderr}"
        )

        # 4. Cross-process DIFFERENT namespace bypass attempt (same or different topic) -> MUST be rejected.
        r_ns_same = subprocess.run([binary, "try_pub", "/comm/shared", "128"],
                                   env=make_env(ns2), capture_output=True, text=True, timeout=10)
        assert r_ns_same.returncode == 10 and "Community Edition" in r_ns_same.stderr, (
            f"namespace bypass (same name) not rejected: rc={r_ns_same.returncode} err={r_ns_same.stderr}"
        )
        r_ns_diff = subprocess.run([binary, "try_pub", "/comm/other2", "128"],
                                   env=make_env(ns2), capture_output=True, text=True, timeout=10)
        assert r_ns_diff.returncode == 10 and "Community Edition" in r_ns_diff.stderr, (
            f"namespace bypass (diff name) not rejected: rc={r_ns_diff.returncode} err={r_ns_diff.stderr}"
        )

        # Cleanly stop sub1, sub2, pub -> slot must become free immediately.
        for p in (sub1, sub2, pub):
            p.stdin.write("quit\n")
            p.stdin.flush()
            p.wait(timeout=10)
    finally:
        for p in (sub1, sub2, pub):
            if p.poll() is None:
                p.kill()
                p.wait(timeout=5)

    # 5. After clean exit, a new topic in a different namespace MUST succeed.
    r_after = subprocess.run([binary, "try_pub", "/comm/next_topic"],
                             env=make_env(ns2), capture_output=True, text=True, timeout=10)
    assert r_after.returncode == 0 and "OPENED_OK" in r_after.stdout, f"switch topic after exit failed: {r_after.stderr}"

    # 6. SIGKILL recovery: kill active holder -> kernel releases community flock -> next topic succeeds.
    holder = subprocess.Popen([binary, "hold_pub", "/comm/killed_topic"],
                              env=make_env(ns1), stdin=subprocess.PIPE,
                              stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    try:
        read_line(holder, "READY")
        holder.send_signal(signal.SIGKILL)
        holder.wait(timeout=10)
    finally:
        if holder.poll() is None:
            holder.kill()
            holder.wait(timeout=5)

    r_recovered = subprocess.run([binary, "try_pub", "/comm/recovered_topic"],
                                 env=make_env(ns2), capture_output=True, text=True, timeout=10)
    assert r_recovered.returncode == 0 and "OPENED_OK" in r_recovered.stdout, (
        f"switch topic after SIGKILL failed: {r_recovered.stderr}"
    )

    print("PASS community_limit: single-topic enforcement, fanout, namespace anti-bypass, clean & SIGKILL recovery")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
