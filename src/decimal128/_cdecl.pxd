# _cdecl.pxd -- C declarations for the decimal128-c public umbrella header.
#
# Mirrors exactly the subset of `decimal128.h` the wrapper binds. Phase 0 needs
# only the value struct, parse, ties-to-even add, format, and bitwise equality.
# Grows as later phases bind more of the `d128_*` surface.

from libc.stdint cimport int64_t


cdef extern from "decimal128.h":

    # The 16-byte value struct (two int64 limbs); embedded inline in Decimal128.
    ctypedef struct D128:
        int64_t ubdLo64
        int64_t ubdHi64

    # Parse an ASCII/NUL-terminated literal: true + *out on success, false on
    # syntactic failure (quiet -- no context/flag sink).
    bint d128_parse(const char *s, D128 *out)

    # IEEE add, bare ties-to-even, no flags (the `_tte` rung -> bare `+`).
    D128 d128_add_tte(D128 x, D128 y)

    # Render into `out` (>= 64 bytes, NUL-terminated); returns the string length.
    int d128_format(D128 x, int formatStyle, char *out)

    # Bit-for-bit identity of two D128s (static inline in the header).
    bint d128_bitwiseEQ(D128 x, D128 y)

    # Format-style selector codes (#defines in D128Print.h).
    int FORMAT_AUTO
