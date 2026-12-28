# SPDX-FileCopyrightText: 2026 MiguelDecimal128
# SPDX-License-Identifier: MIT

"""Phase 3: compare, min/max, classification, quantum, conversion, formatting."""

import pytest

import decimal128 as m
from decimal128 import (
    Decimal128 as D,
    DecimalContext,
    Rounding,
    DecimalFlags,
    DecimalComparison,
    DecimalClass,
    DecimalStyle,
)

NT = DecimalFlags(0)


# --- three-way compare (Section 4.10) -------------------------------------

def test_compare_three_way():
    assert D("1").compare(D("2")) is DecimalComparison.ASCENDING
    assert D("2").compare(D("1")) is DecimalComparison.DESCENDING
    assert D("1").compare(D("1.0")) is DecimalComparison.EQUAL
    assert D("1").compare(D("NaN")) is DecimalComparison.UNORDERED


def test_compare_codes_match_core():
    assert DecimalComparison.ASCENDING == 0
    assert DecimalComparison.EQUAL == 1
    assert DecimalComparison.DESCENDING == 2
    assert DecimalComparison.UNORDERED == 3


def test_context_compare_and_signaling():
    ctx = DecimalContext(traps=NT)
    assert ctx.compare(D("1"), D("2")) is DecimalComparison.ASCENDING
    assert ctx.compare(D("1"), D("NaN")) is DecimalComparison.UNORDERED
    # signaling compare against a quiet NaN raises invalid under a trap
    tctx = DecimalContext()
    with pytest.raises(m.InvalidOperation):
        tctx.compare_signaling(D("1"), D("NaN"))


# --- classification (Section 4.9) -----------------------------------------

def test_classification_predicates():
    assert D("NaN").is_nan
    assert D("sNaN").is_signaling_nan
    assert D("Infinity").is_infinite
    assert not D("Infinity").is_finite
    assert D("0").is_zero
    assert D("1.5").is_finite and D("1.5").is_normal
    assert D("-1.5").is_negative
    assert not D("1.5").is_negative
    assert D("1.5").is_canonical


def test_decimal_class():
    assert D("sNaN").decimal_class is DecimalClass.SIGNALING_NAN
    assert D("NaN").decimal_class is DecimalClass.QUIET_NAN
    assert D("-Infinity").decimal_class is DecimalClass.NEGATIVE_INFINITY
    assert D("-1.5").decimal_class is DecimalClass.NEGATIVE_NORMAL
    assert D("-0").decimal_class is DecimalClass.NEGATIVE_ZERO
    assert D("0").decimal_class is DecimalClass.POSITIVE_ZERO
    assert D("1.5").decimal_class is DecimalClass.POSITIVE_NORMAL
    assert D("Infinity").decimal_class is DecimalClass.POSITIVE_INFINITY


# --- min / max family -----------------------------------------------------

def test_minmax_static():
    assert D.minimum(D("1"), D("2")) == D("1")
    assert D.maximum(D("1"), D("2")) == D("2")
    assert D.minimum_magnitude(D("-3"), D("2")) == D("2")
    assert D.maximum_magnitude(D("-3"), D("2")) == D("-3")


def test_minmax_nan_propagation_vs_number():
    # minimum/maximum propagate NaN; the *_number variants ignore it.
    assert D.maximum(D("1"), D("NaN")).is_nan
    assert D.maximum_number(D("1"), D("NaN")) == D("1")
    assert D.minimum_number(D("NaN"), D("5")) == D("5")


def test_context_minmax():
    ctx = DecimalContext(traps=NT)
    assert ctx.minimum(D("3"), D("5")) == D("3")
    assert ctx.maximum_number(D("3"), D("NaN")) == D("3")


# --- next up / down -------------------------------------------------------

def test_next_up_down():
    assert D("1").next_up() > D("1")
    assert D("1").next_down() < D("1")
    assert D("1").next_up().next_down() == D("1")


# --- round to integral ----------------------------------------------------

def test_round_to_integral_bare_ties_to_even():
    assert D("2.5").round_to_integral() == D("2")
    assert D("3.5").round_to_integral() == D("4")


def test_round_to_integral_rounding_receiver():
    assert Rounding.TOWARD_POSITIVE.round_to_integral(D("2.1")) == D("3")
    assert Rounding.TOWARD_ZERO.round_to_integral(D("2.9")) == D("2")


def test_round_to_integral_context():
    ctx = DecimalContext(rounding=Rounding.TOWARD_NEGATIVE, traps=NT)
    assert ctx.round_to_integral(D("2.9")) == D("2")


# --- quantize -------------------------------------------------------------

def test_quantize_bare():
    assert D("1.23456").quantize(D("1.00")) == D("1.23")
    assert str(D("1.23456").quantize(D("1.00"))) == "1.23"


def test_quantize_context_invalid_traps():
    # quantizing to a finer quantum than 34 digits can hold -> invalid
    ctx = DecimalContext()  # traps InvalidOperation
    with pytest.raises(m.InvalidOperation):
        ctx.quantize(D("1234"), D("1E-34"))  # would need 38 coefficient digits


# --- scaleb / logb / strip ------------------------------------------------

def test_scaleb():
    assert D("1").scaleb(3) == D("1000")
    assert str(D("1").scaleb(3)) == "1E+3"


def test_logb():
    assert D("1000").logb() == D("3")
    assert D("0.001").logb() == D("-3")


def test_strip_trailing_zeros():
    assert str(D("1.2300").strip_trailing_zeros()) == "1.23"
    assert D("1.2300").strip_trailing_zeros() == D("1.23")


# --- quantum --------------------------------------------------------------

def test_same_quantum():
    assert D("1.00").same_quantum(D("9.99"))
    assert not D("1.0").same_quantum(D("1.00"))


def test_quantum_exponent():
    assert D("1.23").quantum_exponent() == -2
    assert D("100").quantum_exponent() == 0
    with pytest.raises(ValueError):
        D("NaN").quantum_exponent()


# --- integer conversion (Section 4.8) -------------------------------------

def test_int_truncates_toward_zero():
    assert int(D("2.9")) == 2
    assert int(D("-2.9")) == -2
    assert int(D("5")) == 5


def test_int_nan_inf_raise():
    with pytest.raises(ValueError):
        int(D("NaN"))
    with pytest.raises(OverflowError):
        int(D("Infinity"))
    with pytest.raises(OverflowError):
        int(D("1E40"))  # out of int64 range


def test_convert_to_integer_rounding_and_context():
    assert Rounding.TIES_TO_EVEN.convert_to_integer(D("2.5")) == 2
    assert Rounding.TOWARD_POSITIVE.convert_to_integer(D("2.1")) == 3
    ctx = DecimalContext(rounding=Rounding.TIES_TO_EVEN, traps=NT)
    assert ctx.convert_to_integer(D("2.9")) == 3


def test_convert_to_integer_signaling_inexact():
    ctx = DecimalContext(traps=NT)
    assert ctx.convert_to_integer_signaling_inexact(D("2.9")) == 3
    assert DecimalFlags.INEXACT in ctx.raised_flags
    ctx.clear_flags()
    assert ctx.convert_to_integer_signaling_inexact(D("3")) == 3
    assert DecimalFlags.INEXACT not in ctx.raised_flags  # exact -> no inexact


# --- formatting -----------------------------------------------------------

def test_to_string_styles():
    v = D("1.23E+5")
    assert v.to_string(DecimalStyle.AUTOMATIC) == "1.23E+5"
    assert v.to_string(DecimalStyle.ENGINEERING) == "123E+3"
    assert v.to_string(DecimalStyle.COEFFICIENT_EXPONENT) == "123E+3"
    assert v.to_string(DecimalStyle.INTEL_LIBBID) == "+123E+3"
    assert D("1500").to_string(DecimalStyle.INTEL_LIBBID) == "+1500E+0"
    assert D("-0.050").to_string(DecimalStyle.INTEL_LIBBID) == "-50E-3"
    assert D("0.0").to_string(DecimalStyle.INTEL_LIBBID) == "+0E-1"
    assert D("-Infinity").to_string(DecimalStyle.INTEL_LIBBID) == "-Inf"
    assert D("NaN12").to_string(DecimalStyle.INTEL_LIBBID) == "+NaN"  # no payload
    assert D("-sNaN").to_string(DecimalStyle.INTEL_LIBBID) == "-SNaN"
    assert v.to_string() == "1.23E+5"  # default = automatic


def test_format_protocol():
    assert format(D("1.5"), "") == "1.5"
    assert format(D("1.5"), ">8") == "     1.5"
    assert f"{D('1.5')}" == "1.5"
