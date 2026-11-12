"""The neutral Rosetta case model shared by the corpus parsers.

Operand/result strings stay verbatim; decoding to Decimal128 is the dispatch
layer's job (each suite encodes operands differently). Ported from the Rust
reference `case.rs`.
"""

from dataclasses import dataclass, field

DECTEST = "dectest"
FPTEST = "fptest"
INTEL = "intel"


@dataclass
class Case:
    source: str
    text: str                  # source line (for diagnostics / skip-list key)
    operation: str             # canonical lower-case op token
    operands: list             # raw operand strings
    result: str                # raw result string
    expected_flags: str        # canonical xuozi letter string
    rounding: object           # a Rounding enum member
    traps: str = ""            # fptest trap column (xuozi); empty elsewhere
    token: str = ""            # corpus operator token (dectest lower-cased; native: the canonical op name)


def flag_letters_canonical(letters):
    """Canonical xuozi-ordered flag string; unknown letters ignored."""
    s = set(letters)
    return "".join(c for c in "xuozi" if c in s)
