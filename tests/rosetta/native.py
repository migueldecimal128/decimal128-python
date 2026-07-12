"""Native-dialect corpus parser.

A native line is a printed RosettaCase:

    <op-token> <ROUNDING> <operand...> -> <result> [flags]

Comments start with ``//``. The op token (``d128_<op>_ctx``) is normalized to
the short canonical name the dispatch uses. Mirrors the sibling ports' native
harness so the native-only vectors (pow / pown / rootn / compound, plus sqrt /
exp / ln / log10 / fma) reach the public wrapper.
"""

from decimal128 import Rounding

from .case import Case, flag_letters_canonical

_ROUNDING = {
    "TIES_TO_EVEN": Rounding.TIES_TO_EVEN,
    "TIES_TO_AWAY": Rounding.TIES_TO_AWAY,
    "TOWARD_ZERO": Rounding.TOWARD_ZERO,
    "TOWARD_POSITIVE": Rounding.TOWARD_POSITIVE,
    "TOWARD_NEGATIVE": Rounding.TOWARD_NEGATIVE,
}


def _norm_op(tok):
    """d128_<op>_ctx / _tte / _rnd / _ctxnull -> <op> (lower-case)."""
    t = tok
    if t.startswith("d128_"):
        t = t[5:]
    for suf in ("_ctxnull", "_ctx", "_rnd", "_tte"):
        if t.endswith(suf):
            t = t[: -len(suf)]
            break
    return t.lower()


def parse(text):
    cases = []
    for line in text.splitlines():
        s = line.strip()
        if not s or s.startswith("//"):
            continue
        toks = s.split()
        if "->" not in toks or len(toks) < 4:
            continue
        arrow = toks.index("->")
        rounding = _ROUNDING.get(toks[1])
        if rounding is None:
            continue
        result = toks[arrow + 1] if arrow + 1 < len(toks) else ""
        flags = toks[arrow + 2] if arrow + 2 < len(toks) else ""
        cases.append(Case(
            source="native",
            text=line,
            operation=_norm_op(toks[0]),
            operands=toks[2:arrow],
            result=result,
            expected_flags=flag_letters_canonical(flags),
            rounding=rounding,
        ))
    return cases
