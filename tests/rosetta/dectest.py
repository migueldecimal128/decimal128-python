# SPDX-FileCopyrightText: 2026 MiguelDecimal128
# SPDX-License-Identifier: MIT

"""Cowlishaw dectest parser, ported from the Rust reference `dectest.rs`.

Directive lines (`key: value`) update a running environment; test lines (with
`->`) are parsed against it. Only precision-34 blocks under a supported rounding
mode emit a Case.
"""

from decimal128 import Rounding

from . import shared
from .case import Case, DECTEST

_ROUNDING = {
    "half_even": Rounding.TIES_TO_EVEN,
    "half_up": Rounding.TIES_TO_AWAY,
    "ceiling": Rounding.TOWARD_POSITIVE,
    "floor": Rounding.TOWARD_NEGATIVE,
    "down": Rounding.TOWARD_ZERO,
    "up": Rounding.AWAY_FROM_ZERO,
    "05up": Rounding.ROUND_05_UP,
    # half_down (and unknown): unsupported -> drop the block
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
    """Strip a trailing `--` comment: the leftmost `--` outside a single- or
    double-quoted operand (dqbas504 toSci '--1', dqbas555 toSci '1E--1';
    RosettaHarnessAlignmentWorkOrder.md Phase 4). A doubled quote toggles twice."""
    quote = None
    for i, c in enumerate(line):
        if quote is None:
            if c in "'\"":
                quote = c
            elif line.startswith("--", i):
                return line[:i]
        elif c == quote:
            quote = None
    return line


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
    # Every operation maps through resources/rosetta/dectest.map; an excluded or
    # undecided token is dropped here and caught by check_rosetta.py.
    token = lhs_tokens[1].lower()
    operation = shared.op_for("dectest", token)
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
        rounding=rounding, traps="", token=token,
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
        if str(precision) != shared.scope("dectest", "precision"):
            continue  # dectest.map's `precision` scope rule
        if "->" not in raw:
            continue
        case = _parse_case(raw, rounding)
        if case is None:
            continue
        if any(o == "#" for o in case.operands):
            continue
        out.append(case)
    return out
