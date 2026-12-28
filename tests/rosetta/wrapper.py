# SPDX-FileCopyrightText: 2026 MiguelDecimal128
# SPDX-License-Identifier: MIT

"""Public-API Rosetta driver (WrapperLayer.md Section 7), ported from the Rust
reference `wrapper.rs`. Drives the three corpora through the PUBLIC decimal128
surface only; only dispatch + comparison differ from the engine harness.
"""

import os

from decimal128 import (
    Decimal128, DecimalContext, Rounding, DecimalComparison, DecimalStyle, DecimalFlags,
)

from . import dectest, fptest, intel, native
from .case import CAIRO, DECTEST, FPTEST, INTEL
from . import shared

FAILURE_CAP = 30

_NO_TRAPS = DecimalFlags(0)
_LETTER_BIT = {"x": 16, "u": 8, "o": 4, "z": 2, "i": 1}

_QUIET_PREDICATES = frozenset([
    "isequal", "isnotequal", "isgreater", "isgreaterequal", "isgreaterunordered",
    "isless", "islessequal", "islessunordered", "isnotgreater", "isnotless",
    "isordered", "isunordered",
])
_SIGNALING_PREDICATES = frozenset([
    "sig_greater", "sig_greater_equal", "sig_greater_unordered", "sig_less",
    "sig_less_equal", "sig_less_unordered", "sig_not_greater", "sig_not_less",
])
_TO_INTEGER_DIRECTION = {
    "to_int64_rnint": Rounding.TIES_TO_EVEN, "to_int64_xrnint": Rounding.TIES_TO_EVEN,
    "to_int64_rninta": Rounding.TIES_TO_AWAY,
    "to_int64_xrninta": Rounding.TIES_TO_AWAY,
    "to_int64_ceil": Rounding.TOWARD_POSITIVE, "to_int64_xceil": Rounding.TOWARD_POSITIVE,
    "to_int64_floor": Rounding.TOWARD_NEGATIVE, "to_int64_xfloor": Rounding.TOWARD_NEGATIVE,
    "to_int64_int": Rounding.TOWARD_ZERO, "to_int64_xint": Rounding.TOWARD_ZERO,
    "to_uint64_rnint": Rounding.TIES_TO_EVEN, "to_uint64_xrnint": Rounding.TIES_TO_EVEN,
    "to_uint64_rninta": Rounding.TIES_TO_AWAY,
    "to_uint64_xrninta": Rounding.TIES_TO_AWAY,
    "to_uint64_ceil": Rounding.TOWARD_POSITIVE, "to_uint64_xceil": Rounding.TOWARD_POSITIVE,
    "to_uint64_floor": Rounding.TOWARD_NEGATIVE, "to_uint64_xfloor": Rounding.TOWARD_NEGATIVE,
    "to_uint64_int": Rounding.TOWARD_ZERO, "to_uint64_xint": Rounding.TOWARD_ZERO,
}
_FORMAT_OPS = frozenset(["tosci", "toeng", "toexp", "toraw", "tointellibbid"])


class Outcome:
    def __init__(self):
        self.passed = 0
        self.failed = 0
        self.skipped = 0
        self.failures = []
        self.skip_reasons = {}  # per-reason skip counts, as Swift's runner keeps

    def skip(self, reason):
        self.skipped += 1
        self.skip_reasons[reason] = self.skip_reasons.get(reason, 0) + 1


# --- Intel expectation-normalize (WrapperIntelNormalizeWorkOrder.md WN-3) ----
#
# Intel's readtest.in predates IEEE 754-2019 on choices that change which
# equivalent result is expected, not the flags. Python has no core runner, so
# the core runners' rewrites (Swift RosettaIntelNormalize: nanBinary,
# nanTernary, number) are transliterated here over the public API. Each fires
# only when Intel's expected value IS Intel's pick, so it cannot hide a wrong
# answer.

_SNAN_BIT = 1 << 121  # BID: the sNaN bit (bit 6 of the top byte)
_ZERO = Decimal128(0)


def _quieted(x):
    return Decimal128.from_bid128(x.to_bid128() & ~_SNAN_BIT)


def _same(a, b):
    return a.to_bid128() == b.to_bid128()


def _intel_nan_binary(op1, op2, expected):
    """Intel first-NaN-wins -> GDAS sNaN-prefers (both operands NaN)."""
    if not (expected.is_nan and op1.is_nan and op2.is_nan):
        return expected
    if not _same(expected, _quieted(op1)):
        return expected
    if op1.is_signaling_nan:
        return _quieted(op1)
    if op2.is_signaling_nan:
        return _quieted(op2)
    return _quieted(op1)


def _intel_nan_ternary(op1, op2, op3, expected):
    """fma: Intel first-NaN-wins -> GDAS sNaN-prefers, scanning op1..op3."""
    if not expected.is_nan:
        return expected
    if not (op1.is_nan or op2.is_nan or op3.is_nan):
        return expected
    src = op3
    if op2.is_nan:
        src = op2
    if op1.is_nan:
        src = op1
    if not _same(expected, _quieted(src)):
        return expected
    for op in (op1, op2, op3):
        if op.is_signaling_nan:
            return _quieted(op)
    for op in (op1, op2):
        if op.is_nan:
            return _quieted(op)
    return _quieted(op3)


def _intel_number(op1, op2, expected, is_max):
    """min/max Number forms: (A) exactly one sNaN -> the other operand (Intel
    quiets the sNaN); (B) equal-value, different-cohort tie on finite nonzero
    operands -> GDAS's sign-asymmetric cohort pick."""
    x_nan, y_nan = op1.is_nan, op2.is_nan
    if x_nan != y_nan and expected.is_nan:
        if x_nan and op1.is_signaling_nan:
            return op2
        if y_nan and op2.is_signaling_nan:
            return op1
    if (not x_nan and not y_nan and op1 == op2 and op1 != _ZERO
            and not _same(op1, op2)):
        negative = op1 < _ZERO
        want_larger_exponent = (not negative) if is_max else negative
        e1, e2 = op1.quantum_exponent(), op2.quantum_exponent()
        keep_first = (e1 >= e2) if want_larger_exponent else (e1 <= e2)
        return op1 if keep_first else op2
    return expected


def _intel_expected(case, want):
    """Rewrite an Intel expected value, chosen by arity and op exactly as the
    core runners do. Returns None when an operand doesn't decode."""
    ops = [_decode(_op_at(case, i), None) for i in range(len(case.operands))]
    if any(o is None for o in ops):
        return None
    if len(ops) == 2:
        r = _intel_nan_binary(ops[0], ops[1], want)
        if case.operation in ("max", "maxmag"):
            r = _intel_number(ops[0], ops[1], r, True)
        elif case.operation in ("min", "minmag"):
            r = _intel_number(ops[0], ops[1], r, False)
        return r
    if len(ops) == 3:
        return _intel_nan_ternary(ops[0], ops[1], ops[2], want)
    return want


# --- operand decode (public construction only) ------------------------------

def _strip_quotes(s):
    if len(s) >= 2 and s[0] == "'" and s[-1] == "'":
        return s[1:-1]
    return s


def _bid_hex_to_int(s):
    if not (s.startswith("[") and s.endswith("]")):
        return None
    inner = s[1:-1]
    try:
        if "," in inner:
            hi, lo = inner.split(",", 1)
            return (int(hi, 16) << 64) | int(lo, 16)
        return int(inner, 16)
    except ValueError:
        return None


def _decode(s, pctx):
    if s == "Q":
        return Decimal128("NaN")
    if s == "S":
        return Decimal128("sNaN")
    if s.startswith("#"):
        try:
            return Decimal128.from_dpd128(int(s[1:], 16))
        except ValueError:
            return None
    if s.startswith("["):
        u = _bid_hex_to_int(s)
        return Decimal128.from_bid128(u) if u is not None else None
    t = _strip_quotes(s)
    if pctx is not None:
        return pctx.parse_or_nan(t)
    return Decimal128.parse_or_nan(t)


def _op_at(case, i):
    return case.operands[i] if i < len(case.operands) else ""


# --- dispatch ---------------------------------------------------------------

def _predicate_bool(c, op):
    A, E, D, U = (DecimalComparison.ASCENDING, DecimalComparison.EQUAL,
                  DecimalComparison.DESCENDING, DecimalComparison.UNORDERED)
    if op == "isequal":
        return c == E
    if op == "isnotequal":
        return c != E
    if op in ("isless", "sig_less"):
        return c == A
    if op in ("islessequal", "sig_less_equal"):
        return c in (A, E)
    if op in ("isgreater", "sig_greater"):
        return c == D
    if op in ("isgreaterequal", "sig_greater_equal"):
        return c in (D, E)
    if op in ("isnotgreater", "sig_not_greater"):
        return c != D
    if op in ("isnotless", "sig_not_less"):
        return c != A
    if op == "isordered":
        return c != U
    if op == "isunordered":
        return c == U
    if op in ("islessunordered", "sig_less_unordered"):
        return c in (A, U)
    if op in ("isgreaterunordered", "sig_greater_unordered"):
        return c in (D, U)
    return False


def _plan(case, ctx):
    """Return a Plan tuple: ('dec', v, style, chk) | ('bool', v, chk) |
    ('cmp', v, chk) | ('int', v, chk) | ('skip',)."""
    pc = ctx if case.source == DECTEST else None
    op = case.operation
    rnd = ctx.rounding

    def dec0(i):
        return _decode(_op_at(case, i), pc)

    def un(check_flags, style, body):
        x = dec0(0)
        return ("skip", "operand-form") if x is None else ("dec", body(x), style, check_flags)

    def binop(check_flags, body):
        x, y = dec0(0), dec0(1)
        if x is None or y is None:
            return ("skip", "operand-form")
        return ("dec", body(x, y), DecimalStyle.AUTOMATIC, check_flags)

    # The *_rnd helpers run a math op through BOTH the _ctx (flag-tracking) and the
    # _rnd (flag-free, direction on Rounding) surfaces; the two must be bit-
    # identical. The _ctx result then carries the value/flags check.
    def un_rnd(body_ctx, body_rnd):
        x = dec0(0)
        if x is None:
            return ("skip", "operand-form")
        return ("decrnd", body_ctx(x), body_rnd(x), True)

    def binop_rnd(body_ctx, body_rnd):
        x, y = dec0(0), dec0(1)
        if x is None or y is None:
            return ("skip", "operand-form")
        return ("decrnd", body_ctx(x, y), body_rnd(x, y), True)

    def int_rnd(body_ctx, body_rnd):
        x = dec0(0)
        try:
            n = int(_strip_quotes(_op_at(case, 1)))
        except ValueError:
            return ("skip", "operand-form")
        if x is None:
            return ("skip", "operand-form")
        return ("decrnd", body_ctx(x, n), body_rnd(x, n), True)

    def pred(body):
        x = dec0(0)
        return ("skip", "operand-form") if x is None else ("bool", body(x), False)

    def cmp(check_flags, body):
        x, y = dec0(0), dec0(1)
        if x is None or y is None:
            return ("skip", "operand-form")
        return ("cmp", body(x, y), check_flags)

    def int_op(body):
        x = dec0(0)
        return ("skip", "operand-form") if x is None else ("int", body(x), True)

    if op in _QUIET_PREDICATES or op in _SIGNALING_PREDICATES:
        x, y = dec0(0), dec0(1)
        if x is None or y is None:
            return ("skip", "operand-form")
        c = (ctx.compare_signaling(x, y) if op in _SIGNALING_PREDICATES
             else ctx.compare(x, y))
        return ("bool", _predicate_bool(c, op), True)

    A = DecimalStyle.AUTOMATIC
    if op in ("from_bid64", "from_dpd64"):
        # decimal64 -> decimal128 widening decode. Operand is a 16-hex decimal64
        # word in brackets; parse it OP-SPECIFICALLY as a raw 64-bit int (NOT via
        # _decode, which reads a bracketed token as a 32-hex bid128 pattern). The
        # widening decode is exact (a strict subset), so it never signals -> quiet.
        s = _op_at(case, 0)
        if not (s.startswith("[") and s.endswith("]")):
            return ("skip", "operand-form")
        try:
            n = int(s[1:-1], 16)
        except ValueError:
            return ("skip", "operand-form")
        v = (Decimal128.from_bid64(n) if op == "from_bid64"
             else Decimal128.from_dpd64(n))
        return ("dec", v, A, False)
    if op == "parse":
        # Strict parse (decimal character sequence -> Decimal128) through the
        # public failable parse. Native-only; the operand is the RAW string
        # (NOT via _decode -- a failure case is deliberately un-decodable), and a
        # `FAIL` result asserts the strict parse rejects it (returns None).
        raw = _op_at(case, 0)
        parsed = Decimal128.parse(raw)
        if case.result == "FAIL":
            if parsed is None:
                return ("pass",)
            return ("fail", "parse: '%s' should have failed to parse" % raw)
        if parsed is None:
            return ("fail", "parse: '%s' unexpectedly failed to parse" % raw)
        return ("dec", parsed, A, False)
    if op == "add":
        return binop(True, ctx.add)
    if op == "subtract":
        return binop(True, ctx.subtract)
    if op == "multiply":
        return binop(True, ctx.multiply)
    if op == "divide":
        return binop(True, ctx.divide)
    if op == "fma":
        a, b, c = dec0(0), dec0(1), dec0(2)
        if a is None or b is None or c is None:
            return ("skip", "operand-form")
        return ("decrnd", ctx.fma(a, b, c), rnd.fma(a, b, c), True)
    if op == "fms":
        # Cairo `*-` (a*b - c), test-only: composed from the public fma with -c,
        # except that a NaN c propagates unchanged (CairoVectorsWorkOrder.md C-4,
        # D-1 (a)). Cross-checked through `_rnd` as the fma arm is.
        a, b, c = dec0(0), dec0(1), dec0(2)
        if a is None or b is None or c is None:
            return ("skip", "operand-form")
        nc = c if c.is_nan else -c
        return ("decrnd", ctx.fma(a, b, nc), rnd.fma(a, b, nc), True)
    if op == "sqrt":
        return un_rnd(ctx.square_root, rnd.square_root)
    if op == "square":
        return un_rnd(ctx.square, rnd.square)
    if op == "exp":
        return un_rnd(ctx.exp, rnd.exp)
    if op == "exp2":
        return un_rnd(ctx.exp2, rnd.exp2)
    if op == "exp10":
        return un_rnd(ctx.exp10, rnd.exp10)
    if op == "log":
        return un_rnd(ctx.log, rnd.log)
    if op == "log2":
        return un_rnd(ctx.log2, rnd.log2)
    if op == "log10":
        return un_rnd(ctx.log10, rnd.log10)
    if op == "logp1":
        return un_rnd(ctx.logp1, rnd.logp1)
    if op == "log2p1":
        return un_rnd(ctx.log2p1, rnd.log2p1)
    if op == "log10p1":
        return un_rnd(ctx.log10p1, rnd.log10p1)
    if op == "expm1":
        return un_rnd(ctx.expm1, rnd.expm1)
    if op == "exp2m1":
        return un_rnd(ctx.exp2m1, rnd.exp2m1)
    if op == "exp10m1":
        return un_rnd(ctx.exp10m1, rnd.exp10m1)
    if op == "rSqrt":
        return un_rnd(ctx.rSqrt, rnd.rSqrt)
    if op == "hypot":
        return binop_rnd(ctx.hypot, rnd.hypot)
    if op == "pow":
        return binop_rnd(ctx.pow, rnd.pow)
    if op == "powr":
        return binop_rnd(ctx.powr, rnd.powr)
    if op == "sinh":
        return un_rnd(ctx.sinh, rnd.sinh)
    if op == "cosh":
        return un_rnd(ctx.cosh, rnd.cosh)
    if op == "tanh":
        return un_rnd(ctx.tanh, rnd.tanh)
    if op == "asinh":
        return un_rnd(ctx.asinh, rnd.asinh)
    if op == "acosh":
        return un_rnd(ctx.acosh, rnd.acosh)
    if op == "atanh":
        return un_rnd(ctx.atanh, rnd.atanh)
    if op == "sinPi":
        return un_rnd(ctx.sinPi, rnd.sinPi)
    if op == "cosPi":
        return un_rnd(ctx.cosPi, rnd.cosPi)
    if op == "tanPi":
        return un_rnd(ctx.tanPi, rnd.tanPi)
    if op == "sin":
        return un_rnd(ctx.sin, rnd.sin)
    if op == "cos":
        return un_rnd(ctx.cos, rnd.cos)
    if op == "tan":
        return un_rnd(ctx.tan, rnd.tan)
    if op == "asin":
        return un_rnd(ctx.asin, rnd.asin)
    if op == "acos":
        return un_rnd(ctx.acos, rnd.acos)
    if op == "atan":
        return un_rnd(ctx.atan, rnd.atan)
    if op == "atan2":
        return binop_rnd(ctx.atan2, rnd.atan2)
    if op == "asinPi":
        return un_rnd(ctx.asinPi, rnd.asinPi)
    if op == "acosPi":
        return un_rnd(ctx.acosPi, rnd.acosPi)
    if op == "atanPi":
        return un_rnd(ctx.atanPi, rnd.atanPi)
    if op == "atan2Pi":
        return binop_rnd(ctx.atan2Pi, rnd.atan2Pi)
    if op == "pown":
        return int_rnd(ctx.pown, rnd.pown)
    if op == "rootn":
        return int_rnd(ctx.rootn, rnd.rootn)
    if op == "compound":
        return int_rnd(ctx.compound, rnd.compound)
    if op == "tointegralx":
        return un(True, A, ctx.round_to_integral)
    if op == "round_integral_nearest_even":
        return un(False, A, Rounding.TIES_TO_EVEN.round_to_integral)
    if op == "round_integral_nearest_away":
        return un(False, A, Rounding.TIES_TO_AWAY.round_to_integral)
    if op == "round_integral_zero":
        return un(False, A, Rounding.TOWARD_ZERO.round_to_integral)
    if op == "round_integral_positive":
        return un(False, A, Rounding.TOWARD_POSITIVE.round_to_integral)
    if op == "round_integral_negative":
        return un(False, A, Rounding.TOWARD_NEGATIVE.round_to_integral)
    if op == "remaindernear":
        return binop(True, ctx.remainder_near)
    if op == "remainder":
        return binop(True, ctx.remainder_trunc)
    if op == "divideint":
        return binop(True, ctx.integer_divide)
    # IEEE 754-2019 minimum/maximum (NaN-propagating); the *Number forms below.
    if op == "maximum":
        return binop(True, ctx.maximum)
    if op == "minimum":
        return binop(True, ctx.minimum)
    if op == "maximummag":
        return binop(True, ctx.maximum_magnitude)
    if op == "minimummag":
        return binop(True, ctx.minimum_magnitude)
    if op == "max":
        return binop(True, ctx.maximum_number)
    if op == "min":
        return binop(True, ctx.minimum_number)
    if op == "maxmag":
        return binop(True, ctx.maximum_magnitude_number)
    if op == "minmag":
        return binop(True, ctx.minimum_magnitude_number)
    if op == "reduce":
        return un(False, A, lambda x: x.strip_trailing_zeros())
    if op == "logb":
        return un(True, A, ctx.logb)
    if op in ("abs", "copyabs"):
        return un(False, A, lambda x: abs(x))
    if op in ("minus", "copynegate"):
        return un(False, A, lambda x: -x)
    if op in ("copy", "apply"):
        return un(False, A, lambda x: x)
    if op == "nextplus":
        return un(False, A, lambda x: x.next_up())
    if op == "nextminus":
        return un(False, A, lambda x: x.next_down())
    if op == "copysign":
        x, y = dec0(0), dec0(1)
        if x is None or y is None:
            return ("skip", "operand-form")
        return ("dec", x.copy_sign(y), A, False)
    if op == "quantize":
        return binop(True, ctx.quantize)
    if op == "samequantum":
        x, y = dec0(0), dec0(1)
        if x is None or y is None:
            return ("skip", "operand-form")
        return ("bool", x.same_quantum(y), False)
    if op == "scaleb":
        x = dec0(0)
        try:
            n = int(_strip_quotes(_op_at(case, 1)))
        except ValueError:
            return ("skip", "operand-form")
        if x is None:
            return ("skip", "operand-form")
        return ("dec", ctx.scaleb(x, n), A, True)
    if op == "ieeeclass":
        x = dec0(0)
        if x is None:
            return ("skip", "operand-form")
        if case.source == DECTEST:
            # dectest spells the class as a name ("+Normal", "sNaN", ...).
            got = _DECTEST_CLASS_NAMES[int(x.decimal_class)]
            if got == case.result:
                return ("pass",)
            return ("fail", "class: got %s want %s: %s" % (got, case.result, case.text))
        return ("int", int(x.decimal_class), False)
    if op == "quantexp":
        x = dec0(0)
        return ("skip", "operand-form") if x is None else ("int", ctx.quantum_exponent(x), True)
    if op in ("to_int64_rnint", "to_int64_rninta", "to_int64_ceil",
              "to_int64_floor", "to_int64_int"):
        return int_op(ctx.convert_to_integer)
    if op in ("to_int64_xrnint", "to_int64_xrninta", "to_int64_xceil",
              "to_int64_xfloor", "to_int64_xint"):
        return int_op(ctx.convert_to_integer_signaling_inexact)
    # Directed unsigned convert-to-integer (the full family; direction is carried
    # on ctx.rounding via _TO_INTEGER_DIRECTION). The core returns 0 on an invalid
    # conversion (NaN/Infinity/negative/>= 2^64) and raises invalidOperation; with
    # no traps, the value is 0 and _compare_int allows the value mismatch whenever
    # the expected 'i' flag is set. Python ints are arbitrary-precision, so the
    # expected (up to 2^64-1) and the returned uint compare directly -- no separate
    # fixed-width unsigned compare path is needed (unlike Swift's compareUInt).
    if op in ("to_uint64_rnint", "to_uint64_rninta", "to_uint64_ceil",
              "to_uint64_floor", "to_uint64_int"):
        return int_op(ctx.convert_to_unsigned_integer)
    if op in ("to_uint64_xrnint", "to_uint64_xrninta", "to_uint64_xceil",
              "to_uint64_xfloor", "to_uint64_xint"):
        return int_op(ctx.convert_to_unsigned_integer_signaling_inexact)
    if op == "fitsint64":
        return pred(lambda x: x.fits_int64)
    if op == "fitsuint64":
        return pred(lambda x: x.fits_uint64)
    if op == "isfinite":
        return pred(lambda x: x.is_finite)
    if op == "isinf":
        return pred(lambda x: x.is_infinite)
    if op == "isnan":
        return pred(lambda x: x.is_nan)
    if op == "isqnan":
        return pred(lambda x: x.is_nan and not x.is_signaling_nan)
    if op == "issignaling":
        return pred(lambda x: x.is_signaling_nan)
    if op == "isnormal":
        return pred(lambda x: x.is_normal)
    if op == "issubnormal":
        return pred(lambda x: x.is_subnormal)
    if op == "iszero":
        return pred(lambda x: x.is_zero)
    if op == "issigned":
        return pred(lambda x: x.is_negative)
    if op == "totalorder":
        x, y = dec0(0), dec0(1)
        if x is None or y is None:
            return ("skip", "operand-form")
        return ("bool", x.is_totally_ordered_below_or_equal_to(y), False)
    if op == "totalordermag":
        x, y = dec0(0), dec0(1)
        if x is None or y is None:
            return ("skip", "operand-form")
        return ("bool", x.is_totally_ordered_by_magnitude_below_or_equal_to(y), False)
    if op == "compare":
        return cmp(True, ctx.compare)
    if op == "comparesig":
        return cmp(True, ctx.compare_signaling)
    if op == "comparetotal":
        return cmp(False, lambda x, y: x.total_ordering(y))
    if op == "comparetotmag":
        return cmp(False, lambda x, y: x.total_magnitude_ordering(y))
    if op == "tosci":
        return un(True, DecimalStyle.AUTOMATIC, lambda x: x)
    if op == "toeng":
        return un(True, DecimalStyle.ENGINEERING, lambda x: x)
    if op == "toexp":
        return un(True, DecimalStyle.EXPONENTIAL, lambda x: x)
    if op == "toraw":
        return un(True, DecimalStyle.COEFFICIENT_EXPONENT, lambda x: x)
    if op == "tointellibbid":
        return un(True, DecimalStyle.INTEL_LIBBID, lambda x: x)
    # Intel-only conversions (RosettaCoveragePartitionWorkOrder.md Phase 1).
    if op in ("from_int64", "from_uint64"):
        try:
            n = int(_op_at(case, 0))
        except ValueError:
            return ("skip", "operand-form")
        return ("dec", Decimal128(n), A, False)
    if op == "parse_ctx":
        # Rounding parse: the context's direction, flags into the context.
        return ("dec", ctx.parse_or_nan(_op_at(case, 0)), A, True)
    if op == "round_integral_mode":
        # Quiet round-to-integral in the case's direction. The public quiet form
        # lives on Rounding and is flag-free, so only the value is checked.
        return un(False, A, rnd.round_to_integral)
    if op == "to_int64_xmode":
        # Convert to Int64, signaling inexact, in the case's direction (the
        # context already carries it).
        return int_op(ctx.convert_to_integer_signaling_inexact)
    return ("skip", "op:" + op)


# dectest's class names, indexed by the IEEE class code (0 sNaN ... 9 +Infinity).
_DECTEST_CLASS_NAMES = ("sNaN", "NaN", "-Infinity", "-Normal", "-Subnormal",
                        "-Zero", "+Zero", "+Subnormal", "+Normal", "+Infinity")


# --- comparison -------------------------------------------------------------

def _flags_from_letters(letters):
    f = 0
    for ch in letters:
        f |= _LETTER_BIT.get(ch, 0)
    return f


def _flag_letters(intf):
    s = []
    if intf & 16:
        s.append("x")
    if intf & 8:
        s.append("u")
    if intf & 4:
        s.append("o")
    if intf & 2:
        s.append("z")
    if intf & 1:
        s.append("i")
    return "".join(s)


def _flags_match(case, ctx):
    expected = _flags_from_letters(case.expected_flags)
    got = int(ctx.raised_flags)
    if case.source == FPTEST:
        # Strip the tininess `u` divergence from both sides, but (as the core
        # runners do) a `u` we raise that fptest doesn't expect is a mismatch.
        u = int(DecimalFlags.UNDERFLOW)
        if (got & u) and not (expected & u):
            return False
        expected &= ~u
        got &= ~u
    return got == expected


def _fptest_to_coef_exp(s):
    t = s.upper()
    if t.startswith("+"):
        t = t[1:]
    e = t.find("E")
    if e >= 0 and e + 1 < len(t) and t[e + 1] not in ("-", "+"):
        t = t[:e + 1] + "+" + t[e + 1:]
    return t


def _finish(case, value_ok, check_flags, ctx, got_repr, out):
    flags_ok = (not check_flags) or _flags_match(case, ctx)
    if value_ok and flags_ok:
        out.passed += 1
    else:
        out.failed += 1
        if len(out.failures) < FAILURE_CAP:
            out.failures.append(
                "[%s] %s: %s\n  value got %s want %s ok=%s\n  flags got '%s' want '%s' ok=%s"
                % (case.source, case.operation, case.text, got_repr, case.result,
                   value_ok, _flag_letters(int(ctx.raised_flags)),
                   case.expected_flags, flags_ok)
            )


def _compare_dec_rnd(case, ctx_result, rnd_result, ctx, check_flags, out):
    """Verify the _rnd wrapper matches the _ctx wrapper bit-for-bit (they forward
    to the same core body), then run the usual value/flags check on the _ctx
    result. This validates the flag-free math surface from the shared corpus with
    no new vectors required."""
    if ctx_result.to_bid128() != rnd_result.to_bid128():
        _finish(case, False, False, ctx,
                "%s (wrapper _rnd/_ctx diverge)" % rnd_result, out)
        return
    _compare_dec(case, ctx_result, DecimalStyle.AUTOMATIC, ctx, check_flags, out)


def _compare_dec(case, actual, style, ctx, check_flags, out):
    if case.source == FPTEST:
        _compare_fptest(case, actual, ctx, check_flags, out)
        return
    if case.source == CAIRO:
        _compare_cairo(case, actual, ctx, out)
        return
    expected = _strip_quotes(case.result)
    CE = DecimalStyle.COEFFICIENT_EXPONENT
    if expected.startswith("#") or expected.startswith("["):
        want = _decode(expected, None)
        if want is None:
            out.skip("result-form")
            return
        if case.source == INTEL:
            # Intel's first-NaN-wins payload and min/max Number cohort picks ->
            # the library's, exactly as the core runners rewrite them.
            want = _intel_expected(case, want)
            if want is None:
                out.skip("operand-form")
                return
        value_ok = actual.to_bid128() == want.to_bid128()
    elif expected == "Q":
        value_ok = actual.is_nan and not actual.is_signaling_nan
    elif expected == "S":
        value_ok = actual.is_signaling_nan
    elif actual.to_string(style) == expected:
        value_ok = True
    elif case.operation in _FORMAT_OPS:
        value_ok = False  # for a format op the rendered text IS under test
    else:
        parsed = Decimal128.parse(expected)
        if parsed is not None:
            value_ok = parsed.to_string(CE) == actual.to_string(CE)
        else:
            value_ok = False
    _finish(case, value_ok, check_flags, ctx, actual.to_string(style), out)


# fptest trap un-wrap (WrapperSkipParityWorkOrder.md WS-2). Python has no core
# runner, so the core runners' rule (Swift RosettaCompare.trapWrapDelta) is
# transliterated here over the public API: a trap-enabled overflow/underflow
# line's expected value is the IEEE 754-1985 trap handler's result, the true
# value with its exponent offset by +-9216 (3*Emax/2) so it is representable.
_TRAP_WRAP_BIAS = 9216


def _trap_unwrap(case, actual, want, overflowed):
    """The un-wrapped expected value, or None if the line is not a trapped
    overflow/underflow (then the value compares as written)."""
    if "o" in case.traps and "o" in case.expected_flags and overflowed:
        delta = _TRAP_WRAP_BIAS
    elif ("u" in case.traps and "u" in case.expected_flags
          and actual.is_finite and not actual.is_normal):
        delta = -_TRAP_WRAP_BIAS
    else:
        return None
    return DecimalContext(rounding=case.rounding, traps=_NO_TRAPS).scaleb(want, delta)


def _compare_cairo(case, actual, ctx, out):
    """Cairo results are cohort-exact: compare the BID128 pattern and every flag
    including `u` (CairoVectorsWorkOrder.md C-6, D-2 (a)). Cairo has no trap
    column and no `#` result; a case that shows either is a failure (C-3)."""
    CE = DecimalStyle.COEFFICIENT_EXPONENT
    if case.traps or case.result == "#":
        _finish(case, False, True, ctx,
                "%s [cairo: unexpected trap column or '#' result]" % actual.to_string(CE), out)
        return
    want = _decode(case.result, None)
    value_ok = want is not None and actual.to_bid128() == want.to_bid128()
    _finish(case, value_ok, True, ctx, actual.to_string(CE), out)


def _compare_fptest(case, actual, ctx, check_flags, out):
    exp = _strip_quotes(case.result)
    CE = DecimalStyle.COEFFICIENT_EXPONENT
    if exp == "#":
        value_ok = True  # `#` = any value; flags still checked
    elif exp.startswith("Q"):
        value_ok = actual.is_nan and not actual.is_signaling_nan
    elif exp.startswith("S"):
        value_ok = actual.is_signaling_nan
    elif exp == "+inf":
        value_ok = actual.is_infinite and not actual.is_negative
    elif exp == "-inf":
        value_ok = actual.is_infinite and actual.is_negative
    else:
        value_ok = _fptest_to_coef_exp(exp) == actual.to_string(CE)
    # Trap-enabled overflow/underflow line: un-wrap the expected value, assert
    # it, and skip the flag check (trapped flags follow 1985 conventions),
    # exactly as the core runners do.
    if not value_ok and exp != "#" and case.traps:
        want = _decode(_fptest_to_coef_exp(exp), None)
        overflowed = bool(int(ctx.raised_flags) & int(DecimalFlags.OVERFLOW))
        unwrapped = None if want is None else _trap_unwrap(case, actual, want, overflowed)
        if unwrapped is not None:
            _finish(case, unwrapped.to_bid128() == actual.to_bid128(), False, ctx,
                    actual.to_string(CE), out)
            return
    _finish(case, value_ok, check_flags, ctx, actual.to_string(CE), out)


def _compare_cmp(case, actual, ctx, check_flags, out):
    exp = _strip_quotes(case.result)
    if exp == "-1":
        want = DecimalComparison.ASCENDING
    elif exp == "0":
        want = DecimalComparison.EQUAL
    elif exp == "1":
        want = DecimalComparison.DESCENDING
    elif "NAN" in exp.upper() or exp.startswith("Q"):
        want = DecimalComparison.UNORDERED
    elif exp.startswith("#"):
        try:
            p = int(exp[1:], 16)
        except ValueError:
            out.skip("cmp-result:" + exp)
            return
        # dqCanonical spells the result as a DPD bit pattern (-1, 0, 1, or a
        # NaN): decode and classify by NaN / zero / sign, as the core does.
        d = Decimal128.from_dpd128(p)
        if d.is_nan:
            want = DecimalComparison.UNORDERED
        elif d.is_zero:
            want = DecimalComparison.EQUAL
        elif d.is_negative:
            want = DecimalComparison.ASCENDING
        else:
            want = DecimalComparison.DESCENDING
    else:
        out.skip("cmp-result:" + exp)
        return
    _finish(case, actual == want, check_flags, ctx, str(actual), out)


def _compare_int(case, actual, ctx, check_flags, out):
    exp = _strip_quotes(case.result)
    try:
        want = int(exp)
    except ValueError:
        out.skip("int-result:" + exp)
        return
    # Invalid conversion returns an unspecified sentinel; only the flag matters.
    value_ok = ("i" in case.expected_flags) or (actual == want)
    _finish(case, value_ok, check_flags, ctx, str(actual), out)


def _compare_bool(case, actual, ctx, check_flags, out):
    exp = _strip_quotes(case.result)
    if exp == "1":
        want = True
    elif exp == "0":
        want = False
    else:
        out.skip("bool-result:" + exp)
        return
    _finish(case, actual == want, check_flags, ctx, str(actual), out)


# --- evaluate / run ---------------------------------------------------------

def _evaluate(case, out):
    # The shared per-line skips (resources/rosetta/<source>.skip), counted by
    # reason tag.
    tag = shared.skip_tag(case)
    if tag is not None:
        out.skip(tag)
        return

    ctx = DecimalContext(rounding=case.rounding, traps=_NO_TRAPS)
    direction = _TO_INTEGER_DIRECTION.get(case.operation)
    if direction is not None:
        ctx.rounding = direction

    plan = _plan(case, ctx)
    kind = plan[0]
    if kind == "skip" and case.source == "native":
        # A native line is written for this library, so a line the wrapper
        # can't run is a failure, not a skip (D48RustWorkOrder.md R-10).
        out.failed += 1
        if len(out.failures) < FAILURE_CAP:
            out.failures.append("[native] %s\n  the wrapper runner has no plan for this op (%s)"
                                % (case.text, plan[1]))
    elif kind == "skip":
        out.skip(plan[1])
    elif kind == "pass":
        # An unconditional pass the arm already adjudicated (e.g. the strict
        # parse correctly rejected a malformed string -- no value/flag column).
        out.passed += 1
    elif kind == "fail":
        out.failed += 1
        if len(out.failures) < FAILURE_CAP:
            out.failures.append("[%s] %s" % (case.source, plan[1]))
    elif kind == "dec":
        _compare_dec(case, plan[1], plan[2], ctx, plan[3], out)
    elif kind == "decrnd":
        _compare_dec_rnd(case, plan[1], plan[2], ctx, plan[3], out)
    elif kind == "bool":
        _compare_bool(case, plan[1], ctx, plan[2], out)
    elif kind == "cmp":
        _compare_cmp(case, plan[1], ctx, plan[2], out)
    elif kind == "int":
        _compare_int(case, plan[1], ctx, plan[2], out)


def run_file(source, name):
    """The wrapper runner over one corpus file: the cases the shared data selects
    (minus this runner's runner.exclude tokens), evaluated."""
    if source == CAIRO:
        # Cairo files are large: parse and evaluate one line at a time.
        out = Outcome()
        with open(os.path.join(shared.ROOT, source, name), encoding="utf-8", errors="replace") as f:
            for case in fptest.iter_cairo(f):
                if not shared.excludes(source, case.token):
                    _evaluate(case, out)
        return out
    with open(os.path.join(shared.ROOT, source, name), encoding="utf-8", errors="replace") as f:
        text = f.read()
    if source == "native":
        cases = native.parse(text, name)
    else:
        cases = {"dectest": dectest, "fptest": fptest, "intel": intel}[source].parse(text)
    out = Outcome()
    for case in cases:
        if not shared.excludes(source, case.token):
            _evaluate(case, out)
    return out
