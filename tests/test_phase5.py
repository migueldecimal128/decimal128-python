"""Phase 5: BID / DPD interchange (Section 4.7) -- lossless 128-bit patterns."""

import pytest

from decimal128 import Decimal128 as D

# A spread of cohorts, signs, zeros, and non-finites with/without payload.
SAMPLES = [
    "1", "1.0", "1.00", "0", "-0", "1.75", "123.456", "-9.99E+100",
    "9.999999999999999999999999999999999E+6144",  # near max
    "NaN", "sNaN", "Infinity", "-Infinity", "NaN123", "-sNaN999",
]


def test_known_canonical_patterns():
    # The textbook decimal128 encodings of the value 1.
    assert D("1").to_bid128() == 0x30400000000000000000000000000001
    assert D("1").to_dpd128() == 0x22080000000000000000000000000001


@pytest.mark.parametrize("s", SAMPLES)
def test_bid_round_trip_is_lossless(s):
    x = D(s)
    pattern = x.to_bid128()
    back = D.from_bid128(pattern)
    assert str(back) == str(x)                  # cohort/payload preserved
    assert back.to_bid128() == pattern      # re-encode is stable


@pytest.mark.parametrize("s", SAMPLES)
def test_dpd_round_trip_is_lossless(s):
    x = D(s)
    pattern = x.to_dpd128()
    back = D.from_dpd128(pattern)
    assert str(back) == str(x)
    assert back.to_dpd128() == pattern


@pytest.mark.parametrize("s", SAMPLES)
def test_patterns_are_128_bit(s):
    x = D(s)
    assert 0 <= x.to_bid128() < (1 << 128)
    assert 0 <= x.to_dpd128() < (1 << 128)


def test_bid_and_dpd_differ_for_finite():
    x = D("123.456")
    assert x.to_bid128() != x.to_dpd128()


def test_non_finite_bid_equals_dpd():
    # Infinity / quiet-NaN / signaling-NaN with zero payload encode identically.
    for s in ("Infinity", "-Infinity", "NaN", "sNaN"):
        x = D(s)
        assert x.to_bid128() == x.to_dpd128()


def test_cohorts_have_distinct_patterns():
    assert D("1.0").to_bid128() != D("1.00").to_bid128()
    assert D("1.0").to_dpd128() != D("1.00").to_dpd128()


def test_cross_encoding_reconstructs_same_value():
    x = D("123.456")
    assert str(D.from_bid128(x.to_bid128())) == "123.456"
    assert str(D.from_dpd128(x.to_dpd128())) == "123.456"


def test_signed_zero_sign_bit():
    assert D("-0").to_bid128() == D("0").to_bid128() | (1 << 127)
    assert D("-0").to_dpd128() == D("0").to_dpd128() | (1 << 127)


def test_from_bid_validation():
    with pytest.raises(ValueError):
        D.from_bid128(-1)
    with pytest.raises(ValueError):
        D.from_bid128(1 << 128)
    with pytest.raises(TypeError):
        D.from_bid128("x")
    with pytest.raises(TypeError):
        D.from_bid128(1.5)
    with pytest.raises(TypeError):
        D.from_bid128(True)  # bool rejected (it's an int subclass)


def test_from_dpd_validation():
    with pytest.raises(ValueError):
        D.from_dpd128(1 << 128)
    with pytest.raises(TypeError):
        D.from_dpd128(None)
