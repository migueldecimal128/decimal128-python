"""Phase 4: the IEEE 754-2019 Section 9.2 elementary functions."""

import pytest

import decimal128 as m
from decimal128 import Decimal128 as D, DecimalContext, DecimalFlags

NT = DecimalFlags(0)


# --- bare forms (ties-to-even) --------------------------------------------

def test_sqrt():
    assert D("4").sqrt() == D("2")
    assert D("2").sqrt() == D("1.414213562373095048801688724209698")  # correctly rounded


def test_exp_exp10():
    assert D("0").exp() == D("1")
    assert D("1").exp() == D("2.718281828459045235360287471352662")   # e, correctly rounded
    assert D("2").exp10() == D("100")
    assert D("0").exp10() == D("1")


def test_ln_log10():
    assert D("1").ln() == D("0")
    assert D("1").exp().ln() == D("0.9999999999999999999999999999999998")  # ln(e), ~1
    assert D("1000").log10() == D("3")
    assert D("0.001").log10() == D("-3")


def test_pow_and_pown():
    assert D("2").pow(D("10")) == D("1024")
    assert D("2").pown(10) == D("1024")
    assert D("2").pown(-2) == D("0.25")
    assert D("9").pow(D("0.5")) == D("3")


def test_rootn_compound():
    assert D("8").rootn(3) == D("2")
    assert D("2").rootn(-1) == D("0.5")
    assert D("0.05").compound(2) == D("1.1025")
    assert D("0.1").compound(3) == D("1.331")


# --- the ** operator ------------------------------------------------------

def test_pow_operator():
    assert D("2") ** D("0.5") == D("2").sqrt()   # Decimal exponent -> pow
    assert D("2") ** 10 == D("1024")             # int exponent -> pown
    assert D("2") ** -2 == D("0.25")


def test_three_arg_pow_unsupported():
    with pytest.raises(TypeError):
        pow(D("2"), D("3"), D("5"))


# --- domain behavior: bare returns NaN/Inf; ctx traps ---------------------

def test_ln_negative_is_invalid():
    assert D("-1").ln().is_nan
    with pytest.raises(m.InvalidOperation):
        DecimalContext().ln(D("-1"))


def test_sqrt_negative_is_invalid():
    assert D("-4").sqrt().is_nan
    with pytest.raises(m.InvalidOperation):
        DecimalContext().square_root(D("-4"))


def test_ln_zero_is_division_by_zero():
    assert D("0").ln() == D("-Infinity")
    with pytest.raises(m.DivisionByZero):
        DecimalContext().ln(D("0"))


def test_compound_below_minus_one_is_invalid():
    assert D("-2").compound(3).is_nan
    with pytest.raises(m.InvalidOperation):
        DecimalContext().compound(D("-2"), 3)


def test_exp_overflow():
    ctx = DecimalContext(traps=NT)
    r = ctx.exp(D("1e6"))   # e^1_000_000 >> decimal128 max -> Infinity
    assert r == D("Infinity")
    assert DecimalFlags.OVERFLOW in ctx.raised_flags


# --- context forms accumulate flags + honor rounding ----------------------

def test_context_math_matches_bare():
    ctx = DecimalContext(traps=NT)
    assert ctx.exp(D("1")) == D("1").exp()
    assert ctx.ln(D("2")) == D("2").ln()
    assert ctx.log10(D("1000")) == D("3")
    assert ctx.pow(D("2"), D("10")) == D("1024")
    assert ctx.pown(D("3"), 4) == D("81")
    assert ctx.rootn(D("27"), 3) == D("3")
    assert ctx.compound(D("0.1"), 3) == D("1.331")


def test_context_math_sets_inexact():
    ctx = DecimalContext(traps=NT)
    ctx.exp(D("1"))
    assert DecimalFlags.INEXACT in ctx.raised_flags


# --- regression: per-operation traps on a reused context ------------------

def test_trapped_signal_raises_each_time_on_reused_context():
    # A flag left set by a prior trapped op must not suppress the next op's trap.
    ctx = DecimalContext()  # traps InvalidOperation
    with pytest.raises(m.InvalidOperation):
        ctx.ln(D("-1"))
    assert DecimalFlags.INVALID_OPERATION in ctx.raised_flags  # flag stayed set
    with pytest.raises(m.InvalidOperation):
        ctx.square_root(D("-4"))  # must raise again despite the flag already set
