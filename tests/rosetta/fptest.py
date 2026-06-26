"""IBM FPgen (fptest) parser, ported from the Rust reference `fptest.rs`.

Line: <format><op> <round> [<traps>] <op1> [<op2>] -> <result> [<exceptions>].
A coarse width pre-filter keeps only d128 lines; only `+ - * /` are in scope.
"""

from decimal128 import Rounding

from .case import Case, FPTEST, flag_letters_canonical

CORPUS_FILES = [
    "Decimal-Basic-Types-Inputs.fptest",
    "Decimal-Basic-Types-Intermediate.fptest",
    "Decimal-Clamping.fptest",
    "Decimal-Mul-Trailing-Zeros.fptest",
    "Decimal-Overflow-correctedByMTH.fptest",
    "Decimal-Rounding.fptest",
    "Decimal-Trailing-And-Leading-Zeros-Input.fptest",
    "Decimal-Trailing-And-Leading-Zeros-Result.fptest",
    "Decimal-Underflow.fptest",
]

_OPERATION = {"+": "add", "-": "subtract", "*": "multiply", "/": "divide"}

_ROUNDING = {
    "=0": Rounding.TO_NEAREST_OR_EVEN,
    "=^": Rounding.TO_NEAREST_OR_AWAY_FROM_ZERO,
    ">": Rounding.TOWARD_POSITIVE,
    "<": Rounding.TOWARD_NEGATIVE,
    "0": Rounding.TOWARD_ZERO,
}


def _is_trapped_exception(s):
    return bool(s) and all(c in "xuozi" for c in s)


def _parse_line(line):
    tokens = line.split()
    if not tokens:
        return None
    head = tokens[0]
    if not head.startswith("d128"):
        return None  # coarse width pre-filter: only decimal128 survives
    symbol = head[4:]  # len("d128")
    operation = _OPERATION.get(symbol)
    if operation is None:
        return None
    round_tok = tokens[1]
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
        source=FPTEST, text=line, operation=operation, operands=operands,
        result=result, expected_flags=flag_letters_canonical(exceptions),
        rounding=_ROUNDING[round_tok], traps=traps,
    )


def parse(text):
    out = []
    for line in text.splitlines():
        case = _parse_line(line)
        if case is not None:
            out.append(case)
    return out
