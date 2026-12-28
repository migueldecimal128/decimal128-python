# SPDX-FileCopyrightText: 2026 MiguelDecimal128
# SPDX-License-Identifier: MIT

"""from_int64_qexp: n * 10^qexp from a signed coefficient and a quantum exponent.

In range it packs exactly; out of range it is scaleb. The reference for both is
scaleb of the parsed integer, compared bit for bit with the same flags, in every
rounding direction.
"""

import pytest

from decimal128 import Decimal128 as D, DecimalContext, DecimalFlags, Rounding

NT = DecimalFlags(0)
INT64_MIN = -(2**63)
INT64_MAX = 2**63 - 1
INT32_MIN = -(2**31)
INT32_MAX = 2**31 - 1


def test_packs_in_range():
    x = D.from_int64_qexp(1234, -2)
    assert str(x) == "12.34"
    assert x.quantum_exponent() == -2

    assert str(D.from_int64_qexp(-1234, -2)) == "-12.34"

    x = D.from_int64_qexp(0, -2)
    assert str(x) == "0.00"
    assert not x.is_negative

    assert str(D.from_int64_qexp(INT64_MIN, 0)) == "-9223372036854775808"

    x = D.from_int64_qexp(INT64_MAX, 6111)
    assert str(x) == "9.223372036854775807E+6129"
    assert x.quantum_exponent() == 6111

    assert str(D.from_int64_qexp(-1, -6176)) == "-1E-6176"


def test_out_of_range():
    ctx = DecimalContext(rounding=Rounding.TIES_TO_EVEN, traps=NT)

    # Clamped: 5e6112 is 50e6111, exact.
    x = ctx.from_int64_qexp(5, 6112)
    assert str(x) == "5.0E+6112"
    assert ctx.raised_flags == NT

    # Overflow.
    x = ctx.from_int64_qexp(1, 6200)
    assert x.is_infinite and not x.is_negative
    assert DecimalFlags.OVERFLOW in ctx.raised_flags
    assert DecimalFlags.INEXACT in ctx.raised_flags

    # Rounded below the subnormal range: 15e-6177 ties to 2e-6176.
    ctx.clear_flags()
    x = ctx.from_int64_qexp(15, -6177)
    assert str(x) == "2E-6176"
    assert DecimalFlags.UNDERFLOW in ctx.raised_flags
    assert DecimalFlags.INEXACT in ctx.raised_flags

    # Extreme exponents.
    x = D.from_int64_qexp(-1, INT64_MAX)
    assert x.is_infinite and x.is_negative
    assert D.from_int64_qexp(1, INT64_MIN).is_zero


def test_argument_errors():
    with pytest.raises(OverflowError):
        D.from_int64_qexp(INT64_MAX + 1, 0)
    with pytest.raises(OverflowError):
        D.from_int64_qexp(INT64_MIN - 1, 0)
    with pytest.raises(TypeError):
        D.from_int64_qexp(True, 0)
    with pytest.raises(TypeError):
        D.from_int64_qexp(1.5, 0)


NS = [
    0, 1, -1, 9, -10, 1234, -1234, 999999999999999999, INT64_MAX, -INT64_MAX, INT64_MIN,
    5000000000000000000, 15, 25, -35,
]
QS = [
    INT64_MIN, INT32_MIN, -100000, -6200, -6195, -6177, -6176, -6175, -2, 0, 2, 6100, 6110,
    6111, 6112, 6125, 6129, 6130, 6145, 6146, 6200, 100000, INT32_MAX, INT64_MAX,
]
DIRS = [
    Rounding.TIES_TO_EVEN, Rounding.TIES_TO_AWAY, Rounding.TOWARD_ZERO,
    Rounding.TOWARD_POSITIVE, Rounding.TOWARD_NEGATIVE, Rounding.AWAY_FROM_ZERO,
    Rounding.ROUND_05_UP,
]


@pytest.mark.parametrize("n", NS)
def test_matches_scaleb(n):
    parsed = D(str(n))
    for q in QS:
        for r in DIRS:
            got = DecimalContext(rounding=r, traps=NT)
            want = DecimalContext(rounding=r, traps=NT)
            x = got.from_int64_qexp(n, q)
            y = want.scaleb(parsed, q)
            assert x.to_bid128() == y.to_bid128() and got.raised_flags == want.raised_flags, (
                f"n={n} qexp={q} {r}: {x} flags {got.raised_flags}, "
                f"scaleb {y} flags {want.raised_flags}"
            )
        x, y = D.from_int64_qexp(n, q), parsed.scaleb(q)
        assert x.to_bid128() == y.to_bid128(), f"n={n} qexp={q}: {x}, scaleb {y}"
