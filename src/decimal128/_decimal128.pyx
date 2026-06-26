# cython: language_level=3
#
# _decimal128.pyx -- the Decimal128 wrapper over the decimal128-c core.
#
# Phase 1: the immutable value type `Decimal128` (embeds the 16-byte C `D128`
#   inline) with construction, str/repr, bare `+ - * /` (ties-to-even), IEEE
#   comparisons, and bit-level sign ops.
#
# Phase 2: the context/rounding surface (WrapperLayer.md Section 4.6 + Section 11
#   modifier-as-receiver):
#     * Rounding / DecimalFlags enums (rawValues mirror the core codes)
#     * DecimalContext (thread-local get/set) carrying rounding + a Flags sink,
#       with the arithmetic surface as RECEIVER methods (ctx.add(a, b), ...)
#     * Rounding receiver methods for the ops with a `_rnd` core entry
#     * parse_or_nan, and the trapping flag -> Python exception mapping

import enum
import threading
from contextlib import contextmanager

from cpython.object cimport Py_EQ, Py_NE, Py_LT, Py_LE, Py_GT, Py_GE
from libc.stdint cimport int64_t

from _cdecl cimport (
    D128,
    D128_QNAN0,
    Round,
    Flags,
    Context,
    flags_make,
    context_make,
    d128_parse,
    d128_parse_ctx,
    d128_add_tte,
    d128_subtract_tte,
    d128_multiply_tte,
    d128_divide_tte,
    d128_add_rnd,
    d128_subtract_rnd,
    d128_multiply_rnd,
    d128_divide_rnd,
    d128_add_ctx,
    d128_subtract_ctx,
    d128_multiply_ctx,
    d128_divide_ctx,
    d128_fma_ctx,
    d128_sqrt_ctx,
    d128_divideInteger_ctx,
    d128_remainderTrunc_ctx,
    d128_remainderNear_ctx,
    d128_isEqual,
    d128_isNotEqual,
    d128_isLess,
    d128_isLessEqual,
    d128_isGreater,
    d128_isGreaterEqual,
    d128_negate,
    d128_abs,
    d128_format,
    FORMAT_AUTO,
)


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

    # Receiver-method arithmetic (the `_rnd` rung -- explicit rounding, no flags).
    # Only the ops with a `_rnd` core entry appear here (Section 11.2.3).
    def add(self, a, b):
        return _add_rnd(a, b, self.value)

    def subtract(self, a, b):
        return _subtract_rnd(a, b, self.value)

    def multiply(self, a, b):
        return _multiply_rnd(a, b, self.value)

    def divide(self, a, b):
        return _divide_rnd(a, b, self.value)


class DecimalFlags(enum.IntFlag):
    """The IEEE 754 exception flags, as a bitset over the core Flags word."""
    INVALID_OPERATION = 1 << 0
    DIVISION_BY_ZERO = 1 << 1
    OVERFLOW = 1 << 2
    UNDERFLOW = 1 << 3
    INEXACT = 1 << 4


# ===========================================================================
# Exceptions (mirroring the stdlib `decimal` hierarchy; raised only at the
# wrapper edge by trapping contexts -- the core itself never throws, Section 4 #4)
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


# ===========================================================================
# The value type
# ===========================================================================

cdef inline D128 _vof(object x) except *:
    if not isinstance(x, Decimal128):
        raise TypeError(
            "expected Decimal128 operand, got %s" % type(x).__name__
        )
    return (<Decimal128>x)._v


cdef class Decimal128:
    """An immutable IEEE 754 decimal128 value."""

    cdef D128 _v

    # Hashing is deferred (Section 4.2): a correct hash needs a cohort/total-order
    # decision (1.0 vs 1.00, NaN-consistency). Until then the type is deliberately
    # unhashable -- matching the Swift reference.
    __hash__ = None

    def __cinit__(self, value=None):
        cdef D128 out
        cdef bytes b
        if value is None:
            # Bare construction; also the path _wrap takes before setting _v.
            return
        if isinstance(value, str):
            b = value.encode("ascii")
        elif isinstance(value, bool):
            # bool is an int subclass; normalize to "1"/"0" before the int path.
            b = b"1" if value else b"0"
        elif isinstance(value, int):
            # Any machine/arbitrary integer, via its decimal spelling (exact for
            # <= 34 significant digits; rounds ties-to-even beyond, like parse).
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

    # --- Arithmetic: bare operators -> the `_tte` rung -----------------------

    def __add__(self, other):
        if not isinstance(other, Decimal128):
            return NotImplemented
        return Decimal128._wrap(d128_add_tte(self._v, (<Decimal128>other)._v))

    def __sub__(self, other):
        if not isinstance(other, Decimal128):
            return NotImplemented
        return Decimal128._wrap(d128_subtract_tte(self._v, (<Decimal128>other)._v))

    def __mul__(self, other):
        if not isinstance(other, Decimal128):
            return NotImplemented
        return Decimal128._wrap(d128_multiply_tte(self._v, (<Decimal128>other)._v))

    def __truediv__(self, other):
        if not isinstance(other, Decimal128):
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
        if not isinstance(other, Decimal128):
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

    # --- Rendering -----------------------------------------------------------

    def __str__(self):
        cdef char buf[64]
        cdef int n = d128_format(self._v, FORMAT_AUTO, buf)
        return buf[:n].decode("ascii")

    def __repr__(self):
        return "Decimal128('%s')" % (self.__str__(),)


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

    cdef _trap(self, int64_t before):
        cdef int64_t trapped = (self._flags.bits & ~before) & self._traps
        if trapped != 0:
            _raise_traps(trapped)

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
        cdef int64_t before = self._flags.bits
        cdef Context c = context_make(self._round, &self._flags)
        if not d128_parse_ctx(b, &c, &out):
            out = D128_QNAN0
        self._trap(before)
        return Decimal128._wrap(out)

    # --- Arithmetic: receiver methods (the `_ctx` rung) ----------------------

    def add(self, a, b):
        cdef D128 av = _vof(a), bv = _vof(b)
        cdef int64_t before = self._flags.bits
        cdef Context c = context_make(self._round, &self._flags)
        cdef D128 r = d128_add_ctx(av, bv, &c)
        self._trap(before)
        return Decimal128._wrap(r)

    def subtract(self, a, b):
        cdef D128 av = _vof(a), bv = _vof(b)
        cdef int64_t before = self._flags.bits
        cdef Context c = context_make(self._round, &self._flags)
        cdef D128 r = d128_subtract_ctx(av, bv, &c)
        self._trap(before)
        return Decimal128._wrap(r)

    def multiply(self, a, b):
        cdef D128 av = _vof(a), bv = _vof(b)
        cdef int64_t before = self._flags.bits
        cdef Context c = context_make(self._round, &self._flags)
        cdef D128 r = d128_multiply_ctx(av, bv, &c)
        self._trap(before)
        return Decimal128._wrap(r)

    def divide(self, a, b):
        cdef D128 av = _vof(a), bv = _vof(b)
        cdef int64_t before = self._flags.bits
        cdef Context c = context_make(self._round, &self._flags)
        cdef D128 r = d128_divide_ctx(av, bv, &c)
        self._trap(before)
        return Decimal128._wrap(r)

    def fma(self, a, b, c_operand):
        """Fused multiply-add: a*b + c_operand, single rounding (Section 11.3)."""
        cdef D128 av = _vof(a), bv = _vof(b), cv = _vof(c_operand)
        cdef int64_t before = self._flags.bits
        cdef Context c = context_make(self._round, &self._flags)
        cdef D128 r = d128_fma_ctx(av, bv, cv, &c)
        self._trap(before)
        return Decimal128._wrap(r)

    def square_root(self, a):
        cdef D128 av = _vof(a)
        cdef int64_t before = self._flags.bits
        cdef Context c = context_make(self._round, &self._flags)
        cdef D128 r = d128_sqrt_ctx(av, &c)
        self._trap(before)
        return Decimal128._wrap(r)

    def integer_divide(self, a, b):
        cdef D128 av = _vof(a), bv = _vof(b)
        cdef int64_t before = self._flags.bits
        cdef Context c = context_make(self._round, &self._flags)
        cdef D128 r = d128_divideInteger_ctx(av, bv, &c)
        self._trap(before)
        return Decimal128._wrap(r)

    def remainder(self, a, b):
        cdef D128 av = _vof(a), bv = _vof(b)
        cdef int64_t before = self._flags.bits
        cdef Context c = context_make(self._round, &self._flags)
        cdef D128 r = d128_remainderTrunc_ctx(av, bv, &c)
        self._trap(before)
        return Decimal128._wrap(r)

    def remainder_near(self, a, b):
        cdef D128 av = _vof(a), bv = _vof(b)
        cdef int64_t before = self._flags.bits
        cdef Context c = context_make(self._round, &self._flags)
        cdef D128 r = d128_remainderNear_ctx(av, bv, &c)
        self._trap(before)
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
