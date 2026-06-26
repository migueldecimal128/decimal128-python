"""decimal128 -- a first-class Decimal128 type over the decimal128-c core.

Phases 0-2: the immutable ``Decimal128`` value type (arithmetic, comparison,
sign, str), plus the ``DecimalContext`` rounding/flag environment with the
modifier-as-receiver arithmetic surface, thread-local ``getcontext`` /
``setcontext`` / ``localcontext``, the ``Rounding`` / ``DecimalFlags`` enums, and
the trapping flag -> exception mapping. The full WrapperLayer.md surface (compare,
quantize, math, interchange) lands in later phases.
"""

from ._decimal128 import (
    Decimal128,
    DecimalContext,
    Rounding,
    DecimalFlags,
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
