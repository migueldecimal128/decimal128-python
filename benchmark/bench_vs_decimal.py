#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 MiguelDecimal128
# SPDX-License-Identifier: MIT

"""Same-process benchmark: decimal128.Decimal128 vs the stdlib decimal.Decimal.

The doc hub's bench/python_decimal_bench.py times decimal.Decimal *alone* as an
order-of-magnitude external baseline (run i). This harness runs BOTH types in the
SAME interpreter on the SAME operands, so the ratio (decimal / decimal128) is a
fair like-for-like Python comparison -- both pay the same per-op interpreter
overhead (bytecode dispatch + __add__/context lookup). Closes the loop on run i.

Run:  python benchmark/bench_vs_decimal.py
"""
import decimal
from decimal import Decimal, Context, ROUND_HALF_EVEN
import timeit

from decimal128 import Decimal128

# IEEE decimal128-parity context for decimal.Decimal (matches our ties-to-even).
decimal.setcontext(Context(prec=34, Emax=6144, Emin=-6143,
                           rounding=ROUND_HALF_EVEN, clamp=1))

A34 = "12345.67890123456789012345678901234"   # 34 significant digits
B34 = "98765.43210987654321098765432109876"

# (op, band, profile, a, b, symbol). add/sub/mul operands are identical to run i (§4.4)
# so those rows line up with the external baseline; the divide bands were rebuilt to the
# BenchmarkMatrix.md §3.3 taxonomy (CD/WD/XD non-terminating + explicit ET/PT) — the
# earlier all-"P-max" div rows only varied the divisor over a 34-digit dividend and so
# never exercised the compact/exact-terminating path the C bench (run h) measured.
CASES = [
    ("add", "SQ", "P-fin", "123456.789", "987654.321", "+"),
    ("sub", "SQ", "P-fin", "123456.789", "987654.321", "-"),
    ("add", "NQ", "P-fin", "12345.678", "9876.54321", "+"),
    ("sub", "NQ", "P-fin", "12345.678", "9876.54321", "-"),
    ("add", "OQ", "P-max", "1234567890123456789012345678901234",
     "9876543210987654321098765432109876E-4", "+"),
    ("sub", "OQ", "P-max", "1234567890123456789012345678901234",
     "9876543210987654321098765432109876E-4", "-"),
    ("add", "FQ", "P-fin", "1.23456789E+30", "9.87654321E-30", "+"),
    ("sub", "FQ", "P-fin", "1.23456789E+30", "9.87654321E-30", "-"),
    ("mul", "CP", "P-fin", "12345.678", "9876.54321", "*"),          # product <= 34
    ("mul", "WP", "P-fin", "123456789012345678", "987654321098765432", "*"),  # ~36
    ("mul", "XP", "P-max", A34, B34, "*"),                            # ~68
    # Divide bands per BenchmarkMatrix.md §3.3 — binned by divisor digitLen, with the
    # quotient NON-terminating so the residue is inexact (the generic kernel path):
    ("div", "CD", "P-fin", A34, "98.76", "/"),       # divisor 4 dig  -> 128÷64 (cheapest)
    ("div", "WD", "P-fin", A34, "9876.54321", "/"),  # divisor 9 dig  -> 256÷64
    ("div", "XD", "P-max", A34, B34, "/"),           # divisor 34 dig -> 256÷128 M&G (costliest)
    # Value-driven fast/slow paths (the strip that run h's random CD accidentally hit):
    ("div", "ET", "P-gen", A34, "1.25", "/"),        # exact/terminating: A34/1.25 = A34*0.8 exact
    ("div", "PT", "P-gen", A34, "1000", "/"),        # power-of-ten divisor (y = 10^3)
]

REPEAT = 9


def bench(stmt, g):
    n, _ = timeit.Timer(stmt, globals=g).autorange()   # pick n for ~0.2 s
    best = min(timeit.repeat(stmt, globals=g, number=n, repeat=REPEAT))
    return best / n * 1e9  # ns/op


def main():
    print("== same-process: decimal128.Decimal128 vs decimal.Decimal "
          f"(libmpdec {decimal.__libmpdec_version__}) — ns/op ==")
    print(f"{'op':4} {'band':4} {'profile':6} {'ours':>8} {'decimal':>8} {'ratio':>7}")
    for op, band, prof, sa, sb, sym in CASES:
        gd = {"a": Decimal(sa), "b": Decimal(sb)}
        gw = {"a": Decimal128(sa), "b": Decimal128(sb)}
        dec = bench(f"a {sym} b", gd)
        ours = bench(f"a {sym} b", gw)
        print(f"{op:4} {band:4} {prof:6} {ours:8.1f} {dec:8.1f} {dec / ours:6.2f}x")


if __name__ == "__main__":
    main()
