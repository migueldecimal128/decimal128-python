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


# --- Rosetta.md §9 operator coverage -----------------------------------------
#
# Every distinct operator token each corpus contains must be in exactly one of
# that source's INCLUDE / EXCLUDE maps: neither -> "undecided" (corpus drift),
# both -> "contradictory", a map key the corpus no longer contains -> "stale".
# Python is wrapper-only, so R-7's no-dispatch-arm rule does not apply here; the
# partition does (RosettaCoveragePartitionWorkOrder.md Phase 7).

from rosetta import dectest, fptest, intel  # noqa: E402


def _read(*parts):
    path = os.path.join(RESOURCES, *parts)
    with open(path, encoding="utf-8", errors="replace") as f:
        return f.read()


def _partition_errors(source, corpus, include, exclude):
    errors = []
    if not corpus:
        errors.append("%s: no operators found in the corpus — path or parser broken?" % source)
    both = sorted(set(include) & set(exclude))
    if both:
        errors.append("%s: contradictory decision for: %s" % (source, ", ".join(both)))
    undecided = sorted(t for t in corpus if t not in include and t not in exclude)
    if undecided:
        errors.append("%s: undecided operator(s) — add to INCLUDE or EXCLUDE:\n  %s"
                      % (source, "\n  ".join(undecided)))
    stale = sorted(k for k in set(include) | set(exclude) if k not in corpus)
    if stale:
        errors.append("%s: map key(s) not present in the corpus — prune:\n  %s"
                      % (source, "\n  ".join(stale)))
    no_reason = sorted(k for k, why in exclude.items() if not why.strip())
    if no_reason:
        errors.append("%s: exclusion(s) with no reason: %s" % (source, ", ".join(no_reason)))
    return errors


def _require_corpora():
    if not os.path.isdir(RESOURCES):
        pytest.skip("corpora missing; run `git submodule update --init --recursive`")


def test_intel_operator_coverage():
    _require_corpora()
    corpus = intel.corpus_tokens(_read("intel", intel.CORPUS_FILE))
    errors = _partition_errors("intel", corpus, intel.INCLUDE, intel.EXCLUDE)
    assert not errors, "\n".join(errors)


def test_dectest_operator_coverage():
    _require_corpora()
    corpus = set()
    for name in dectest.CORPUS_FILES:
        corpus |= dectest.corpus_tokens(_read("dectest", name))
    errors = _partition_errors("dectest", corpus, dectest.INCLUDE, dectest.EXCLUDE)
    assert not errors, "\n".join(errors)


def test_fptest_operator_coverage():
    _require_corpora()
    corpus = set()
    for name in fptest.CORPUS_FILES:
        corpus |= fptest.corpus_tokens(_read("fptest", name))
    errors = _partition_errors("fptest", corpus, fptest.INCLUDE, fptest.EXCLUDE)
    assert not errors, "\n".join(errors)
