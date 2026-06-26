# cython: language_level=3
#
# _decimal128.pyx -- Phase 0 build spike.
#
# A first-class `Decimal128` extension type that embeds the C core's 16-byte
# `D128` value struct INLINE (no pointer hop) and forwards to the `d128_*`
# umbrella functions directly. Phase 0 binds just the three calls needed to take
# a string in, add two values, and print the result:
#
#     Decimal128("1.5") + Decimal128("0.25")  ==  Decimal128("1.75")   # 1.75
#
# Everything else in WrapperLayer.md Section 2/4/11 arrives in later phases.

from _cdecl cimport (
    D128,
    d128_parse,
    d128_add_tte,
    d128_format,
    d128_bitwiseEQ,
    FORMAT_AUTO,
)


cdef class Decimal128:
    """An IEEE 754 decimal128 value (Phase 0: parse / add / str / ==)."""

    cdef D128 _v

    def __cinit__(self, value=None):
        cdef D128 out
        cdef bytes b
        if value is None:
            # Bare construction (also the path taken by _wrap before _v is set).
            return
        if isinstance(value, str):
            b = value.encode("ascii")
            if not d128_parse(b, &out):
                raise ValueError("invalid Decimal128 literal: %r" % (value,))
            self._v = out
            return
        raise TypeError(
            "Decimal128() argument must be str, not %s" % type(value).__name__
        )

    @staticmethod
    cdef Decimal128 _wrap(D128 v):
        cdef Decimal128 d = Decimal128.__new__(Decimal128)
        d._v = v
        return d

    def __add__(self, other):
        if not isinstance(other, Decimal128):
            return NotImplemented
        return Decimal128._wrap(d128_add_tte(self._v, (<Decimal128>other)._v))

    def __str__(self):
        cdef char buf[64]
        cdef int n = d128_format(self._v, FORMAT_AUTO, buf)
        return buf[:n].decode("ascii")

    def __repr__(self):
        return "Decimal128('%s')" % (self.__str__(),)

    def __eq__(self, other):
        if not isinstance(other, Decimal128):
            return NotImplemented
        return bool(d128_bitwiseEQ(self._v, (<Decimal128>other)._v))
