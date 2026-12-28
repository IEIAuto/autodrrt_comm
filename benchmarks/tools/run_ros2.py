#!/usr/bin/env python3
"""Run isolated pub/sub pairs and retain the exact plan, binaries and outcomes."""
import argparse
import csv
import datetime
import json
import os
from pathlib import Path
import signal
import subprocess
import time
import uuid
from provenance import environment, git_state, linked_libraries, sha256


def stop(child):
    if child is None:
        return
    try:
        os.killpg(child.pid, signal.SIGTERM)
        child.wait(timeout=3)
    except subprocess.TimeoutExpired:
        os.killpg(child.pid, signal.SIGKILL)
        child.wait()
    except ProcessLookupError:
        pass


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('mode', choices=['two', 'three', 'image', 'lidar'])
    parser.add_argument('--install-prefix', type=Path, help='Merged install, or isolated install parent')
    parser.add_argument('--core-source', type=Path)
    parser.add_argument('--output', type=Path, default=Path('results'))
    parser.add_argument('--config', type=Path, default=Path(__file__).resolve().parent.parent / 'configs/camera_30hz.json')
    parser.add_argument('--count', type=int)
    parser.add_argument('--hz', type=float)
    parser.add_argument('--timeout', type=float, default=90)
    parser.add_argument('--warmup', type=float, default=3)
    parser.add_argument('--agnocast-preload', type=Path)
    parser.add_argument('--dry-run', action='store_true')
    args = parser.parse_args()
    camera = json.loads(args.config.read_text())
    count = args.count if args.count is not None else camera['count']
    hz = args.hz if args.hz is not None else (camera['hz'] if args.mode == 'image' else 100)
    if count <= 0 or not 0 < hz < 100000 or not 0 < args.timeout < 86400 or not 0 <= args.warmup < 3600:
        parser.error('count, hz and timeout must be positive and finite')
    package, stem = {'two': ('two_way_bench', 'tb'), 'three': ('three_way_bench', 'tb'),
                     'image': ('autodrrt_image_bench', 'img'), 'lidar': ('autodrrt_lidar_bench', 'lidar')}[args.mode]
    if args.install_prefix:
        prefix = args.install_prefix.resolve()
        if (prefix / package).is_dir():
            prefix /= package
    elif args.dry_run:
        prefix = Path('/ROS_INSTALL')
    else:
        prefix = Path(subprocess.check_output(['ros2', 'pkg', 'prefix', package], text=True).strip())
    bindir = prefix / 'lib' / package
    run_id = datetime.datetime.now(datetime.timezone.utc).strftime('%Y%m%dT%H%M%SZ_') + uuid.uuid4().hex[:8]
    namespace = 'bench_' + uuid.uuid4().hex[:20]
    output = args.output.resolve() / run_id
    shapes = camera['sizes'] if args.mode == 'image' else (
        [28800, 57600, 131072, 262144] if args.mode == 'lidar' else
        [1024, 4096, 65536, 524288, 1048576, 4194304, 8388608, 16777216])
    paths = ['ros2', 'autodrrt']
    if args.agnocast_preload:
        if args.mode == 'two':
            parser.error('Use three mode for the Agnocast comparison')
        if not args.agnocast_preload.is_file():
            parser.error('Agnocast preload must exist')
        paths.append('agnocast')
    plan = []
    for shape in shapes:
        dimensions = shape if isinstance(shape, list) else [shape]
        payload = dimensions[0] * dimensions[1] * 3 if args.mode == 'image' else dimensions[0] * (16 if args.mode == 'lidar' else 1)
        label = 'x'.join(map(str, dimensions))
        for transport in paths:
            topic = f'/bench/{run_id}/{label}/{transport}'
            stats = output / f'{label}_{transport}.pubstats'
            pub_shape = dimensions if args.mode in ('image', 'lidar') else [max(shape // 8, 3)]
            publisher = [str(bindir / f'{stem}_{transport}_pub'), *map(str, pub_shape),
                         str(round(1000 / hz)), str(count), topic, str(stats)]
            subscriber = [str(bindir / f'{stem}_{transport}_sub'), str(count), str(int(args.timeout)),
                          topic, str(output / 'raw.csv'), f'{transport}_{label}', str(stats)]
            if transport == 'autodrrt':
                subscriber.append(str((payload * 3 // 2 + 4194304) // 4096 * 4096))
            if transport == 'agnocast' and args.mode == 'three':
                publisher = [publisher[0], '--ros-args', '-p', f'elements:={pub_shape[0]}',
                             '-p', f'count:={count}', '-p', f'period_ms:={round(1000 / hz)}',
                             '-p', f'topic:={topic}', '-p', f'statsfile:={stats}']
                subscriber = [subscriber[0], '--ros-args', '-p', f'count:={count}',
                              '-p', f'timeout_s:={int(args.timeout)}', '-p', f'topic:={topic}',
                              '-p', f'csv:={output / "raw.csv"}', '-p', f'label:=agnocast_{label}',
                              '-p', f'statsfile:={stats}']
            plan.append({'label': label + '_' + transport, 'transport': transport,
                         'payload_bytes': payload, 'publisher': publisher, 'subscriber': subscriber})
    manifest = {'schema': 1, 'run_id': run_id, 'namespace': namespace, 'count': count, 'target_hz': hz,
                'mode': args.mode, 'plan': plan, 'environment': environment(),
                'bench_source': git_state(Path(__file__).resolve().parent.parent),
                'core_source': git_state(args.core_source) if args.core_source else None,
                'status': 'planned', 'outcomes': []}
    if args.dry_run:
        print(json.dumps(manifest, indent=2))
        return 0
    # Resolve every binary before launching or creating a partial measurement.
    manifest['binary_sha256'] = {command[0]: sha256(command[0]) for item in plan
                                 for command in (item['publisher'], item['subscriber'])}
    manifest['core_libraries'] = {binary: linked_libraries(binary)
                                  for binary in manifest['binary_sha256']}
    output.mkdir(parents=True, exist_ok=False)
    record = output / 'manifest.json'
    def save():
        record.write_text(json.dumps(manifest, indent=2) + '\n')
    save()
    env = dict(os.environ, AUTODRRT_COMM_NAMESPACE=namespace, AUTODRRT_BENCH_HZ=str(hz))
    try:
        for item in plan:
            child = pub_child = None
            pair_env = dict(env)
            if item['transport'] == 'agnocast':
                pair_env.update(LD_PRELOAD=str(args.agnocast_preload.resolve()), AGNOCAST_BRIDGE_MODE='off')
            with (output / (item['label'] + '.log')).open('w') as log:
                try:
                    child = subprocess.Popen(item['subscriber'], env=pair_env, stdout=log,
                                             stderr=subprocess.STDOUT, start_new_session=True)
                    time.sleep(args.warmup)  # Discovery warmup; recorded and not a delivery guarantee.
                    if child.poll() is not None:
                        raise RuntimeError('subscriber exited during warmup: ' + item['label'])
                    pub_child = subprocess.Popen(item['publisher'], env=pair_env, stdout=log,
                                                 stderr=subprocess.STDOUT, start_new_session=True)
                    pub_rc = pub_child.wait(timeout=args.timeout)
                    sub_rc = child.wait(timeout=args.timeout)
                    outcome = {'label': item['label'], 'publisher_rc': pub_rc, 'subscriber_rc': sub_rc}
                    manifest['outcomes'].append(outcome)
                    if pub_rc or sub_rc:
                        raise RuntimeError('pub/sub failed: ' + item['label'])
                finally:
                    stop(pub_child)
                    stop(child)
                    save()
        with (output / 'raw.csv').open() as stream:
            rows = list(csv.DictReader(stream))
        manifest['delivery_complete'] = len(rows) == len(plan) and all(int(row['count']) == count for row in rows)
        manifest['status'] = 'complete' if manifest['delivery_complete'] else 'incomplete_delivery'
        save()
        print(output)
        return 0 if manifest['delivery_complete'] else 1
    except BaseException as error:
        manifest.update(status='failed', error=str(error))
        save()
        raise
    finally:
        for directory in (Path('/dev/shm'), Path('/dev/mqueue')):
            for path in directory.glob('autodrrt_comm*__' + namespace):
                path.unlink(missing_ok=True)


if __name__ == '__main__':
    raise SystemExit(main())
