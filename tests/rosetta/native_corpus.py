# SPDX-FileCopyrightText: 2026 MiguelDecimal128
# SPDX-License-Identifier: MIT

"""The native corpus files a Rosetta runner runs.

Every file in ``resources/rosetta/native.index``, minus this port's lines in
``resources/rosetta/native.exclude`` (NativeCorpusExclusionWorkOrder.md). Ports
never list ``native/`` themselves, so excluding or re-enabling a file is a change
in decimal128-resources only.

native.exclude lines: ``<port>[:<runner>] <file> <reason>``, ``#`` comments. A
line without a runner applies to every runner of the port. Errors (D-4): an
exclusion of ours naming a file not in the index, an exclusion with no reason,
an index entry with no file on disk. Mirrors the Swift reference
(Tests/Decimal128Tests/rosetta/NativeCorpus.swift).
"""

import os

PORT = "python"


class NativeCorpusError(Exception):
    pass


class Selection:
    def __init__(self):
        self.run = []        # file names, index order
        self.excluded = []   # (file, reason)


def _content_lines(text):
    """(1-based line number, stripped text) for lines that are not blank or # comments."""
    out = []
    for n, line in enumerate(text.split("\n"), 1):
        t = line.strip()
        if t and not t.startswith("#"):
            out.append((n, t))
    return out


def select(index_text, exclude_text, port, runner):
    """The selection for port/runner from the two files' text (no disk access)."""
    files = [t for _, t in _content_lines(index_text)]
    sel = Selection()
    excluded = []
    for n, text in _content_lines(exclude_text):
        fields = text.split(None, 2)
        line_port, _, line_runner = fields[0].partition(":")
        if (line_port != port) or (line_runner and (line_runner != runner)):
            continue  # another port's or another runner's line
        if len(fields) < 3:
            raise NativeCorpusError("native.exclude:%d: exclusion has no reason" % n)
        if fields[1] not in files:
            raise NativeCorpusError(
                "native.exclude:%d: %s is not in native.index (stale exclusion)" % (n, fields[1]))
        if fields[1] not in excluded:
            excluded.append(fields[1])
            sel.excluded.append((fields[1], fields[2]))
    for f in files:
        if f not in excluded:
            sel.run.append(f)
    return sel


def selection(rosetta_dir, runner):
    """The selection for one of this port's runners, read from the resources
    submodule; also checks that every indexed file exists."""
    with open(os.path.join(rosetta_dir, "native.index"), encoding="utf-8") as f:
        index_text = f.read()
    with open(os.path.join(rosetta_dir, "native.exclude"), encoding="utf-8") as f:
        exclude_text = f.read()
    sel = select(index_text, exclude_text, PORT, runner)
    for name in sel.run:
        if not os.path.isfile(os.path.join(rosetta_dir, "native", name)):
            raise NativeCorpusError("native.index lists %s, which is not in native/" % name)
    if not sel.run:
        raise NativeCorpusError("native.index selects no files for %s:%s" % (PORT, runner))
    return sel


def report(runner, sel):
    """Print the run count and each excluded file with its reason (D-6)."""
    print("=== native %s: %d files, %d excluded ===" % (runner, len(sel.run), len(sel.excluded)))
    for name, reason in sel.excluded:
        print("    excluded %s: %s" % (name, reason))
