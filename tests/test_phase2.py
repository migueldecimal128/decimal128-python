# SPDX-FileCopyrightText: 2026 MiguelDecimal128
# SPDX-License-Identifier: MIT

"""Phase 2: context, flags, rounding, receiver-method arithmetic, traps."""

import threading

import pytest

import decimal128 as m
from decimal128 import (
    Decimal128 as D,
    DecimalContext,
    Rounding,
    DecimalFlags,
    getcontext,
    setcontext,
    localcontext,
)

NO_TRAPS = DecimalFlags(0)


# --- enums mirror the core codes ------------------------------------------

def test_rounding_codes():
    assert Rounding.TIES_TO_EVEN == 0
    assert Rounding.TIES_TO_AWAY == 1
    assert Rounding.TOWARD_ZERO == 2
    assert Rounding.TOWARD_POSITIVE == 3
    assert Rounding.TOWARD_NEGATIVE == 4
    assert Rounding.AWAY_FROM_ZERO == 5
    assert Rounding.ROUND_05_UP == 6


def test_flag_codes():
    assert DecimalFlags.INVALID_OPERATION == 1
    assert DecimalFlags.DIVISION_BY_ZERO == 2
    assert DecimalFlags.OVERFLOW == 4
    assert DecimalFlags.UNDERFLOW == 8
    assert DecimalFlags.INEXACT == 16


# --- Rounding receiver methods (the _rnd rung, no flags) -------------------

def test_rounding_directions_differ():
    a, b = D("1"), D("3")
    down = Rounding.TOWARD_ZERO.divide(a, b)
    up = Rounding.TOWARD_POSITIVE.divide(a, b)
    assert str(down) == "0." + "3" * 34
    assert str(up) == "0." + "3" * 33 + "4"
    assert down != up


def test_rounding_add_subtract_multiply():
    assert Rounding.TIES_TO_EVEN.add(D("1.5"), D("0.25")) == D("1.75")
    assert Rounding.TIES_TO_EVEN.subtract(D("1.75"), D("0.25")) == D("1.5")
    assert Rounding.TIES_TO_EVEN.multiply(D("1.5"), D("2")) == D("3.0")


def test_rounding_rejects_non_decimal():
    with pytest.raises(TypeError):
        Rounding.TOWARD_ZERO.add(D("1"), 2)


# --- DecimalContext configuration -----------------------------------------

def test_context_defaults():
    ctx = DecimalContext()
    assert ctx.rounding == Rounding.TIES_TO_EVEN
    assert ctx.traps == DecimalFlags.INVALID_OPERATION | DecimalFlags.DIVISION_BY_ZERO | DecimalFlags.OVERFLOW
    assert ctx.raised_flags == NO_TRAPS


def test_context_rounding_setter():
    ctx = DecimalContext()
    ctx.rounding = Rounding.TOWARD_NEGATIVE
    assert ctx.rounding == Rounding.TOWARD_NEGATIVE


# --- context arithmetic: rounds by ctx + accumulates flags ----------------

def test_context_arithmetic_and_flags():
    ctx = DecimalContext(rounding=Rounding.TOWARD_POSITIVE, traps=NO_TRAPS)
    q = ctx.divide(D("1"), D("3"))
    assert str(q) == "0." + "3" * 33 + "4"          # rounded toward positive
    assert DecimalFlags.INEXACT in ctx.raised_flags


def test_context_fma_sqrt_intdiv_remainder():
    ctx = DecimalContext(traps=NO_TRAPS)
    assert ctx.fma(D("2"), D("3"), D("4")) == D("10")     # 2*3 + 4
    assert ctx.square_root(D("4")) == D("2")
    assert ctx.integer_divide(D("7"), D("2")) == D("3")
    assert ctx.remainder_trunc(D("7"), D("2")) == D("1")
    assert ctx.remainder_near(D("7"), D("2")) == D("-1")  # 7 - 4*2
    # `%` and the instance methods mirror the context ops (remainderTrunc / remainderNear).
    assert D("7") % D("2") == D("1")
    assert D("7").remainder_trunc(D("2")) == D("1")
    assert D("7").remainder_near(D("2")) == D("-1")


def test_context_clear_flags():
    ctx = DecimalContext(traps=NO_TRAPS)
    ctx.divide(D("1"), D("3"))
    assert ctx.raised_flags != NO_TRAPS
    ctx.clear_flags()
    assert ctx.raised_flags == NO_TRAPS


def test_context_rejects_non_decimal():
    ctx = DecimalContext(traps=NO_TRAPS)
    with pytest.raises(TypeError):
        ctx.add(D("1"), 2)


# --- trapping vs non-trapping ---------------------------------------------

def test_division_by_zero_traps_by_default():
    ctx = DecimalContext()
    with pytest.raises(m.DivisionByZero):
        ctx.divide(D("1"), D("0"))


def test_division_by_zero_non_trapping_returns_infinity():
    ctx = DecimalContext(traps=NO_TRAPS)
    assert ctx.divide(D("1"), D("0")) == D("Infinity")
    assert DecimalFlags.DIVISION_BY_ZERO in ctx.raised_flags


def test_invalid_operation_traps():
    ctx = DecimalContext()
    with pytest.raises(m.InvalidOperation):
        ctx.divide(D("0"), D("0"))           # 0/0 -> NaN + invalid
    ctx2 = DecimalContext()
    with pytest.raises(m.InvalidOperation):
        ctx2.square_root(D("-1"))            # sqrt(-1) -> NaN + invalid


def test_invalid_operation_non_trapping_returns_nan():
    ctx = DecimalContext(traps=NO_TRAPS)
    r = ctx.divide(D("0"), D("0"))
    assert str(r) == "NaN"
    assert DecimalFlags.INVALID_OPERATION in ctx.raised_flags


def test_overflow_traps_by_default():
    ctx = DecimalContext()
    with pytest.raises(m.Overflow):
        ctx.multiply(D("1e6000"), D("1e6000"))


def test_overflow_non_trapping_returns_infinity():
    ctx = DecimalContext(traps=NO_TRAPS)
    r = ctx.multiply(D("1e6000"), D("1e6000"))
    assert r == D("Infinity")
    assert DecimalFlags.OVERFLOW in ctx.raised_flags


def test_underflow_not_trapped_by_default():
    # underflow is not in the default trap set -> no exception, flag accumulates
    ctx = DecimalContext()
    r = ctx.multiply(D("1e-6000"), D("1e-6000"))
    assert DecimalFlags.UNDERFLOW in ctx.raised_flags


def test_exception_hierarchy():
    assert issubclass(m.DivisionByZero, m.DecimalException)
    assert issubclass(m.DivisionByZero, ZeroDivisionError)
    assert issubclass(m.DecimalException, ArithmeticError)


# --- parse_or_nan ---------------------------------------------------------

def test_parse_or_nan_ok():
    ctx = DecimalContext(traps=NO_TRAPS)
    assert ctx.parse_or_nan("1.5") == D("1.5")


def test_parse_or_nan_malformed_non_trapping():
    ctx = DecimalContext(traps=NO_TRAPS)
    assert str(ctx.parse_or_nan("not a number")) == "NaN"
    assert DecimalFlags.INVALID_OPERATION in ctx.raised_flags


def test_parse_or_nan_malformed_trapping():
    ctx = DecimalContext()  # default traps InvalidOperation
    with pytest.raises(m.InvalidOperation):
        ctx.parse_or_nan("not a number")


def test_parse_or_nan_overprecision_rounds_and_signals_inexact():
    ctx = DecimalContext(traps=NO_TRAPS)
    r = ctx.parse_or_nan("0." + "3" * 40)        # 40 digits -> rounds to 34
    assert DecimalFlags.INEXACT in ctx.raised_flags


# --- thread-local context -------------------------------------------------

def test_getcontext_is_per_thread():
    main_ctx = getcontext()
    seen = {}

    def worker():
        seen["ctx"] = getcontext()

    t = threading.Thread(target=worker)
    t.start()
    t.join()
    assert seen["ctx"] is not main_ctx


def test_setcontext():
    new = DecimalContext(rounding=Rounding.TOWARD_NEGATIVE)
    setcontext(new)
    assert getcontext() is new
    setcontext(DecimalContext())  # restore a default for other tests


def test_localcontext_restores():
    before = getcontext().rounding
    with localcontext(DecimalContext(rounding=Rounding.TOWARD_POSITIVE)) as lc:
        assert lc.rounding == Rounding.TOWARD_POSITIVE
        assert getcontext() is lc
    assert getcontext().rounding == before


def test_context_copy_is_independent():
    ctx = DecimalContext(traps=NO_TRAPS)
    ctx.divide(D("1"), D("3"))               # set INEXACT
    dup = ctx.copy()
    assert dup.raised_flags == ctx.raised_flags
    dup.clear_flags()
    assert dup.raised_flags == NO_TRAPS
    assert ctx.raised_flags != NO_TRAPS      # original unaffected
