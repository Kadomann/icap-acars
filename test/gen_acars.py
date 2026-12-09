#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Generate ACARS test audio (8 kHz mono WAV): MSK 2400 bit/s, 1200/2400 Hz tones, as it comes out of an
AM receiver.  Options add noise, a band-pass like the radio's AF path, and a sample-rate error.

  gen_acars.py out.wav [--snr DB] [--bp LO HI] [--ppm PPM] [--msgs N] [--seed S]
"""
import argparse
import numpy as np
import scipy.io.wavfile as wavfile
import scipy.signal as sig

FS = 8000
BAUD = 2400


def crc16(data):
    crc = 0
    for c in data:
        crc ^= c
        for _ in range(8):
            crc = (crc >> 1) ^ 0x8408 if crc & 1 else crc >> 1
    return crc


def odd(c):
    c &= 0x7F
    return c | (0x80 if bin(c).count("1") % 2 == 0 else 0)


def block(mode, reg, label, bid, msgno, flight, text, ack="!"):
    """Bytes from SOH+1 up to and including ETX, with parity, + 2 CRC bytes."""
    reg = reg.rjust(7, ".")
    body = mode + reg + ack + label + bid
    b = [odd(ord(c)) for c in body]
    b.append(odd(0x02))  # STX
    payload = (msgno + flight.ljust(6) if bid.isdigit() else "") + text
    b += [odd(ord(c)) for c in payload]
    b.append(odd(0x03))  # ETX
    crc = crc16(b)
    return b + [crc & 0xFF, crc >> 8]


def frame_bits(blk):
    data = [0xFF] * 16 + [odd(ord("+")), odd(ord("*")), 0x16, 0x16, 0x01] + blk + [0x7F]
    bits = []
    for byte in data:
        for i in range(8):  # LSB first
            bits.append((byte >> i) & 1)
    return bits


def msk(bits, fs):
    """Continuous-phase FSK at exactly 2400 bit/s, sampled at fs.  ACARS MSK as measured on real
    recordings: the tone of a bit is 2400 Hz when it equals the previous bit, 1200 Hz when it differs
    (so the all-ones pre-key is a steady 2400 Hz tone)."""
    tones = []
    prev = 1
    for b in bits:
        tones.append(2400.0 if b == prev else 1200.0)
        prev = b
    tones = np.array(tones)
    # phase at each bit start
    ph0 = np.concatenate([[0.0], np.cumsum(2 * np.pi * tones / BAUD)])
    n = int(len(bits) / BAUD * fs)
    t = np.arange(n) / fs
    k = np.minimum((t * BAUD).astype(int), len(bits) - 1)
    ph = ph0[k] + 2 * np.pi * tones[k] * (t - k / BAUD)
    return np.sin(ph)


def adsc_basic(lat, lon, alt_ft):
    """ADS-C basic report group (tag 7): lat 21 bit, lon 21 bit (180/2^20 deg), alt 16 bit (4 ft), time 15, FOM 7."""
    la = round(lat * (1 << 20) / 180) & 0x1FFFFF
    lo = round(lon * (1 << 20) / 180) & 0x1FFFFF
    al = (alt_ft // 4) & 0xFFFF
    v = (la << 59) | (lo << 38) | (al << 22) | (1234 << 7) | 0x25
    return "07" + "%020X" % v + "1A2B"


MSGS = [
    ("2", "D-AIXA", "H1", "3", "M01A", "LH0400", "POSN50038E008341,TOBAK,123456,350,ROBEN,124500,,M45,24010,190"),
    ("2", "D-ABYC", "16", "5", "M02A", "LH0480", "N 50.123,E  8.456,350,M45"),
    ("2", "HB-JNA", "B6", "7", "M03A", "LX0016", "/FRAEXYA.ADS..HB-JNA" + adsc_basic(50.5, -8.25, 36000)),
    ("2", "F-GTAE", "QQ", "2", "M04A", "AF7728", "LFPGEDDF1234"),
    ("2", "G-EUUA", "_\x7f", "A", "", "", ""),
]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("out")
    ap.add_argument("--snr", type=float, default=None, help="SNR in dB in 3 kHz (default: no noise)")
    ap.add_argument("--bp", type=float, nargs=2, default=None, help="band-pass lo hi Hz")
    ap.add_argument("--ppm", type=float, default=0.0, help="sample-rate error, ppm")
    ap.add_argument("--msgs", type=int, default=len(MSGS))
    ap.add_argument("--seed", type=int, default=1)
    a = ap.parse_args()
    rng = np.random.default_rng(a.seed)
    fs_tx = FS * (1 + a.ppm * 1e-6)
    sigs = [np.zeros(int(0.3 * FS))]
    for i in range(a.msgs):
        m = MSGS[i % len(MSGS)]
        sigs.append(msk(frame_bits(block(*m)), fs_tx) * 0.5)
        sigs.append(np.zeros(int(0.25 * FS)))
    x = np.concatenate(sigs)
    if a.bp:
        b = sig.butter(4, [a.bp[0], a.bp[1]], btype="band", fs=FS, output="sos")
        x = sig.sosfilt(b, x)
    if a.snr is not None:
        p = 0.125  # signal power (0.5 amplitude sine)
        n0 = p / 10 ** (a.snr / 10) / 3000.0  # noise density per Hz
        noise = rng.normal(0, np.sqrt(n0 * FS / 2), len(x))
        x = x + noise
    x = x / max(1e-9, np.abs(x).max()) * 20000
    wavfile.write(a.out, FS, x.astype(np.int16))


if __name__ == "__main__":
    main()
