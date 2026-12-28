#!/usr/bin/env python3
"""Run an IPC regression in a unique namespace; never globally clean resources."""
import argparse
import os
from pathlib import Path
import signal
import subprocess
import uuid


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--preload')
    parser.add_argument('--relocated', action='store_true')
    parser.add_argument('command', nargs=argparse.REMAINDER)
    args = parser.parse_args()
    namespace = 'test_' + uuid.uuid4().hex[:20]
    env = dict(os.environ, AUTODRRT_COMM_NAMESPACE=namespace)
    if args.preload:
        env['LD_PRELOAD'] = args.preload
    if args.relocated:
        env['AUTODRRT_TEST_RELOCATE'] = '1'
    child = None
    try:
        child = subprocess.Popen(args.command, env=env, start_new_session=True)
        return child.wait(timeout=50)
    finally:
        if child:
            try:
                os.killpg(child.pid, signal.SIGKILL)
            except ProcessLookupError:
                pass
            child.wait()
        for path in Path('/dev/shm').glob('autodrrt_metrics_v1_*__' + namespace):
            path.unlink(missing_ok=True)
        for directory in (Path('/dev/shm'), Path('/dev/mqueue')):
            for path in directory.glob('autodrrt_comm*__' + namespace):
                path.unlink(missing_ok=True)


if __name__ == '__main__':
    raise SystemExit(main())
