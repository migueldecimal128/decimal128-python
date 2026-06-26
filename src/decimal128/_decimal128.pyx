# cython: language_level=3
#
# _decimal128.pyx -- the Decimal128 wrapper over the decimal128-c core.
#
# Phase 1: the immutable value type `Decimal128` (embeds the 16-byte C `D128`
#   inline): construction, str/repr, bare `+ - * /`, IEEE comparisons, sign ops.
# Phase 2: the context/rounding surface (Section 11 modifier-as-receiver):
#   Rounding / DecimalFlags, DecimalContext (thread-local), trapping exceptions.
# Phase 3: the full required surface -- three-way compare + DecimalComparison,
#   quantize, round_to_integral, scaleb/logb, min/max family, next_up/next_down,
#   classification + IEEEClass + quantum, integer conversion, strip_trailing_zeros,
#   to_string / __format__ + DecimalStyle.

import enum
import threading
from contextlib import contextmanager

cimport cython
from cpython.object cimport Py_EQ, Py_NE, Py_LT, Py_LE, Py_GT, Py_GE
from libc.stdint cimport int64_t, uint64_t
from libc.stdlib cimport malloc, free

from _cdecl cimport (
    D128, D128_QNAN0, U128, Round, Flags, Context,
    d128_toBID, d128_fromBID, d128_toDPD, d128_fromDPD,
    flags_make, context_make,
    d128_parse, d128_parse_ctx, d128_parseOrNaN,
    d128_add_tte, d128_subtract_tte, d128_multiply_tte, d128_divide_tte,
    d128_add_rnd, d128_subtract_rnd, d128_multiply_rnd, d128_divide_rnd,
    d128_add_ctx, d128_subtract_ctx, d128_multiply_ctx, d128_divide_ctx,
    d128_fma_ctx, d128_sqrt_ctx, d128_divideInteger_ctx,
    d128_remainderTrunc_ctx, d128_remainderNear_ctx,
    d128_isEqual, d128_isNotEqual, d128_isLess, d128_isLessEqual,
    d128_isGreater, d128_isGreaterEqual,
    d128_compare, d128_compare_ctx, d128_compareSignaling_ctx,
    d128_isTotallyOrdered, d128_isTotallyOrderedMag,
    compareTotalOrder, compareTotalOrderMag, d128_copySign,
    d128_minimum, d128_maximum, d128_minimumNumber, d128_maximumNumber,
    d128_minimumMagnitude, d128_maximumMagnitude,
    d128_minimumMagnitudeNumber, d128_maximumMagnitudeNumber,
    d128_minimum_ctx, d128_maximum_ctx, d128_minimumNumber_ctx,
    d128_maximumNumber_ctx, d128_minimumMagnitude_ctx, d128_maximumMagnitude_ctx,
    d128_minimumMagnitudeNumber_ctx, d128_maximumMagnitudeNumber_ctx,
    d128_nextUp, d128_nextDown,
    d128_roundedToIntegral, d128_roundedToIntegralRnd,
    d128_roundToIntegralSignalInexact,
    d128_logB, d128_scaleB, d128_isSameQuantum, d128_quantumInt, d128_quantize,
    d128_stripTrailingZeros, d128_stripTrailingZeros_ctx,
    d128_toInt64TiesToEven, d128_toInt64TiesToAway, d128_toInt64TowardZero,
    d128_toInt64TowardPositive, d128_toInt64TowardNegative,
    d128_toInt64TiesToEvenSignalInexact, d128_toInt64TiesToAwaySignalInexact,
    d128_toInt64TowardZeroSignalInexact, d128_toInt64TowardPositiveSignalInexact,
    d128_toInt64TowardNegativeSignalInexact,
    d128_sqrt_tte, d128_exp_tte, d128_exp10_tte, d128_ln_tte, d128_log10_tte,
    d128_pow_tte, d128_pown_tte, d128_rootn_tte, d128_compound_tte,
    d128_exp_ctx, d128_exp10_ctx, d128_ln_ctx, d128_log10_ctx,
    d128_pow_ctx, d128_pown_ctx, d128_rootn_ctx, d128_compound_ctx,
    d128_negate, d128_abs,
    d128_isNAN, d128_isSNAN, d128_isFinite, d128_isINF, d128_isZER,
    d128_isNegative, d128_isNormal, d128_isSubnormal, d128_isCanonical,
    d128_ieeeClass,
    AmortizationRow as CAmortizationRow,
    d128_simpleInterest_tte, d128_compoundInterest_tte, d128_effectiveAnnualRate_tte,
    d128_mortgagePayment_tte, d128_amortizationSchedule_tte,
    d128_presentValueAnnuity_tte, d128_futureValueAnnuity_tte,
    d128_presentValue_tte, d128_futureValue_tte, d128_cagr_tte,
    d128_npv_tte, d128_irr_tte, d128_mirr_tte,
    d128_format, FORMAT_AUTO,
)

# Function-pointer shapes for the generic `_ctx` dispatch helpers below.
ctypedef D128 (*binop_ctx_t)(D128, D128, Context *)
ctypedef D128 (*unop_ctx_t)(D128, Context *)


# ===========================================================================
# Supporting enums (rawValues mirror the core's load-bearing codes, Section 2.2)
# ===========================================================================

class Rounding(enum.IntEnum):
    """The five IEEE 754 rounding directions (values match the core Round codes)."""
    TO_NEAREST_OR_EVEN = 0
    TO_NEAREST_OR_AWAY_FROM_ZERO = 1
    TOWARD_ZERO = 2
    TOWARD_POSITIVE = 3
    TOWARD_NEGATIVE = 4

    # Receiver methods for the ops with a `_rnd` core entry (Section 11.2.3).
    def add(self, a, b):
        return _add_rnd(a, b, self.value)

    def subtract(self, a, b):
        return _subtract_rnd(a, b, self.value)

    def multiply(self, a, b):
        return _multiply_rnd(a, b, self.value)

    def divide(self, a, b):
        return _divide_rnd(a, b, self.value)

    def round_to_integral(self, a):
        return _rti_rnd(a, self.value)

    def convert_to_integer(self, a):
        return _toint_rnd(a, self.value)


class DecimalFlags(enum.IntFlag):
    """The IEEE 754 exception flags, as a bitset over the core Flags word."""
    INVALID_OPERATION = 1 << 0
    DIVISION_BY_ZERO = 1 << 1
    OVERFLOW = 1 << 2
    UNDERFLOW = 1 << 3
    INEXACT = 1 << 4


class DecimalComparison(enum.IntEnum):
    """A three-way comparison result (values match the core CMP754_* codes)."""
    ASCENDING = 0    # x < y
    EQUAL = 1
    DESCENDING = 2   # x > y
    UNORDERED = 3    # a NaN was involved


class IEEEClass(enum.IntEnum):
    """The ten IEEE 754-2019 Section 5.7.2 classes (values match CLASS_* codes)."""
    SIGNALING_NAN = 0
    QUIET_NAN = 1
    NEGATIVE_INFINITY = 2
    NEGATIVE_NORMAL = 3
    NEGATIVE_SUBNORMAL = 4
    NEGATIVE_ZERO = 5
    POSITIVE_ZERO = 6
    POSITIVE_SUBNORMAL = 7
    POSITIVE_NORMAL = 8
    POSITIVE_INFINITY = 9


class DecimalStyle(enum.IntEnum):
    """The four formatting styles (values match the core FORMAT_* codes)."""
    AUTOMATIC = 0
    EXPONENTIAL = 1
    ENGINEERING = 2
    COEFFICIENT_EXPONENT = 3


# ===========================================================================
# Exceptions (mirroring stdlib `decimal`; raised only at the wrapper edge by
# trapping contexts -- the core itself never throws, Section 4 #4)
# ===========================================================================

class DecimalException(ArithmeticError):
    """Base of the trapped decimal128 signals."""


class InvalidOperation(DecimalException):
    pass


class DivisionByZero(DecimalException, ZeroDivisionError):
    pass


class Overflow(DecimalException):
    pass


class Underflow(DecimalException):
    pass


class Inexact(DecimalException):
    pass


cdef _raise_traps(int64_t trapped):
    # Raise the most-severe trapped signal first (matching `decimal`'s priority).
    if trapped & (1 << 0):
        raise InvalidOperation()
    if trapped & (1 << 1):
        raise DivisionByZero()
    if trapped & (1 << 2):
        raise Overflow()
    if trapped & (1 << 3):
        raise Underflow()
    if trapped & (1 << 4):
        raise Inexact()


# The default trapped set, matching stdlib `decimal`'s default context.
cdef int64_t _DEFAULT_TRAPS = (1 << 0) | (1 << 1) | (1 << 2)


cdef inline D128 _vof(object x) except *:
    if not isinstance(x, Decimal128):
        raise TypeError(
            "expected Decimal128 operand, got %s" % type(x).__name__
        )
    return (<Decimal128>x)._v


cdef inline int _signum_to_cmp(int n):
    # memcmp-style signum -> CMP754 code (ASCENDING / EQUAL / DESCENDING).
    if n < 0:
        return 0
    elif n == 0:
        return 1
    else:
        return 2


# --- 128-bit interchange bit-pattern <-> Python int -------------------------

cdef object _u128_to_int(U128 u):
    cdef uint64_t lo = <uint64_t>u.dw0
    cdef uint64_t hi = <uint64_t>u.dw1
    return (<object>hi << 64) | <object>lo

cdef U128 _u128_from_int(object value) except *:
    if (not isinstance(value, int)) or isinstance(value, bool):
        raise TypeError("bit pattern must be an int, not %s" % type(value).__name__)
    if value < 0 or value >= (1 << 128):
        raise ValueError("bit pattern must be a 128-bit unsigned integer (0 <= n < 2**128)")
    cdef U128 u
    cdef uint64_t lo = <uint64_t>(value & 0xFFFFFFFFFFFFFFFF)
    cdef uint64_t hi = <uint64_t>((value >> 64) & 0xFFFFFFFFFFFFFFFF)
    u.dw0 = <int64_t>lo
    u.dw1 = <int64_t>hi
    return u


# ===========================================================================
# The value type
# ===========================================================================

@cython.final
@cython.freelist(1024)
cdef class Decimal128:
    """An immutable IEEE 754 decimal128 value."""

    cdef D128 _v

    # Hashing is deferred (Section 4.2): a correct hash needs a cohort/total-order
    # decision (1.0 vs 1.00, NaN-consistency). Until then the type is deliberately
    # unhashable -- matching the Swift reference.
    __hash__ = None

    # Parsing lives in __init__ (not __cinit__) so the _wrap fast path -- which
    # uses __new__ and never calls __init__ -- pays zero initialization cost.
    def __init__(self, value=None):
        cdef D128 out
        cdef bytes b
        if value is None:
            return  # bare construction -> +0 (tp_alloc zero-inits _v)
        if isinstance(value, str):
            b = value.encode("ascii")
        elif isinstance(value, bool):
            b = b"1" if value else b"0"
        elif isinstance(value, int):
            b = ("%d" % value).encode("ascii")
        else:
            raise TypeError(
                "Decimal128() argument must be str or int, not %s"
                % type(value).__name__
            )
        if not d128_parse(b, &out):
            raise ValueError("invalid Decimal128 literal: %r" % (value,))
        self._v = out

    @staticmethod
    cdef Decimal128 _wrap(D128 v):
        cdef Decimal128 d = Decimal128.__new__(Decimal128)
        d._v = v
        return d

    # --- Context-free parse entry points (Section 4.5) -----------------------

    @staticmethod
    def parse(s):
        """Context-free parse: a Decimal128, or None if `s` is malformed."""
        if not isinstance(s, str):
            raise TypeError("parse() argument must be str, not %s" % type(s).__name__)
        cdef D128 out
        cdef bytes b = s.encode("ascii")
        if not d128_parse(b, &out):
            return None
        return Decimal128._wrap(out)

    @staticmethod
    def parse_or_nan(s):
        """Context-free parse: a Decimal128, or a quiet NaN if `s` is malformed (no flags)."""
        if not isinstance(s, str):
            raise TypeError("parse_or_nan() argument must be str, not %s" % type(s).__name__)
        cdef bytes b = s.encode("ascii")
        return Decimal128._wrap(d128_parseOrNaN(b))

    # --- Arithmetic: bare operators -> the `_tte` rung -----------------------

    # @cython.final makes the type unsubclassable, so an exact-type check is both
    # correct and faster than isinstance for the hot operator paths.
    def __add__(self, other):
        if type(other) is not Decimal128:
            return NotImplemented
        return Decimal128._wrap(d128_add_tte(self._v, (<Decimal128>other)._v))

    def __sub__(self, other):
        if type(other) is not Decimal128:
            return NotImplemented
        return Decimal128._wrap(d128_subtract_tte(self._v, (<Decimal128>other)._v))

    def __mul__(self, other):
        if type(other) is not Decimal128:
            return NotImplemented
        return Decimal128._wrap(d128_multiply_tte(self._v, (<Decimal128>other)._v))

    def __truediv__(self, other):
        if type(other) is not Decimal128:
            return NotImplemented
        return Decimal128._wrap(d128_divide_tte(self._v, (<Decimal128>other)._v))

    # --- Sign: bit-level (Section 4.4), never signals ------------------------

    def __neg__(self):
        return Decimal128._wrap(d128_negate(self._v))

    def __pos__(self):
        return self  # immutable; +x is x

    def __abs__(self):
        return Decimal128._wrap(d128_abs(self._v))

    # --- Comparison: IEEE quiet predicates (Section 4.2) ---------------------

    def __richcmp__(self, other, int op):
        if type(other) is not Decimal128:
            return NotImplemented
        cdef D128 a = self._v
        cdef D128 b = (<Decimal128>other)._v
        if op == Py_EQ:
            return bool(d128_isEqual(a, b))
        elif op == Py_NE:
            return bool(d128_isNotEqual(a, b))
        elif op == Py_LT:
            return bool(d128_isLess(a, b))
        elif op == Py_LE:
            return bool(d128_isLessEqual(a, b))
        elif op == Py_GT:
            return bool(d128_isGreater(a, b))
        else:  # Py_GE
            return bool(d128_isGreaterEqual(a, b))

    def compare(self, other):
        """Three-way compare (quiet; sNaN signals): a DecimalComparison."""
        return DecimalComparison(d128_compare(self._v, _vof(other)))

    def total_ordering(self, other):
        """IEEE 754 Section 5.10 total order as a DecimalComparison (never UNORDERED)."""
        return DecimalComparison(_signum_to_cmp(compareTotalOrder(self._v, _vof(other))))

    def total_magnitude_ordering(self, other):
        return DecimalComparison(_signum_to_cmp(compareTotalOrderMag(self._v, _vof(other))))

    def is_totally_ordered_below_or_equal_to(self, other):
        return bool(d128_isTotallyOrdered(self._v, _vof(other)))

    def is_totally_ordered_by_magnitude_below_or_equal_to(self, other):
        return bool(d128_isTotallyOrderedMag(self._v, _vof(other)))

    def copy_sign(self, other):
        """The magnitude of self with the sign of other (bit-level, never signals)."""
        return Decimal128._wrap(d128_copySign(self._v, _vof(other)))

    # --- Classification (Section 4.9) ----------------------------------------

    @property
    def is_nan(self):
        return bool(d128_isNAN(self._v))

    @property
    def is_signaling_nan(self):
        return bool(d128_isSNAN(self._v))

    @property
    def is_finite(self):
        return bool(d128_isFinite(self._v))

    @property
    def is_infinite(self):
        return bool(d128_isINF(self._v))

    @property
    def is_zero(self):
        return bool(d128_isZER(self._v))

    @property
    def is_normal(self):
        return bool(d128_isNormal(self._v))

    @property
    def is_subnormal(self):
        return bool(d128_isSubnormal(self._v))

    @property
    def is_canonical(self):
        return bool(d128_isCanonical(self._v))

    @property
    def is_negative(self):
        return bool(d128_isNegative(self._v))

    @property
    def ieee_class(self):
        return IEEEClass(d128_ieeeClass(self._v))

    # --- Quantum (Section 4.9) -----------------------------------------------

    def same_quantum(self, other):
        return bool(d128_isSameQuantum(self._v, _vof(other)))

    def quantum_exponent(self):
        if not d128_isFinite(self._v):
            raise ValueError("quantum_exponent is undefined for non-finite values")
        return d128_quantumInt(self._v, NULL)

    # --- Exponent / integral / quantize (bare, ties-to-even, quiet) ----------

    def next_up(self):
        return Decimal128._wrap(d128_nextUp(self._v, NULL))

    def next_down(self):
        return Decimal128._wrap(d128_nextDown(self._v, NULL))

    def round_to_integral(self):
        return Decimal128._wrap(d128_roundedToIntegral(self._v))

    def quantize(self, other):
        return Decimal128._wrap(d128_quantize(self._v, _vof(other), NULL))

    def logb(self):
        return Decimal128._wrap(d128_logB(self._v, NULL))

    def scaleb(self, n):
        return Decimal128._wrap(d128_scaleB(self._v, <int>n, NULL))

    def strip_trailing_zeros(self):
        return Decimal128._wrap(d128_stripTrailingZeros(self._v, 34))

    # --- Elementary functions (Section 9.2; bare ties-to-even) ---------------

    def sqrt(self):
        return Decimal128._wrap(d128_sqrt_tte(self._v))

    def exp(self):
        return Decimal128._wrap(d128_exp_tte(self._v))

    def exp10(self):
        return Decimal128._wrap(d128_exp10_tte(self._v))

    def ln(self):
        return Decimal128._wrap(d128_ln_tte(self._v))

    def log10(self):
        return Decimal128._wrap(d128_log10_tte(self._v))

    def pow(self, other):
        """x ** y (decimal power)."""
        return Decimal128._wrap(d128_pow_tte(self._v, _vof(other)))

    def pown(self, n):
        """x ** n for integer n."""
        return Decimal128._wrap(d128_pown_tte(self._v, <int>n))

    def rootn(self, n):
        """The integer n-th root, x ** (1/n)."""
        return Decimal128._wrap(d128_rootn_tte(self._v, <int>n))

    def compound(self, n):
        """(1 + x) ** n for integer n (x >= -1)."""
        return Decimal128._wrap(d128_compound_tte(self._v, <int>n))

    def __pow__(self, other, modulo):
        if modulo is not None:
            return NotImplemented  # 3-argument pow() is unsupported
        if isinstance(other, Decimal128):
            return Decimal128._wrap(d128_pow_tte(self._v, (<Decimal128>other)._v))
        if isinstance(other, int):
            return Decimal128._wrap(d128_pown_tte(self._v, <int>other))
        return NotImplemented

    # --- min / max family (static; bare, NaN handling per IEEE) --------------

    @staticmethod
    def minimum(a, b):
        return Decimal128._wrap(d128_minimum(_vof(a), _vof(b)))

    @staticmethod
    def maximum(a, b):
        return Decimal128._wrap(d128_maximum(_vof(a), _vof(b)))

    @staticmethod
    def minimum_number(a, b):
        return Decimal128._wrap(d128_minimumNumber(_vof(a), _vof(b)))

    @staticmethod
    def maximum_number(a, b):
        return Decimal128._wrap(d128_maximumNumber(_vof(a), _vof(b)))

    @staticmethod
    def minimum_magnitude(a, b):
        return Decimal128._wrap(d128_minimumMagnitude(_vof(a), _vof(b)))

    @staticmethod
    def maximum_magnitude(a, b):
        return Decimal128._wrap(d128_maximumMagnitude(_vof(a), _vof(b)))

    @staticmethod
    def minimum_magnitude_number(a, b):
        return Decimal128._wrap(d128_minimumMagnitudeNumber(_vof(a), _vof(b)))

    @staticmethod
    def maximum_magnitude_number(a, b):
        return Decimal128._wrap(d128_maximumMagnitudeNumber(_vof(a), _vof(b)))

    # --- Integer conversion (Section 4.8) ------------------------------------

    def __int__(self):
        # Truncate toward zero (matching int(float)); NaN/Inf/out-of-range raise.
        cdef Flags f = flags_make()
        cdef Context c = context_make(2, &f)  # ROUND_TOWARD_ZERO
        cdef int64_t r = d128_toInt64TowardZero(self._v, &c)
        if f.bits & 1:  # invalidOperation
            if d128_isNAN(self._v):
                raise ValueError("cannot convert Decimal128 NaN to integer")
            raise OverflowError("Decimal128 out of int64 range for int()")
        return r

    # --- Interchange: BID / DPD 128-bit patterns (Section 4.7; lossless) ------

    @classmethod
    def from_bid(cls, pattern):
        """Decode a Decimal128 from a 128-bit BID bit pattern (int, lossless)."""
        return Decimal128._wrap(d128_fromBID(_u128_from_int(pattern)))

    @classmethod
    def from_dpd(cls, pattern):
        """Decode a Decimal128 from a 128-bit DPD bit pattern (int, lossless)."""
        return Decimal128._wrap(d128_fromDPD(_u128_from_int(pattern)))

    @property
    def bid_bit_pattern(self):
        """The 128-bit BID (Binary Integer Decimal) encoding, as an int."""
        return _u128_to_int(d128_toBID(self._v))

    @property
    def dpd_bit_pattern(self):
        """The 128-bit DPD (Densely Packed Decimal) encoding, as an int."""
        return _u128_to_int(d128_toDPD(self._v))

    # --- Rendering -----------------------------------------------------------

    def to_string(self, style=DecimalStyle.AUTOMATIC):
        cdef char buf[64]
        cdef int n = d128_format(self._v, <int>int(style), buf)
        return buf[:n].decode("ascii")

    def __str__(self):
        cdef char buf[64]
        cdef int n = d128_format(self._v, FORMAT_AUTO, buf)
        return buf[:n].decode("ascii")

    def __repr__(self):
        return "Decimal128('%s')" % (self.__str__(),)

    def __format__(self, format_spec):
        # The core renders full precision in four styles; apply any Python
        # string format spec (fill/align/width) to the automatic rendering.
        return format(self.__str__(), format_spec)


# ===========================================================================
# `_rnd` rung helpers (module-level so the Rounding enum methods can call them)
# ===========================================================================

cdef Decimal128 _add_rnd(object a, object b, int rnd):
    return Decimal128._wrap(d128_add_rnd(_vof(a), _vof(b), rnd))

cdef Decimal128 _subtract_rnd(object a, object b, int rnd):
    return Decimal128._wrap(d128_subtract_rnd(_vof(a), _vof(b), rnd))

cdef Decimal128 _multiply_rnd(object a, object b, int rnd):
    return Decimal128._wrap(d128_multiply_rnd(_vof(a), _vof(b), rnd))

cdef Decimal128 _divide_rnd(object a, object b, int rnd):
    return Decimal128._wrap(d128_divide_rnd(_vof(a), _vof(b), rnd))

cdef Decimal128 _rti_rnd(object a, int rnd):
    return Decimal128._wrap(d128_roundedToIntegralRnd(_vof(a), rnd))

cdef _toint_rnd(object a, int rnd):
    # Directed conversion, no flag sink (quiet); returns a Python int.
    return _toint_dispatch(rnd, _vof(a), NULL)


# --- rounding-direction dispatch shared by Rounding and DecimalContext -------

cdef int64_t _toint_dispatch(int rnd, D128 x, Context *cnull):
    if rnd == 1:
        return d128_toInt64TiesToAway(x, cnull)
    elif rnd == 2:
        return d128_toInt64TowardZero(x, cnull)
    elif rnd == 3:
        return d128_toInt64TowardPositive(x, cnull)
    elif rnd == 4:
        return d128_toInt64TowardNegative(x, cnull)
    else:
        return d128_toInt64TiesToEven(x, cnull)

cdef int64_t _toint_signal_dispatch(int rnd, D128 x, Context *cnull):
    if rnd == 1:
        return d128_toInt64TiesToAwaySignalInexact(x, cnull)
    elif rnd == 2:
        return d128_toInt64TowardZeroSignalInexact(x, cnull)
    elif rnd == 3:
        return d128_toInt64TowardPositiveSignalInexact(x, cnull)
    elif rnd == 4:
        return d128_toInt64TowardNegativeSignalInexact(x, cnull)
    else:
        return d128_toInt64TiesToEvenSignalInexact(x, cnull)


# ===========================================================================
# The arithmetic context
# ===========================================================================

cdef class DecimalContext:
    """Rounding + an accumulating flag sink, hosting the arithmetic surface as
    receiver methods (the Python `decimal.Context` model, Section 11).

    Not thread-safe: one context per thread/task (the core's Flags contract).
    Trapped signals raised by an operation become Python exceptions; untrapped
    signals only accumulate (and the operation returns NaN/Inf).
    """

    cdef Round _round
    cdef Flags _flags
    cdef int64_t _traps

    def __cinit__(self, rounding=None, traps=None):
        self._flags = flags_make()
        self._round = 0 if rounding is None else <int>int(rounding)  # TO_NEAREST_OR_EVEN
        self._traps = _DEFAULT_TRAPS if traps is None else <int64_t>int(traps)

    # --- Configuration -------------------------------------------------------

    @property
    def rounding(self):
        return Rounding(self._round)

    @rounding.setter
    def rounding(self, value):
        self._round = <int>int(value)

    @property
    def traps(self):
        return DecimalFlags(self._traps)

    @traps.setter
    def traps(self, value):
        self._traps = <int64_t>int(value)

    @property
    def raised_flags(self):
        """A snapshot of the flags accumulated so far (a DecimalFlags bitset)."""
        return DecimalFlags(self._flags.bits)

    def clear_flags(self):
        self._flags.bits = 0

    def copy(self):
        cdef DecimalContext c = DecimalContext.__new__(DecimalContext)
        c._round = self._round
        c._traps = self._traps
        c._flags.bits = self._flags.bits
        return c

    def __repr__(self):
        return "DecimalContext(rounding=%s, traps=%r)" % (
            Rounding(self._round).name, DecimalFlags(self._traps)
        )

    # --- Trap helper ---------------------------------------------------------
    #
    # Each operation runs against a FRESH temporary Flags sink so we capture
    # exactly the signals THIS op raised (independent of flags already set from
    # prior ops); _emit then accumulates them into the context's persistent sink
    # and raises if any is trapped -- matching `decimal`'s per-operation traps.

    cdef _emit(self, int64_t raised):
        self._flags.bits |= raised
        cdef int64_t trapped = raised & self._traps
        if trapped != 0:
            _raise_traps(trapped)

    cdef Decimal128 _binop(self, binop_ctx_t fn, object a, object b):
        cdef D128 av = _vof(a), bv = _vof(b)
        cdef Flags tmp = flags_make()
        cdef Context c = context_make(self._round, &tmp)
        cdef D128 r = fn(av, bv, &c)
        self._emit(tmp.bits)
        return Decimal128._wrap(r)

    cdef Decimal128 _unop(self, unop_ctx_t fn, object a):
        cdef D128 av = _vof(a)
        cdef Flags tmp = flags_make()
        cdef Context c = context_make(self._round, &tmp)
        cdef D128 r = fn(av, &c)
        self._emit(tmp.bits)
        return Decimal128._wrap(r)

    # --- Parsing -------------------------------------------------------------

    def parse_or_nan(self, s):
        """Parse `s`; a malformed string yields NaN + invalidOperation (which a
        trapping context turns into an InvalidOperation exception)."""
        if not isinstance(s, str):
            raise TypeError(
                "parse_or_nan() argument must be str, not %s" % type(s).__name__
            )
        cdef bytes b = s.encode("ascii")
        cdef D128 out
        cdef Flags tmp = flags_make()
        cdef Context c = context_make(self._round, &tmp)
        if not d128_parse_ctx(b, &c, &out):
            out = D128_QNAN0
        self._emit(tmp.bits)
        return Decimal128._wrap(out)

    # --- Arithmetic: receiver methods (the `_ctx` rung) ----------------------

    def add(self, a, b):
        return self._binop(d128_add_ctx, a, b)

    def subtract(self, a, b):
        return self._binop(d128_subtract_ctx, a, b)

    def multiply(self, a, b):
        return self._binop(d128_multiply_ctx, a, b)

    def divide(self, a, b):
        return self._binop(d128_divide_ctx, a, b)

    def integer_divide(self, a, b):
        return self._binop(d128_divideInteger_ctx, a, b)

    def remainder(self, a, b):
        return self._binop(d128_remainderTrunc_ctx, a, b)

    def remainder_near(self, a, b):
        return self._binop(d128_remainderNear_ctx, a, b)

    def square_root(self, a):
        return self._unop(d128_sqrt_ctx, a)

    def fma(self, a, b, c_operand):
        """Fused multiply-add: a*b + c_operand, single rounding (Section 11.3)."""
        cdef D128 av = _vof(a), bv = _vof(b), cv = _vof(c_operand)
        cdef Flags tmp = flags_make()
        cdef Context c = context_make(self._round, &tmp)
        cdef D128 r = d128_fma_ctx(av, bv, cv, &c)
        self._emit(tmp.bits)
        return Decimal128._wrap(r)

    # --- Selection: min/max family (the `_ctx` rung) -------------------------

    def minimum(self, a, b):
        return self._binop(d128_minimum_ctx, a, b)

    def maximum(self, a, b):
        return self._binop(d128_maximum_ctx, a, b)

    def minimum_number(self, a, b):
        return self._binop(d128_minimumNumber_ctx, a, b)

    def maximum_number(self, a, b):
        return self._binop(d128_maximumNumber_ctx, a, b)

    def minimum_magnitude(self, a, b):
        return self._binop(d128_minimumMagnitude_ctx, a, b)

    def maximum_magnitude(self, a, b):
        return self._binop(d128_maximumMagnitude_ctx, a, b)

    def minimum_magnitude_number(self, a, b):
        return self._binop(d128_minimumMagnitudeNumber_ctx, a, b)

    def maximum_magnitude_number(self, a, b):
        return self._binop(d128_maximumMagnitudeNumber_ctx, a, b)

    # --- Exponent / integral / quantize / quantum (the `_ctx` rung) ----------

    def quantize(self, a, b):
        return self._binop(d128_quantize, a, b)

    def logb(self, a):
        return self._unop(d128_logB, a)

    def scaleb(self, a, n):
        cdef D128 av = _vof(a)
        cdef Flags tmp = flags_make()
        cdef Context c = context_make(self._round, &tmp)
        cdef D128 r = d128_scaleB(av, <int>n, &c)
        self._emit(tmp.bits)
        return Decimal128._wrap(r)

    def strip_trailing_zeros(self, a):
        cdef D128 av = _vof(a)
        cdef Flags tmp = flags_make()
        cdef Context c = context_make(self._round, &tmp)
        cdef D128 r = d128_stripTrailingZeros_ctx(av, 34, &c)
        self._emit(tmp.bits)
        return Decimal128._wrap(r)

    def round_to_integral(self, a):
        """Round to an integral value by ctx.rounding, signaling inexact on a
        discarded fraction (the IEEE roundToIntegralExact form)."""
        cdef D128 av = _vof(a)
        cdef Flags tmp = flags_make()
        cdef Context c = context_make(self._round, &tmp)
        cdef D128 r = d128_roundToIntegralSignalInexact(av, &c)
        self._emit(tmp.bits)
        return Decimal128._wrap(r)

    def quantum_exponent(self, a):
        cdef D128 av = _vof(a)
        cdef Flags tmp = flags_make()
        cdef Context c = context_make(self._round, &tmp)
        cdef int64_t r = d128_quantumInt(av, &c)
        self._emit(tmp.bits)
        return r

    # --- Comparison (the flag-raising forms) ---------------------------------

    def compare(self, a, b):
        cdef D128 av = _vof(a), bv = _vof(b)
        cdef Flags tmp = flags_make()
        cdef Context c = context_make(self._round, &tmp)
        cdef int r = d128_compare_ctx(av, bv, &c)
        self._emit(tmp.bits)
        return DecimalComparison(r)

    def compare_signaling(self, a, b):
        cdef D128 av = _vof(a), bv = _vof(b)
        cdef Flags tmp = flags_make()
        cdef Context c = context_make(self._round, &tmp)
        cdef int r = d128_compareSignaling_ctx(av, bv, &c)
        self._emit(tmp.bits)
        return DecimalComparison(r)

    # --- Integer conversion (Section 4.8 / 11.2.2) ---------------------------

    def convert_to_integer(self, a):
        """Directed conversion to int using ctx.rounding; flags accumulate."""
        cdef D128 av = _vof(a)
        cdef Flags tmp = flags_make()
        cdef Context c = context_make(self._round, &tmp)
        cdef int64_t r = _toint_dispatch(self._round, av, &c)
        self._emit(tmp.bits)
        return r

    def convert_to_integer_signaling_inexact(self, a):
        """As convert_to_integer, but also signals inexact on a discarded fraction."""
        cdef D128 av = _vof(a)
        cdef Flags tmp = flags_make()
        cdef Context c = context_make(self._round, &tmp)
        cdef int64_t r = _toint_signal_dispatch(self._round, av, &c)
        self._emit(tmp.bits)
        return r

    # --- Elementary functions (Section 9.2; the `_ctx` rung) -----------------
    # square_root lives above with the core arithmetic; the rest follow here.

    def exp(self, a):
        return self._unop(d128_exp_ctx, a)

    def exp10(self, a):
        return self._unop(d128_exp10_ctx, a)

    def ln(self, a):
        return self._unop(d128_ln_ctx, a)

    def log10(self, a):
        return self._unop(d128_log10_ctx, a)

    def pow(self, a, b):
        return self._binop(d128_pow_ctx, a, b)

    def pown(self, a, n):
        cdef D128 av = _vof(a)
        cdef Flags tmp = flags_make()
        cdef Context c = context_make(self._round, &tmp)
        cdef D128 r = d128_pown_ctx(av, <int>n, &c)
        self._emit(tmp.bits)
        return Decimal128._wrap(r)

    def rootn(self, a, n):
        cdef D128 av = _vof(a)
        cdef Flags tmp = flags_make()
        cdef Context c = context_make(self._round, &tmp)
        cdef D128 r = d128_rootn_ctx(av, <int>n, &c)
        self._emit(tmp.bits)
        return Decimal128._wrap(r)

    def compound(self, a, n):
        cdef D128 av = _vof(a)
        cdef Flags tmp = flags_make()
        cdef Context c = context_make(self._round, &tmp)
        cdef D128 r = d128_compound_ctx(av, <int>n, &c)
        self._emit(tmp.bits)
        return Decimal128._wrap(r)


# ===========================================================================
# Thread-local current context (the `decimal` idiom)
# ===========================================================================

_local = threading.local()


def getcontext():
    """Return the calling thread's current DecimalContext (created on demand)."""
    try:
        return _local.context
    except AttributeError:
        ctx = DecimalContext()
        _local.context = ctx
        return ctx


def setcontext(ctx):
    """Set the calling thread's current DecimalContext."""
    if not isinstance(ctx, DecimalContext):
        raise TypeError("setcontext() argument must be a DecimalContext")
    _local.context = ctx


@contextmanager
def localcontext(ctx=None):
    """Context manager: temporarily install a copy of `ctx` (or the current
    context) as the thread context, restoring the previous one on exit."""
    new = (ctx if ctx is not None else getcontext()).copy()
    old = getcontext()
    setcontext(new)
    try:
        yield new
    finally:
        setcontext(old)


# ===========================================================================
# Finance -- convenience compositions over the core (BasicFinance), all
# ties-to-even and quiet. An uninstantiable namespace of static methods.
# ===========================================================================

class AmortizationRow:
    """One row of an amortization schedule."""

    __slots__ = ("period", "payment", "interest", "principal_paid", "balance")

    def __init__(self, period, payment, interest, principal_paid, balance):
        self.period = period
        self.payment = payment
        self.interest = interest
        self.principal_paid = principal_paid
        self.balance = balance

    def __repr__(self):
        return ("AmortizationRow(period=%d, payment=%s, interest=%s, "
                "principal_paid=%s, balance=%s)"
                % (self.period, self.payment, self.interest,
                   self.principal_paid, self.balance))


cdef D128 *_to_d128_array(object cash_flows, int *count_out) except NULL:
    cdef int n = len(cash_flows)
    cdef D128 *arr = <D128 *>malloc((n if n > 0 else 1) * sizeof(D128))
    if arr == NULL:
        raise MemoryError()
    cdef int i
    for i in range(n):
        arr[i] = _vof(cash_flows[i])
    count_out[0] = n
    return arr


class Finance:
    """Financial calculations over Decimal128 (compositions over the core, all
    ties-to-even/quiet). Uninstantiable: every member is a static method."""

    def __init__(self):
        raise TypeError("Finance is a namespace and cannot be instantiated")

    @staticmethod
    def simple_interest(principal, rate, periods):
        """principal x rate x periods."""
        return Decimal128._wrap(
            d128_simpleInterest_tte(_vof(principal), _vof(rate), _vof(periods)))

    @staticmethod
    def compound_interest(principal, rate, periods):
        """principal x (1 + rate)**periods (integer periods)."""
        return Decimal128._wrap(
            d128_compoundInterest_tte(_vof(principal), _vof(rate), <int>periods))

    @staticmethod
    def effective_annual_rate(nominal_rate, times_per_year):
        """(1 + nominal_rate / times_per_year)**times_per_year - 1."""
        return Decimal128._wrap(
            d128_effectiveAnnualRate_tte(_vof(nominal_rate), <int>times_per_year))

    @staticmethod
    def mortgage_payment(principal, periodic_rate, num_payments):
        """Fixed-rate mortgage / annuity payment (rate 0 -> principal/num_payments)."""
        return Decimal128._wrap(
            d128_mortgagePayment_tte(_vof(principal), _vof(periodic_rate), <int>num_payments))

    @staticmethod
    def amortization_schedule(principal, periodic_rate, num_payments):
        """One AmortizationRow per payment period."""
        cdef int n = <int>num_payments
        if n <= 0:
            return []
        cdef CAmortizationRow *rows = <CAmortizationRow *>malloc(n * sizeof(CAmortizationRow))
        if rows == NULL:
            raise MemoryError()
        cdef int i
        try:
            d128_amortizationSchedule_tte(_vof(principal), _vof(periodic_rate), n, rows)
            result = []
            for i in range(n):
                result.append(AmortizationRow(
                    rows[i].period,
                    Decimal128._wrap(rows[i].payment),
                    Decimal128._wrap(rows[i].interest),
                    Decimal128._wrap(rows[i].principalPaid),
                    Decimal128._wrap(rows[i].balance),
                ))
            return result
        finally:
            free(rows)

    @staticmethod
    def present_value_annuity(payment, periodic_rate, num_periods):
        """Present value of an ordinary annuity (rate 0 -> payment x num_periods)."""
        return Decimal128._wrap(
            d128_presentValueAnnuity_tte(_vof(payment), _vof(periodic_rate), <int>num_periods))

    @staticmethod
    def future_value_annuity(payment, periodic_rate, num_periods):
        """Future value of an ordinary annuity (rate 0 -> payment x num_periods)."""
        return Decimal128._wrap(
            d128_futureValueAnnuity_tte(_vof(payment), _vof(periodic_rate), <int>num_periods))

    @staticmethod
    def present_value(future_value, rate, num_periods):
        """future_value / (1 + rate)**num_periods."""
        return Decimal128._wrap(
            d128_presentValue_tte(_vof(future_value), _vof(rate), <int>num_periods))

    @staticmethod
    def future_value(present_value, rate, num_periods):
        """present_value x (1 + rate)**num_periods."""
        return Decimal128._wrap(
            d128_futureValue_tte(_vof(present_value), _vof(rate), <int>num_periods))

    @staticmethod
    def cagr(present_value, future_value, num_periods):
        """Compound annual growth rate (both values must be positive)."""
        return Decimal128._wrap(
            d128_cagr_tte(_vof(present_value), _vof(future_value), <int>num_periods))

    @staticmethod
    def npv(rate, cash_flows):
        """Net present value; cash_flows[0] is the immediate (t=0) flow."""
        cdef int n
        cdef D128 *arr = _to_d128_array(cash_flows, &n)
        try:
            return Decimal128._wrap(d128_npv_tte(_vof(rate), arr, n))
        finally:
            free(arr)

    @staticmethod
    def irr(cash_flows, guess, tolerance, max_iter):
        """Internal rate of return (Newton-Raphson), or None if it does not
        converge. Needs >= 2 cash flows."""
        cdef int n
        cdef D128 *arr = _to_d128_array(cash_flows, &n)
        cdef D128 r
        try:
            r = d128_irr_tte(arr, n, _vof(guess), _vof(tolerance), <int>max_iter)
        finally:
            free(arr)
        res = Decimal128._wrap(r)
        return None if res.is_nan else res

    @staticmethod
    def irr_default(cash_flows):
        """irr with the conventional defaults (guess 0.1, tolerance 1e-10, 200 iters)."""
        return Finance.irr(cash_flows, Decimal128("0.1"), Decimal128("1e-10"), 200)

    @staticmethod
    def mirr(cash_flows, finance_rate, reinvest_rate):
        """Modified IRR (needs at least one negative cash flow)."""
        cdef int n
        cdef D128 *arr = _to_d128_array(cash_flows, &n)
        try:
            return Decimal128._wrap(
                d128_mirr_tte(arr, n, _vof(finance_rate), _vof(reinvest_rate)))
        finally:
            free(arr)
