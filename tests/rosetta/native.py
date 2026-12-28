# SPDX-FileCopyrightText: 2026 MiguelDecimal128
# SPDX-License-Identifier: MIT

"""Native-dialect corpus parser.

A native line is a printed RosettaCase:

    <canonicalOp> <ROUNDING> <op1> [op2 [op3]] -> <result> [flags]

Comments start with ``//``. The canonical op name maps to the dispatch token
through an explicit table, transliterated from the Rust reference
(``src/core_/tests/rosetta/native.rs`` ``operation_for``, itself from the Swift
NativeParser). A line that isn't a case (no ``->``, too few tokens, an unknown
op or rounding name) raises with ``file:line``, so no line is lost silently and
the case count always equals the file's active lines (D48RustWorkOrder.md R-10).
"""

from decimal128 import Rounding

from .case import Case, flag_letters_canonical

# Canonical d128 op name -> dispatch token (Rust native.rs operation_for).
_OPERATION = {
    "d128_add_ctx": "add",
    "d128_subtract_ctx": "subtract",
    "d128_multiply_ctx": "multiply",
    "d128_divide_ctx": "divide",
    "d128_remainderTrunc_ctx": "remainder",
    "d128_remainderNear_ctx": "remaindernear",
    "d128_fma_ctx": "fma",
    "d128_sqrt_ctx": "sqrt",
    "d128_compare_ctx": "compare",
    "d128_compareSignaling_ctx": "comparesig",
    "d128_pow_ctx": "pow",
    "d128_pown_ctx": "pown",
    "d128_rootn_ctx": "rootn",
    "d128_compound_ctx": "compound",
    "d128_exp_ctx": "exp",
    "d128_exp2_ctx": "exp2",
    "d128_exp10_ctx": "exp10",
    "d128_log_ctx": "log",
    "d128_log2_ctx": "log2",
    "d128_log10_ctx": "log10",
    "d128_logp1_ctx": "logp1",
    "d128_log2p1_ctx": "log2p1",
    "d128_log10p1_ctx": "log10p1",
    "d128_expm1_ctx": "expm1",
    "d128_exp2m1_ctx": "exp2m1",
    "d128_exp10m1_ctx": "exp10m1",
    "d128_rSqrt_ctx": "rSqrt",
    "d128_hypot_ctx": "hypot",
    "d128_powr_ctx": "powr",
    "d128_sinh_ctx": "sinh",
    "d128_cosh_ctx": "cosh",
    "d128_tanh_ctx": "tanh",
    "d128_asinh_ctx": "asinh",
    "d128_acosh_ctx": "acosh",
    "d128_atanh_ctx": "atanh",
    "d128_sinPi_ctx": "sinPi",
    "d128_cosPi_ctx": "cosPi",
    "d128_tanPi_ctx": "tanPi",
    "d128_sin_ctx": "sin",
    "d128_cos_ctx": "cos",
    "d128_tan_ctx": "tan",
    "d128_asin_ctx": "asin",
    "d128_acos_ctx": "acos",
    "d128_atan_ctx": "atan",
    "d128_atan2_ctx": "atan2",
    "d128_asinPi_ctx": "asinPi",
    "d128_acosPi_ctx": "acosPi",
    "d128_atanPi_ctx": "atanPi",
    "d128_atan2Pi_ctx": "atan2Pi",
    "d128_toString": "tosci",
    "d128_toEngString": "toeng",
    "d128_toExpString": "toexp",
    "d128_toRawString": "toraw",
    "d128_toIntelLibbidString": "tointellibbid",
    "d128_isLess_ctx": "isless",
    "d128_isEqual_ctx": "isequal",
    "d128_isFinite": "isfinite",
    "d128_isInf": "isinf",
    "d128_isNaN": "isnan",
    "d128_isQNaN": "isqnan",
    "d128_isSignaling": "issignaling",
    "d128_isSigned": "issigned",
    "d128_roundToIntegralSignalInexact": "tointegralx",
    "d128_round_integral_nearest_even": "round_integral_nearest_even",
    "d128_round_integral_nearest_away": "round_integral_nearest_away",
    "d128_round_integral_zero": "round_integral_zero",
    "d128_round_integral_positive": "round_integral_positive",
    "d128_round_integral_negative": "round_integral_negative",
    "d128_minimum_ctx": "minimum",
    "d128_maximum_ctx": "maximum",
    "d128_minimumMagnitude_ctx": "minimummag",
    "d128_maximumMagnitude_ctx": "maximummag",
    "d128_minimumNumber_ctx": "min",
    "d128_maximumNumber_ctx": "max",
    "d128_minimumMagnitudeNumber_ctx": "minmag",
    "d128_maximumMagnitudeNumber_ctx": "maxmag",
    "d128_totalOrder": "totalorder",
    "d128_totalOrderMag": "totalordermag",
    "d128_fitsInt64": "fitsint64",
    "d128_fitsUInt64": "fitsuint64",
    "d128_square_ctx": "square",
    "d128_from_bid64": "from_bid64",
    "d128_from_dpd64": "from_dpd64",
    "d128_parse": "parse",
    "d128_parse_ctx": "parse_ctx",
    "d128_toInt64SignalInexact_ctx": "to_int64_xmode",
}

_ROUNDING = {
    "TIES_TO_EVEN": Rounding.TIES_TO_EVEN,
    "TIES_TO_AWAY": Rounding.TIES_TO_AWAY,
    "TOWARD_ZERO": Rounding.TOWARD_ZERO,
    "TOWARD_POSITIVE": Rounding.TOWARD_POSITIVE,
    "TOWARD_NEGATIVE": Rounding.TOWARD_NEGATIVE,
    "AWAY_FROM_ZERO": Rounding.AWAY_FROM_ZERO,
    "05_UP": Rounding.ROUND_05_UP,
}


def parse(text, file):
    """Parse a whole native resource file into cases. Blank and ``//`` lines
    are skipped; every other line must be a case, or this raises."""
    cases = []
    for i, line in enumerate(text.splitlines()):
        s = line.strip()
        if not s or s.startswith("//"):
            continue
        try:
            cases.append(_parse_line(s))
        except ValueError as why:
            raise ValueError("native %s:%d: %s: %s" % (file, i + 1, why, s)) from None
    return cases


def _parse_line(s):
    toks = s.split()
    if "->" not in toks:
        raise ValueError("no '->'")
    arrow = toks.index("->")
    # op rounding op1 [op2 op3] -> result [flags]
    if arrow < 3 or arrow + 1 >= len(toks):
        raise ValueError("malformed line")
    operation = _OPERATION.get(toks[0])
    if operation is None:
        raise ValueError("unknown op name")
    rounding = _ROUNDING.get(toks[1])
    if rounding is None:
        raise ValueError("unknown rounding name '%s'" % toks[1])
    flags = toks[arrow + 2] if arrow + 2 < len(toks) else ""
    return Case(
        source="native",
        text=s,
        token=toks[0],
        operation=operation,
        operands=toks[2:arrow],
        result=toks[arrow + 1],
        expected_flags=flag_letters_canonical(flags),
        rounding=rounding,
    )
