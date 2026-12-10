"""Measure UDP delivery to a Better Coop probe server without running Isaac."""

import argparse
import hmac
import ipaddress
import math
import os
import secrets
import select
import socket
import struct
import time
from pathlib import Path

HEADER = struct.Struct("!8sQQQ")
PACKET_SIZE = HEADER.size + 32
INTERVAL_NS = 33_333_333
TIMEOUT_NS = 1_500_000_000


def signed_ping(key, session, sequence, utc_us):
    header = HEADER.pack(b"BCP1PING", session, sequence, utc_us)
    return header + hmac.digest(key, header, "sha256")


def read_pong(data, key, session):
    if len(data) != PACKET_SIZE:
        return None
    header, tag = data[:HEADER.size], data[HEADER.size:]
    kind, reply_session, sequence, utc_us = HEADER.unpack(header)
    if kind != b"BCP1PONG" or reply_session != session:
        return None
    if not hmac.compare_digest(tag, hmac.digest(key, header, "sha256")):
        return None
    return sequence, utc_us


def print_summary(sent, samples, timed_out, pending, errors):
    completed = len(samples) + timed_out
    loss = f"{timed_out / completed:.2%}" if completed else "n/a"
    print(f"Sent {sent}, replies {len(samples)}, timeouts {timed_out} ({loss}), "
          f"outstanding {pending}, socket errors {errors}.")
    if samples:
        samples.sort()

        def percentile(p):
            return samples[math.ceil(p * len(samples)) - 1] / 1000

        print(f"RTT in ms: p50 {percentile(.50):.2f}, p95 {percentile(.95):.2f}, "
              f"p99 {percentile(.99):.2f}, max {samples[-1] / 1000:.2f}.")


def run(sock, key, seconds, log):
    session = secrets.randbits(64)
    print("utc_us\tevent\tsession\tsequence\trtt_us\tserver_utc_us\terror", file=log)
    print(f"Probing at 30 packets/s for {seconds} s. Session {session:016x}.", flush=True)

    def event(name, sequence=0, rtt=-1, server_time=0, error=0):
        print(f"{time.time_ns() // 1000}\t{name}\t{session:016x}\t{sequence}\t{rtt}\t{server_time}\t{error}",
              file=log, flush=True)

    pending = {}
    samples = []
    sent = sequence = timed_out = errors = 0
    next_send = time.monotonic_ns()
    finish = next_send + seconds * 1_000_000_000
    event("probe_started")
    try:
        while True:
            now = time.monotonic_ns()
            for item, started in list(pending.items()):
                if now - started >= TIMEOUT_NS:
                    del pending[item]
                    timed_out += 1
                    event("timeout", item)
            if now >= finish and not pending:
                break

            if next_send <= now < finish:
                sequence += 1
                next_send += INTERVAL_NS
                if next_send <= now:
                    next_send = now + INTERVAL_NS
                packet = signed_ping(key, session, sequence, time.time_ns() // 1000)
                started = time.monotonic_ns()
                try:
                    sock.send(packet)
                except OSError as exc:
                    errors += 1
                    event("send_error", sequence, error=getattr(exc, "winerror", None) or exc.errno or 0)
                else:
                    pending[sequence] = started
                    sent += 1
                    event("sent", sequence)

            next_wake = min(finish, next_send) if now < finish else now + TIMEOUT_NS
            if pending:
                next_wake = min(next_wake, next(iter(pending.values())) + TIMEOUT_NS)
            wait = max(0, next_wake - time.monotonic_ns()) / 1_000_000_000
            if not select.select([sock], [], [], wait)[0]:
                continue
            try:
                packet = sock.recv(PACKET_SIZE + 1)
            except BlockingIOError:
                continue
            except OSError as exc:
                errors += 1
                event("receive_error", error=getattr(exc, "winerror", None) or exc.errno or 0)
                continue
            arrived = time.monotonic_ns()
            reply = read_pong(packet, key, session)
            if reply is None:
                continue
            item, server_time = reply
            started = pending.pop(item, None)
            if started is None:
                continue
            if arrived - started >= TIMEOUT_NS:
                timed_out += 1
                event("timeout", item)
                continue
            rtt = (arrived - started) // 1000
            samples.append(rtt)
            event("reply", item, rtt, server_time)
    except KeyboardInterrupt:
        print("\nInterrupted.", flush=True)
    print_summary(sent, samples, timed_out, len(pending), errors)


def unicast_ipv4(value):
    try:
        address = ipaddress.IPv4Address(value)
        if 0 < address.packed[0] < 224:
            return str(address)
    except ValueError:
        pass
    raise argparse.ArgumentTypeError("use a unicast IPv4 address")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("address", type=unicast_ipv4)
    parser.add_argument("--port", default=33123, type=int)
    parser.add_argument("--key-file", default=Path("probe-key.txt"), type=Path)
    parser.add_argument("--seconds", default=60, type=int)
    default_log = f"udp-probe-{time.strftime('%Y%m%d-%H%M%S')}-{os.getpid()}.tsv"
    parser.add_argument("--log", default=Path(default_log), type=Path)
    args = parser.parse_args()

    if not 1 <= args.port <= 65535 or args.seconds <= 0:
        parser.error("use a port from 1 through 65535 and a positive duration")
    try:
        encoded = args.key_file.read_text(encoding="ascii").strip()
        key = bytes.fromhex(encoded)
        if len(encoded) != 64 or len(key) != 32:
            raise ValueError()
    except (OSError, ValueError):
        parser.error("the key file must contain exactly 64 hexadecimal characters")

    try:
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
            sock.connect((args.address, args.port))
            sock.setblocking(False)
            with args.log.open("x", encoding="utf-8", newline="") as log:
                run(sock, key, args.seconds, log)
    except OSError as exc:
        parser.exit(1, f"{exc}\n")
    print(f"TSV: {args.log.resolve()}")


if __name__ == "__main__":
    main()
