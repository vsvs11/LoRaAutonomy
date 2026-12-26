#!/usr/bin/env python3
# Copyright 2026 vsvs11
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#     http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.
"""
LoRaAutonomy Unified Data Transfer CLI (lora_xfer.py)

Capabilities:
  - send      : Send any file (1-hop bulk/mhop or multi-hop via Wi-Fi TCP relays)
                with auto-compression (raw/zlib/gzip/bz2/lzma/brotli/webp-ll),
                optional image resize & N-level grayscale quantization, live
                progress bar (rate, ETA, RSSI/SNR, retries), and CSV telemetry.
  - recv      : Receive a file on a serial-connected node (1-hop or multi-hop),
                verify CRC-8 per UART chunk, decompress if wrapped, check SHA-256.
  - compress  : Benchmark & pick the smallest lossless codec for any file/image.
  - probe     : Check local UART, remote Wi-Fi CLI/OTA ports, and LoRa mesh status.
  - ota       : Push firmware .bin over Wi-Fi HTTP OTA (:2324) with Expect fix.
"""

from __future__ import annotations

import argparse
import bz2
import csv
import gzip
import hashlib
import io
import json
import lzma
import os
import socket
import struct
import sys
import time
import urllib.request
import zlib
from pathlib import Path
from typing import Optional

try:
    import serial  # type: ignore
except ImportError:
    serial = None

try:
    import brotli  # type: ignore
except ImportError:
    brotli = None

try:
    from PIL import Image  # type: ignore
except ImportError:
    Image = None

# Optional compact envelope header for auto-compressed payloads
# Magic: b"LXF1" + codec_id(1B) + orig_len(4B LE) + sha256_prefix(4B)
ENVELOPE_MAGIC = b"LXF1"
CODEC_IDS = {
    "raw": 0,
    "zlib": 1,
    "gzip": 2,
    "bz2": 3,
    "lzma": 4,
    "brotli": 5,
    "webp-ll": 6,
}
ID_TO_CODEC = {v: k for k, v in CODEC_IDS.items()}


def crc8_smbus(data: bytes) -> int:
    c = 0
    for b in data:
        c ^= b
        for _ in range(8):
            c = ((c << 1) ^ 0x07) & 0xFF if (c & 0x80) else (c << 1) & 0xFF
    return c


def parse_size(s: str) -> tuple[int, int]:
    parts = s.lower().split("x")
    if len(parts) != 2:
        raise argparse.ArgumentTypeError("Use WxH format, e.g. 64x64 or 128x128")
    w, h = int(parts[0]), int(parts[1])
    if w <= 0 or h <= 0:
        raise argparse.ArgumentTypeError("Width and height must be positive")
    return w, h


def preprocess_image(
    path: Path, resize: Optional[tuple[int, int]], gray_levels: Optional[int]
) -> tuple[bytes, Optional["Image.Image"]]:
    if Image is None:
        raise RuntimeError("Pillow (PIL) is required for --resize / --gray-levels")
    im = Image.open(path)
    if gray_levels is not None:
        im = im.convert("L")
    if resize is not None:
        im = im.resize(resize, Image.Resampling.LANCZOS)
    if gray_levels is not None:
        levels = max(2, min(256, gray_levels))
        step = 256.0 / levels
        lut = [round(min(levels - 1, int(i / step)) * 255 / (levels - 1)) for i in range(256)]
        im = im.point(lut)
    buf = io.BytesIO()
    if gray_levels is not None and gray_levels <= 16:
        bits = 2 if gray_levels <= 4 else 4
        im.convert("P", palette=Image.Palette.ADAPTIVE, colors=gray_levels).save(
            buf, format="PNG", optimize=True, bits=bits
        )
    else:
        im.save(buf, format="PNG", optimize=True)
    return buf.getvalue(), im


def compress_best(
    data: bytes, mode: str = "auto", img: Optional["Image.Image"] = None
) -> tuple[str, bytes]:
    if mode == "none" or mode == "raw":
        return "raw", data

    candidates: list[tuple[str, bytes]] = [("raw", data)]

    if mode in ("auto", "zlib"):
        candidates.append(("zlib", zlib.compress(data, 9)))
    if mode in ("auto", "gzip"):
        candidates.append(("gzip", gzip.compress(data, 9)))
    if mode in ("auto", "bz2"):
        candidates.append(("bz2", bz2.compress(data, 9)))
    if mode in ("auto", "lzma"):
        candidates.append(
            ("lzma", lzma.compress(data, format=lzma.FORMAT_XZ, preset=9 | lzma.PRESET_EXTREME))
        )
    if mode in ("auto", "brotli") and brotli is not None:
        candidates.append(("brotli", brotli.compress(data, quality=11)))
    if mode in ("auto", "webp-ll") and img is not None and Image is not None:
        try:
            wb = io.BytesIO()
            img.save(wb, format="WEBP", lossless=True, quality=100, method=6)
            candidates.append(("webp-ll", wb.getvalue()))
        except Exception:
            pass

    if mode != "auto":
        for name, blob in candidates:
            if name == mode:
                return name, blob
        raise RuntimeError(f"Codec '{mode}' is not available in this environment")

    candidates.sort(key=lambda x: len(x[1]))
    return candidates[0]


def wrap_envelope(codec: str, orig_data: bytes, payload: bytes) -> bytes:
    if codec == "raw":
        return payload
    digest4 = hashlib.sha256(orig_data).digest()[:4]
    hdr = ENVELOPE_MAGIC + struct.pack("<BI", CODEC_IDS[codec], len(orig_data)) + digest4
    return hdr + payload


def unwrap_envelope(blob: bytes) -> tuple[str, bytes, bool]:
    """Return (codec_name, decoded_bytes, sha_prefix_ok)."""
    if len(blob) < 13 or blob[:4] != ENVELOPE_MAGIC:
        return "raw", blob, True
    codec_id, orig_len = struct.unpack("<BI", blob[4:9])
    digest4 = blob[9:13]
    payload = blob[13:]
    codec = ID_TO_CODEC.get(codec_id, "raw")
    if codec == "zlib":
        out = zlib.decompress(payload)
    elif codec == "gzip":
        out = gzip.decompress(payload)
    elif codec == "bz2":
        out = bz2.decompress(payload)
    elif codec == "lzma":
        out = lzma.decompress(payload)
    elif codec == "brotli":
        if brotli is None:
            raise RuntimeError("brotli is required to decode this payload")
        out = brotli.decompress(payload)
    elif codec == "webp-ll":
        out = payload  # valid standalone lossless WebP
        return codec, out, True
    else:
        out = payload
    ok = (len(out) == orig_len) and (hashlib.sha256(out).digest()[:4] == digest4)
    return codec, out, ok


def fmt_progress(seq: int, total: int, elapsed: float, retries: int, rssi: int, snr: float) -> str:
    pct = 100.0 * (seq + 1) / max(1, total)
    rate = ((seq + 1) * 190) / max(0.001, elapsed)
    eta = max(0.0, (total - seq - 1) * (elapsed / max(1, seq + 1)))
    bar_w = 20
    filled = int(bar_w * (seq + 1) / max(1, total))
    bar = "#" * filled + "-" * (bar_w - filled)
    return (
        f"\r[{bar}] {pct:5.1f}% ({seq+1}/{total}) "
        f"{rate:6.0f} B/s | ETA {eta:5.1f}s | ret={retries} | "
        f"RSSI={rssi} SNR={snr:+.1f} dB"
    )


def cmd_compress(args: argparse.Namespace) -> int:
    src = Path(args.file)
    raw = src.read_bytes()
    img = None
    if args.resize or args.gray_levels:
        raw, img = preprocess_image(src, args.resize, args.gray_levels)
    elif Image is not None and src.suffix.lower() in (".png", ".jpg", ".jpeg", ".bmp", ".webp"):
        try:
            img = Image.open(src)
        except Exception:
            img = None

    print(f"Input: {src.name} ({len(raw)} B, sha256={hashlib.sha256(raw).hexdigest()[:16]})")
    modes = ["raw", "zlib", "gzip", "bz2", "lzma"]
    if brotli is not None:
        modes.append("brotli")
    if img is not None:
        modes.append("webp-ll")

    rows = []
    for m in modes:
        name, blob = compress_best(raw, mode=m, img=img)
        rows.append((len(blob), name, blob))
    rows.sort(key=lambda x: x[0])

    print(f"{'Codec':10s} {'Bytes':>8s} {'Chunks':>7s} {'1-hop':>8s} {'2-hop':>8s} {'Ratio':>8s}")
    print("-" * 56)
    for sz, name, _ in rows:
        ch = (sz + 189) // 190
        print(f"{name:10s} {sz:8d} {ch:7d} {sz/1759.0:7.2f}s {sz/820.0:7.2f}s {100.0*sz/len(raw):7.1f}%")

    best_sz, best_name, best_blob = rows[0]
    if args.out:
        out_p = Path(args.out)
        if args.envelope and best_name not in ("raw", "webp-ll"):
            out_p.write_bytes(wrap_envelope(best_name, raw, best_blob))
        else:
            out_p.write_bytes(best_blob)
        print(f"\nSaved best ({best_name}) -> {out_p} ({out_p.stat().st_size} B)")
    return 0


def cmd_probe(args: argparse.Namespace) -> int:
    print("=== LoRaAutonomy Bench Probe ===")
    for target in args.wifi:
        host, _, port_s = target.partition(":")
        cli_port = int(port_s) if port_s else 2323
        ota_port = cli_port + 1
        statuses = []
        for p in (cli_port, ota_port):
            try:
                with socket.create_connection((host, p), timeout=1.5):
                    statuses.append(f":{p}=OPEN")
            except OSError:
                statuses.append(f":{p}=CLOSED")
        print(f"  Wi-Fi {host:15s} -> {' '.join(statuses)}")

    if args.port:
        if serial is None:
            print("  UART  SKIP (pyserial not installed)")
        else:
            try:
                s = serial.Serial(args.port, args.baud, timeout=0.2)
                s.write(b"\n\nstatus\n")
                t0 = time.time()
                out = ""
                while time.time() - t0 < 2.0:
                    d = s.read(2048)
                    if d:
                        out += d.decode("utf-8", "ignore")
                print(f"  UART  {args.port} @ {args.baud}:")
                for ln in out.splitlines():
                    ln = ln.strip()
                    if ln and not ln.startswith("lora>"):
                        print(f"    {ln}")
                if args.mesh_ping:
                    s.write(b"\ncmd all status\n")
                    t0 = time.time()
                    mout = ""
                    while time.time() - t0 < 6.0:
                        d = s.read(2048)
                        if d:
                            mout += d.decode("utf-8", "ignore")
                    print("  LoRa Mesh Ping (cmd all status):")
                    for ln in mout.splitlines():
                        if "CMD RESP" in ln or "Queued" in ln:
                            print(f"    {ln.strip()}")
                s.close()
            except Exception as exc:
                print(f"  UART  {args.port} ERROR: {exc}")
    return 0


def cmd_ota(args: argparse.Namespace) -> int:
    fw = Path(args.firmware)
    if not fw.exists():
        print(f"ERROR: firmware file not found: {fw}", file=sys.stderr)
        return 1
    data = fw.read_bytes()
    url = f"http://{args.host}:{args.port}/ota"
    print(f"Uploading {fw.name} ({len(data)} B) -> {url} ...")
    req = urllib.request.Request(
        url,
        data=data,
        method="POST",
        headers={
            "Content-Type": "application/octet-stream",
            "Content-Length": str(len(data)),
            "Expect": "",
        },
    )
    t0 = time.time()
    try:
        with urllib.request.urlopen(req, timeout=args.timeout) as resp:
            body = resp.read().decode("utf-8", "ignore").strip()
            dt = time.time() - t0
            print(f"HTTP {resp.status} ({dt:.2f}s, {len(data)/dt/1024:.1f} KB/s): {body}")
            return 0 if resp.status == 200 else 1
    except Exception as exc:
        print(f"OTA FAILED: {exc}", file=sys.stderr)
        return 1


def _open_relays(relays: list[str], total: int, src_id: int, dst_id: int, pwr: int) -> list[socket.socket]:
    socks: list[socket.socket] = []
    # relays format: "host:port:node_id"
    parsed = []
    for r in relays:
        parts = r.split(":")
        if len(parts) != 3:
            raise ValueError(f"Invalid relay spec '{r}', expected host:port:node_id")
        parsed.append((parts[0], int(parts[1]), int(parts[2])))

    for idx, (host, port, nid) in enumerate(parsed):
        prev_id = src_id if idx == 0 else parsed[idx - 1][2]
        next_id = dst_id if idx == len(parsed) - 1 else parsed[idx + 1][2]
        sock = socket.create_connection((host, port), timeout=5)
        sock.settimeout(2.0)
        banner = sock.recv(1024).decode("ascii", "ignore")
        if "lora>" not in banner:
            sock.close()
            raise RuntimeError(f"Relay {nid} ({host}:{port}) is busy or not ready")
        cmd = f"mhop relay {total} {prev_id} {next_id} {pwr}\n"
        sock.sendall(cmd.encode())
        print(f"Relay {nid} ({host}:{port}): {cmd.strip()}", flush=True)
        socks.append(sock)
    if socks:
        time.sleep(1.2)
    return socks


def cmd_send(args: argparse.Namespace) -> int:
    if serial is None:
        print("ERROR: pyserial is required (pip install pyserial)", file=sys.stderr)
        return 1
    src = Path(args.file)
    orig = src.read_bytes()
    img = None
    if args.resize or args.gray_levels:
        orig, img = preprocess_image(src, args.resize, args.gray_levels)
    elif Image is not None and src.suffix.lower() in (".png", ".jpg", ".jpeg", ".bmp", ".webp"):
        try:
            img = Image.open(src)
        except Exception:
            img = None

    codec, compressed = compress_best(orig, mode=args.compress, img=img)
    payload = wrap_envelope(codec, orig, compressed) if args.envelope else compressed
    total = len(payload)
    chunk_sz = 200 if args.proto == "bulk" else 190
    chunks = (total + chunk_sz - 1) // chunk_sz
    sha_tx = hashlib.sha256(payload).hexdigest()

    print(
        f"TX {src.name}: orig={len(orig)} B -> codec={codec} payload={total} B "
        f"({chunks}x{chunk_sz}B) proto={args.proto} pwr={args.pwr} dBm"
    )
    print(f"SHA256(payload): {sha_tx}")

    relay_socks: list[socket.socket] = []
    if args.proto == "mhop" and args.relay:
        relay_socks = _open_relays(args.relay, total, args.src_id, args.dst_id, args.pwr)
        first_hop = int(args.relay[0].split(":")[2])
    else:
        first_hop = args.dst_id

    s = serial.Serial(args.port, args.baud, timeout=0.05)
    s.write(b"\n")
    time.sleep(0.15)
    s.reset_input_buffer()

    if args.proto == "bulk":
        cmd = f"bulk tx {total} {args.pwr} {args.bw}\n"
        ready_tok = "BULK_TX_READY"
        line_pfx = "TX "
        done_tok = "BULK_TX_DONE"
    else:
        cmd = f"mhop tx {total} {first_hop} {args.pwr}\n"
        ready_tok = "MHOP_TX_READY"
        line_pfx = "MX "
        done_tok = "MHOP_TX_DONE"

    s.write(cmd.encode())
    buf = ""
    t_r = time.time()
    ready = False
    while time.time() - t_r < 10.0:
        d = s.read(2048)
        if d:
            buf += d.decode("ascii", "ignore")
            if ready_tok in buf:
                ready = True
                buf = ""
                break
    if not ready:
        s.close()
        for sk in relay_socks:
            sk.close()
        print(f"ERROR: timed out waiting for {ready_tok}", file=sys.stderr)
        return 1

    rows = []
    total_retries = 0
    t_start = time.time()
    ok = 0
    try:
        for seq in range(chunks):
            chunk = payload[seq * chunk_sz : (seq + 1) * chunk_sz]
            if args.proto == "bulk":
                s.write(chunk)
            else:
                s.write(chunk.hex().encode() + b"\n")
            s.flush()

            t_w = time.time()
            got = False
            while time.time() - t_w < args.chunk_timeout:
                d = s.read(2048)
                if not d:
                    continue
                buf += d.decode("ascii", "ignore")
                while "\n" in buf:
                    ln, buf = buf.split("\n", 1)
                    ln = ln.strip()
                    if ln.startswith(f"{line_pfx}{seq} "):
                        p = ln.split()
                        ret = int(p[3])
                        rssi = int(p[4])
                        snr = int(p[5]) / 10.0
                        dt_ms = int(p[6])
                        total_retries += ret
                        ok += 1
                        rows.append((seq, len(chunk), ret, rssi, snr, dt_ms))
                        sys.stdout.write(fmt_progress(seq, chunks, time.time() - t_start, total_retries, rssi, snr))
                        sys.stdout.flush()
                        got = True
                        break
                    elif done_tok in ln or "ERR" in ln:
                        print(f"\nNODE: {ln}")
                        got = True
                        break
                if got:
                    break
            if not got:
                print(f"\nTIMEOUT at seq={seq}")
                break
    finally:
        s.close()
        for sk in relay_socks:
            try:
                sk.close()
            except Exception:
                pass

    elapsed = time.time() - t_start
    print(f"\nDONE: {ok}/{chunks} chunks in {elapsed:.2f}s ({total/max(0.001,elapsed):.1f} B/s), retries={total_retries}")
    if args.csv:
        with open(args.csv, "w", newline="") as f:
            w = csv.writer(f)
            w.writerow(["seq", "len", "retries", "ack_rssi", "ack_snr", "dt_ms"])
            w.writerows(rows)
        print(f"CSV telemetry saved -> {args.csv}")
    return 0 if ok == chunks else 1


def cmd_recv(args: argparse.Namespace) -> int:
    if serial is None:
        print("ERROR: pyserial is required (pip install pyserial)", file=sys.stderr)
        return 1
    chunk_sz = 200 if args.proto == "bulk" else 190
    s = serial.Serial(args.port, args.baud, timeout=0.1)
    s.write(b"\n")
    time.sleep(0.15)
    s.reset_input_buffer()
    if args.proto == "bulk":
        s.write(f"bulk rx {args.bytes} {args.pwr} {args.bw}\n".encode())
        ready_tok, done_tok = "BULK_RX_READY", "BULK_RX_DONE"
    else:
        s.write(f"mhop rx {args.bytes} {args.prev_id} {args.pwr}\n".encode())
        ready_tok, done_tok = "MHOP_RX_READY", "MHOP_RX_DONE"

    data = bytearray()
    buf = ""
    uart_retries = 0
    rssi_list: list[int] = []
    snr_list: list[float] = []
    t0 = time.time()
    done = False

    while time.time() - t0 < args.timeout:
        d = s.read(4096)
        if not d:
            continue
        buf += d.decode("ascii", "ignore")
        while "\n" in buf:
            ln, buf = buf.split("\n", 1)
            ln = ln.strip()
            if ln.startswith(ready_tok):
                print(ln, flush=True)
            elif ln.startswith("B") and ln.count(":") == 5:
                parts = ln[1:].split(":")
                try:
                    seq = int(parts[0], 16)
                    clen = int(parts[1], 16)
                    ucrc = int(parts[2], 16)
                    rssi = int(parts[3])
                    snr = int(parts[4]) / 10.0
                    raw = bytes.fromhex(parts[5])
                    if len(raw) == clen and crc8_smbus(raw) == ucrc:
                        s.write(b"K")
                        if len(data) == seq * chunk_sz:
                            data.extend(raw)
                            rssi_list.append(rssi)
                            snr_list.append(snr)
                    else:
                        s.write(b"R")
                        uart_retries += 1
                except Exception:
                    s.write(b"R")
                    uart_retries += 1
            elif ln.startswith(done_tok):
                avg_r = sum(rssi_list) / len(rssi_list) if rssi_list else 0.0
                avg_s = sum(snr_list) / len(snr_list) if snr_list else 0.0
                print(f"{ln} uart_retries={uart_retries} avg_rssi={avg_r:.2f} avg_snr={avg_s:.2f}", flush=True)
                done = True
                break
        if done:
            break
    s.close()

    out_bytes = bytes(data)
    if args.unwrap:
        codec, out_bytes, ok = unwrap_envelope(out_bytes)
        print(f"Unwrap: codec={codec} len={len(out_bytes)} sha_prefix_ok={ok}")
    Path(args.out).write_bytes(out_bytes)
    print(f"Saved {len(out_bytes)} B -> {args.out} (sha256={hashlib.sha256(out_bytes).hexdigest()})")
    return 0 if len(data) == args.bytes else 1


def build_parser() -> argparse.ArgumentParser:
    p = argparse.ArgumentParser(
        prog="lora_xfer",
        description="LoRaAutonomy Unified Data Transfer, Compression, Probe & OTA CLI",
    )
    sub = p.add_subparsers(dest="cmd", required=True)

    pc = sub.add_parser("compress", help="Benchmark and pick best lossless compression for any file/image")
    pc.add_argument("file", help="Input file path")
    pc.add_argument("--resize", type=parse_size, help="Optional image resize WxH (e.g. 64x64)")
    pc.add_argument("--gray-levels", type=int, help="Optional grayscale quantization (e.g. 4 or 8)")
    pc.add_argument("--envelope", action="store_true", help="Wrap with LXF1 auto-decode header")
    pc.add_argument("-o", "--out", help="Write winning compressed file to path")
    pc.set_defaults(func=cmd_compress)

    pp = sub.add_parser("probe", help="Probe UART node, Wi-Fi CLI/OTA ports, and LoRa mesh")
    pp.add_argument("--port", default="/dev/ttyUSB0", help="Local serial port")
    pp.add_argument("--baud", type=int, default=115200)
    pp.add_argument("--wifi", nargs="*", default=["192.168.3.45:2323", "192.168.3.46:2323"])
    pp.add_argument("--mesh-ping", action="store_true", help="Also run 'cmd all status' over LoRa")
    pp.set_defaults(func=cmd_probe)

    po = sub.add_parser("ota", help="Push firmware .bin over Wi-Fi HTTP OTA (:2324)")
    po.add_argument("host", help="Node IP address")
    po.add_argument("firmware", help="Path to firmware.bin")
    po.add_argument("--port", type=int, default=2324)
    po.add_argument("--timeout", type=int, default=90)
    po.set_defaults(func=cmd_ota)

    ps = sub.add_parser("send", help="Send a file over LoRa (1-hop or multi-hop)")
    ps.add_argument("file", help="File to transmit")
    ps.add_argument("--port", default="/dev/ttyUSB0")
    ps.add_argument("--baud", type=int, default=115200)
    ps.add_argument("--proto", choices=["bulk", "mhop"], default="mhop")
    ps.add_argument("--src-id", type=int, default=244)
    ps.add_argument("--dst-id", type=int, default=161)
    ps.add_argument("--relay", action="append", default=[], help="Relay node host:port:node_id (repeatable)")
    ps.add_argument("--pwr", type=int, default=10)
    ps.add_argument("--bw", type=int, default=500, choices=[125, 250, 500])
    ps.add_argument("--compress", default="auto", choices=["none", "raw", "auto", "zlib", "gzip", "bz2", "lzma", "brotli", "webp-ll"])
    ps.add_argument("--envelope", action="store_true", help="Wrap compressed payload with LXF1 header")
    ps.add_argument("--resize", type=parse_size, help="Optional image resize WxH")
    ps.add_argument("--gray-levels", type=int, help="Optional grayscale levels (e.g. 4 or 8)")
    ps.add_argument("--chunk-timeout", type=float, default=22.0)
    ps.add_argument("--csv", help="Save per-chunk CSV telemetry")
    ps.set_defaults(func=cmd_send)

    pr = sub.add_parser("recv", help="Receive a file on a serial-connected node")
    pr.add_argument("bytes", type=int, help="Expected payload bytes")
    pr.add_argument("out", help="Output file path")
    pr.add_argument("--port", default="/dev/serial0")
    pr.add_argument("--baud", type=int, default=115200)
    pr.add_argument("--proto", choices=["bulk", "mhop"], default="mhop")
    pr.add_argument("--prev-id", type=int, default=244)
    pr.add_argument("--pwr", type=int, default=10)
    pr.add_argument("--bw", type=int, default=500, choices=[125, 250, 500])
    pr.add_argument("--timeout", type=float, default=240.0)
    pr.add_argument("--unwrap", action="store_true", help="Auto-decode LXF1 envelope")
    pr.set_defaults(func=cmd_recv)

    return p


def main(argv: Optional[list[str]] = None) -> int:
    parser = build_parser()
    args = parser.parse_args(argv)
    return args.func(args)


if __name__ == "__main__":
    raise SystemExit(main())
