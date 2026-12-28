# SPDX-FileCopyrightText: 2026 MiguelDecimal128
# SPDX-License-Identifier: MIT

"""native_corpus.select: native.index minus this port's native.exclude lines
(NativeCorpusExclusionWorkOrder.md D-1..D-4), on inline text; and the real
index in the resources submodule."""

import os

import pytest

from rosetta import native_corpus
from rosetta.native_corpus import NativeCorpusError

INDEX = "# header comment\nadd.txt\npow.txt\n\npown.txt\n"
RESOURCES = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))),
                         "resources", "rosetta")


def select(exclude, runner="wrapper"):
    return native_corpus.select(INDEX, exclude, "python", runner)


def test_no_exclusions_runs_the_index_in_order():
    sel = select("# nothing excluded\n")
    assert sel.run == ["add.txt", "pow.txt", "pown.txt"]
    assert sel.excluded == []


def test_port_wide_exclusion_applies_to_every_runner():
    exclude = "python  pow.txt  still on D38; remove at the D48 switch\n"
    for runner in ("core", "wrapper"):
        sel = select(exclude, runner)
        assert sel.run == ["add.txt", "pown.txt"]
        assert sel.excluded == [("pow.txt", "still on D38; remove at the D48 switch")]


def test_runner_exclusion_applies_to_that_runner_only():
    exclude = "python:wrapper pown.txt not exposed on the wrapper\n"
    assert select(exclude, "wrapper").run == ["add.txt", "pow.txt"]
    assert select(exclude, "core").run == ["add.txt", "pow.txt", "pown.txt"]


def test_other_ports_lines_are_ignored():
    exclude = ("kotlin pow.txt a Kotlin reason\n"
               "pythonic pow.txt a prefix of our name is another port\n"
               "c gone.txt another port's stale line is not ours to report\n")
    assert select(exclude).run == ["add.txt", "pow.txt", "pown.txt"]


def test_stale_exclusion_fails():
    with pytest.raises(NativeCorpusError, match="native.exclude:2: gone.txt is not in native.index"):
        select("# comment\npython gone.txt removed long ago\n")


def test_exclusion_without_reason_fails():
    with pytest.raises(NativeCorpusError, match="native.exclude:1: exclusion has no reason"):
        select("python:wrapper pow.txt\n")


def test_real_index_loads_and_every_file_exists():
    if not os.path.isdir(RESOURCES):
        pytest.skip("corpora missing; run `git submodule update --init --recursive`")
    sel = native_corpus.selection(RESOURCES, "wrapper")
    assert "transcendental_pown.txt" in sel.run
