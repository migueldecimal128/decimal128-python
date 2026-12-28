# SPDX-FileCopyrightText: 2026 MiguelDecimal128
# SPDX-License-Identifier: MIT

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


def test_log_log10():
    assert D("1").log() == D("0")
    assert D("1").exp().log() == D("0.9999999999999999999999999999999998")  # log(e), ~1
    assert D("1000").log10() == D("3")
    assert D("0.001").log10() == D("-3")


def test_pow_and_pown():
    assert D("2").pow(D("10")) == D("1024")
    assert D("2").pown(10) == D("1024")
    assert D("2").pown(-2) == D("0.25")
    assert D("9").pow(D("0.5")) == D("3")


def test_exp2_log2_exp2m1():
    assert D("10").exp2() == D("1024")
    assert D("-2").exp2() == D("0.25")
    assert D("1024").log2() == D("10")
    assert D("0.125").log2() == D("-3")
    assert D("3").exp2m1() == D("7")
    assert D("1").logp1() == D("2").log()


def test_rsqrt_hypot_powr():
    assert D("4").rSqrt() == D("0.5")
    assert D("2").rSqrt() == D("0.7071067811865475244008443621048490")  # correctly rounded
    assert D("3").hypot(D("4")) == D("5")
    assert D("2").powr(D("10")) == D("1024")
    assert D("-2").powr(D("2")).is_nan      # powr has no negative base
    assert D("-2").pow(D("2")) == D("4")    # pow does


def test_hyperbolic():
    assert D("0").sinh() == D("0")
    assert D("0").cosh() == D("1")
    assert D("0").tanh() == D("0")
    assert D("1").acosh() == D("0")
    assert D("1").sinh() == D("1.175201193643801456882381850595601")  # correctly rounded
    assert D("1").cosh() == D("1.543080634815243778477905620757062")
    assert D("1").tanh() == D("0.7615941559557648881194582826047936")
    assert D("1").asinh() == D("0.8813735870195430252326093249797923")
    assert D("2").acosh() == D("1.316957896924816708625046347307968")
    assert D("0.5").atanh() == D("0.5493061443340548456976226184612629")
    assert D("-1").sinh() == -D("1").sinh()
    assert D("-1").cosh() == D("1").cosh()


def test_hyperbolic_domain():
    assert D("0.5").acosh().is_nan
    assert D("2").atanh().is_nan
    assert D("1").atanh() == D("Infinity")
    assert D("-1").atanh() == D("-Infinity")
    with pytest.raises(m.InvalidOperation):
        DecimalContext().acosh(D("0.5"))
    with pytest.raises(m.InvalidOperation):
        DecimalContext().atanh(D("2"))
    with pytest.raises(m.DivisionByZero):
        DecimalContext().atanh(D("1"))


def test_trig():
    assert D("0").sin() == D("0")
    assert D("0").cos() == D("1")
    assert D("0").tan() == D("0")
    assert D("0.5").sin() == D("0.4794255386042030002732879352155714")  # correctly rounded
    assert D("0.5").cos() == D("0.8775825618903727161162815826038297")
    assert D("0.5").tan() == D("0.5463024898437905132551794657802854")
    assert D("-0.5").sin() == -D("0.5").sin()
    assert D("-0.5").cos() == D("0.5").cos()
    assert D("0.5").sinPi() == D("1")
    assert D("0.5").cosPi() == D("0")
    assert D("1").cosPi() == D("-1")
    assert D("0.25").tanPi() == D("1")
    assert D("0.5").asin() == D("0.5235987755982988730771072305465838")
    assert D("0.5").acos() == D("1.047197551196597746154214461093168")
    assert D("0.5").atan() == D("0.4636476090008061162142562314612144")
    assert D("0.5").asinPi() == D("0.1666666666666666666666666666666667")
    assert D("0.5").acosPi() == D("0.3333333333333333333333333333333333")
    assert D("1").atanPi() == D("0.25")
    assert D("-1").acosPi() == D("1")


def test_atan2_takes_y_first():
    from decimal128 import Rounding
    assert D("1").atan2(D("-1")) == D("2.356194490192344928846982537459627")  # atan2(y=1, x=-1)
    assert D("1").atan2Pi(D("-1")) == D("0.75")
    assert DecimalContext().atan2Pi(D("-1"), D("1")) == D("-0.25")
    assert Rounding.TIES_TO_EVEN.atan2Pi(D("1"), D("-1")) == D("0.75")


def test_trig_domain():
    assert D("Infinity").sin().is_nan
    assert D("-Infinity").cosPi().is_nan
    assert D("2").asin().is_nan
    assert D("-2").acosPi().is_nan
    assert D("0.5").tanPi() == D("Infinity")
    assert D("-0.5").tanPi() == D("-Infinity")
    with pytest.raises(m.InvalidOperation):
        DecimalContext().tan(D("Infinity"))
    with pytest.raises(m.InvalidOperation):
        DecimalContext().acos(D("2"))
    with pytest.raises(m.DivisionByZero):
        DecimalContext().tanPi(D("0.5"))


def test_rootn_compound():
    assert D("8").rootn(3) == D("2")
    assert D("2").rootn(-1) == D("0.5")
    assert D("0.05").compound(2) == D("1.1025")
    assert D("0.1").compound(3) == D("1.331")


def test_square_bare():
    assert D("3").square() == D("9")
    assert D("1.5").square() == D("2.25")


def test_fma_bare():
    # self.fma(y, z) = self*y + z, one rounding.
    assert D("2").fma(D("3"), D("0.5")) == D("6.5")


# --- the rounding-direction (_rnd) and context (_ctx) math surfaces --------

def test_rounding_math_matches_context():
    from decimal128 import Rounding
    two, three, ten, half, x3 = D("2"), D("3"), D("10"), D("0.5"), D("0.3")
    for r in Rounding:  # the five IEEE 754 directions and the two GDAS modes
        ctx = DecimalContext(rounding=r)
        assert r.square_root(two).to_bid128() == ctx.square_root(two).to_bid128()
        assert r.square(three).to_bid128() == ctx.square(three).to_bid128()
        assert r.exp(two).to_bid128() == ctx.exp(two).to_bid128()
        assert r.log(ten).to_bid128() == ctx.log(ten).to_bid128()
        assert r.log10(two).to_bid128() == ctx.log10(two).to_bid128()
        assert r.exp2(half).to_bid128() == ctx.exp2(half).to_bid128()
        assert r.exp2m1(half).to_bid128() == ctx.exp2m1(half).to_bid128()
        assert r.log2(ten).to_bid128() == ctx.log2(ten).to_bid128()
        assert r.logp1(half).to_bid128() == ctx.logp1(half).to_bid128()
        assert r.rSqrt(two).to_bid128() == ctx.rSqrt(two).to_bid128()
        assert r.hypot(two, three).to_bid128() == ctx.hypot(two, three).to_bid128()
        assert r.powr(two, half).to_bid128() == ctx.powr(two, half).to_bid128()
        assert r.sinh(half).to_bid128() == ctx.sinh(half).to_bid128()
        assert r.cosh(half).to_bid128() == ctx.cosh(half).to_bid128()
        assert r.tanh(half).to_bid128() == ctx.tanh(half).to_bid128()
        assert r.asinh(half).to_bid128() == ctx.asinh(half).to_bid128()
        assert r.acosh(two).to_bid128() == ctx.acosh(two).to_bid128()
        assert r.atanh(half).to_bid128() == ctx.atanh(half).to_bid128()
        assert r.sinPi(x3).to_bid128() == ctx.sinPi(x3).to_bid128()
        assert r.cosPi(x3).to_bid128() == ctx.cosPi(x3).to_bid128()
        assert r.tanPi(x3).to_bid128() == ctx.tanPi(x3).to_bid128()
        assert r.sin(x3).to_bid128() == ctx.sin(x3).to_bid128()
        assert r.cos(x3).to_bid128() == ctx.cos(x3).to_bid128()
        assert r.tan(x3).to_bid128() == ctx.tan(x3).to_bid128()
        assert r.asin(x3).to_bid128() == ctx.asin(x3).to_bid128()
        assert r.acos(x3).to_bid128() == ctx.acos(x3).to_bid128()
        assert r.atan(x3).to_bid128() == ctx.atan(x3).to_bid128()
        assert r.atan2(x3, two).to_bid128() == ctx.atan2(x3, two).to_bid128()
        assert r.asinPi(x3).to_bid128() == ctx.asinPi(x3).to_bid128()
        assert r.acosPi(x3).to_bid128() == ctx.acosPi(x3).to_bid128()
        assert r.atanPi(x3).to_bid128() == ctx.atanPi(x3).to_bid128()
        assert r.atan2Pi(x3, two).to_bid128() == ctx.atan2Pi(x3, two).to_bid128()
        assert r.fma(two, three, half).to_bid128() == ctx.fma(two, three, half).to_bid128()
        assert r.pow(two, half).to_bid128() == ctx.pow(two, half).to_bid128()
        assert r.pown(two, 10).to_bid128() == ctx.pown(two, 10).to_bid128()
        assert r.rootn(two, 3).to_bid128() == ctx.rootn(two, 3).to_bid128()
        assert r.compound(half, 3).to_bid128() == ctx.compound(half, 3).to_bid128()
    # directed rounding of an inexact result actually diverges (teeth).
    assert (Rounding.TOWARD_POSITIVE.log(D("10")).to_bid128()
            != Rounding.TOWARD_NEGATIVE.log(D("10")).to_bid128())


def test_gdas_rounding_modes():
    from decimal128 import Rounding
    # round-up (AWAY_FROM_ZERO): any discarded nonzero digit moves away from zero.
    assert Rounding.AWAY_FROM_ZERO.round_to_integral(D("12.1")) == D("13")
    assert Rounding.AWAY_FROM_ZERO.round_to_integral(D("-12.1")) == D("-13")
    # round-05up: away from zero only when the kept last digit is 0 or 5.
    assert Rounding.ROUND_05_UP.round_to_integral(D("15.3")) == D("16")
    assert Rounding.ROUND_05_UP.round_to_integral(D("-10.3")) == D("-11")
    assert Rounding.ROUND_05_UP.round_to_integral(D("12.9")) == D("12")
    assert Rounding.ROUND_05_UP.round_to_integral(D("0.3")) == D("1")
    # exact results are untouched
    assert Rounding.ROUND_05_UP.round_to_integral(D("15")) == D("15")
    # through a context: 1/3 ends in 3, so it truncates
    ctx = DecimalContext(rounding=Rounding.ROUND_05_UP, traps=NT)
    assert ctx.divide(D("1"), D("3")) == D("0.3333333333333333333333333333333333")


def test_context_square():
    assert DecimalContext().square(D("1.5")) == D("2.25")


# --- the ** operator ------------------------------------------------------

def test_pow_operator():
    assert D("2") ** D("0.5") == D("2").sqrt()   # Decimal exponent -> pow
    assert D("2") ** 10 == D("1024")             # int exponent -> pown
    assert D("2") ** -2 == D("0.25")


def test_three_arg_pow_unsupported():
    with pytest.raises(TypeError):
        pow(D("2"), D("3"), D("5"))


# --- domain behavior: bare returns NaN/Inf; ctx traps ---------------------

def test_log_negative_is_invalid():
    assert D("-1").log().is_nan
    with pytest.raises(m.InvalidOperation):
        DecimalContext().log(D("-1"))


def test_sqrt_negative_is_invalid():
    assert D("-4").sqrt().is_nan
    with pytest.raises(m.InvalidOperation):
        DecimalContext().square_root(D("-4"))


def test_log_zero_is_division_by_zero():
    assert D("0").log() == D("-Infinity")
    with pytest.raises(m.DivisionByZero):
        DecimalContext().log(D("0"))


def test_rsqrt_zero_is_division_by_zero():
    assert D("0").rSqrt() == D("Infinity")
    assert D("-0").rSqrt() == D("-Infinity")
    with pytest.raises(m.DivisionByZero):
        DecimalContext().rSqrt(D("0"))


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
    assert ctx.log(D("2")) == D("2").log()
    assert ctx.log2(D("3")) == D("3").log2()
    assert ctx.logp1(D("0.5")) == D("0.5").logp1()
    assert ctx.exp2(D("0.5")) == D("0.5").exp2()
    assert ctx.exp2m1(D("0.5")) == D("0.5").exp2m1()
    assert ctx.rSqrt(D("3")) == D("3").rSqrt()
    assert ctx.hypot(D("1"), D("2")) == D("1").hypot(D("2"))
    assert ctx.powr(D("2"), D("0.5")) == D("2").powr(D("0.5"))
    assert ctx.sinh(D("0.5")) == D("0.5").sinh()
    assert ctx.cosh(D("0.5")) == D("0.5").cosh()
    assert ctx.tanh(D("0.5")) == D("0.5").tanh()
    assert ctx.asinh(D("0.5")) == D("0.5").asinh()
    assert ctx.acosh(D("3")) == D("3").acosh()
    assert ctx.atanh(D("0.5")) == D("0.5").atanh()
    assert ctx.sinPi(D("0.3")) == D("0.3").sinPi()
    assert ctx.cosPi(D("0.3")) == D("0.3").cosPi()
    assert ctx.tanPi(D("0.3")) == D("0.3").tanPi()
    assert ctx.sin(D("0.3")) == D("0.3").sin()
    assert ctx.cos(D("0.3")) == D("0.3").cos()
    assert ctx.tan(D("0.3")) == D("0.3").tan()
    assert ctx.asin(D("0.3")) == D("0.3").asin()
    assert ctx.acos(D("0.3")) == D("0.3").acos()
    assert ctx.atan(D("0.3")) == D("0.3").atan()
    assert ctx.atan2(D("0.3"), D("2")) == D("0.3").atan2(D("2"))
    assert ctx.asinPi(D("0.3")) == D("0.3").asinPi()
    assert ctx.acosPi(D("0.3")) == D("0.3").acosPi()
    assert ctx.atanPi(D("0.3")) == D("0.3").atanPi()
    assert ctx.atan2Pi(D("0.3"), D("2")) == D("0.3").atan2Pi(D("2"))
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
        ctx.log(D("-1"))
    assert DecimalFlags.INVALID_OPERATION in ctx.raised_flags  # flag stayed set
    with pytest.raises(m.InvalidOperation):
        ctx.square_root(D("-4"))  # must raise again despite the flag already set


# --- IEEE 754-2019 Table 9.1 names ----------------------------------------

def test_table_9_1_names():
    from decimal128 import Rounding
    names = ("exp", "expm1", "exp2", "exp2m1", "exp10", "exp10m1", "log", "log2", "log10",
             "logp1", "log2p1", "log10p1", "hypot", "rSqrt", "compound", "rootn", "pown",
             "pow", "powr", "sinh", "cosh", "tanh", "asinh", "acosh", "atanh", "sin", "cos",
             "tan", "sinPi", "cosPi", "tanPi", "asin", "acos", "atan", "atan2", "asinPi",
             "acosPi", "atanPi", "atan2Pi")
    for owner in (D, DecimalContext, Rounding):
        for name in names:
            assert hasattr(owner, name), "%s.%s" % (owner.__name__, name)
        for old in ("ln", "lnp1", "rsqrt", "log1p"):
            assert not hasattr(owner, old), "%s.%s" % (owner.__name__, old)
