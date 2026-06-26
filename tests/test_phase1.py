"""Phase 1: value type + core arithmetic, comparisons, sign, construction."""

import pytest

from decimal128 import Decimal128 as D


# --- construction ---------------------------------------------------------

def test_str_roundtrip_preserves_cohort():
    assert str(D("1.0")) == "1.0"
    assert str(D("1.00")) == "1.00"
    assert str(D("1.75")) == "1.75"


def test_int_construction():
    assert str(D(5)) == "5"
    assert str(D(-42)) == "-42"
    assert str(D(0)) == "0"
    assert D(5) == D("5")


def test_bool_construction():
    assert D(True) == D(1)
    assert D(False) == D(0)


def test_big_int_construction_exact_up_to_34_digits():
    n = 12345678901234567890123456789012  # 32 digits
    assert str(D(n)) == str(n)


def test_invalid_string_raises_value_error():
    with pytest.raises(ValueError):
        D("not a number")


def test_wrong_type_raises_type_error():
    with pytest.raises(TypeError):
        D(1.5)  # float not accepted (would be lossy); str/int only


def test_repr():
    assert repr(D("1.75")) == "Decimal128('1.75')"


# --- arithmetic (ties-to-even, no flags) ----------------------------------

def test_add():
    assert D("1.5") + D("0.25") == D("1.75")


def test_subtract():
    assert D("1.75") - D("0.25") == D("1.5")


def test_multiply():
    assert D("1.5") * D("2") == D("3.0")


def test_divide_exact():
    assert D("1") / D("4") == D("0.25")


def test_divide_rounds_ties_to_even():
    # 1/3 to 34 significant digits, correctly rounded.
    assert str(D("1") / D("3")) == "0." + "3" * 34


def test_mixed_type_operand_is_type_error():
    with pytest.raises(TypeError):
        D("1") + 1
    with pytest.raises(TypeError):
        1 + D("1")


# --- comparison: IEEE semantics (Section 4.2) -----------------------------

def test_equality_is_numeric_not_bitwise():
    assert D("1.0") == D("1.00")        # equal numerically across cohorts
    assert not (D("1.0") != D("1.00"))


def test_signed_zeros_compare_equal():
    assert D("0") == D("-0")
    assert not (D("0") < D("-0"))


def test_ordering():
    assert D("1") < D("2")
    assert D("2") > D("1")
    assert D("1") <= D("1")
    assert D("1") >= D("1")
    assert sorted([D("3"), D("1"), D("2")]) == [D("1"), D("2"), D("3")]


def test_nan_compares_unequal_and_unordered():
    nan = D("NaN")
    assert nan != nan
    assert not (nan == nan)
    assert not (nan < D("1"))
    assert not (nan > D("1"))
    assert not (nan <= D("1"))
    assert not (nan >= D("1"))


def test_compare_to_non_decimal_is_not_equal_not_error():
    assert (D("1") == 1) is False     # falls back, never raises
    assert (D("1") != "x") is True


# --- sign: bit-level (Section 4.4) ----------------------------------------

def test_negate_is_bit_level():
    assert str(-D("0")) == "-0"        # bit-level: -(+0) -> -0
    assert -D("1.5") == D("-1.5")


def test_pos_returns_self():
    x = D("1.5")
    assert (+x) is x


def test_abs_clears_sign_bit():
    assert str(abs(D("-0"))) == "0"    # bit-level abs of -0 -> +0
    assert abs(D("-1.5")) == D("1.5")
    assert abs(D("1.5")) == D("1.5")


# --- hashing deferred -> unhashable (Section 4.2) -------------------------

def test_unhashable():
    with pytest.raises(TypeError):
        hash(D("1"))
    with pytest.raises(TypeError):
        {D("1")}
