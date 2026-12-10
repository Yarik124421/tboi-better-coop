"""Run a Better Coop UDP probe endpoint on a server you control."""

import argparse
import hashlib
import hmac
import socket
import struct
import time
from pathlib import Path

HEADER = struct.Struct("!8sQQQ")
MAC_SIZE = hashlib.sha256().digest_size
PACKET_SIZE = HEADER.size + MAC_SIZE
REPLIES_PER_SECOND = 120


def sign(key, header):
    return header + hmac.digest(key, header, "sha256")


def serve(bind, port, key, log):
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as server:
        server.bind((bind, port))
        print(f"Better Coop UDP probe listening on {bind}:{server.getsockname()[1]}", flush=True)
        print("utc_us\tsession\tsequence\tevent", file=log, flush=True)
        tokens = float(REPLIES_PER_SECOND)
        last = time.monotonic()
        while True:
            packet, peer = server.recvfrom(PACKET_SIZE + 1)
            received_at = time.time_ns() // 1000
            if len(packet) != PACKET_SIZE or not packet.startswith(b"BCP1PING"):
                continue
            header, tag = packet[:HEADER.size], packet[HEADER.size:]
            if not hmac.compare_digest(hmac.digest(key, header, "sha256"), tag):
                continue
            _, session, sequence, client_time = HEADER.unpack(header)
            if not sequence or abs(received_at - client_time) > 120_000_000:
                continue

            now = time.monotonic()
            tokens = min(REPLIES_PER_SECOND, tokens + (now - last) * REPLIES_PER_SECOND)
            last = now
            if tokens < 1:
                event = "rate_limited"
            else:
                tokens -= 1
                try:
                    server.sendto(sign(key, HEADER.pack(b"BCP1PONG", session, sequence, received_at)), peer)
                    event = "replied"
                except OSError:
                    event = "send_error"
            print(f"{received_at}\t{session:016x}\t{sequence}\t{event}", file=log, flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bind", default="0.0.0.0")
    parser.add_argument("--port", default=33123, type=int)
    parser.add_argument("--key-file", type=Path, required=True)
    parser.add_argument("--log", type=Path, default=Path("probe-server.tsv"))
    args = parser.parse_args()
    try:
        encoded = args.key_file.read_text(encoding="ascii").strip()
        key = bytes.fromhex(encoded)
        if len(encoded) != 64 or len(key) != 32:
            raise ValueError()
    except (OSError, ValueError):
        parser.error("the key file must contain exactly 64 hexadecimal characters")
    if not 1 <= args.port <= 65535:
        parser.error("the port must be between 1 and 65535")
    try:
        with args.log.open("a", encoding="utf-8") as log:
            serve(args.bind, args.port, key, log)
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
