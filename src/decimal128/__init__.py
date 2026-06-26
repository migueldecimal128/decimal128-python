"""decimal128 -- a first-class Decimal128 type over the decimal128-c core.

Phases 0-3: the immutable ``Decimal128`` value type (arithmetic, comparison,
three-way compare, sign, classification, quantum, integer conversion, min/max,
next_up/next_down, quantize, round_to_integral, scaleb/logb,
strip_trailing_zeros, formatting), plus the ``DecimalContext`` rounding/flag
environment with the modifier-as-receiver arithmetic surface, thread-local
``getcontext`` / ``setcontext`` / ``localcontext``, the supporting enums, and the
trapping flag -> exception mapping. The remaining surface (math, interchange)
lands in later phases.
"""

from ._decimal128 import (
    Decimal128,
    DecimalContext,
    Rounding,
    DecimalFlags,
    DecimalComparison,
    IEEEClass,
    DecimalStyle,
    Finance,
    AmortizationRow,
    getcontext,
    setcontext,
    localcontext,
    DecimalException,
    InvalidOperation,
    DivisionByZero,
    Overflow,
    Underflow,
    Inexact,
)

__all__ = [
    "Decimal128",
    "DecimalContext",
    "Rounding",
    "DecimalFlags",
    "DecimalComparison",
    "IEEEClass",
    "DecimalStyle",
    "Finance",
    "AmortizationRow",
    "getcontext",
    "setcontext",
    "localcontext",
    "DecimalException",
    "InvalidOperation",
    "DivisionByZero",
    "Overflow",
    "Underflow",
    "Inexact",
]
