"""Capture only build/measurement context, without dumping the environment."""
import hashlib
import os
from pathlib import Path
import platform
import json
import re
import subprocess


def sha256(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def git_state(path):
    def git(*args):
        return subprocess.check_output(['git', '-C', str(path), *args], stderr=subprocess.DEVNULL)
    try:
        return {'head': git('rev-parse', 'HEAD').decode().strip(),
                'status': git('status', '--porcelain').decode(),
                'diff_sha256': hashlib.sha256(git('diff', '--binary', 'HEAD')).hexdigest()}
    except subprocess.CalledProcessError:
        return {'head': None, 'status': 'not a Git checkout'}


def environment():
    governors = {}
    for path in Path('/sys/devices/system/cpu').glob('cpu[0-9]*/cpufreq/scaling_governor'):
        governors[path.parts[-3]] = path.read_text().strip()
    return {'machine': platform.machine(), 'kernel': platform.release(),
            'page_size': os.sysconf('SC_PAGE_SIZE'), 'cpu_governors': governors,
            'runtime': {key: os.environ.get(key) for key in
                        ('ROS_DISTRO', 'RMW_IMPLEMENTATION')},
            'cyclonedds_uri_sha256': hashlib.sha256(os.environ.get('CYCLONEDDS_URI', '').encode()).hexdigest(),
            'cpu_affinity': sorted(os.sched_getaffinity(0))}


def linked_libraries(binary):
    try:
        output = subprocess.check_output(['ldd', str(binary)], text=True, stderr=subprocess.DEVNULL)
    except (subprocess.CalledProcessError, FileNotFoundError):
        return {}
    libraries = {}
    for name in re.findall(r'libautodrrt_comm[^ ]* => ([^ ]+)', output):
        path = Path(name).resolve()
        libraries[str(path)] = {'sha256': sha256(path)}
        candidates = [path.parent.parent / 'share/autodrrt_comm/autodrrt_build_mode.json',
                      path.parent.parent / 'manifest.json']
        for metadata in candidates:
            if metadata.is_file():
                libraries[str(path)]['metadata'] = json.loads(metadata.read_text())
                break
    return libraries
