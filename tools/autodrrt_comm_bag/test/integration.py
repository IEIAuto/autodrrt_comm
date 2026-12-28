#!/usr/bin/env python3
"""Isolated real IPC -> rosbag2 -> IPC regression, including complete payloads."""
import json
import os
from pathlib import Path
import signal
import sqlite3
import subprocess
import sys
import time
import uuid

bag, fixture, directory = map(Path, sys.argv[1:4])
if directory.exists():
    directory = directory / ("run_" + uuid.uuid4().hex[:12])
directory.mkdir(parents=True, exist_ok=False)
env = dict(os.environ, AUTODRRT_COMM_NAMESPACE="bag_test_" + uuid.uuid4().hex[:12],
           AUTODRRT_COMM_LOG_LEVEL="error", ROS_LOG_DIR=str(directory / "roslogs"))
processes = []
results = []


def start(name, args):
    log = directory / (name + ".log")
    with log.open("w") as stream:
        process = subprocess.Popen([str(x) for x in args], stdout=stream,
                                   stderr=subprocess.STDOUT, env=env)
    processes.append(process)
    return process, log


def ready(pair):
    process, log = pair
    deadline = time.monotonic() + 12
    while time.monotonic() < deadline:
        if "READY" in log.read_text():
            return
        if process.poll() is not None:
            raise AssertionError(log.read_text())
        time.sleep(.05)
    raise AssertionError("startup timeout: " + str(log))


def finish(pair, expected=0, timeout=20):
    code = pair[0].wait(timeout=timeout)
    assert code == expected, (code, expected, pair[1].read_text())


def check(name, args, expected, absent=None):
    pair = start(name, [bag, *args])
    finish(pair, expected)
    if absent is not None:
        assert not absent.exists()
    results.append(name)


types = {"string": "std_msgs/msg/String", "array": "std_msgs/msg/Float64MultiArray",
         "laser": "sensor_msgs/msg/LaserScan", "image": "sensor_msgs/msg/Image",
         "cloud": "sensor_msgs/msg/PointCloud2", "imu": "sensor_msgs/msg/Imu"}
try:
    output = directory / "normal"
    args = [bag, "record", "--output", output, "--duration", "4", "--split-bytes", "131072"]
    for short, type_name in types.items():
        args += ["--topic", "/bag_test/" + short + "=" + type_name]
    recorder = start("record", args)
    ready(recorder)
    senders = [start("send_" + short, [fixture, "send", "/bag_test/" + short, short, "20", "unused"])
               for short in types]
    for sender in senders:
        finish(sender)
    finish(recorder)
    databases = list(output.glob("*.db3"))
    assert len(databases) > 1, "bag split did not occur"
    counts = {}
    for database in databases:
        with sqlite3.connect(database) as db:
            for topic, count in db.execute("SELECT topics.name,COUNT(*) FROM messages JOIN topics ON messages.topic_id=topics.id GROUP BY topics.name"):
                counts[topic] = counts.get(topic, 0) + count
    assert counts == {"/bag_test/" + name: 20 for name in types}, counts
    assert "saved=120 dropped=0 errors=0" in recorder[1].read_text()
    results.append("six_types_record_and_split")
    check("info", ["info", "--input", output], 0)
    standard = start("standard_rosbag_info", ["ros2", "bag", "info", output])
    finish(standard)
    assert "120" in standard[1].read_text()
    results.append("standard_rosbag2_compatibility")

    receivers = [start("recv_" + short, [fixture, "recv", "/replay/bag_test/" + short,
                         short, "20", directory / (short + ".json")]) for short in types]
    for receiver in receivers:
        ready(receiver)
    player = start("play", [bag, "play", "--input", output, "--rate", "2", "--startup-delay", ".4"])
    finish(player)
    for receiver in receivers:
        finish(receiver)
    for short in types:
        assert json.loads((directory / (short + ".json")).read_text()) == {"received": 20, "bad": 0}
    assert "published=120 errors=0" in player[1].read_text()
    results.append("six_types_full_payload_replay")

    holders = [start("hold_" + short, [fixture, "hold", "/blocked/bag_test/" + short,
                       short, "1", directory / ("hold_" + short + ".json")]) for short in types]
    for holder in holders:
        ready(holder)
    exhausted = start("exhausted_play", [bag, "play", "--input", output, "--prefix", "/blocked",
                       "--rate", "10", "--startup-delay", ".2"])
    finish(exhausted, 2)
    assert "published=6 errors=114" in exhausted[1].read_text(), exhausted[1].read_text()
    for holder in holders:
        finish(holder)
    results.append("exhausted_pool_reports_error_without_invalid_access")

    check("unsupported_type", ["record", "--output", directory / "bad_type", "--topic", "/x=custom/msg/Unknown"], 1, directory / "bad_type")
    check("duplicate_topic", ["record", "--output", directory / "duplicate", "--topic", "/x=std_msgs/msg/String", "--topic", "/x=std_msgs/msg/String"], 1, directory / "duplicate")
    check("negative_limit", ["record", "--output", directory / "negative", "--topic", "/x=std_msgs/msg/String", "--queue-bytes", "-1"], 1, directory / "negative")
    check("disk_reserve", ["record", "--output", directory / "disk", "--topic", "/x=std_msgs/msg/String", "--min-free-bytes", str(2**64-1)], 1, directory / "disk")
    before = (output / "metadata.yaml").read_bytes()
    check("refuse_overwrite", ["record", "--output", output, "--topic", "/x=std_msgs/msg/String"], 1)
    assert before == (output / "metadata.yaml").read_bytes()
    check("zero_rate", ["play", "--input", output, "--rate", "0"], 1)

    overflow = start("overflow", [bag, "record", "--output", directory / "overflow",
                     "--topic", "/overflow=std_msgs/msg/String", "--duration", "2", "--queue-bytes", "1"])
    ready(overflow)
    finish(start("overflow_sender", [fixture, "send", "/overflow", "string", "10", "unused"]))
    finish(overflow, 2)
    assert "received=10 saved=0 dropped=10 errors=0" in overflow[1].read_text()
    results.append("bounded_queue_rejection_accounted")

    interrupted = start("interrupt", [bag, "record", "--output", directory / "interrupt", "--topic", "/interrupt=std_msgs/msg/String"])
    ready(interrupted)
    finish(start("interrupt_sender", [fixture, "send", "/interrupt", "string", "10", "unused"]))
    time.sleep(.2)
    interrupted[0].send_signal(signal.SIGINT)
    finish(interrupted)
    assert (directory / "interrupt/metadata.yaml").exists()
    assert "saved=10 dropped=0 errors=0" in interrupted[1].read_text()
    results.append("sigint_flush_and_metadata")
    (directory / "results.json").write_text(json.dumps({"passed": results}, indent=2))
    print(json.dumps({"passed": len(results), "checks": results}, indent=2))
finally:
    for process in processes:
        if process.poll() is None:
            process.terminate()
    for process in processes:
        try:
            process.wait(timeout=3)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()
