# SPDX-FileCopyrightText: 2026 MiguelDecimal128
# SPDX-License-Identifier: MIT

"""Rosetta: the shared run set (RosettaHarnessAlignmentWorkOrder.md R-1..R-4).

What this harness runs from the dectest, fptest and Intel corpora is data in the
resources submodule (resources/rosetta), read here, not tables in this port:

  files.index      the corpus files
  <source>.map     scope filters + operator include (-> canonical op) / exclude
  <source>.skip    per-line skips, each with a reason tag
  runner.exclude   operators one port's runner does not run
  expected.tsv     exact cases / skipped per port x runner x source x file

The only local table is CANONICAL: canonical op name -> this harness's dispatch
token (the wrapper dispatches on strings). An include value missing from it is
a load error. A load error never raises here: the data is then empty, every
count check fails, and test_shared_data_loads names it.

Python is wrapper-only: its one runner is `wrapper`.

This module also holds the shared report (R-3, R-4): per file and (except
native) once per source,

  ROSETTA python wrapper <source> <file> cases=<n> passed=<n> skipped=<n> failed=<n>
  ROSETTA python wrapper <source> TOTAL cases=<n> passed=<n> skipped=<n> failed=<n>
  ROSETTA-SKIP python wrapper <source> <count> <reason-tag>

and each file's counts checked against its expected.tsv row.
"""

import os
import sys

PORT = "python"
RUNNER = "wrapper"
MAPPED_SOURCES = ("dectest", "fptest", "intel", "cairo")

ROOT = os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))),
                    "resources", "rosetta")

# Canonical op name -> this harness's dispatch token.
CANONICAL = {
    "d128_abs": "abs",
    "d128_add_ctx": "add",
    "d128_apply_ctx": "apply",
    "d128_compareSignaling_ctx": "comparesig",
    "d128_compareTotal": "comparetotal",
    "d128_compareTotalMag": "comparetotmag",
    "d128_compare_ctx": "compare",
    "d128_copy": "copy",
    "d128_copySign": "copysign",
    "d128_divideInteger_ctx": "divideint",
    "d128_divide_ctx": "divide",
    "d128_exp10_ctx": "exp10",
    "d128_exp2_ctx": "exp2",
    "d128_exp_ctx": "exp",
    "d128_expm1_ctx": "expm1",
    "d128_fma_ctx": "fma",
    "d128_fms_ctx": "fms",
    # Cairo `*-`, the fused a*b - c. Test-only: not a core or wrapper entry point;
    # the arm composes it from fma (CairoVectorsWorkOrder.md C-4, D-1).
    "d128_fromInt64": "from_int64",
    "d128_fromUInt64": "from_uint64",
    "d128_hypot_ctx": "hypot",
    "d128_ieeeClass": "ieeeclass",
    "d128_isEqual_ctx": "isequal",
    "d128_isFinite": "isfinite",
    "d128_isGreaterEqualSignaling_ctx": "sig_greater_equal",
    "d128_isGreaterEqual_ctx": "isgreaterequal",
    "d128_isGreaterSignaling_ctx": "sig_greater",
    "d128_isGreaterUnorderedSignaling_ctx": "sig_greater_unordered",
    "d128_isGreaterUnordered_ctx": "isgreaterunordered",
    "d128_isGreater_ctx": "isgreater",
    "d128_isInf": "isinf",
    "d128_isLessEqualSignaling_ctx": "sig_less_equal",
    "d128_isLessEqual_ctx": "islessequal",
    "d128_isLessSignaling_ctx": "sig_less",
    "d128_isLessUnorderedSignaling_ctx": "sig_less_unordered",
    "d128_isLessUnordered_ctx": "islessunordered",
    "d128_isLess_ctx": "isless",
    "d128_isNaN": "isnan",
    "d128_isNormal": "isnormal",
    "d128_isNotEqual_ctx": "isnotequal",
    "d128_isNotGreaterSignaling_ctx": "sig_not_greater",
    "d128_isNotGreater_ctx": "isnotgreater",
    "d128_isNotLessSignaling_ctx": "sig_not_less",
    "d128_isNotLess_ctx": "isnotless",
    "d128_isOrdered_ctx": "isordered",
    "d128_isSignaling": "issignaling",
    "d128_isSigned": "issigned",
    "d128_isSubnormal": "issubnormal",
    "d128_isUnordered_ctx": "isunordered",
    "d128_isZero": "iszero",
    "d128_log10_ctx": "log10",
    "d128_log2_ctx": "log2",
    "d128_logB_ctxnull": "logb",
    "d128_log_ctx": "log",
    "d128_logp1_ctx": "logp1",
    "d128_maximumMagnitudeNumber_ctx": "maxmag",
    "d128_maximumNumber_ctx": "max",
    "d128_minimumMagnitudeNumber_ctx": "minmag",
    "d128_minimumNumber_ctx": "min",
    "d128_multiply_ctx": "multiply",
    "d128_negate": "minus",
    "d128_nextDown_ctxnull": "nextminus",
    "d128_nextUp_ctxnull": "nextplus",
    "d128_parse_ctx": "parse_ctx",
    "d128_pow_ctx": "pow",
    "d128_quantexp": "quantexp",
    "d128_quantize_ctx": "quantize",
    "d128_remainderNear_ctx": "remaindernear",
    "d128_remainderTrunc_ctx": "remainder",
    "d128_roundToIntegralSignalInexact": "tointegralx",
    "d128_roundToIntegral_ctx": "round_integral_mode",
    "d128_round_integral_nearest_away": "round_integral_nearest_away",
    "d128_round_integral_nearest_even": "round_integral_nearest_even",
    "d128_round_integral_negative": "round_integral_negative",
    "d128_round_integral_positive": "round_integral_positive",
    "d128_round_integral_zero": "round_integral_zero",
    "d128_sameQuantum": "samequantum",
    "d128_scaleB_ctxnull": "scaleb",
    "d128_sqrt_ctx": "sqrt",
    "d128_stripTrailingZeros": "reduce",
    "d128_subtract_ctx": "subtract",
    "d128_toEngString": "toeng",
    "d128_toInt64SignalInexact_ctx": "to_int64_xmode",
    "d128_toString": "tosci",
    "d128_to_int64_ceil": "to_int64_ceil",
    "d128_to_int64_floor": "to_int64_floor",
    "d128_to_int64_int": "to_int64_int",
    "d128_to_int64_rnint": "to_int64_rnint",
    "d128_to_int64_rninta": "to_int64_rninta",
    "d128_to_int64_xceil": "to_int64_xceil",
    "d128_to_int64_xfloor": "to_int64_xfloor",
    "d128_to_int64_xint": "to_int64_xint",
    "d128_to_int64_xrnint": "to_int64_xrnint",
    "d128_to_int64_xrninta": "to_int64_xrninta",
    "d128_to_uint64_ceil": "to_uint64_ceil",
    "d128_to_uint64_floor": "to_uint64_floor",
    "d128_to_uint64_int": "to_uint64_int",
    "d128_to_uint64_rnint": "to_uint64_rnint",
    "d128_to_uint64_rninta": "to_uint64_rninta",
    "d128_to_uint64_xceil": "to_uint64_xceil",
    "d128_to_uint64_xfloor": "to_uint64_xfloor",
    "d128_to_uint64_xint": "to_uint64_xint",
    "d128_to_uint64_xrnint": "to_uint64_xrnint",
    "d128_to_uint64_xrninta": "to_uint64_xrninta",
    "d128_totalOrder": "totalorder",
    "d128_totalOrderMag": "totalordermag",
}


class _Data:
    def __init__(self):
        self.files = {}          # source -> [file]
        self.maps = {}           # source -> {"scope": {}, "include": {}, "exclude": {}}
        self.skip_lines = {}     # source -> {exact trimmed line: tag}
        self.skip_attrs = {}     # source -> [(tag, set(ops), attribute)]
        self.exclusions = []     # (port, runner or "", source, token)
        self.expected = {}       # (runner, source, file) -> (cases, skipped), this port's rows
        self.expected_keys = []
        self.errors = []


_DATA = None


def data():
    global _DATA
    if _DATA is None:
        _DATA = _load()
    return _DATA


def errors():
    return data().errors


def files(source):
    return data().files.get(source, [])


def scope(source, rule):
    return data().maps.get(source, {}).get("scope", {}).get(rule)


def include(source):
    return data().maps.get(source, {}).get("include", {})


def op_for(source, token):
    """The dispatch token for an included corpus token of source, or None."""
    canonical = include(source).get(token)
    return CANONICAL.get(canonical) if canonical is not None else None


def excludes(source, token):
    """True iff this port's wrapper runner does not run token of source (native:
    a canonical op name)."""
    for port, runner, src, tok in data().exclusions:
        if port == PORT and src == source and tok == token and runner in ("", RUNNER):
            return True
    return False


def skip_tag(case):
    """The reason tag of the per-line skip that drops case, or None."""
    src = case.source
    if src not in MAPPED_SOURCES:
        return None
    text = case.text.strip()
    attrs = data().skip_attrs.get(src, [])
    if attrs:
        tokens = text.split()
        for tag, ops, attribute in attrs:
            if tokens and tokens[0] in ops and attribute in tokens:
                return tag
    return data().skip_lines.get(src, {}).get(text)


def _data_lines(text):
    for n, line in enumerate(text.split("\n"), 1):
        t = line.strip()
        if t and not t.startswith("#"):
            yield n, line


def _fields(line, count):
    parts = [p.strip() for p in line.split("\t", count - 1)]
    if len(parts) != count or any(not p for p in parts):
        return None
    return parts


def _load():
    d = _Data()

    def read(name, optional=False):
        try:
            with open(os.path.join(ROOT, name), encoding="utf-8") as f:
                return f.read()
        except OSError as e:
            if not optional:
                d.errors.append("%s: %s" % (name, e))
            return None

    text = read("files.index")
    for n, line in _data_lines(text or ""):
        f = _fields(line, 2)
        if f is None:
            d.errors.append("files.index:%d: expected <source>\\t<file>" % n)
            continue
        d.files.setdefault(f[0], []).append(f[1])
    for src in MAPPED_SOURCES:
        m = {"scope": {}, "include": {}, "exclude": {}}
        d.maps[src] = m
        for n, line in _data_lines(read(src + ".map") or ""):
            at = "%s.map:%d" % (src, n)
            f = _fields(line, 3)
            if f is None:
                d.errors.append(at + ": expected 3 tab-separated fields")
                continue
            if f[0] == "include" and f[2] not in CANONICAL:
                d.errors.append("%s: %s includes %s, which has no entry in CANONICAL" % (at, f[1], f[2]))
                continue
            if f[0] not in m:
                d.errors.append("%s: unknown entry kind %r" % (at, f[0]))
                continue
            m[f[0]][f[1]] = f[2]
        lines, attrs = {}, []
        d.skip_lines[src], d.skip_attrs[src] = lines, attrs
        for n, line in _data_lines(read(src + ".skip", optional=True) or ""):  # fptest has none
            at = "%s.skip:%d" % (src, n)
            if line.startswith("="):
                continue  # a reason definition; the tag is what we report
            if line.startswith("line\t"):
                f = _fields(line, 3)
                if f is None:
                    d.errors.append(at + ": expected line\\t<tag>\\t<line>")
                else:
                    lines[f[2]] = f[1]
            elif line.startswith("attr\t"):
                f = _fields(line, 4)
                if f is None:
                    d.errors.append(at + ": expected attr\\t<tag>\\t<ops>\\t<attribute>")
                else:
                    attrs.append((f[1], set(f[2].split(",")), f[3]))
            else:
                d.errors.append(at + ": unknown entry")
    for n, line in _data_lines(read("runner.exclude") or ""):
        f = _fields(line, 4)
        if f is None:
            d.errors.append("runner.exclude:%d: expected 4 tab-separated fields" % n)
            continue
        port, _, runner = f[0].partition(":")
        d.exclusions.append((port, runner, f[1], f[2]))
    text = read("expected.tsv")
    if text is not None:
        for n, line in _data_lines(text):
            f = _fields(line, 6)
            if f is None:
                d.errors.append("expected.tsv:%d: expected 6 tab-separated fields" % n)
                continue
            if f[0] != PORT:
                continue
            try:
                d.expected[(f[1], f[2], f[3])] = (int(f[4]), int(f[5]))
                d.expected_keys.append((f[1], f[2], f[3]))
            except ValueError:
                d.errors.append("expected.tsv:%d: counts are not integers" % n)
        if not d.expected:
            d.errors.append("expected.tsv: no rows for port " + PORT)
    return d


def emit(source, line):
    """Print one report line. With ROSETTA_REPORT_DIR set (CI), the line is
    appended to <dir>/<port>-<runner>-<source>.txt instead of going to stdout:
    opened, written whole and closed, so that runners in parallel never split
    a line. The CI step prints the totals and problems from those files."""
    d = os.environ.get("ROSETTA_REPORT_DIR")
    if d:
        path = "%s/%s-%s-%s.txt" % (d, PORT, RUNNER, source)
        try:
            with open(path, "ab") as f:
                f.write((line + "\n").encode("utf-8"))
            return
        except OSError:
            print("rosetta: cannot append to %s" % path, file=sys.stderr)
    print(line)


class Report:
    """One source's ROSETTA lines and expected.tsv check (R-3, R-4)."""

    def __init__(self, source):
        self.source = source
        self.mismatches = ["shared data: " + e for e in errors()]
        self.reported = set()
        self.reasons = {}
        self.failures = []
        self.cases = self.passed = self.skipped = self.failed = 0

    def _prefix(self):
        return "ROSETTA %s %s %s" % (PORT, RUNNER, self.source)

    def file(self, name, out):
        c = out.passed + out.skipped + out.failed
        emit(self.source, "%s %s cases=%d passed=%d skipped=%d failed=%d"
             % (self._prefix(), name, c, out.passed, out.skipped, out.failed))
        self.cases += c
        self.passed += out.passed
        self.skipped += out.skipped
        self.failed += out.failed
        for tag, n in out.skip_reasons.items():
            self.reasons[tag] = self.reasons.get(tag, 0) + n
        self.failures += ["%s: %s" % (name, f) for f in out.failures]
        self.reported.add(name)
        want = data().expected.get((RUNNER, self.source, name))
        if want is None:
            self.mismatches.append("%s: ran, but expected.tsv has no %s %s %s row" % (name, PORT, RUNNER, self.source))
        elif want != (c, out.skipped):
            self.mismatches.append("%s: cases=%d skipped=%d, expected cases=%d skipped=%d"
                                   % (name, c, out.skipped, want[0], want[1]))

    def finish(self):
        emit(self.source, "%s TOTAL cases=%d passed=%d skipped=%d failed=%d"
             % (self._prefix(), self.cases, self.passed, self.skipped, self.failed))
        for tag in sorted(self.reasons):
            emit(self.source, "ROSETTA-SKIP %s %s %s %d %s" % (PORT, RUNNER, self.source, self.reasons[tag], tag))
        self.check_rows(self.reported)

    def check_rows(self, selected):
        for f in sorted(selected):
            if (RUNNER, self.source, f) not in data().expected:
                self.mismatches.append("%s: selected, but expected.tsv has no %s %s %s row" % (f, PORT, RUNNER, self.source))
        rows = [k[2] for k in data().expected_keys if k[0] == RUNNER and k[1] == self.source]
        for f in rows:
            if f not in selected:
                self.mismatches.append("expected.tsv row never run: %s %s %s" % (RUNNER, self.source, f))
        if not rows:
            self.mismatches.append("expected.tsv has no %s %s %s rows" % (PORT, RUNNER, self.source))

    def problems(self):
        """Mismatch and failure messages; empty when the source is clean."""
        for m in self.mismatches:
            emit(self.source, "ROSETTA-MISMATCH %s %s %s %s" % (PORT, RUNNER, self.source, m))
        out = list(self.mismatches) + self.failures
        if self.cases == 0 and not self.mismatches:
            out.append("%s: no Rosetta cases ran" % self.source)
        return out
