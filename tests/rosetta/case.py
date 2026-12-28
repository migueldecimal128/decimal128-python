# SPDX-FileCopyrightText: 2026 MiguelDecimal128
# SPDX-License-Identifier: MIT

"""The neutral Rosetta case model shared by the corpus parsers.

Operand/result strings stay verbatim; decoding to Decimal128 is the dispatch
layer's job (each suite encodes operands differently). Ported from the Rust
reference `case.rs`.
"""

from dataclasses import dataclass, field

DECTEST = "dectest"
FPTEST = "fptest"
INTEL = "intel"
# The Cairo University decimal128 vectors: fptest syntax with `h>` (ties-to-away)
# and the `*+`/`*-`/`V` operators, cohort-exact, no trap column and no `#`
# result; reconciled strictly (bitwise value, every flag including `u`).
# CairoVectorsWorkOrder.md C-3, C-6, D-2.
CAIRO = "cairo"


@dataclass
class Case:
    source: str
    text: str                  # source line (for diagnostics / skip-list key)
    operation: str             # canonical lower-case op token
    operands: list             # raw operand strings
    result: str                # raw result string
    expected_flags: str        # canonical xuozi letter string
    rounding: object           # a Rounding enum member
    traps: str = ""            # fptest/cairo trap column (xuozi); empty elsewhere (a cairo case carrying one fails)
    token: str = ""            # corpus operator token (dectest lower-cased; native: the canonical op name)


def flag_letters_canonical(letters):
    """Canonical xuozi-ordered flag string; unknown letters ignored."""
    s = set(letters)
    return "".join(c for c in "xuozi" if c in s)
