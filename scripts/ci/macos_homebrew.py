#!/usr/bin/env python3
"""Run Homebrew release setup with time bounds and safe retries."""

from __future__ import annotations

import os
import signal
import subprocess
import sys
import time


def terminate_process_group(process: subprocess.Popen[bytes]) -> None:
    try:
        os.killpg(process.pid, signal.SIGTERM)
    except ProcessLookupError:
        return
    try:
        process.wait(timeout=10)
    except subprocess.TimeoutExpired:
        try:
            os.killpg(process.pid, signal.SIGKILL)
        except ProcessLookupError:
            pass
        process.wait()


def run(command: list[str], timeout: int, attempts: int, retry_timeouts: bool) -> int:
    for attempt in range(1, attempts + 1):
        started = time.monotonic()
        print(f"[macOS release] attempt {attempt}/{attempts}: {' '.join(command)}", flush=True)
        process = subprocess.Popen(command, start_new_session=True)
        try:
            result = process.wait(timeout=timeout)
        except subprocess.TimeoutExpired:
            elapsed = int(time.monotonic() - started)
            print(f"[macOS release] command exceeded {timeout}s after {elapsed}s", flush=True)
            terminate_process_group(process)
            if not retry_timeouts or attempt == attempts:
                return 124
            time.sleep(10)
            continue

        elapsed = int(time.monotonic() - started)
        print(f"[macOS release] command ended after {elapsed}s with status {result}", flush=True)
        if result == 0:
            return 0
        if attempt < attempts:
            time.sleep(10)
    return result


def main(argv: list[str]) -> int:
    if len(argv) < 2 or argv[1] not in {"update", "install"}:
        print("usage: macos_homebrew.py update | install <formula...>", file=sys.stderr)
        return 2

    action = argv[1]
    if action == "update":
        if len(argv) != 2:
            print("update does not take formula arguments", file=sys.stderr)
            return 2
        return run(["brew", "update"], timeout=900, attempts=2, retry_timeouts=True)

    if len(argv) < 3:
        print("install requires at least one formula", file=sys.stderr)
        return 2
    return run(["brew", "install", *argv[2:]], timeout=5400, attempts=2, retry_timeouts=False)


if __name__ == "__main__":
    raise SystemExit(main(sys.argv))
