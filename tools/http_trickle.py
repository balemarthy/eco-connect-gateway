#!/usr/bin/env python3
"""Slow HTTP client: sends a valid request one byte at a time.

Reproduces the slow-client watchdog reset described in
docs/teaching/21-bug-slow-http-client-resets-the-board.md.
Use it only against your own board on your own network.

    python3 tools/http_trickle.py 192.168.1.50             # one byte every 2.5 s
    python3 tools/http_trickle.py 192.168.1.50 --gap 1.0   # faster, still "slow"

What to expect with the code at commit c519987 (bug present):
    the board's console prints "[E][sup] task http missed" about 8 s in,
    then the watchdog resets the board 1.4-3.8 s later; this script sees
    the connection die (reset or timeout) instead of an answer.
With the fix proposed in note 21:
    the board answers "408 Request Timeout" after about 5 s and stays up.
"""
import argparse
import select
import socket
import time

REQUEST = b"GET /status HTTP/1.1\r\nHost: board\r\n\r\n"


def main() -> int:
    ap = argparse.ArgumentParser(description="send an HTTP request one byte at a time")
    ap.add_argument("host")
    ap.add_argument("--port", type=int, default=80)
    ap.add_argument("--gap", type=float, default=2.5,
                    help="seconds between bytes; keep it below the board's 3 s receive timeout")
    a = ap.parse_args()

    t0 = time.monotonic()
    now = lambda: time.monotonic() - t0          # noqa: E731
    s = socket.create_connection((a.host, a.port), timeout=10)
    print(f"{now():6.1f} s  connected to {a.host}:{a.port}, {len(REQUEST)} bytes to send")
    try:
        for i, byte in enumerate(REQUEST):
            ready, _, _ = select.select([s], [], [], 0)
            if ready:                             # the board answered or closed early
                break
            s.sendall(bytes([byte]))
            print(f"{now():6.1f} s  sent byte {i + 1}/{len(REQUEST)}", flush=True)
            if i + 1 < len(REQUEST):
                time.sleep(a.gap)
        s.settimeout(15)
        answer = s.recv(2048)
        if answer:
            first = answer.split(b"\r\n", 1)[0].decode(errors="replace")
            print(f"{now():6.1f} s  answer: {first}")
        else:
            print(f"{now():6.1f} s  board closed the connection without an answer")
    except OSError as e:
        print(f"{now():6.1f} s  connection ended: {e}")
    finally:
        s.close()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
