# SPDX-FileCopyrightText: 2026 MiguelDecimal128
# SPDX-License-Identifier: MIT

"""Phase 0 gate: parse + add + str + == end-to-end through the C core."""

from decimal128 import Decimal128


def test_phase0_gate():
    result = Decimal128("1.5") + Decimal128("0.25")
    assert str(result) == "1.75"
    assert result == Decimal128("1.75")


def test_parse_roundtrip():
    assert str(Decimal128("1.75")) == "1.75"


def test_invalid_literal_raises():
    import pytest

    with pytest.raises(ValueError):
        Decimal128("not a number")
