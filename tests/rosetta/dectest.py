"""Cowlishaw dectest parser, ported from the Rust reference `dectest.rs`.

Directive lines (`key: value`) update a running environment; test lines (with
`->`) are parsed against it. Only precision-34 blocks under a supported rounding
mode emit a Case.
"""

from decimal128 import Rounding

from .case import Case, DECTEST

CORPUS_FILES = [
    "_754_2019.dectest", "decQuad.decTest", "dqAbs.decTest", "dqAdd.decTest",
    "dqBase.decTest", "dqCanonical.decTest", "dqClass.decTest", "dqCompare.decTest",
    "dqCompareSig.decTest", "dqCompareTotal.decTest", "dqCompareTotalMag.decTest",
    "dqCopy.decTest", "dqCopyAbs.decTest", "dqCopyNegate.decTest", "dqCopySign.decTest",
    "dqDivide.decTest", "dqDivideInt.decTest", "dqEncode.decTest", "dqFMA.decTest",
    "dqLogB.decTest", "dqMax.decTest", "dqMaxMag.decTest", "dqMin.decTest",
    "dqMinMag.decTest", "dqMinus.decTest", "dqMultiply.decTest", "dqNextMinus.decTest",
    "dqNextPlus.decTest", "dqPlus.decTest", "dqQuantize.decTest", "dqReduce.decTest",
    "dqRemainder.decTest", "dqRemainderNear.decTest", "dqSameQuantum.decTest",
    "dqScaleB.decTest", "dqShift.decTest", "dqSubtract.decTest", "dqToIntegral.decTest",
    "exp.decTest", "ln.decTest", "log10.decTest",
]

# Rosetta.md §9 partition: dectest operation (lower-cased) -> wrapper dispatch
# token, and the excluded operations with their reasons (Swift's
# RosettaDectestMaps). canonical (dqCanonical decodes non-canonical DPD
# encodings) runs as copy; class compares the class by its dectest name.
INCLUDE = {
    'abs': 'abs',
    'add': 'add',
    'apply': 'apply',
    'canonical': 'copy',
    'class': 'ieeeclass',
    'compare': 'compare',
    'comparesig': 'comparesig',
    'comparetotal': 'comparetotal',
    'comparetotmag': 'comparetotmag',
    'copy': 'copy',
    'copyabs': 'copyabs',
    'copynegate': 'copynegate',
    'copysign': 'copysign',
    'divide': 'divide',
    'divideint': 'divideint',
    'exp': 'exp',
    'fma': 'fma',
    'ln': 'ln',
    'log10': 'log10',
    'logb': 'logb',
    'max': 'max',
    'maxmag': 'maxmag',
    'min': 'min',
    'minmag': 'minmag',
    'minus': 'minus',
    'multiply': 'multiply',
    'nextminus': 'nextminus',
    'nextplus': 'nextplus',
    'quantize': 'quantize',
    'reduce': 'reduce',
    'remainder': 'remainder',
    'remaindernear': 'remaindernear',
    'samequantum': 'samequantum',
    'scaleb': 'scaleb',
    'subtract': 'subtract',
    'toeng': 'toeng',
    'tointegralx': 'tointegralx',
    'tosci': 'tosci',
}

EXCLUDE = {
    'plus': 'plus (unary 0+x) — not an IEEE 754-2019 operation (Cowlishaw GDAS only); see dq-coverage decision log',
    'shift': 'shift (coefficient digit shift) — not an IEEE 754-2019 operation (Cowlishaw GDAS only); see dq-coverage decision log',
}


def corpus_tokens(text):
    """Every distinct operation token (lower-cased) on a test line, before any
    precision / rounding / skip filter."""
    out = set()
    for line in text.splitlines():
        raw = _strip_comment(line).strip()
        if "->" not in raw:
            continue
        tokens = raw.split()
        if len(tokens) > 1:
            out.add(tokens[1].lower())
    return out


_ROUNDING = {
    "half_even": Rounding.TIES_TO_EVEN,
    "half_up": Rounding.TIES_TO_AWAY,
    "ceiling": Rounding.TOWARD_POSITIVE,
    "floor": Rounding.TOWARD_NEGATIVE,
    "down": Rounding.TOWARD_ZERO,
    # up / 05up / half_down (and unknown): unsupported -> drop the block
}

_CONDITION_LETTER = {
    "invalid_operation": "i", "division_undefined": "i", "division_impossible": "i",
    "conversion_syntax": "i", "division_by_zero": "z", "overflow": "o",
    "underflow": "u", "inexact": "x",
}


def _expected_flags(rhs):
    s = set()
    for tok in rhs.split():
        c = _CONDITION_LETTER.get(tok.lower())
        if c:
            s.add(c)
    return "".join(c for c in "xuozi" if c in s)


def _strip_comment(line):
    i = line.find("--")
    return line[:i] if i >= 0 else line


def _split_whitespace_limit(s, limit):
    """Split on whitespace into at most `limit` tokens; the last keeps trailing text."""
    result = []
    n = len(s)
    i = 0
    while i < n and len(result) < limit - 1:
        while i < n and s[i].isspace():
            i += 1
        if i >= n:
            break
        start = i
        while i < n and not s[i].isspace():
            i += 1
        result.append(s[start:i])
    while i < n and s[i].isspace():
        i += 1
    if i < n:
        result.append(s[i:].strip())
    return result


def _parse_quoted_token(s, start):
    n = len(s)
    first = s[start]
    if first not in ("'", '"'):
        i = start
        while i < n and not s[i].isspace():
            i += 1
        return s[start:i], i
    quote = first
    sb = []
    i = start + 1
    while i < n:
        c = s[i]
        if c == quote:
            if i + 1 < n and s[i + 1] == quote:
                sb.append(quote)
                i += 2
                continue
            return "".join(sb), i + 1
        sb.append(c)
        i += 1
    raise ValueError("unterminated quoted token: %s" % s[start:])


def _extract_operands(text, maximum):
    result = []
    n = len(text)
    i = 0
    while i < n and len(result) < maximum:
        while i < n and text[i].isspace():
            i += 1
        if i >= n:
            break
        token, i = _parse_quoted_token(text, i)
        result.append(token)
    return result


def _parse_case(line, rounding):
    arrow = line.find("->")
    if arrow < 0:
        return None
    lhs = line[:arrow]
    rhs = line[arrow + 2:]
    lhs_tokens = _split_whitespace_limit(lhs, 3)
    if len(lhs_tokens) < 3:
        return None
    # Every operation maps through INCLUDE; an excluded or undecided token is
    # dropped here and caught by the coverage test.
    operation = INCLUDE.get(lhs_tokens[1].lower())
    if operation is None:
        return None
    operands = _extract_operands(lhs_tokens[2], 3)
    if not operands:
        return None
    rhs_trim = rhs.strip()
    result = _extract_operands(rhs_trim, 1)
    if not result:
        return None
    return Case(
        source=DECTEST, text=line, operation=operation, operands=operands,
        result=result[0], expected_flags=_expected_flags(rhs_trim),
        rounding=rounding, traps="",
    )


def parse(text):
    precision = 34
    rounding = Rounding.TIES_TO_EVEN
    out = []
    for line in text.splitlines():
        raw = _strip_comment(line).strip()
        if not raw:
            continue
        if (":" in raw) and ("->" not in raw):
            colon = raw.find(":")
            key = raw[:colon].strip().lower()
            value = raw[colon + 1:].strip().lower()
            if key == "precision":
                try:
                    precision = int(value)
                except ValueError:
                    pass
            elif key == "rounding":
                rounding = _ROUNDING.get(value)  # None marks unsupported modes
            continue
        if rounding is None:
            continue
        if precision != 34:
            continue
        if "->" not in raw:
            continue
        case = _parse_case(raw, rounding)
        if case is None:
            continue
        if any(o == "#" for o in case.operands):
            continue
        out.append(case)
    return out
