#!/usr/bin/env python3
"""Build an Eco-Connect serial-protocol frame (app/proto/serial_protocol.h).

    '$'  BODY  '*'  CS_HI CS_LO  CR LF
    BODY = inner packet "OP TYPE LL VALUE", with '$', '*', '/', CR and LF
           sent as '/' followed by the byte itself
    CS   = one's complement of the 8-bit sum of the inner packet bytes

Examples:
    python3 tools/proto_frame.py GET S temp              -> $GET S 04 temp*52
    python3 tools/proto_frame.py SET S interval 5000     -> $SET S 0D interval 5000*A2
    python3 tools/proto_frame.py PING N                  -> $PING N 00 *C3

Checked against the C encoder (proto_build_frame) for the frames listed in
docs/teaching/20-serial-protocol-the-second-door.md, escaping included.
"""
import sys

ESCAPED = b"$*/\r\n"


def frame(op: str, typ: str, value: str = "") -> bytes:
    v = value.encode()
    if len(v) > 200:                                  # PROTO_VALUE_MAX
        raise ValueError("value longer than 200 bytes")
    inner = f"{op} {typ} {len(v):02X} ".encode() + v
    cs = (~sum(inner)) & 0xFF
    body = b"".join(b"/" + bytes([c]) if c in ESCAPED else bytes([c]) for c in inner)
    return b"$" + body + b"*" + f"{cs:02X}".encode() + b"\r\n"


def main() -> int:
    if len(sys.argv) < 3:
        print(__doc__)
        return 1
    sys.stdout.write(frame(sys.argv[1], sys.argv[2], " ".join(sys.argv[3:])).decode())
    return 0


if __name__ == "__main__":
    sys.exit(main())
