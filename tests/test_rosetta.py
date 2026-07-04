"""Phase 6: the public-API Rosetta conformance gate (WrapperLayer.md Section 7).

Runs the three corpora (Cowlishaw dectest, IBM fptest, Intel readtest) through
the PUBLIC decimal128 surface only, targeting parity with the other ports
(46,507 passing vectors, zero mismatches).
"""

import os

import pytest

from rosetta import wrapper

HERE = os.path.dirname(os.path.abspath(__file__))
# The Rosetta corpora live once in the shared decimal128-resources submodule,
# mounted at <repo>/resources (resources/rosetta), rather than duplicated per port.
RESOURCES = os.path.join(os.path.dirname(HERE), "resources", "rosetta")

PARITY = 46_507  # the cross-port public-API pass count


@pytest.fixture(scope="module")
def outcome():
    if not os.path.isdir(RESOURCES):
        pytest.skip("corpora missing; run `git submodule update --init --recursive`")
    return wrapper.run_all_wrapper(RESOURCES)


def test_no_mismatches(outcome):
    assert outcome.failed == 0, (
        "Rosetta mismatches (%d):\n%s" % (outcome.failed, "\n".join(outcome.failures))
    )


def test_parity_pass_count(outcome):
    assert outcome.passed >= PARITY, (
        "too few vectors passed: %d (expected >= %d)" % (outcome.passed, PARITY)
    )
