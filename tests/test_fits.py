# SPDX-FileCopyrightText: 2026 MiguelDecimal128
# SPDX-License-Identifier: MIT

"""Range predicates: fits_int64 / fits_uint64 (guard int64/uint64 conversion).

Rounding-independent, conservative closed-interval semantics; -0 fits uint64
(it converts to 0), a negative nonzero does not. NaN/inf never fit.
"""

from decimal128 import Decimal128 as D


def test_fits_int64_in_range():
    assert D("0").fits_int64
    assert D("1").fits_int64
    assert D("-1").fits_int64
    assert D("3.7").fits_int64                      # range only, not integrality
    assert D("-3.7").fits_int64
    assert D("9223372036854775807").fits_int64      # int64 max
    assert D("-9223372036854775808").fits_int64     # int64 min


def test_fits_int64_out_of_range():
    assert not D("9223372036854775808").fits_int64   # max + 1
    assert not D("-9223372036854775809").fits_int64  # min - 1
    assert not D("9223372036854775807.5").fits_int64  # conservative: real value > max
    assert not D("18446744073709551615").fits_int64  # uint64 max (> int64 max)
    assert not D("1E100").fits_int64


def test_fits_int64_non_finite():
    assert not D("NaN").fits_int64
    assert not D("Infinity").fits_int64
    assert not D("-Infinity").fits_int64


def test_fits_uint64_in_range():
    assert D("0").fits_uint64
    assert D("-0").fits_uint64                       # negative zero converts to 0
    assert D("1").fits_uint64
    assert D("3.7").fits_uint64
    assert D("9223372036854775808").fits_uint64      # > int64 max, still fits uint64
    assert D("18446744073709551615").fits_uint64     # uint64 max


def test_fits_uint64_rejects_negative_and_overflow():
    assert not D("-1").fits_uint64
    assert not D("-0.3").fits_uint64                 # negative nonzero (trunc would be 0)
    assert not D("18446744073709551616").fits_uint64  # uint64 max + 1
    assert not D("18446744073709551615.5").fits_uint64  # conservative
    assert not D("NaN").fits_uint64
    assert not D("Infinity").fits_uint64
