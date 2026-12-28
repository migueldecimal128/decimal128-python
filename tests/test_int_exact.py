# SPDX-FileCopyrightText: 2026 MiguelDecimal128
# SPDX-License-Identifier: MIT

"""Exact int64 / uint64 conversions (WrapperLayer.md 4.8(b)).

to_int64() / to_uint64() require an exact integer in range: a fractional value
or NaN raises ValueError, an out-of-range value raises OverflowError. No
rounding, no truncation. (int() remains the Pythonic truncating conversion; a
rounded conversion uses Rounding.<dir>.convert_to_integer.)
"""

import pytest

from decimal128 import Decimal128 as D


# --- to_int64 (exact, signed) ---

def test_to_int64_valid():
    assert D("0").to_int64() == 0
    assert D("-0").to_int64() == 0
    assert D("1").to_int64() == 1
    assert D("-1").to_int64() == -1
    assert D("255").to_int64() == 255
    assert D("1E3").to_int64() == 1000
    assert D("9223372036854775807").to_int64() == 9223372036854775807     # int64 max
    assert D("-9223372036854775808").to_int64() == -9223372036854775808   # int64 min


def test_to_int64_fraction_raises_valueerror():
    for s in ["3.7", "-3.7", "0.5", "-0.3"]:
        with pytest.raises(ValueError):
            D(s).to_int64()


def test_to_int64_out_of_range_raises_overflowerror():
    for s in ["9223372036854775808", "-9223372036854775809", "18446744073709551615", "1E100"]:
        with pytest.raises(OverflowError):
            D(s).to_int64()


# --- to_uint64 (exact, unsigned) ---

def test_to_uint64_valid():
    assert D("0").to_uint64() == 0
    assert D("-0").to_uint64() == 0                                       # -0 -> 0
    assert D("1").to_uint64() == 1
    assert D("255").to_uint64() == 255
    assert D("9223372036854775808").to_uint64() == 9223372036854775808    # > int64 max
    assert D("10000000000000000000").to_uint64() == 10000000000000000000  # 1e19
    assert D("18446744073709551615").to_uint64() == 18446744073709551615  # uint64 max


def test_to_uint64_fraction_raises_valueerror():
    for s in ["3.7", "-0.3", "18446744073709551615.9"]:
        with pytest.raises(ValueError):
            D(s).to_uint64()


def test_to_uint64_out_of_range_raises_overflowerror():
    for s in ["-1", "18446744073709551616", "1E20", "1E100"]:
        with pytest.raises(OverflowError):
            D(s).to_uint64()


# --- NaN / infinity (both) ---

def test_nan_raises_valueerror():
    with pytest.raises(ValueError):
        D("NaN").to_int64()
    with pytest.raises(ValueError):
        D("NaN").to_uint64()


def test_infinity_raises_overflowerror():
    for s in ["Infinity", "-Infinity"]:
        with pytest.raises(OverflowError):
            D(s).to_int64()
        with pytest.raises(OverflowError):
            D(s).to_uint64()
