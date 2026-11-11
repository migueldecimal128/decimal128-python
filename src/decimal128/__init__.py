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
    DecimalClass,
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
    "DecimalClass",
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

def _Rounding_convert_to_unsigned_integer(self, a):
    from ._decimal128 import _touint_rnd
    return _touint_rnd(a, self.value)

# Math family on the rounding direction (flag-free): operands positional, rounding
# is the receiver — the no-flag counterpart of the DecimalContext math.
def _Rounding_square_root(self, a):
    from ._decimal128 import _sqrt_rnd
    return _sqrt_rnd(a, self.value)

def _Rounding_square(self, a):
    from ._decimal128 import _square_rnd
    return _square_rnd(a, self.value)

def _Rounding_fma(self, a, b, c):
    from ._decimal128 import _fma_rnd
    return _fma_rnd(a, b, c, self.value)

def _Rounding_exp(self, a):
    from ._decimal128 import _exp_rnd
    return _exp_rnd(a, self.value)

def _Rounding_exp10(self, a):
    from ._decimal128 import _exp10_rnd
    return _exp10_rnd(a, self.value)

def _Rounding_ln(self, a):
    from ._decimal128 import _ln_rnd
    return _ln_rnd(a, self.value)

def _Rounding_log10(self, a):
    from ._decimal128 import _log10_rnd
    return _log10_rnd(a, self.value)

def _Rounding_lnp1(self, a):
    from ._decimal128 import _lnp1_rnd
    return _lnp1_rnd(a, self.value)

def _Rounding_log2p1(self, a):
    from ._decimal128 import _log2p1_rnd
    return _log2p1_rnd(a, self.value)

def _Rounding_log10p1(self, a):
    from ._decimal128 import _log10p1_rnd
    return _log10p1_rnd(a, self.value)

def _Rounding_expm1(self, a):
    from ._decimal128 import _expm1_rnd
    return _expm1_rnd(a, self.value)

def _Rounding_exp10m1(self, a):
    from ._decimal128 import _exp10m1_rnd
    return _exp10m1_rnd(a, self.value)

def _Rounding_pow(self, a, b):
    from ._decimal128 import _pow_rnd
    return _pow_rnd(a, b, self.value)

def _Rounding_pown(self, a, n):
    from ._decimal128 import _pown_rnd
    return _pown_rnd(a, n, self.value)

def _Rounding_rootn(self, a, n):
    from ._decimal128 import _rootn_rnd
    return _rootn_rnd(a, n, self.value)

def _Rounding_compound(self, a, n):
    from ._decimal128 import _compound_rnd
    return _compound_rnd(a, n, self.value)

Rounding.add = _Rounding_add
Rounding.subtract = _Rounding_subtract
Rounding.multiply = _Rounding_multiply
Rounding.divide = _Rounding_divide
Rounding.quantize = _Rounding_quantize
Rounding.round_to_integral = _Rounding_round_to_integral
Rounding.convert_to_integer = _Rounding_convert_to_integer
Rounding.convert_to_unsigned_integer = _Rounding_convert_to_unsigned_integer
Rounding.square_root = _Rounding_square_root
Rounding.square = _Rounding_square
Rounding.fma = _Rounding_fma
# The documented accuracy gap of the transcendentals (D48CWorkOrder.md C-9), as
# on the Decimal128 / DecimalContext methods.
_TRANSCENDENTAL_GAP_DOC = (
    "Correctly rounded, except that for arguments very close to 1 (for `exp` and "
    "`exp10`, very close to 0) the result can be 1 ulp off, almost always in a "
    "directed rounding mode (CrossPlatformArchitecture.md, \"Transcendental accuracy\")."
)
for _f in (_Rounding_exp, _Rounding_exp10, _Rounding_ln, _Rounding_log10,
           _Rounding_pow, _Rounding_pown, _Rounding_rootn):
    _f.__doc__ = _TRANSCENDENTAL_GAP_DOC
# lnp1 / log2p1 / log10p1 / expm1 / exp10m1 (LogP1ExpM1WorkOrder.md).
for _f in (_Rounding_lnp1, _Rounding_log2p1, _Rounding_log10p1, _Rounding_expm1, _Rounding_exp10m1):
    _f.__doc__ = (
        "Correctly rounded, except that a result very close to a rounding boundary can be "
        "1 ulp off in a directed rounding mode (CrossPlatformArchitecture.md, "
        "\"Transcendental accuracy\")."
    )
del _f

Rounding.exp = _Rounding_exp
Rounding.exp10 = _Rounding_exp10
Rounding.ln = _Rounding_ln
Rounding.log10 = _Rounding_log10
Rounding.lnp1 = _Rounding_lnp1
Rounding.log2p1 = _Rounding_log2p1
Rounding.log10p1 = _Rounding_log10p1
Rounding.expm1 = _Rounding_expm1
Rounding.exp10m1 = _Rounding_exp10m1
Rounding.pow = _Rounding_pow
Rounding.pown = _Rounding_pown
Rounding.rootn = _Rounding_rootn
Rounding.compound = _Rounding_compound
