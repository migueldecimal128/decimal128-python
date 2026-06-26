# _cdecl.pxd -- C declarations for the decimal128-c public umbrella header.
#
# Mirrors exactly the subset of `decimal128.h` the wrapper binds; grows per phase.
# Phases 0-1: value struct, parse, the four `_tte` ops, quiet IEEE predicates,
# bit-level negate/abs, format.
# Phase 2: the Round/Flags/Context facade, the `_rnd` and `_ctx` arithmetic
# rungs, fma/sqrt/integer-divide/remainder, ctx-parse, and the QNAN constant.

from libc.stdint cimport int64_t


cdef extern from "decimal128.h":

    # The 16-byte value struct (two int64 limbs); embedded inline in Decimal128.
    ctypedef struct D128:
        int64_t ubdLo64
        int64_t ubdHi64

    # Canonical quiet-NaN constant (parse_or_nan failure result).
    const D128 D128_QNAN0

    # --- Rounding / flags / context facade -----------------------------------
    ctypedef int Round
    ctypedef int Exception754

    ctypedef struct Flags:
        int64_t bits

    ctypedef struct Context:
        Round round
        Flags *flags

    Flags flags_make()
    void flags_clearAll(Flags *flags)
    Context context_make(Round rounding, Flags *flags)

    # --- Parsing -------------------------------------------------------------
    # Parse an ASCII/NUL-terminated literal: true + *out on success, false on
    # syntactic failure (quiet -- no context/flag sink).
    bint d128_parse(const char *s, D128 *out)
    # Parse observing flags on ctx (signals invalidOperation on failure).
    bint d128_parse_ctx(const char *s, Context *ctx, D128 *out)

    # --- Arithmetic: bare ties-to-even (the bare operators) ------------------
    D128 d128_add_tte(D128 x, D128 y)
    D128 d128_subtract_tte(D128 x, D128 y)
    D128 d128_multiply_tte(D128 x, D128 y)
    D128 d128_divide_tte(D128 x, D128 y)

    # --- Arithmetic: explicit rounding, no flags (the `_rnd` rung) -----------
    D128 d128_add_rnd(D128 x, D128 y, Round rnd)
    D128 d128_subtract_rnd(D128 x, D128 y, Round rnd)
    D128 d128_multiply_rnd(D128 x, D128 y, Round rnd)
    D128 d128_divide_rnd(D128 x, D128 y, Round rnd)

    # --- Arithmetic: rounds by ctx + raises flags into it (the `_ctx` rung) --
    D128 d128_add_ctx(D128 x, D128 y, Context *ctx)
    D128 d128_subtract_ctx(D128 x, D128 y, Context *ctx)
    D128 d128_multiply_ctx(D128 x, D128 y, Context *ctx)
    D128 d128_divide_ctx(D128 x, D128 y, Context *ctx)
    D128 d128_fma_ctx(D128 x, D128 y, D128 a, Context *ctx)
    D128 d128_sqrt_ctx(D128 x, Context *ctx)
    D128 d128_divideInteger_ctx(D128 x, D128 y, Context *ctx)
    D128 d128_remainderTrunc_ctx(D128 x, D128 y, Context *ctx)
    D128 d128_remainderNear_ctx(D128 x, D128 y, Context *ctx)

    # --- Comparison: quiet IEEE boolean predicates (signal only on sNaN) -----
    bint d128_isEqual(D128 x, D128 y)
    bint d128_isNotEqual(D128 x, D128 y)
    bint d128_isLess(D128 x, D128 y)
    bint d128_isLessEqual(D128 x, D128 y)
    bint d128_isGreater(D128 x, D128 y)
    bint d128_isGreaterEqual(D128 x, D128 y)

    # --- Sign manipulation (bit-level, never signals; static inline) ----------
    D128 d128_negate(D128 x)
    D128 d128_abs(D128 x)

    # --- Formatting ----------------------------------------------------------
    # Render into `out` (>= 64 bytes, NUL-terminated); returns the string length.
    int d128_format(D128 x, int formatStyle, char *out)

    # Format-style selector codes (#defines in D128Print.h).
    int FORMAT_AUTO
