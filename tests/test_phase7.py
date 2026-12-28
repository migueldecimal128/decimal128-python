# SPDX-FileCopyrightText: 2026 MiguelDecimal128
# SPDX-License-Identifier: MIT

"""Phase 7: the Finance facade (compositions over the core, ties-to-even)."""

import pytest

from decimal128 import Decimal128 as D, Finance, AmortizationRow


def test_simple_interest():
    assert Finance.simple_interest(D("1000"), D("0.05"), D("3")) == D("150")


def test_compound_interest():
    assert Finance.compound_interest(D("1000"), D("0.1"), 2) == D("1210")


def test_effective_annual_rate():
    # (1 + 0.12/12)^12 - 1 -- positive, just under 0.1268...
    r = Finance.effective_annual_rate(D("0.12"), 12)
    assert r > D("0.126") and r < D("0.127")


def test_present_value_and_future_value_round_trip():
    fv = Finance.future_value(D("1000"), D("0.1"), 2)
    assert fv == D("1210")
    assert Finance.present_value(fv, D("0.1"), 2) == D("1000")


def test_cagr():
    assert Finance.cagr(D("1000"), D("1210"), 2) == D("0.1")


def test_mortgage_payment_zero_rate():
    assert Finance.mortgage_payment(D("1200"), D("0"), 12) == D("100")


def test_annuities():
    pv = Finance.present_value_annuity(D("100"), D("0.05"), 3)
    fv = Finance.future_value_annuity(D("100"), D("0.05"), 3)
    assert pv > D("272") and pv < D("273")
    assert fv == D("315.25")


def test_amortization_schedule_closes_to_zero():
    rows = Finance.amortization_schedule(D("1000"), D("0.01"), 3)
    assert len(rows) == 3
    assert isinstance(rows[0], AmortizationRow)
    assert [r.period for r in rows] == [1, 2, 3]
    assert rows[-1].balance == D("0")
    # principal_paid sums to the original principal
    total_principal = rows[0].principal_paid + rows[1].principal_paid + rows[2].principal_paid
    assert total_principal == D("1000")


def test_amortization_empty():
    assert Finance.amortization_schedule(D("1000"), D("0.01"), 0) == []


def test_npv():
    cf = [D("-1000"), D("500"), D("600"), D("700")]
    npv = Finance.npv(D("0.1"), cf)
    assert D("476") < npv < D("477")


def test_irr_round_trips_through_npv():
    cf = [D("-1000"), D("500"), D("600"), D("700")]
    rate = Finance.irr_default(cf)
    assert rate is not None
    assert abs(Finance.npv(rate, cf)) < D("0.000001")  # NPV at IRR is ~0


def test_irr_non_convergence_is_none():
    # all-positive flows have no root -> None
    assert Finance.irr_default([D("100"), D("200")]) is None


def test_irr_explicit_params():
    cf = [D("-500"), D("200"), D("200"), D("200")]
    r = Finance.irr(cf, D("0.1"), D("1e-10"), 200)
    assert r is not None


def test_mirr():
    cf = [D("-1000"), D("500"), D("600"), D("700")]
    m = Finance.mirr(cf, D("0.1"), D("0.12"))
    assert m > D("0.25") and m < D("0.26")


def test_finance_is_uninstantiable():
    with pytest.raises(TypeError):
        Finance()


def test_rejects_non_decimal_operands():
    with pytest.raises(TypeError):
        Finance.simple_interest(1000, D("0.05"), D("3"))
    with pytest.raises(TypeError):
        Finance.npv(D("0.1"), [D("-1000"), 500])


# Caller-contract violations raise a catchable ValueError at the glue edge
# rather than tripping the vendored core's verify() (which would abort the
# process, or silently return garbage when built with VERIFY_ENABLED=0).

def test_irr_requires_two_cash_flows():
    with pytest.raises(ValueError):
        Finance.irr_default([D("-1000")])
    with pytest.raises(ValueError):
        Finance.irr([D("-1000")], D("0.1"), D("1e-10"), 200)


def test_mirr_requires_a_negative_cash_flow():
    with pytest.raises(ValueError):
        Finance.mirr([D("1000"), D("500")], D("0.1"), D("0.12"))


def test_cagr_requires_positive_values():
    with pytest.raises(ValueError):
        Finance.cagr(D("0"), D("1210"), 2)
    with pytest.raises(ValueError):
        Finance.cagr(D("1000"), D("-1"), 2)
