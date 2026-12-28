# SPDX-FileCopyrightText: 2026 MiguelDecimal128
# SPDX-License-Identifier: MIT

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


# --- decimal64 (BID64) decode: from_bid64 ---
# decimal64 is a strict subset of decimal128, so from_bid64 is an exact widening
# decode. Decode-only (no bid64 encoder). The C engine's decode is validated by
# the Intel bid64_to_bid128 corpus in ctest; here we exercise the Python binding.

# (bid64 pattern, canonical string) known vectors.
BID64_VECTORS = [
    (0x31C0000000000001, "1"),
    (0xB1C0000000000001, "-1"),
    (0x31C0000000000064, "100"),
    (0x3180000000000064, "1.00"),
    (0x7800000000000000, "Infinity"),
    (0xF800000000000000, "-Infinity"),
    (0x7C00000000000000, "NaN"),
    (0x7E00000000000000, "sNaN"),
    (0x7C00000000003039, "NaN12345"),
]


@pytest.mark.parametrize("bits,text", BID64_VECTORS)
def test_from_bid64_known_vectors(bits, text):
    assert str(D.from_bid64(bits)) == text


# Finite decimal64 patterns paired with the same value spelled as decimal128:
# widening must be bit-identical (cohort/quantum preserved).
@pytest.mark.parametrize("bits,text", [
    (0x31C0000000000001, "1"),
    (0xB1C0000000000001, "-1"),
    (0x31C0000000000064, "100"),
    (0x3180000000000064, "1.00"),
    (0x31C0000000000000, "0"),
])
def test_from_bid64_widens_exactly(bits, text):
    assert D.from_bid64(bits).to_bid128() == D(text).to_bid128()


def test_from_bid64_validation():
    with pytest.raises(ValueError):
        D.from_bid64(-1)
    with pytest.raises(ValueError):
        D.from_bid64(1 << 64)
    with pytest.raises(TypeError):
        D.from_bid64("x")
    with pytest.raises(TypeError):
        D.from_bid64(1.5)
    with pytest.raises(TypeError):
        D.from_bid64(True)  # bool rejected (it's an int subclass)


# --- decimal64 (DPD) decode: from_dpd64 ---
# decimal64 is a strict subset of decimal128, so from_dpd64 is an exact widening
# decode. Decode-only (no dpd64 encoder). The C engine's decode is validated by
# the telco .testr/.testb corpus in ctest; here we exercise the Python binding.

# (dpd64 pattern, canonical string) known vectors.
DPD64_VECTORS = [
    (0x2238000000000001, "1"),
    (0xA238000000000001, "-1"),
    (0x2238000000000400, "1000"),
    (0x2230000000000080, "1.00"),
    (0x7800000000000000, "Infinity"),
    (0xF800000000000000, "-Infinity"),
    (0x7C00000000000000, "NaN"),
    (0x7E00000000000000, "sNaN"),
    (0x7C00000000000005, "NaN5"),
]


@pytest.mark.parametrize("bits,text", DPD64_VECTORS)
def test_from_dpd64_known_vectors(bits, text):
    assert str(D.from_dpd64(bits)) == text


# Finite decimal64 patterns paired with the same value spelled as decimal128:
# widening must be bit-identical (cohort/quantum preserved).
@pytest.mark.parametrize("bits,text", [
    (0x2238000000000001, "1"),
    (0xA238000000000001, "-1"),
    (0x2238000000000400, "1000"),
    (0x2230000000000080, "1.00"),
    (0x2238000000000000, "0"),
])
def test_from_dpd64_widens_exactly(bits, text):
    assert D.from_dpd64(bits).to_dpd128() == D(text).to_dpd128()


def test_from_dpd64_validation():
    with pytest.raises(ValueError):
        D.from_dpd64(-1)
    with pytest.raises(ValueError):
        D.from_dpd64(1 << 64)
    with pytest.raises(TypeError):
        D.from_dpd64("x")
    with pytest.raises(TypeError):
        D.from_dpd64(1.5)
    with pytest.raises(TypeError):
        D.from_dpd64(True)  # bool rejected (it's an int subclass)
