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

def _Rounding_add(self, a, b):
    from ._decimal128 import _add_rnd
    return _add_rnd(a, b, self.value)

def _Rounding_subtract(self, a, b):
    from ._decimal128 import _subtract_rnd
    return _subtract_rnd(a, b, self.value)

def _Rounding_multiply(self, a, b):
    from ._decimal128 import _multiply_rnd
    return _multiply_rnd(a, b, self.value)

def _Rounding_divide(self, a, b):
    from ._decimal128 import _divide_rnd
    return _divide_rnd(a, b, self.value)

def _Rounding_quantize(self, a, b):
    from ._decimal128 import _quantize_rnd
    return _quantize_rnd(a, b, self.value)

def _Rounding_round_to_integral(self, a):
    from ._decimal128 import _rti_rnd
    return _rti_rnd(a, self.value)

def _Rounding_convert_to_integer(self, a):
    from ._decimal128 import _toint_rnd
    return _toint_rnd(a, self.value)

Rounding.add = _Rounding_add
Rounding.subtract = _Rounding_subtract
Rounding.multiply = _Rounding_multiply
Rounding.divide = _Rounding_divide
Rounding.quantize = _Rounding_quantize
Rounding.round_to_integral = _Rounding_round_to_integral
Rounding.convert_to_integer = _Rounding_convert_to_integer
