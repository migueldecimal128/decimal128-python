"""Intel readtest.in (bid128) parser, ported from the Rust reference `intel.rs`.

Line: <func> <rnd-int> <op1> [op2] [op3] <result> <flags-hex> [tail-attrs].
A coarse `bid128_` pre-filter drops non-bid128 ops; the include map partitions
the survivors. The flag register is the rightmost bare 1-2 hex-digit token.
"""

from decimal128 import Rounding

from .case import Case, INTEL
from .skips import INTEL_SKIPS, intel_skips  # noqa: F401  (re-exported for the driver)

CORPUS_FILE = "readtest.in"

# Rosetta.md §9 partition: every in-scope (bid128_) corpus token is in exactly one
# of INCLUDE (token -> wrapper dispatch token) or EXCLUDE (token -> reason it is
# not run); tests/test_rosetta.py fails otherwise. Keys and reasons are Swift's
# (RosettaIntelMaps), verbatim. The C99-named entries (copy, negate, from_*,
# ldexp, scalbln, logb, llquantexp, nearbyint, llrint, lrint, llround, lround)
# map to the IEEE 754 operation the core implements
# (RosettaCoveragePartitionWorkOrder.md Phase 1).
INCLUDE = {
    'bid128_abs': 'abs',
    'bid128_add': 'add',
    'bid128_class': 'ieeeclass',
    'bid128_copy': 'copy',
    'bid128_copySign': 'copysign',
    'bid128_div': 'divide',
    'bid128_exp': 'exp',
    'bid128_exp10': 'exp10',
    'bid128_expm1': 'expm1',
    'bid128_fma': 'fma',
    'bid128_from_int32': 'from_int64',
    'bid128_from_int64': 'from_int64',
    'bid128_from_string': 'parse_ctx',
    'bid128_from_uint32': 'from_uint64',
    'bid128_from_uint64': 'from_uint64',
    'bid128_isFinite': 'isfinite',
    'bid128_isInf': 'isinf',
    'bid128_isNaN': 'isnan',
    'bid128_isNormal': 'isnormal',
    'bid128_isSignaling': 'issignaling',
    'bid128_isSigned': 'issigned',
    'bid128_isSubnormal': 'issubnormal',
    'bid128_isZero': 'iszero',
    'bid128_ldexp': 'scaleb',
    'bid128_llquantexp': 'quantexp',
    'bid128_llrint': 'to_int64_xmode',
    'bid128_llround': 'to_int64_rninta',
    'bid128_log': 'ln',
    'bid128_log10': 'log10',
    'bid128_log1p': 'lnp1',
    'bid128_logb': 'logb',
    'bid128_lrint': 'to_int64_xmode',
    'bid128_lround': 'to_int64_rninta',
    'bid128_maxnum': 'max',
    'bid128_maxnum_mag': 'maxmag',
    'bid128_minnum': 'min',
    'bid128_minnum_mag': 'minmag',
    'bid128_mul': 'multiply',
    'bid128_nearbyint': 'round_integral_mode',
    'bid128_negate': 'minus',
    'bid128_nextdown': 'nextminus',
    'bid128_nextup': 'nextplus',
    'bid128_quantexp': 'quantexp',
    'bid128_quantize': 'quantize',
    'bid128_quiet_equal': 'isequal',
    'bid128_quiet_greater': 'isgreater',
    'bid128_quiet_greater_equal': 'isgreaterequal',
    'bid128_quiet_greater_unordered': 'isgreaterunordered',
    'bid128_quiet_less': 'isless',
    'bid128_quiet_less_equal': 'islessequal',
    'bid128_quiet_less_unordered': 'islessunordered',
    'bid128_quiet_not_equal': 'isnotequal',
    'bid128_quiet_not_greater': 'isnotgreater',
    'bid128_quiet_not_less': 'isnotless',
    'bid128_quiet_ordered': 'isordered',
    'bid128_quiet_unordered': 'isunordered',
    'bid128_rem': 'remaindernear',
    'bid128_round_integral_exact': 'tointegralx',
    'bid128_round_integral_nearest_away': 'round_integral_nearest_away',
    'bid128_round_integral_nearest_even': 'round_integral_nearest_even',
    'bid128_round_integral_negative': 'round_integral_negative',
    'bid128_round_integral_positive': 'round_integral_positive',
    'bid128_round_integral_zero': 'round_integral_zero',
    'bid128_sameQuantum': 'samequantum',
    'bid128_scalbln': 'scaleb',
    'bid128_scalbn': 'scaleb',
    'bid128_signaling_greater': 'sig_greater',
    'bid128_signaling_greater_equal': 'sig_greater_equal',
    'bid128_signaling_greater_unordered': 'sig_greater_unordered',
    'bid128_signaling_less': 'sig_less',
    'bid128_signaling_less_equal': 'sig_less_equal',
    'bid128_signaling_less_unordered': 'sig_less_unordered',
    'bid128_signaling_not_greater': 'sig_not_greater',
    'bid128_signaling_not_less': 'sig_not_less',
    'bid128_sqrt': 'sqrt',
    'bid128_sub': 'subtract',
    'bid128_to_int64_ceil': 'to_int64_ceil',
    'bid128_to_int64_floor': 'to_int64_floor',
    'bid128_to_int64_int': 'to_int64_int',
    'bid128_to_int64_rnint': 'to_int64_rnint',
    'bid128_to_int64_rninta': 'to_int64_rninta',
    'bid128_to_int64_xceil': 'to_int64_xceil',
    'bid128_to_int64_xfloor': 'to_int64_xfloor',
    'bid128_to_int64_xint': 'to_int64_xint',
    'bid128_to_int64_xrnint': 'to_int64_xrnint',
    'bid128_to_int64_xrninta': 'to_int64_xrninta',
    'bid128_to_uint64_ceil': 'to_uint64_ceil',
    'bid128_to_uint64_floor': 'to_uint64_floor',
    'bid128_to_uint64_int': 'to_uint64_int',
    'bid128_to_uint64_rnint': 'to_uint64_rnint',
    'bid128_to_uint64_rninta': 'to_uint64_rninta',
    'bid128_to_uint64_xceil': 'to_uint64_xceil',
    'bid128_to_uint64_xfloor': 'to_uint64_xfloor',
    'bid128_to_uint64_xint': 'to_uint64_xint',
    'bid128_to_uint64_xrnint': 'to_uint64_xrnint',
    'bid128_to_uint64_xrninta': 'to_uint64_xrninta',
    'bid128_totalOrder': 'totalorder',
    'bid128_totalOrderMag': 'totalordermag',
}

EXCLUDE = {
    'bid128_acos': 'trig/inverse-trig — not required by IEEE 754-2019 decimal',
    'bid128_acosh': 'trig/inverse-trig — not required by IEEE 754-2019 decimal',
    'bid128_asin': 'trig/inverse-trig — not required by IEEE 754-2019 decimal',
    'bid128_asinh': 'trig/inverse-trig — not required by IEEE 754-2019 decimal',
    'bid128_atan': 'trig/inverse-trig — not required by IEEE 754-2019 decimal',
    'bid128_atan2': 'trig/inverse-trig — not required by IEEE 754-2019 decimal',
    'bid128_atanh': 'trig/inverse-trig — not required by IEEE 754-2019 decimal',
    'bid128_cbrt': 'not an IEEE 754-2019 operation (rootn covers cube roots)',
    'bid128_cos': 'trig/inverse-trig — not required by IEEE 754-2019 decimal',
    'bid128_cosh': 'trig/inverse-trig — not required by IEEE 754-2019 decimal',
    'bid128_erf': 'not an IEEE 754-2019 operation',
    'bid128_erfc': 'not an IEEE 754-2019 operation',
    'bid128_exp2': 'IEEE 754-2019 §9.2 recommended operation, not implemented',
    'bid128_fdim': 'C99 <math.h> helper with no IEEE 754 counterpart in the core',
    'bid128_fmod': 'C fmod is exact for any quotient; d128_remainderTrunc (GDAS remainder) raises division-impossible when the quotient exceeds 34 digits (10 of 90 vectors differ)',
    'bid128_frexp': 'C99 <math.h> helper with no IEEE 754 counterpart in the core (two results)',
    'bid128_hypot': 'IEEE 754-2019 §9.2 recommended operation, not implemented',
    'bid128_ilogb': 'integer-result logB — not implemented; bid128_logb covers the value',
    'bid128_inf': 'special-value constructor — out of scope (library builds these directly)',
    'bid128_isCanonical': 'isCanonical over a UBD value is always true (754-conformant: UBD admits only canonical representations). Intel tests BID-encoding canonicality, which is normalized away at decode per 754-2019 — not a property of a decoded value, so not expressible through d128_isCanonical (which is correctly a `{ true }` stub).',
    'bid128_lgamma': 'not an IEEE 754-2019 operation',
    'bid128_log2': 'IEEE 754-2019 §9.2 recommended operation, not implemented (log2p1 is)',
    'bid128_modf': 'C99 <math.h> helper with no IEEE 754 counterpart in the core (two results)',
    'bid128_nan': 'special-value constructor — out of scope (library builds these directly)',
    'bid128_nextafter': 'nextafter/nexttoward — declined (not in IEEE 754-2019; see decision log)',
    'bid128_nexttoward': 'nextafter/nexttoward — declined (not in IEEE 754-2019; see decision log)',
    'bid128_pow': 'not yet passing (134/168 in Phase 0): inexact-result cohort (punchlist: pow drops a trailing zero), x < 0 with a huge integer y (punchlist), and Intel conventions; include when fixed',
    'bid128_quantum': '754 quantum as a decimal (1E q) — not implemented; quantexp covers the exponent',
    'bid128_radix': 'radix() constant accessor — trivially 10; not a test-worthy operation',
    'bid128_sin': 'trig/inverse-trig — not required by IEEE 754-2019 decimal',
    'bid128_sinh': 'trig/inverse-trig — not required by IEEE 754-2019 decimal',
    'bid128_tan': 'trig/inverse-trig — not required by IEEE 754-2019 decimal',
    'bid128_tanh': 'trig/inverse-trig — not required by IEEE 754-2019 decimal',
    'bid128_tgamma': 'not an IEEE 754-2019 operation',
    'bid128_to_bid32': 'narrowing to other decimal width — out of scope (this library is decimal128 only)',
    'bid128_to_bid64': 'narrowing to other decimal width — out of scope (this library is decimal128 only)',
    'bid128_to_binary128': 'decimal→binary interchange conversion — out of scope',
    'bid128_to_binary32': 'decimal→binary interchange conversion — out of scope',
    'bid128_to_binary64': 'decimal→binary interchange conversion — out of scope',
    'bid128_to_binary80': 'decimal→binary interchange conversion — out of scope',
    'bid128_to_int16_ceil': '8/16/32-bit integer conversion — out of scope (int64 and uint64 are in scope)',
    'bid128_to_int16_floor': '8/16/32-bit integer conversion — out of scope (int64 and uint64 are in scope)',
    'bid128_to_int16_int': '8/16/32-bit integer conversion — out of scope (int64 and uint64 are in scope)',
    'bid128_to_int16_rnint': '8/16/32-bit integer conversion — out of scope (int64 and uint64 are in scope)',
    'bid128_to_int16_rninta': '8/16/32-bit integer conversion — out of scope (int64 and uint64 are in scope)',
    'bid128_to_int16_xceil': '8/16/32-bit integer conversion — out of scope (int64 and uint64 are in scope)',
    'bid128_to_int16_xfloor': '8/16/32-bit integer conversion — out of scope (int64 and uint64 are in scope)',
    'bid128_to_int16_xint': '8/16/32-bit integer conversion — out of scope (int64 and uint64 are in scope)',
    'bid128_to_int16_xrnint': '8/16/32-bit integer conversion — out of scope (int64 and uint64 are in scope)',
    'bid128_to_int16_xrninta': '8/16/32-bit integer conversion — out of scope (int64 and uint64 are in scope)',
    'bid128_to_int32_ceil': '8/16/32-bit integer conversion — out of scope (int64 and uint64 are in scope)',
    'bid128_to_int32_floor': '8/16/32-bit integer conversion — out of scope (int64 and uint64 are in scope)',
    'bid128_to_int32_int': '8/16/32-bit integer conversion — out of scope (int64 and uint64 are in scope)',
    'bid128_to_int32_rnint': '8/16/32-bit integer conversion — out of scope (int64 and uint64 are in scope)',
    'bid128_to_int32_rninta': '8/16/32-bit integer conversion — out of scope (int64 and uint64 are in scope)',
    'bid128_to_int32_xceil': '8/16/32-bit integer conversion — out of scope (int64 and uint64 are in scope)',
    'bid128_to_int32_xfloor': '8/16/32-bit integer conversion — out of scope (int64 and uint64 are in scope)',
    'bid128_to_int32_xint': '8/16/32-bit integer conversion — out of scope (int64 and uint64 are in scope)',
    'bid128_to_int32_xrnint': '8/16/32-bit integer conversion — out of scope (int64 and uint64 are in scope)',
    'bid128_to_int32_xrninta': '8/16/32-bit integer conversion — out of scope (int64 and uint64 are in scope)',
    'bid128_to_int8_ceil': '8/16/32-bit integer conversion — out of scope (int64 and uint64 are in scope)',
    'bid128_to_int8_floor': '8/16/32-bit integer conversion — out of scope (int64 and uint64 are in scope)',
    'bid128_to_int8_int': '8/16/32-bit integer conversion — out of scope (int64 and uint64 are in scope)',
    'bid128_to_int8_rnint': '8/16/32-bit integer conversion — out of scope (int64 and uint64 are in scope)',
    'bid128_to_int8_rninta': '8/16/32-bit integer conversion — out of scope (int64 and uint64 are in scope)',
    'bid128_to_int8_xceil': '8/16/32-bit integer conversion — out of scope (int64 and uint64 are in scope)',
    'bid128_to_int8_xfloor': '8/16/32-bit integer conversion — out of scope (int64 and uint64 are in scope)',
    'bid128_to_int8_xint': '8/16/32-bit integer conversion — out of scope (int64 and uint64 are in scope)',
    'bid128_to_int8_xrnint': '8/16/32-bit integer conversion — out of scope (int64 and uint64 are in scope)',
    'bid128_to_int8_xrninta': '8/16/32-bit integer conversion — out of scope (int64 and uint64 are in scope)',
    'bid128_to_string': "Intel's own text format (+cccE±q, +Inf, +NaN); our raw format differs only in sign and special-value spelling",
    'bid128_to_uint16_ceil': '8/16/32-bit integer conversion — out of scope (int64 and uint64 are in scope)',
    'bid128_to_uint16_floor': '8/16/32-bit integer conversion — out of scope (int64 and uint64 are in scope)',
    'bid128_to_uint16_int': '8/16/32-bit integer conversion — out of scope (int64 and uint64 are in scope)',
    'bid128_to_uint16_rnint': '8/16/32-bit integer conversion — out of scope (int64 and uint64 are in scope)',
    'bid128_to_uint16_rninta': '8/16/32-bit integer conversion — out of scope (int64 and uint64 are in scope)',
    'bid128_to_uint16_xceil': '8/16/32-bit integer conversion — out of scope (int64 and uint64 are in scope)',
    'bid128_to_uint16_xfloor': '8/16/32-bit integer conversion — out of scope (int64 and uint64 are in scope)',
    'bid128_to_uint16_xint': '8/16/32-bit integer conversion — out of scope (int64 and uint64 are in scope)',
    'bid128_to_uint16_xrnint': '8/16/32-bit integer conversion — out of scope (int64 and uint64 are in scope)',
    'bid128_to_uint16_xrninta': '8/16/32-bit integer conversion — out of scope (int64 and uint64 are in scope)',
    'bid128_to_uint32_ceil': '8/16/32-bit integer conversion — out of scope (int64 and uint64 are in scope)',
    'bid128_to_uint32_floor': '8/16/32-bit integer conversion — out of scope (int64 and uint64 are in scope)',
    'bid128_to_uint32_int': '8/16/32-bit integer conversion — out of scope (int64 and uint64 are in scope)',
    'bid128_to_uint32_rnint': '8/16/32-bit integer conversion — out of scope (int64 and uint64 are in scope)',
    'bid128_to_uint32_rninta': '8/16/32-bit integer conversion — out of scope (int64 and uint64 are in scope)',
    'bid128_to_uint32_xceil': '8/16/32-bit integer conversion — out of scope (int64 and uint64 are in scope)',
    'bid128_to_uint32_xfloor': '8/16/32-bit integer conversion — out of scope (int64 and uint64 are in scope)',
    'bid128_to_uint32_xint': '8/16/32-bit integer conversion — out of scope (int64 and uint64 are in scope)',
    'bid128_to_uint32_xrnint': '8/16/32-bit integer conversion — out of scope (int64 and uint64 are in scope)',
    'bid128_to_uint32_xrninta': '8/16/32-bit integer conversion — out of scope (int64 and uint64 are in scope)',
    'bid128_to_uint8_ceil': '8/16/32-bit integer conversion — out of scope (int64 and uint64 are in scope)',
    'bid128_to_uint8_floor': '8/16/32-bit integer conversion — out of scope (int64 and uint64 are in scope)',
    'bid128_to_uint8_int': '8/16/32-bit integer conversion — out of scope (int64 and uint64 are in scope)',
    'bid128_to_uint8_rnint': '8/16/32-bit integer conversion — out of scope (int64 and uint64 are in scope)',
    'bid128_to_uint8_rninta': '8/16/32-bit integer conversion — out of scope (int64 and uint64 are in scope)',
    'bid128_to_uint8_xceil': '8/16/32-bit integer conversion — out of scope (int64 and uint64 are in scope)',
    'bid128_to_uint8_xfloor': '8/16/32-bit integer conversion — out of scope (int64 and uint64 are in scope)',
    'bid128_to_uint8_xint': '8/16/32-bit integer conversion — out of scope (int64 and uint64 are in scope)',
    'bid128_to_uint8_xrnint': '8/16/32-bit integer conversion — out of scope (int64 and uint64 are in scope)',
    'bid128_to_uint8_xrninta': '8/16/32-bit integer conversion — out of scope (int64 and uint64 are in scope)',
}


def in_scope(func):
    """Coarse width pre-filter: only decimal128 (bid128_) tokens are partitioned."""
    return func.startswith("bid128_")


def corpus_tokens(text):
    """Every distinct in-scope operator token (first token, `--` comment stripped)."""
    out = set()
    for line in text.splitlines():
        i = line.find("--")
        body = line[:i] if i >= 0 else line
        tokens = body.split()
        if tokens and in_scope(tokens[0]):
            out.add(tokens[0])
    return out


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
    if not in_scope(tokens[0]):
        return None
    operation = INCLUDE.get(tokens[0])  # excluded / undecided: dropped (coverage test)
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
