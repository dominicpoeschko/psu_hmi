#!/usr/bin/env python3
"""CAN bring-up check of the PSU front panel: frames to 0x7F0 come back on 0x7F1 with the same data
(src/main.cpp, CanPingId / CanPongId). Stdlib only (SocketCAN through socket.AF_CAN).

    sudo tools/can/setup.sh (kvasir_work root) once; 500 kbit/s = CANConfig
    tools/can_ping.py [--iface can0] [--count 100] [--timeout 0.1]

Prints round trips and losses; exit 0 when every ping was answered with its own data.
"""

import argparse
import os
import socket
import struct
import sys
import time

PING, PONG = 0x7F0, 0x7F1
FMT = "=IB3x8s"   # struct can_frame: id, dlc, pad, data


def main() -> int:
    ap = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--iface", default="can0")
    ap.add_argument("--count", type=int, default=100)
    ap.add_argument("--timeout", type=float, default=0.1,
                    help="seconds to wait for each answer")
    args = ap.parse_args()

    s = socket.socket(socket.AF_CAN, socket.SOCK_RAW, socket.CAN_RAW)
    s.setsockopt(socket.SOL_CAN_RAW, socket.CAN_RAW_FILTER,
                 struct.pack("=II", PONG, socket.CAN_SFF_MASK))
    s.bind((args.iface,))

    ok = lost = wrong = 0
    rtts = []
    for i in range(args.count):
        n = i % 9   # every length 0..8
        data = os.urandom(n)
        s.send(struct.pack(FMT, PING, n, data.ljust(8, b"\0")))
        t0 = time.perf_counter()
        s.settimeout(args.timeout)
        try:
            frame = s.recv(16)
        except socket.timeout:
            lost += 1
            print(f"ping {i}: no answer within {args.timeout * 1000:.0f} ms")
            continue
        rtts.append((time.perf_counter() - t0) * 1000)
        can_id, dlc, payload = struct.unpack(FMT, frame)
        if (can_id & socket.CAN_SFF_MASK) != PONG or payload[:dlc] != data:
            wrong += 1
            print(
                f"ping {i}: sent {data.hex()} got id {can_id:#x} {payload[:dlc].hex()}")
        else:
            ok += 1

    print(f"{ok}/{args.count} answered correctly, {lost} lost, {wrong} wrong", end="")
    if rtts:
        rtts.sort()
        print(
            f"; round trip min {rtts[0]:.2f} / median {rtts[len(rtts) // 2]:.2f} / max {rtts[-1]:.2f} ms")
    else:
        print()
    return 0 if ok == args.count else 1


if __name__ == "__main__":
    sys.exit(main())
