# SPDX-FileCopyrightText: 2026 MiguelDecimal128
# SPDX-License-Identifier: MIT

"""Intel readtest.in (bid128) parser, ported from the Rust reference `intel.rs`.

Line: <func> <rnd-int> <op1> [op2] [op3] <result> <flags-hex> [tail-attrs].
A coarse `bid128_` pre-filter drops non-bid128 ops; the include map partitions
the survivors. The flag register is the rightmost bare 1-2 hex-digit token.
"""

from decimal128 import Rounding

from .case import Case, INTEL
from . import shared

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
    operation = shared.op_for("intel", tokens[0])  # excluded / undecided: dropped (check_rosetta.py)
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
        rounding=_ROUNDING[rcode], traps="", token=tokens[0],
    )


def parse(text):
    out = []
    for line in text.splitlines():
        case = _parse_line(line)
        if case is not None:
            out.append(case)
    return out
