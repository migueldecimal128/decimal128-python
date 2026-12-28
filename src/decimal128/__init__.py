# SPDX-FileCopyrightText: 2026 MiguelDecimal128
# SPDX-License-Identifier: MIT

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
    """`a + b`, rounded in this direction."""
    from ._decimal128 import _add_rnd
    return _add_rnd(a, b, self.value)

def _Rounding_subtract(self, a, b):
    """`a - b`, rounded in this direction."""
    from ._decimal128 import _subtract_rnd
    return _subtract_rnd(a, b, self.value)

def _Rounding_multiply(self, a, b):
    """`a * b`, rounded in this direction."""
    from ._decimal128 import _multiply_rnd
    return _multiply_rnd(a, b, self.value)

def _Rounding_divide(self, a, b):
    """`a / b`, rounded in this direction."""
    from ._decimal128 import _divide_rnd
    return _divide_rnd(a, b, self.value)

def _Rounding_quantize(self, a, b):
    """`x` re-expressed to share `other`'s quantum (IEEE `quantize`), rounding the
    coefficient in this direction. Quiet -- raises no flags."""
    from ._decimal128 import _quantize_rnd
    return _quantize_rnd(a, b, self.value)

def _Rounding_round_to_integral(self, a):
    """`x` rounded to an integral (no fractional digits) in this direction. Quiet -- raises
    no flags."""
    from ._decimal128 import _rti_rnd
    return _rti_rnd(a, self.value)

def _Rounding_convert_to_integer(self, a):
    """Converts `x` to `Int64`, discarding any fraction in this direction, with no flag
    tracking. A NaN/infinite/out-of-range operand returns an unspecified sentinel."""
    from ._decimal128 import _toint_rnd
    return _toint_rnd(a, self.value)

def _Rounding_convert_to_unsigned_integer(self, a):
    """Converts `x` to `UInt64`, discarding any fraction in this direction, with no flag
    tracking. A NaN/infinite/negative/out-of-range operand returns an unspecified
    sentinel (`0`); guard with `x.fits_uint64` if that matters."""
    from ._decimal128 import _touint_rnd
    return _touint_rnd(a, self.value)

# Math family on the rounding direction (flag-free): operands positional, rounding
# is the receiver — the no-flag counterpart of the DecimalContext math.
def _Rounding_square_root(self, a):
    """The square root of `x`, rounded in this direction."""
    from ._decimal128 import _sqrt_rnd
    return _sqrt_rnd(a, self.value)

def _Rounding_square(self, a):
    """`x^2` (`x * x`), rounded in this direction."""
    from ._decimal128 import _square_rnd
    return _square_rnd(a, self.value)

def _Rounding_fma(self, a, b, c):
    """`a * b + c` (fused multiply-add) with a single rounding in this direction."""
    from ._decimal128 import _fma_rnd
    return _fma_rnd(a, b, c, self.value)

def _Rounding_exp(self, a):
    """`e^x`, rounded in this direction. Correctly rounded."""
    from ._decimal128 import _exp_rnd
    return _exp_rnd(a, self.value)

def _Rounding_exp2(self, a):
    """`2^x`, rounded in this direction. Correctly rounded."""
    from ._decimal128 import _exp2_rnd
    return _exp2_rnd(a, self.value)

def _Rounding_exp10(self, a):
    """`10^x`, rounded in this direction. Correctly rounded."""
    from ._decimal128 import _exp10_rnd
    return _exp10_rnd(a, self.value)

def _Rounding_log(self, a):
    """`log x` (the natural logarithm), rounded in this direction. Correctly rounded."""
    from ._decimal128 import _log_rnd
    return _log_rnd(a, self.value)

def _Rounding_log2(self, a):
    """`log2 x`, rounded in this direction. Correctly rounded."""
    from ._decimal128 import _log2_rnd
    return _log2_rnd(a, self.value)

def _Rounding_log10(self, a):
    """`log10 x`, rounded in this direction. Correctly rounded."""
    from ._decimal128 import _log10_rnd
    return _log10_rnd(a, self.value)

def _Rounding_logp1(self, a):
    """`log(1 + x)`, rounded in this direction. Correctly rounded."""
    from ._decimal128 import _logp1_rnd
    return _logp1_rnd(a, self.value)

def _Rounding_log2p1(self, a):
    """`log2(1 + x)`, rounded in this direction. Correctly rounded."""
    from ._decimal128 import _log2p1_rnd
    return _log2p1_rnd(a, self.value)

def _Rounding_log10p1(self, a):
    """`log10(1 + x)`, rounded in this direction. Correctly rounded."""
    from ._decimal128 import _log10p1_rnd
    return _log10p1_rnd(a, self.value)

def _Rounding_expm1(self, a):
    """`e^x - 1`, rounded in this direction. Correctly rounded."""
    from ._decimal128 import _expm1_rnd
    return _expm1_rnd(a, self.value)

def _Rounding_exp2m1(self, a):
    """`2^x - 1`, rounded in this direction. Correctly rounded."""
    from ._decimal128 import _exp2m1_rnd
    return _exp2m1_rnd(a, self.value)

def _Rounding_exp10m1(self, a):
    """`10^x - 1`, rounded in this direction. Correctly rounded."""
    from ._decimal128 import _exp10m1_rnd
    return _exp10m1_rnd(a, self.value)

def _Rounding_rSqrt(self, a):
    """`1 / sqrt(x)` (IEEE 754 `rSqrt`), rounded in this direction. Correctly rounded."""
    from ._decimal128 import _rSqrt_rnd
    return _rSqrt_rnd(a, self.value)

def _Rounding_hypot(self, a, b):
    """`sqrt(x^2 + y^2)` (IEEE 754 `hypot`), rounded in this direction. Correctly
    rounded."""
    from ._decimal128 import _hypot_rnd
    return _hypot_rnd(a, b, self.value)

def _Rounding_pow(self, a, b):
    """`x^exponent` for a decimal power `exponent` (IEEE 754 `pow`), rounded in this direction.
    Correctly rounded."""
    from ._decimal128 import _pow_rnd
    return _pow_rnd(a, b, self.value)

def _Rounding_powr(self, a, b):
    """`x^exponent` defined as `exp(exponent * log(x))` (IEEE 754 `powr`), rounded in
    this direction. Correctly rounded."""
    from ._decimal128 import _powr_rnd
    return _powr_rnd(a, b, self.value)

def _Rounding_sinh(self, a):
    """`sinh x` (IEEE 754 `sinh`), rounded in this direction. Correctly rounded."""
    from ._decimal128 import _sinh_rnd
    return _sinh_rnd(a, self.value)

def _Rounding_cosh(self, a):
    """`cosh x` (IEEE 754 `cosh`), rounded in this direction. Correctly rounded."""
    from ._decimal128 import _cosh_rnd
    return _cosh_rnd(a, self.value)

def _Rounding_tanh(self, a):
    """`tanh x` (IEEE 754 `tanh`), rounded in this direction. Correctly rounded."""
    from ._decimal128 import _tanh_rnd
    return _tanh_rnd(a, self.value)

def _Rounding_asinh(self, a):
    """`asinh x` (IEEE 754 `asinh`), rounded in this direction. Correctly rounded."""
    from ._decimal128 import _asinh_rnd
    return _asinh_rnd(a, self.value)

def _Rounding_acosh(self, a):
    """`acosh x` (IEEE 754 `acosh`), rounded in this direction. Correctly rounded."""
    from ._decimal128 import _acosh_rnd
    return _acosh_rnd(a, self.value)

def _Rounding_atanh(self, a):
    """`atanh x` (IEEE 754 `atanh`), rounded in this direction. Correctly rounded."""
    from ._decimal128 import _atanh_rnd
    return _atanh_rnd(a, self.value)

def _Rounding_sinPi(self, a):
    """`sin(pi x)` (IEEE 754 `sinPi`), rounded in this direction. Correctly rounded."""
    from ._decimal128 import _sinPi_rnd
    return _sinPi_rnd(a, self.value)

def _Rounding_cosPi(self, a):
    """`cos(pi x)` (IEEE 754 `cosPi`), rounded in this direction. Correctly rounded."""
    from ._decimal128 import _cosPi_rnd
    return _cosPi_rnd(a, self.value)

def _Rounding_tanPi(self, a):
    """`tan(pi x)` (IEEE 754 `tanPi`), rounded in this direction. Correctly rounded."""
    from ._decimal128 import _tanPi_rnd
    return _tanPi_rnd(a, self.value)

def _Rounding_sin(self, a):
    """`sin x` (IEEE 754 `sin`), rounded in this direction. Correctly rounded."""
    from ._decimal128 import _sin_rnd
    return _sin_rnd(a, self.value)

def _Rounding_cos(self, a):
    """`cos x` (IEEE 754 `cos`), rounded in this direction. Correctly rounded."""
    from ._decimal128 import _cos_rnd
    return _cos_rnd(a, self.value)

def _Rounding_tan(self, a):
    """`tan x` (IEEE 754 `tan`), rounded in this direction. Correctly rounded."""
    from ._decimal128 import _tan_rnd
    return _tan_rnd(a, self.value)

def _Rounding_asin(self, a):
    """`asin x` (IEEE 754 `asin`), rounded in this direction. Correctly rounded."""
    from ._decimal128 import _asin_rnd
    return _asin_rnd(a, self.value)

def _Rounding_acos(self, a):
    """`acos x` (IEEE 754 `acos`), rounded in this direction. Correctly rounded."""
    from ._decimal128 import _acos_rnd
    return _acos_rnd(a, self.value)

def _Rounding_atan(self, a):
    """`atan x` (IEEE 754 `atan`), rounded in this direction. Correctly rounded."""
    from ._decimal128 import _atan_rnd
    return _atan_rnd(a, self.value)

def _Rounding_atan2(self, y, x):
    """`atan2(y, x)` (IEEE 754 `atan2`, y first), rounded in this direction. Correctly
    rounded."""
    from ._decimal128 import _atan2_rnd
    return _atan2_rnd(y, x, self.value)

def _Rounding_asinPi(self, a):
    """`asin(x) / pi` (IEEE 754 `asinPi`), rounded in this direction. Correctly rounded."""
    from ._decimal128 import _asinPi_rnd
    return _asinPi_rnd(a, self.value)

def _Rounding_acosPi(self, a):
    """`acos(x) / pi` (IEEE 754 `acosPi`), rounded in this direction. Correctly rounded."""
    from ._decimal128 import _acosPi_rnd
    return _acosPi_rnd(a, self.value)

def _Rounding_atanPi(self, a):
    """`atan(x) / pi` (IEEE 754 `atanPi`), rounded in this direction. Correctly rounded."""
    from ._decimal128 import _atanPi_rnd
    return _atanPi_rnd(a, self.value)

def _Rounding_atan2Pi(self, y, x):
    """`atan2(y, x) / pi` (IEEE 754 `atan2Pi`, y first), rounded in this direction. Correctly
    rounded."""
    from ._decimal128 import _atan2Pi_rnd
    return _atan2Pi_rnd(y, x, self.value)

def _Rounding_pown(self, a, n):
    """`x^n` for an integer power `n` (IEEE 754 `pown`), rounded in this direction. Correctly
    rounded."""
    from ._decimal128 import _pown_rnd
    return _pown_rnd(a, n, self.value)

def _Rounding_rootn(self, a, n):
    """The `n`th root of `x` (IEEE 754 `rootn`), rounded in this direction. Correctly
    rounded."""
    from ._decimal128 import _rootn_rnd
    return _rootn_rnd(a, n, self.value)

def _Rounding_compound(self, a, n):
    """`(1 + x)^n` (IEEE 754 `compound`), rounded in this direction."""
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
Rounding.exp = _Rounding_exp
Rounding.exp2 = _Rounding_exp2
Rounding.exp10 = _Rounding_exp10
Rounding.log = _Rounding_log
Rounding.log2 = _Rounding_log2
Rounding.log10 = _Rounding_log10
Rounding.logp1 = _Rounding_logp1
Rounding.log2p1 = _Rounding_log2p1
Rounding.log10p1 = _Rounding_log10p1
Rounding.expm1 = _Rounding_expm1
Rounding.exp2m1 = _Rounding_exp2m1
Rounding.exp10m1 = _Rounding_exp10m1
Rounding.rSqrt = _Rounding_rSqrt
Rounding.hypot = _Rounding_hypot
Rounding.pow = _Rounding_pow
Rounding.powr = _Rounding_powr
Rounding.sinh = _Rounding_sinh
Rounding.cosh = _Rounding_cosh
Rounding.tanh = _Rounding_tanh
Rounding.asinh = _Rounding_asinh
Rounding.acosh = _Rounding_acosh
Rounding.atanh = _Rounding_atanh
Rounding.sinPi = _Rounding_sinPi
Rounding.cosPi = _Rounding_cosPi
Rounding.tanPi = _Rounding_tanPi
Rounding.sin = _Rounding_sin
Rounding.cos = _Rounding_cos
Rounding.tan = _Rounding_tan
Rounding.asin = _Rounding_asin
Rounding.acos = _Rounding_acos
Rounding.atan = _Rounding_atan
Rounding.atan2 = _Rounding_atan2
Rounding.asinPi = _Rounding_asinPi
Rounding.acosPi = _Rounding_acosPi
Rounding.atanPi = _Rounding_atanPi
Rounding.atan2Pi = _Rounding_atan2Pi
Rounding.pown = _Rounding_pown
Rounding.rootn = _Rounding_rootn
Rounding.compound = _Rounding_compound
