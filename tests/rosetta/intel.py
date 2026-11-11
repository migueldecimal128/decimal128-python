"""Intel readtest.in (bid128) parser, ported from the Rust reference `intel.rs`.

Line: <func> <rnd-int> <op1> [op2] [op3] <result> <flags-hex> [tail-attrs].
A coarse `bid128_` pre-filter drops non-bid128 ops; the include map partitions
the survivors. The flag register is the rightmost bare 1-2 hex-digit token.
"""

from decimal128 import Rounding

from .case import Case, INTEL
from .skips import INTEL_SKIPS  # noqa: F401  (re-exported for the driver)

CORPUS_FILE = "readtest.in"

_OPERATION = {
    "bid128_abs": "abs", "bid128_add": "add", "bid128_class": "ieeeclass",
    "bid128_copySign": "copysign", "bid128_div": "divide", "bid128_exp": "exp",
    "bid128_exp10": "exp10", "bid128_expm1": "expm1", "bid128_fma": "fma", "bid128_isFinite": "isfinite",
    "bid128_isInf": "isinf", "bid128_isNaN": "isnan", "bid128_isNormal": "isnormal",
    "bid128_isSignaling": "issignaling", "bid128_isSigned": "issigned",
    "bid128_isSubnormal": "issubnormal", "bid128_isZero": "iszero",
    "bid128_log": "ln", "bid128_log10": "log10", "bid128_log1p": "lnp1", "bid128_maxnum": "max",
    "bid128_maxnum_mag": "maxmag", "bid128_minnum": "min", "bid128_minnum_mag": "minmag",
    "bid128_mul": "multiply", "bid128_nextdown": "nextminus", "bid128_nextup": "nextplus",
    "bid128_quantexp": "quantexp", "bid128_quantize": "quantize",
    "bid128_quiet_equal": "isequal", "bid128_quiet_greater": "isgreater",
    "bid128_quiet_greater_equal": "isgreaterequal",
    "bid128_quiet_greater_unordered": "isgreaterunordered",
    "bid128_quiet_less": "isless", "bid128_quiet_less_equal": "islessequal",
    "bid128_quiet_less_unordered": "islessunordered", "bid128_quiet_not_equal": "isnotequal",
    "bid128_quiet_not_greater": "isnotgreater", "bid128_quiet_not_less": "isnotless",
    "bid128_quiet_ordered": "isordered", "bid128_quiet_unordered": "isunordered",
    "bid128_rem": "remaindernear", "bid128_round_integral_exact": "tointegralx",
    "bid128_round_integral_nearest_away": "round_integral_nearest_away",
    "bid128_round_integral_nearest_even": "round_integral_nearest_even",
    "bid128_round_integral_negative": "round_integral_negative",
    "bid128_round_integral_positive": "round_integral_positive",
    "bid128_round_integral_zero": "round_integral_zero",
    "bid128_sameQuantum": "samequantum", "bid128_scalbn": "scaleb",
    "bid128_signaling_greater": "sig_greater",
    "bid128_signaling_greater_equal": "sig_greater_equal",
    "bid128_signaling_greater_unordered": "sig_greater_unordered",
    "bid128_signaling_less": "sig_less", "bid128_signaling_less_equal": "sig_less_equal",
    "bid128_signaling_less_unordered": "sig_less_unordered",
    "bid128_signaling_not_greater": "sig_not_greater",
    "bid128_signaling_not_less": "sig_not_less", "bid128_sqrt": "sqrt",
    "bid128_sub": "subtract", "bid128_to_int64_ceil": "to_int64_ceil",
    "bid128_to_int64_floor": "to_int64_floor", "bid128_to_int64_int": "to_int64_int",
    "bid128_to_int64_rnint": "to_int64_rnint", "bid128_to_int64_rninta": "to_int64_rninta",
    "bid128_to_int64_xceil": "to_int64_xceil", "bid128_to_int64_xfloor": "to_int64_xfloor",
    "bid128_to_int64_xint": "to_int64_xint", "bid128_to_int64_xrnint": "to_int64_xrnint",
    "bid128_to_int64_xrninta": "to_int64_xrninta",
    # Unsigned convert-to-integer: the full directed family, mirroring the signed
    # to_int64_* set (DecimalContext.convert_to_unsigned_integer[_signaling_inexact]).
    "bid128_to_uint64_ceil": "to_uint64_ceil",
    "bid128_to_uint64_floor": "to_uint64_floor", "bid128_to_uint64_int": "to_uint64_int",
    "bid128_to_uint64_rnint": "to_uint64_rnint", "bid128_to_uint64_rninta": "to_uint64_rninta",
    "bid128_to_uint64_xceil": "to_uint64_xceil", "bid128_to_uint64_xfloor": "to_uint64_xfloor",
    "bid128_to_uint64_xint": "to_uint64_xint", "bid128_to_uint64_xrnint": "to_uint64_xrnint",
    "bid128_to_uint64_xrninta": "to_uint64_xrninta",
    "bid128_totalOrder": "totalorder",
    "bid128_totalOrderMag": "totalordermag",
}

_ROUNDING = {
    0: Rounding.TIES_TO_EVEN, 1: Rounding.TOWARD_NEGATIVE,
    2: Rounding.TOWARD_POSITIVE, 3: Rounding.TOWARD_ZERO, 4: Rounding.TIES_TO_AWAY,
}

_HEXDIGITS = set("0123456789abcdefABCDEF")


def _flag_letters(reg):
    s = []
    if reg & 0x20:
        s.append("x")
    if reg & 0x10:
        s.append("u")
    if reg & 0x08:
        s.append("o")
    if reg & 0x04:
        s.append("z")
    if reg & 0x01:
        s.append("i")
    return "".join(s)


def _strip_hex_prefix(tok):
    if tok.startswith(("0x", "0X")):
        return tok[2:]
    return tok


def _is_flag_register(tok):
    t = _strip_hex_prefix(tok)
    return (1 <= len(t) <= 2) and all(c in _HEXDIGITS for c in t)


def _parse_line(line):
    i = line.find("--")
    body = line[:i] if i >= 0 else line
    tokens = body.split()
    if not tokens:
        return None
    operation = _OPERATION.get(tokens[0])
    if operation is None:
        return None
    flag_idx = None
    for j in range(len(tokens) - 1, -1, -1):
        if _is_flag_register(tokens[j]):
            flag_idx = j
            break
    if flag_idx is None or flag_idx < 4:
        return None
    try:
        rcode = int(tokens[1])
    except ValueError:
        return None
    try:
        flag_reg = int(_strip_hex_prefix(tokens[flag_idx]), 16)
    except ValueError:
        return None
    result = tokens[flag_idx - 1]
    operands = tokens[2:flag_idx - 1]
    return Case(
        source=INTEL, text=line.strip(), operation=operation, operands=operands,
        result=result, expected_flags=_flag_letters(flag_reg),
        rounding=_ROUNDING[rcode], traps="",
    )


def parse(text):
    out = []
    for line in text.splitlines():
        case = _parse_line(line)
        if case is not None:
            out.append(case)
    return out
