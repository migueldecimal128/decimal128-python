"""The public-API Rosetta conformance gate (WrapperLayer.md Section 7).

Python is wrapper-only (its core is the vendored C, covered by C's own suite):
the dectest, fptest, Intel and native corpora run through the PUBLIC decimal128
surface. What runs is the shared data in resources/rosetta
(RosettaHarnessAlignmentWorkOrder.md): one test per source, one per native
file, and a native selection check; every file's counts must equal its
expected.tsv row (rosetta/shared.py).
"""

import os

import pytest

from rosetta import dectest, native_corpus, shared, wrapper


def _require_corpora():
    if not os.path.isdir(shared.ROOT):
        pytest.skip("corpora missing; run `git submodule update --init --recursive`")


def _assert_clean(report):
    problems = report.problems()
    assert not problems, "\n".join(problems)


@pytest.mark.parametrize("source", shared.MAPPED_SOURCES)
def test_rosetta_wrapper_source(source):
    _require_corpora()
    if source == "cairo" and os.environ.get("ROSETTA_CAIRO") != "1":
        # The Cairo vectors (8.9M cases) are opt-in (CairoVectorsWorkOrder.md
        # D-3): reported skipped, never passed. CI runs them in their own job.
        pytest.skip("the Cairo vectors run only with ROSETTA_CAIRO=1")
    report = shared.Report(source)
    for name in shared.files(source):
        report.file(name, wrapper.run_file(source, name))
    report.finish()
    _assert_clean(report)


def _native_files():
    try:
        return native_corpus.selection(shared.ROOT, shared.RUNNER).run
    except Exception:  # reported by test_rosetta_wrapper_native_selection
        return []


@pytest.mark.parametrize("name", _native_files())
def test_rosetta_wrapper_native(name):
    _require_corpora()
    report = shared.Report("native")
    report.file(name, wrapper.run_file("native", name))
    _assert_clean(report)


def test_rosetta_wrapper_native_selection():
    """The native files this runner runs are exactly expected.tsv's native rows."""
    _require_corpora()
    sel = native_corpus.selection(shared.ROOT, shared.RUNNER)
    native_corpus.report(shared.RUNNER, sel)
    report = shared.Report("native")
    report.check_rows(set(sel.run))
    problems = [m for m in report.problems() if "no Rosetta cases ran" not in m]
    assert not problems, "\n".join(problems)


# --- what this port checks about the shared run set (R-2) ---------------------
#
# The partition itself (every corpus token in exactly one of include / exclude,
# no stale keys, every skip matching a case, file lists matching the corpus
# directories) is checked once, in resources/rosetta/check_rosetta.py.

def test_shared_data_loads():
    """The shared data loads, and every include value has a CANONICAL entry."""
    _require_corpora()
    assert not shared.errors(), "\n".join(shared.errors())
    for src in shared.MAPPED_SOURCES:
        assert shared.files(src), "files.index lists no %s files" % src
        assert shared.include(src), "%s.map includes nothing" % src


def test_dectest_scope_matches_parser():
    """The dectest parser applies dectest.map's `rounding` and `null-operand`
    scope rules itself; they must be exactly the data's."""
    _require_corpora()
    listed = set((shared.scope("dectest", "rounding") or "").split(","))
    for mode in ("ceiling", "down", "floor", "half_down", "half_even", "half_up", "up", "05up"):
        runs = bool(dectest.parse("rounding: %s\nt1 add 1 1 -> 2\n" % mode))
        assert runs == (mode in listed), "dectest rounding %r: dectest.map and the parser disagree" % mode
    assert shared.scope("dectest", "null-operand") == "#"
    assert not dectest.parse("rounding: half_even\nt1 add # 1 -> NaN\n"), \
        "the parser no longer drops a bare '#' operand"
    assert shared.scope("dectest", "precision") == "34"
