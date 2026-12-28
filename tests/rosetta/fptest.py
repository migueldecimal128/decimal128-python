# SPDX-FileCopyrightText: 2026 MiguelDecimal128
# SPDX-License-Identifier: MIT

"""IBM FPgen (fptest) parser, ported from the Rust reference `fptest.rs`.

Line: <format><op> <round> [<traps>] <op1> [<op2>] -> <result> [<exceptions>].
A coarse width pre-filter keeps only d128 lines; only `+ - * /` are in scope.
"""

from decimal128 import Rounding

from . import shared
from .case import Case, CAIRO, FPTEST, flag_letters_canonical

_ROUNDING = {
    "=0": Rounding.TIES_TO_EVEN,
    "=^": Rounding.TIES_TO_AWAY,
    ">": Rounding.TOWARD_POSITIVE,
    "<": Rounding.TOWARD_NEGATIVE,
    "0": Rounding.TOWARD_ZERO,
}


def _is_trapped_exception(s):
    return bool(s) and all(c in "xuozi" for c in s)


def _parse_line(line, source=FPTEST):
    """One fptest or cairo line (the two share this syntax; the source picks the
    map and the rounding-token dialect)."""
    tokens = line.split()
    if not tokens:
        return None
    fmt = shared.scope(source, "format") or ""
    if not fmt or not tokens[0].startswith(fmt):
        return None  # coarse width pre-filter: only fptest.map's format (d128)
    symbol = tokens[0][len(fmt):]
    operation = shared.op_for(source, symbol)
    if operation is None:
        return None
    round_tok = tokens[1]
    if source == CAIRO and round_tok == "h>":
        rounding = Rounding.TIES_TO_AWAY  # Cairo spells ties-to-away `h>`; fptest has no such token
    else:
        rounding = _ROUNDING[round_tok]
    i = 2
    if _is_trapped_exception(tokens[2]):
        traps = tokens[2]
        i += 1
    else:
        traps = ""
    operands = []
    while tokens[i] != "->":
        operands.append(tokens[i])
        i += 1
    i += 1
    result = tokens[i]
    i += 1
    exceptions = tokens[i] if i < len(tokens) else ""
    return Case(
        source=source, text=line, operation=operation, operands=operands,
        result=result, expected_flags=flag_letters_canonical(exceptions),
        rounding=rounding, traps=traps, token=symbol,
    )


def iter_cairo(lines):
    """The in-scope cases of cairo `lines`, one at a time (cairo files are large)."""
    for line in lines:
        case = _parse_line(line.rstrip("\n"), CAIRO)
        if case is not None:
            yield case


def parse(text):
    out = []
    for line in text.splitlines():
        case = _parse_line(line)
        if case is not None:
            out.append(case)
    return out
