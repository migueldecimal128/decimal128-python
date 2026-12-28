#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 MiguelDecimal128
# SPDX-License-Identifier: MIT

"""Swept op-benchmark harness for decimal128-python (op-benchmark store, Phase 4).

Reads the shared swept corpus (resources/swept/<profile>/<band>.txt — the SAME
canonical-decimal-string operands every port parses), builds the operand arrays
with the decimal128 C-extension Decimal128 and, for add/sub/mul/div, ALSO with the stdlib
decimal.Decimal idiom peer (IEEE decimal128-parity context: prec=34, HALF_EVEN),
then times each op over the 4096-operand distribution (median-over-reps), reporting
ns/op = elapsed / count.

Env:
  SWEPT_PROFILE   P-gen (default) | P-fin | P-max | FMA
  SWEPT_JSONL=1   emit store-shaped JSON lines (one record/line) instead of a table
  SWEPT_RUN       run-id stamped into the records (default Rpysw2)

d128 rung: `+ - * /` are the flag-free _tte operators (Phase-1 binding). FMA has no
bare wrapper method, so it goes through DecimalContext.fma — the flag-bearing _ctx
rung (wrapper-surface limitation; disclosed in the run note). decimal.Decimal is
arbitrary-precision so it covers every band (no representability gap), including a
TRUE fused FMA peer via Decimal.fma (one rounding), paired against d128's FN/FF.
"""
import os, sys, json
from timeit import Timer
from statistics import median
from operator import add as _add, sub as _sub, mul as _mul, truediv as _div
import decimal
from decimal import Decimal, Context, ROUND_HALF_EVEN

from decimal128 import Decimal128, DecimalContext

# IEEE decimal128-parity context for the decimal.Decimal peer (ties-to-even, 34 dig).
decimal.setcontext(Context(prec=34, Emax=6144, Emin=-6143,
                           rounding=ROUND_HALF_EVEN, clamp=1))

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)
CORPUS = os.path.join(REPO, "resources", "swept")

# Same band sets / dispatch as every other port's swept harness.
PROFILE_BANDS = {
    "P-gen": ["SQ_ss", "SQ_os", "NQ_ss", "NQ_os", "MQ_ss", "MQ_os", "OQ_ss", "OQ_os",
              "FQ_ss", "FQ_os", "CP", "WP", "XP", "CD", "WD", "XD", "ET", "PT"],
    "P-fin": ["MIX", "CP", "WP", "CD", "WD", "ET", "PT"],
    "P-max": ["SQ_ss", "SQ_os", "OQ_ss", "OQ_os", "FQ_ss", "FQ_os", "XP", "XD"],
    "FMA":   ["FN", "FF"],
}
# Add/sub alignment bands are sign-split dataset pairs (AddSubSignSplitWorkOrder):
# <band>_ss (same-sign) / <band>_os (opposite-sign), identical magnitudes; each
# runs on BOTH add and sub so every cell is one path. MIX stays blended by design.
ADDSUB = {"SQ_ss", "SQ_os", "NQ_ss", "NQ_os", "MQ_ss", "MQ_os",
          "OQ_ss", "OQ_os", "FQ_ss", "FQ_os", "MIX"}   # feed BOTH add and sub
MUL    = {"CP", "WP", "XP"}
DIV    = {"CD", "WD", "XD", "ET", "PT"}
FMAB   = {"FN", "FF"}
OPS    = {"add": _add, "sub": _sub, "mul": _mul, "div": _div}

# Median (not min) is the cross-port estimator: robust to the one-sided right tail of
# scheduler/interrupt contamination without reporting an unachievable best case,
# matching Google Benchmark's median aggregate. Odd rep count ⇒ statistics.median
# returns a true single order statistic (no averaging of the two central samples).
REPS = 15


def load(profile, band):
    """Parse a corpus file -> list of token lists (comments / blanks skipped)."""
    rows = []
    with open(os.path.join(CORPUS, profile, band + ".txt")) as f:
        for line in f:
            line = line.strip()
            if (not line) or line.startswith("#"):
                continue
            rows.append(line.split())
    return rows


def measure(one_pass, count):
    """ns/op: autorange to >=0.2 s, MEDIAN over REPS, divide by ops-per-pass."""
    t = Timer(one_pass)
    n, _ = t.autorange()
    med = median(t.repeat(number=n, repeat=REPS))
    return med / (n * count) * 1e9


def bench_binop(func, operands):
    def one_pass():
        for x, y in operands:
            func(x, y)
    return measure(one_pass, len(operands))


def bench_fma(fma, operands):
    def one_pass():
        for lhs, rhs, addend in operands:
            fma(lhs, rhs, addend)      # ctx.fma(a,b,c) = a*b + c  ->  self + lhs*rhs
    return measure(one_pass, len(operands))


def main():
    profile = os.environ.get("SWEPT_PROFILE", "P-gen")
    as_json = os.environ.get("SWEPT_JSONL") == "1"
    run = os.environ.get("SWEPT_RUN", "Rpysw2")
    ctx = DecimalContext()
    recs = []

    for band in PROFILE_BANDS[profile]:
        rows = load(profile, band)
        if band in FMAB:
            # corpus line = "self lhs rhs" (self + lhs*rhs); fma(a,b,c)=a*b+c ⇒ pass
            # (lhs, rhs, self). decimal.Decimal.fma is a TRUE fused multiply-add
            # (one rounding), so FMA carries a peer just like add/sub/mul/div.
            d_ops  = [(Decimal128(l), Decimal128(r), Decimal128(s)) for s, l, r in rows]
            dc_ops = [(Decimal(l), Decimal(r), Decimal(s)) for s, l, r in rows]
            recs.append(dict(lang="python", impl="d128", op="fma", cat=band,
                             profile="FMA", arch="arm64", mode="thru",
                             ns=round(bench_fma(ctx.fma, d_ops), 2), run=run))
            recs.append(dict(lang="python", impl="decimal.Decimal", op="fma", cat=band,
                             profile="FMA", arch="arm64", mode="thru",
                             ns=round(bench_fma(Decimal.fma, dc_ops), 2), run=run))
            continue
        ops = ["add", "sub"] if band in ADDSUB else (["mul"] if band in MUL else ["div"])
        cat = band.replace("_", "")   # store cat: "SQ_ss" -> "SQss"
        d_ops  = [(Decimal128(x), Decimal128(y)) for x, y in rows]
        dc_ops = [(Decimal(x), Decimal(y)) for x, y in rows]
        for op in ops:
            f = OPS[op]
            recs.append(dict(lang="python", impl="d128", op=op, cat=cat,
                             profile=profile, arch="arm64", mode="thru",
                             ns=round(bench_binop(f, d_ops), 2), run=run))
            recs.append(dict(lang="python", impl="decimal.Decimal", op=op, cat=cat,
                             profile=profile, arch="arm64", mode="thru",
                             ns=round(bench_binop(f, dc_ops), 2), run=run))

    if as_json:
        for r in recs:
            print(json.dumps(r, ensure_ascii=False))
    else:
        print(f"== python swept {profile} (ns/op) ==")
        for r in recs:
            print(f"{r['impl']:16} {r['op']:4} {r['cat']:4} {r['ns']:12.2f}")


if __name__ == "__main__":
    main()
