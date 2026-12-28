/* SPDX-FileCopyrightText: 2026 MiguelDecimal128
/* SPDX-License-Identifier: MIT
 *
 * _decimal128.c -- Pure C extension replacement for decimal128 python wrapper.
 */

#define PY_SSIZE_T_CLEAN
#define Py_LIMITED_API 0x03090000
#include <Python.h>
#include <limits.h>
#include "decimal128.h"

/* Exceptions */
static PyObject *DecimalException = NULL;
static PyObject *InvalidOperation = NULL;
static PyObject *DivisionByZero = NULL;
static PyObject *Overflow = NULL;
static PyObject *Underflow = NULL;
static PyObject *Inexact = NULL;

/* Classes / Types */
static PyObject *Decimal128Type = NULL;
static PyObject *DecimalContextType = NULL;
static PyObject *LocalContextType = NULL;

static PyObject *RoundingClass = NULL;
static PyObject *DecimalFlagsClass = NULL;
static PyObject *DecimalComparisonClass = NULL;
static PyObject *DecimalClassClass = NULL;
static PyObject *DecimalStyleClass = NULL;
static PyObject *AmortizationRowClass = NULL;

static PyObject *threading_local_ctx = NULL;
static PyObject *default_context = NULL;

typedef struct Decimal128Object {
    PyObject_HEAD
    union {
        D128 _v;
        struct Decimal128Object *next;
    };
} Decimal128Object;

typedef struct {
    PyObject_HEAD
    int rounding; /* Round */
    int flags;    /* Flags */
    int traps;    /* Flags */
} DecimalContextObject;

typedef struct {
    PyObject_HEAD
    PyObject *old_ctx;
    PyObject *new_ctx;
} LocalContextObject;

/* Freelist for Decimal128Object */
#define FREELIST_MAX 1024
static Decimal128Object *freelist_head = NULL;
static int freelist_size = 0;

static inline Decimal128Object *Decimal128_alloc_from_freelist(void) {
    Decimal128Object *self;
    if (freelist_head != NULL) {
        self = freelist_head;
        freelist_head = self->next;
        freelist_size--;
        Py_INCREF(self);
    } else {
        self = (Decimal128Object *)PyType_GenericAlloc((PyTypeObject *)Decimal128Type, 0);
    }
    return self;
}

static inline void Decimal128_dealloc(Decimal128Object *self) {
    if (freelist_size < FREELIST_MAX) {
        self->next = freelist_head;
        freelist_head = self;
        freelist_size++;
    } else {
        PyTypeObject *tp = Py_TYPE(self);
        PyObject_Free(self);
        Py_DECREF(tp);
    }
}

static inline PyObject *_wrap(D128 v) {
    Decimal128Object *d = Decimal128_alloc_from_freelist();
    if (d) {
        d->_v = v;
    }
    return (PyObject *)d;
}

static inline int _vof(PyObject *obj, D128 *out) {
    if (Py_IS_TYPE(obj, (PyTypeObject *)Decimal128Type)) {
        *out = ((Decimal128Object *)obj)->_v;
        return 1;
    }
    PyObject *tp_name = PyObject_GetAttrString((PyObject *)Py_TYPE(obj), "__name__");
    if (!tp_name) PyErr_Clear();
    PyErr_Format(PyExc_TypeError, "expected Decimal128 operand, got %S", tp_name ? tp_name : Py_None);
    Py_XDECREF(tp_name);
    return 0;
}

static int _raise_traps(int trapped) {
    if (trapped & (1 << 0)) {
        PyErr_SetNone(InvalidOperation);
        return 1;
    }
    if (trapped & (1 << 1)) {
        PyErr_SetNone(DivisionByZero);
        return 1;
    }
    if (trapped & (1 << 2)) {
        PyErr_SetNone(Overflow);
        return 1;
    }
    if (trapped & (1 << 3)) {
        PyErr_SetNone(Underflow);
        return 1;
    }
    if (trapped & (1 << 4)) {
        PyErr_SetNone(Inexact);
        return 1;
    }
    return 0;
}

/* Helper to set and get contexts (renamed to avoid conflict with standard ucontext getcontext/setcontext) */
static PyObject *decimal128_setcontext(PyObject *self, PyObject *ctx);

static PyObject *get_current_context(void) {
    if (!threading_local_ctx) return default_context;
    PyObject *ctx = PyObject_GetAttrString(threading_local_ctx, "context");
    if (!ctx) {
        PyErr_Clear();
        PyObject *new_ctx = PyType_GenericAlloc((PyTypeObject *)DecimalContextType, 0);
        if (new_ctx) {
            ((DecimalContextObject *)new_ctx)->rounding = 0;
            ((DecimalContextObject *)new_ctx)->flags = 0;
            ((DecimalContextObject *)new_ctx)->traps = (1 << 0) | (1 << 1) | (1 << 2);
            if (PyObject_SetAttrString(threading_local_ctx, "context", new_ctx) < 0) {
                PyErr_Clear();
            }
            Py_DECREF(new_ctx);
            ctx = PyObject_GetAttrString(threading_local_ctx, "context");
            if (!ctx) PyErr_Clear();
        }
    }
    if (ctx) {
        Py_DECREF(ctx);   /* return borrowed; the container holds the strong ref */
        return ctx;
    }
    return default_context;  /* last-resort borrowed fallback -- never NULL */
}

static PyObject *decimal128_getcontext(PyObject *self, PyObject *Py_UNUSED(ignored)) {
    PyObject *ctx = get_current_context();
    Py_INCREF(ctx);
    return ctx;
}

static PyObject *decimal128_setcontext(PyObject *self, PyObject *ctx) {
    if (!Py_IS_TYPE(ctx, (PyTypeObject *)DecimalContextType)) {
        PyErr_SetString(PyExc_TypeError, "expected DecimalContext");
        return NULL;
    }
    if (threading_local_ctx) {
        if (PyObject_SetAttrString(threading_local_ctx, "context", ctx) < 0) {
            return NULL;
        }
    }
    Py_RETURN_NONE;
}

/* 128-bit patterns <-> Python int */
static int _u128_from_int(PyObject *value, U128 *out) {
    memset(out, 0, sizeof(U128));
    if (!PyLong_Check(value) || PyBool_Check(value)) {
        PyErr_SetString(PyExc_TypeError, "bit pattern must be an int");
        return 0;
    }
    /* Range check: 0 <= value < 2**128. Every temporary is owned and released;
     * the shift operands must not be passed inline to PyNumber_* (which does not
     * steal them) or they leak, and a NULL from OOM must not reach PyNumber_*. */
    PyObject *zero = PyLong_FromLong(0);
    PyObject *one = PyLong_FromLong(1);
    PyObject *shift128 = PyLong_FromLong(128);
    PyObject *limit = (one && shift128) ? PyNumber_Lshift(one, shift128) : NULL;
    Py_XDECREF(one);
    Py_XDECREF(shift128);
    if (!zero || !limit) {
        Py_XDECREF(zero);
        Py_XDECREF(limit);
        return 0;
    }
    int lt = PyObject_RichCompareBool(value, zero, Py_LT);
    int ge = PyObject_RichCompareBool(value, limit, Py_GE);
    Py_DECREF(zero);
    Py_DECREF(limit);
    if (lt < 0 || ge < 0) return 0;   /* comparison raised */
    if (lt || ge) {
        PyErr_SetString(PyExc_ValueError, "bit pattern must be a 128-bit unsigned integer (0 <= n < 2**128)");
        return 0;
    }

    /* Split into hi/lo 64-bit dwords. */
    PyObject *mask64 = PyLong_FromUnsignedLongLong(0xFFFFFFFFFFFFFFFFULL);
    PyObject *shift64 = PyLong_FromLong(64);
    PyObject *lo_val = mask64 ? PyNumber_And(value, mask64) : NULL;
    PyObject *hi_shifted = shift64 ? PyNumber_Rshift(value, shift64) : NULL;
    PyObject *hi_val = (hi_shifted && mask64) ? PyNumber_And(hi_shifted, mask64) : NULL;
    Py_XDECREF(mask64);
    Py_XDECREF(shift64);
    Py_XDECREF(hi_shifted);
    if (!lo_val || !hi_val) {
        Py_XDECREF(lo_val);
        Py_XDECREF(hi_val);
        return 0;
    }
    unsigned long long lo = PyLong_AsUnsignedLongLong(lo_val);
    unsigned long long hi = PyLong_AsUnsignedLongLong(hi_val);
    Py_DECREF(lo_val);
    Py_DECREF(hi_val);
    if (PyErr_Occurred()) return 0;

    out->dw0 = (int64_t)lo;
    out->dw1 = (int64_t)hi;
    return 1;
}

static PyObject *_u128_to_int(U128 u) {
    uint64_t lo = (uint64_t)u.dw0;
    uint64_t hi = (uint64_t)u.dw1;
    PyObject *hi_val = PyLong_FromUnsignedLongLong(hi);
    PyObject *lo_val = PyLong_FromUnsignedLongLong(lo);
    PyObject *shift64 = PyLong_FromLong(64);
    PyObject *shifted = (hi_val && shift64) ? PyNumber_Lshift(hi_val, shift64) : NULL;
    PyObject *res = (shifted && lo_val) ? PyNumber_Or(shifted, lo_val) : NULL;
    Py_XDECREF(hi_val);
    Py_XDECREF(lo_val);
    Py_XDECREF(shift64);
    Py_XDECREF(shifted);
    return res;   /* NULL with error set on any failure */
}

/* Decimal128 class slots */
static PyObject *Decimal128_new(PyTypeObject *type, PyObject *args, PyObject *kwds) {
    return (PyObject *)Decimal128_alloc_from_freelist();
}

static int Decimal128_init(Decimal128Object *self, PyObject *args, PyObject *kwds) {
    PyObject *value = NULL;
    if (!PyArg_ParseTuple(args, "|O", &value)) {
        return -1;
    }
    if (!value || value == Py_None) {
        memset(&self->_v, 0, sizeof(D128));
        return 0;
    }
    if (PyUnicode_Check(value)) {
        PyObject *ascii = PyUnicode_AsASCIIString(value);
        if (!ascii) return -1;
        const char *s = PyBytes_AsString(ascii);
        int ok = d128_parse(s, &self->_v);
        Py_DECREF(ascii);
        if (!ok) {
            PyErr_Format(PyExc_ValueError, "invalid Decimal128 literal: %R", value);
            return -1;
        }
        return 0;
    } else if (PyBool_Check(value)) {
        self->_v = d128_parseOrNaN(value == Py_True ? "1" : "0");
        return 0;
    } else if (PyLong_Check(value)) {
        PyObject *str_val = PyObject_Str(value);
        if (!str_val) return -1;
        PyObject *ascii = PyUnicode_AsASCIIString(str_val);
        Py_DECREF(str_val);
        if (!ascii) return -1;
        const char *s = PyBytes_AsString(ascii);
        int ok = d128_parse(s, &self->_v);
        Py_DECREF(ascii);
        if (!ok) {
            PyErr_Format(PyExc_ValueError, "invalid Decimal128 literal: %R", value);
            return -1;
        }
        return 0;
    } else {
        PyObject *tp_name = PyObject_GetAttrString((PyObject *)Py_TYPE(value), "__name__");
        if (!tp_name) PyErr_Clear();
        PyErr_Format(PyExc_TypeError, "Decimal128() argument must be str or int, not %S", tp_name ? tp_name : Py_None);
        Py_XDECREF(tp_name);
        return -1;
    }
}

static PyObject *Decimal128_str(Decimal128Object *self) {
    char buf[64];
    int n = d128_format(self->_v, FORMAT_AUTO, buf);
    return PyUnicode_FromStringAndSize(buf, n);
}

static PyObject *Decimal128_repr(Decimal128Object *self) {
    PyObject *s = Decimal128_str(self);
    if (!s) return NULL;
    PyObject *repr = PyUnicode_FromFormat("Decimal128('%U')", s);
    Py_DECREF(s);
    return repr;
}

static PyObject *Decimal128_format(Decimal128Object *self, PyObject *args) {
    PyObject *format_spec;
    if (!PyArg_ParseTuple(args, "O", &format_spec)) {
        return NULL;
    }
    PyObject *s = Decimal128_str(self);
    if (!s) return NULL;
    PyObject *format_func = PyObject_GetAttrString(s, "__format__");
    if (!format_func) {
        Py_DECREF(s);
        return NULL;
    }
    PyObject *res = PyObject_CallFunctionObjArgs(format_func, format_spec, NULL);
    Py_DECREF(format_func);
    Py_DECREF(s);
    return res;
}

/* Arithmetic slots */
static PyObject *Decimal128_add(PyObject *v, PyObject *w) {
    if (!Py_IS_TYPE(v, (PyTypeObject *)Decimal128Type) || !Py_IS_TYPE(w, (PyTypeObject *)Decimal128Type)) {
        Py_RETURN_NOTIMPLEMENTED;
    }
    D128 res_v = d128_add_tte(((Decimal128Object *)v)->_v, ((Decimal128Object *)w)->_v);
    return _wrap(res_v);
}

static PyObject *Decimal128_sub(PyObject *v, PyObject *w) {
    if (!Py_IS_TYPE(v, (PyTypeObject *)Decimal128Type) || !Py_IS_TYPE(w, (PyTypeObject *)Decimal128Type)) {
        Py_RETURN_NOTIMPLEMENTED;
    }
    D128 res_v = d128_subtract_tte(((Decimal128Object *)v)->_v, ((Decimal128Object *)w)->_v);
    return _wrap(res_v);
}

static PyObject *Decimal128_mul(PyObject *v, PyObject *w) {
    if (!Py_IS_TYPE(v, (PyTypeObject *)Decimal128Type) || !Py_IS_TYPE(w, (PyTypeObject *)Decimal128Type)) {
        Py_RETURN_NOTIMPLEMENTED;
    }
    D128 res_v = d128_multiply_tte(((Decimal128Object *)v)->_v, ((Decimal128Object *)w)->_v);
    return _wrap(res_v);
}

static PyObject *Decimal128_div(PyObject *v, PyObject *w) {
    if (!Py_IS_TYPE(v, (PyTypeObject *)Decimal128Type) || !Py_IS_TYPE(w, (PyTypeObject *)Decimal128Type)) {
        Py_RETURN_NOTIMPLEMENTED;
    }
    D128 res_v = d128_divide_tte(((Decimal128Object *)v)->_v, ((Decimal128Object *)w)->_v);
    return _wrap(res_v);
}

/* The `%` operator maps to remainderTrunc (truncated quotient, sign of the dividend),
 * matching C#/Kotlin/Rust. Exact for any quotient size, so unlike stdlib decimal it never
 * raises DivisionImpossible (README, RemainderExactWorkOrder.md RX-2). */
static PyObject *Decimal128_mod(PyObject *v, PyObject *w) {
    if (!Py_IS_TYPE(v, (PyTypeObject *)Decimal128Type) || !Py_IS_TYPE(w, (PyTypeObject *)Decimal128Type)) {
        Py_RETURN_NOTIMPLEMENTED;
    }
    D128 res_v = d128_remainderTrunc(((Decimal128Object *)v)->_v, ((Decimal128Object *)w)->_v);
    return _wrap(res_v);
}

static PyObject *Decimal128_neg(Decimal128Object *self, PyObject *Py_UNUSED(ignored)) {
    return _wrap(d128_negate(self->_v));
}

static PyObject *Decimal128_pos(Decimal128Object *self, PyObject *Py_UNUSED(ignored)) {
    Py_INCREF(self);
    return (PyObject *)self;
}

static PyObject *Decimal128_abs_slot(Decimal128Object *self, PyObject *Py_UNUSED(ignored)) {
    return _wrap(d128_abs(self->_v));
}

static PyObject *Decimal128_richcmp(PyObject *v, PyObject *w, int op) {
    if (!Py_IS_TYPE(v, (PyTypeObject *)Decimal128Type) || !Py_IS_TYPE(w, (PyTypeObject *)Decimal128Type)) {
        Py_RETURN_NOTIMPLEMENTED;
    }
    D128 a = ((Decimal128Object *)v)->_v;
    D128 b = ((Decimal128Object *)w)->_v;
    int res = 0;
    switch (op) {
        case Py_EQ: res = d128_isEqual(a, b); break;
        case Py_NE: res = d128_isNotEqual(a, b); break;
        case Py_LT: res = d128_isLess(a, b); break;
        case Py_LE: res = d128_isLessEqual(a, b); break;
        case Py_GT: res = d128_isGreater(a, b); break;
        case Py_GE: res = d128_isGreaterEqual(a, b); break;
        default: Py_RETURN_NOTIMPLEMENTED;
    }
    return PyBool_FromLong(res);
}

/* Hash consistent with IEEE == (WrapperLayer.md Section 4.2): computed over the
 * canonical hash key, so cohort members (1.0, 1.00, 100E-2) and both zeros hash
 * alike, and every NaN hashes alike. It is d128_hash64, a fixed function of the
 * value (unlike float, whose NaN hash is per-object); == stays IEEE, so a NaN
 * is found in a dict or set only by identity, as a float NaN is. -1 is CPython's
 * error code, so it maps to -2. */
static Py_hash_t Decimal128_hash(PyObject *self) {
    uint64_t h = d128_hash64(((Decimal128Object *)self)->_v);
    if (sizeof(Py_hash_t) < sizeof(uint64_t)) {
        h ^= h >> 32;
    }
    Py_hash_t r = (Py_hash_t)h;
    return (r == -1) ? -2 : r;
}

/* Macros for standard operations */
#define UNARY_OP_TTE(name, c_func) static PyObject *Decimal128_##name(Decimal128Object *self, PyObject *Py_UNUSED(ignored)) {     return _wrap(c_func(self->_v)); }

#define BINARY_OP_TTE(name, c_func) static PyObject *Decimal128_##name(Decimal128Object *self, PyObject *other) {     D128 ov;     if (!_vof(other, &ov)) return NULL;     return _wrap(c_func(self->_v, ov)); }

#define PROP_CHECK(name, c_func) static PyObject *Decimal128_##name(Decimal128Object *self, void *closure) {     return PyBool_FromLong(c_func(self->_v)); }

PROP_CHECK(is_nan, d128_isNAN)
PROP_CHECK(is_signaling_nan, d128_isSNAN)
PROP_CHECK(is_finite, d128_isFinite)
PROP_CHECK(is_infinite, d128_isINF)
PROP_CHECK(is_zero, d128_isZER)
PROP_CHECK(is_normal, d128_isNormal)
PROP_CHECK(is_subnormal, d128_isSubnormal)
PROP_CHECK(is_canonical, d128_isCanonical)
PROP_CHECK(is_negative, d128_isNegative)
PROP_CHECK(fits_int64, d128_fitsInt64)
PROP_CHECK(fits_uint64, d128_fitsUInt64)

static PyObject *Decimal128_decimal_class(Decimal128Object *self, void *closure) {
    int cls = d128_ieeeClass(self->_v);
    return PyObject_CallFunction(DecimalClassClass, "i", cls);
}

static int _signum_to_cmp(int n) {
    if (n < 0) return 0;
    else if (n == 0) return 1;
    else return 2;
}

static PyObject *Decimal128_compare(Decimal128Object *self, PyObject *other) {
    D128 ov;
    if (!_vof(other, &ov)) return NULL;
    int cmp = d128_comparePartial(self->_v, ov);
    return PyObject_CallFunction(DecimalComparisonClass, "i", cmp);
}

static PyObject *Decimal128_total_ordering(Decimal128Object *self, PyObject *other) {
    D128 ov;
    if (!_vof(other, &ov)) return NULL;
    int cmp = _signum_to_cmp(d128_compareTotal(self->_v, ov));
    return PyObject_CallFunction(DecimalComparisonClass, "i", cmp);
}

static PyObject *Decimal128_total_magnitude_ordering(Decimal128Object *self, PyObject *other) {
    D128 ov;
    if (!_vof(other, &ov)) return NULL;
    int cmp = _signum_to_cmp(d128_compareTotalMag(self->_v, ov));
    return PyObject_CallFunction(DecimalComparisonClass, "i", cmp);
}

static PyObject *Decimal128_is_totally_ordered_below_or_equal_to(Decimal128Object *self, PyObject *other) {
    D128 ov;
    if (!_vof(other, &ov)) return NULL;
    return PyBool_FromLong(d128_isTotallyOrdered(self->_v, ov));
}

static PyObject *Decimal128_is_totally_ordered_by_magnitude_below_or_equal_to(Decimal128Object *self, PyObject *other) {
    D128 ov;
    if (!_vof(other, &ov)) return NULL;
    return PyBool_FromLong(d128_isTotallyOrderedMag(self->_v, ov));
}

static PyObject *Decimal128_copy_sign(Decimal128Object *self, PyObject *other) {
    D128 ov;
    if (!_vof(other, &ov)) return NULL;
    return _wrap(d128_copySign(self->_v, ov));
}

static PyObject *Decimal128_remainder_near(Decimal128Object *self, PyObject *other) {
    D128 ov;
    if (!_vof(other, &ov)) return NULL;
    return _wrap(d128_remainderNear(self->_v, ov));
}

static PyObject *Decimal128_remainder_trunc(Decimal128Object *self, PyObject *other) {
    D128 ov;
    if (!_vof(other, &ov)) return NULL;
    return _wrap(d128_remainderTrunc(self->_v, ov));
}

static PyObject *Decimal128_same_quantum(Decimal128Object *self, PyObject *other) {
    D128 ov;
    if (!_vof(other, &ov)) return NULL;
    return PyBool_FromLong(d128_isSameQuantum(self->_v, ov));
}

static PyObject *Decimal128_quantum_exponent(Decimal128Object *self, PyObject *Py_UNUSED(ignored)) {
    if (!d128_isFinite(self->_v)) {
        PyErr_SetString(PyExc_ValueError, "quantum_exponent is undefined for non-finite values");
        return NULL;
    }
    return PyLong_FromLong(d128_quantumInt_ctxnull(self->_v, NULL));
}

static PyObject *Decimal128_next_up(Decimal128Object *self, PyObject *Py_UNUSED(ignored)) {
    return _wrap(d128_nextUp_ctxnull(self->_v, NULL));
}

static PyObject *Decimal128_next_down(Decimal128Object *self, PyObject *Py_UNUSED(ignored)) {
    return _wrap(d128_nextDown_ctxnull(self->_v, NULL));
}

UNARY_OP_TTE(round_to_integral, d128_roundToIntegral)

static PyObject *Decimal128_quantize(Decimal128Object *self, PyObject *other) {
    D128 ov;
    if (!_vof(other, &ov)) return NULL;
    return _wrap(d128_quantize_tte(self->_v, ov));
}

static PyObject *Decimal128_logb(Decimal128Object *self, PyObject *Py_UNUSED(ignored)) {
    return _wrap(d128_logB_ctxnull(self->_v, NULL));
}

/* Saturating narrow of a 64-bit integer exponent/degree to the core's `int`
 * parameter. PyLong_AsLong already rejects |value| > LONG_MAX; the remaining
 * (INT_MAX, LONG_MAX] band would otherwise wrap on the `(int)` cast, silently
 * flipping a large exponent's sign (e.g. 3e9 -> -1.29e9, overflow -> underflow).
 * Clamping to INT_MIN/INT_MAX keeps the sign so the op overflows/underflows
 * correctly -- the core further clamps where needed (scaleB caps the delta to
 * +/-100000). (ADV-02) */
static inline int _sat_int(long n) {
    if (n > INT_MAX) return INT_MAX;
    if (n < INT_MIN) return INT_MIN;
    return (int)n;
}

static PyObject *Decimal128_scaleb(Decimal128Object *self, PyObject *args) {
    PyObject *n_obj;
    if (!PyArg_ParseTuple(args, "O", &n_obj)) return NULL;
    long n = PyLong_AsLong(n_obj);
    if (PyErr_Occurred()) return NULL;
    return _wrap(d128_scaleB_ctxnull(self->_v, _sat_int(n), NULL));
}

/* Parses from_int64_qexp's (n, qexp): n a signed 64-bit coefficient, qexp the
 * quantum exponent, saturated to the core's `int` as scaleb saturates it. */
static int _int64_qexp_args(PyObject *args, int64_t *n, int *qexp) {
    PyObject *n_obj, *q_obj;
    if (!PyArg_ParseTuple(args, "OO", &n_obj, &q_obj)) return 0;
    if (!PyLong_Check(n_obj) || PyBool_Check(n_obj)) {
        PyErr_SetString(PyExc_TypeError, "coefficient must be an int");
        return 0;
    }
    long long v = PyLong_AsLongLong(n_obj);
    if (v == -1 && PyErr_Occurred()) {
        PyErr_Clear();
        PyErr_SetString(PyExc_OverflowError,
            "coefficient must be a signed 64-bit integer (-2**63 <= n < 2**63)");
        return 0;
    }
    long q = PyLong_AsLong(q_obj);
    if (q == -1 && PyErr_Occurred()) return 0;
    *n = (int64_t)v;
    *qexp = _sat_int(q);
    return 1;
}

/* `n * 10^qexp` from a signed coefficient and a quantum exponent (a SQL or
 * Parquet DECIMAL(p, s) value gives qexp = -s). A qexp in -6176..6111 packs
 * exactly, keeping qexp as the quantum; outside it the result is
 * scaleb(n, qexp), rounded ties to even. A zero n gives +0. */
static PyObject *Decimal128_from_int64_qexp(PyObject *cls, PyObject *args) {
    int64_t n;
    int q;
    if (!_int64_qexp_args(args, &n, &q)) return NULL;
    return _wrap(d128_fromInt64QExp_ctxnull(n, q, NULL));
}

static PyObject *Decimal128_strip_trailing_zeros(Decimal128Object *self, PyObject *Py_UNUSED(ignored)) {
    return _wrap(d128_stripTrailingZeros(self->_v, 34));
}

UNARY_OP_TTE(sqrt, d128_sqrt_tte)
UNARY_OP_TTE(square, d128_square_tte)
UNARY_OP_TTE(exp, d128_exp_tte)
UNARY_OP_TTE(exp2, d128_exp2_tte)
UNARY_OP_TTE(exp10, d128_exp10_tte)
UNARY_OP_TTE(log, d128_log_tte)
UNARY_OP_TTE(log2, d128_log2_tte)
UNARY_OP_TTE(log10, d128_log10_tte)
UNARY_OP_TTE(logp1, d128_logp1_tte)
UNARY_OP_TTE(log2p1, d128_log2p1_tte)
UNARY_OP_TTE(log10p1, d128_log10p1_tte)
UNARY_OP_TTE(expm1, d128_expm1_tte)
UNARY_OP_TTE(exp2m1, d128_exp2m1_tte)
UNARY_OP_TTE(exp10m1, d128_exp10m1_tte)
UNARY_OP_TTE(rSqrt, d128_rSqrt_tte)
BINARY_OP_TTE(hypot, d128_hypot_tte)
BINARY_OP_TTE(pow, d128_pow_tte)
BINARY_OP_TTE(powr, d128_powr_tte)
UNARY_OP_TTE(sinh, d128_sinh_tte)
UNARY_OP_TTE(cosh, d128_cosh_tte)
UNARY_OP_TTE(tanh, d128_tanh_tte)
UNARY_OP_TTE(asinh, d128_asinh_tte)
UNARY_OP_TTE(acosh, d128_acosh_tte)
UNARY_OP_TTE(atanh, d128_atanh_tte)
UNARY_OP_TTE(sinPi, d128_sinPi_tte)
UNARY_OP_TTE(cosPi, d128_cosPi_tte)
UNARY_OP_TTE(tanPi, d128_tanPi_tte)
UNARY_OP_TTE(sin, d128_sin_tte)
UNARY_OP_TTE(cos, d128_cos_tte)
UNARY_OP_TTE(tan, d128_tan_tte)
UNARY_OP_TTE(asin, d128_asin_tte)
UNARY_OP_TTE(acos, d128_acos_tte)
UNARY_OP_TTE(atan, d128_atan_tte)
BINARY_OP_TTE(atan2, d128_atan2_tte)
UNARY_OP_TTE(asinPi, d128_asinPi_tte)
UNARY_OP_TTE(acosPi, d128_acosPi_tte)
UNARY_OP_TTE(atanPi, d128_atanPi_tte)
BINARY_OP_TTE(atan2Pi, d128_atan2Pi_tte)

/* Fused multiply-add: self.fma(y, z) = self*y + z, single rounding (ties-to-even),
 * mapping to ctx.fma(self, y, z). */
static PyObject *Decimal128_fma(Decimal128Object *self, PyObject *args) {
    PyObject *y_obj, *z_obj;
    if (!PyArg_ParseTuple(args, "OO", &y_obj, &z_obj)) return NULL;
    D128 yv, zv;
    if (!_vof(y_obj, &yv) || !_vof(z_obj, &zv)) return NULL;
    return _wrap(d128_fma_tte(self->_v, yv, zv));
}

static PyObject *Decimal128_pown(Decimal128Object *self, PyObject *args) {
    PyObject *n_obj;
    if (!PyArg_ParseTuple(args, "O", &n_obj)) return NULL;
    long n = PyLong_AsLong(n_obj);
    if (PyErr_Occurred()) return NULL;
    return _wrap(d128_pown_tte(self->_v, _sat_int(n)));
}

static PyObject *Decimal128_rootn(Decimal128Object *self, PyObject *args) {
    PyObject *n_obj;
    if (!PyArg_ParseTuple(args, "O", &n_obj)) return NULL;
    long n = PyLong_AsLong(n_obj);
    if (PyErr_Occurred()) return NULL;
    return _wrap(d128_rootn_tte(self->_v, _sat_int(n)));
}

static PyObject *Decimal128_compound(Decimal128Object *self, PyObject *args) {
    PyObject *n_obj;
    if (!PyArg_ParseTuple(args, "O", &n_obj)) return NULL;
    long n = PyLong_AsLong(n_obj);
    if (PyErr_Occurred()) return NULL;
    return _wrap(d128_compound_tte(self->_v, _sat_int(n)));
}
static PyObject *Decimal128_pow_slot(Decimal128Object *self, PyObject *other, PyObject *modulo) {
    if (modulo != Py_None) {
        Py_RETURN_NOTIMPLEMENTED;
    }
    if (Py_IS_TYPE(other, (PyTypeObject *)Decimal128Type)) {
        return _wrap(d128_pow_tte(self->_v, ((Decimal128Object *)other)->_v));
    }
    if (PyLong_Check(other)) {
        long n = PyLong_AsLong(other);
        if (PyErr_Occurred()) return NULL;
        return _wrap(d128_pown_tte(self->_v, _sat_int(n)));
    }
    Py_RETURN_NOTIMPLEMENTED;
}

/* Static methods */
static PyObject *Decimal128_parse(PyObject *cls, PyObject *args) {
    PyObject *s_obj;
    if (!PyArg_ParseTuple(args, "O", &s_obj)) return NULL;
    if (!PyUnicode_Check(s_obj)) {
        PyObject *tp_name = PyObject_GetAttrString((PyObject *)Py_TYPE(s_obj), "__name__");
        if (!tp_name) PyErr_Clear();
        PyErr_Format(PyExc_TypeError, "parse() argument must be str, not %S", tp_name ? tp_name : Py_None);
        Py_XDECREF(tp_name);
        return NULL;
    }
    PyObject *ascii = PyUnicode_AsASCIIString(s_obj);
    if (!ascii) return NULL;
    const char *s = PyBytes_AsString(ascii);
    D128 out;
    int ok = d128_parse(s, &out);
    Py_DECREF(ascii);
    if (!ok) {
        Py_RETURN_NONE;
    }
    return _wrap(out);
}

static PyObject *Decimal128_parse_or_nan(PyObject *cls, PyObject *args) {
    PyObject *s_obj;
    if (!PyArg_ParseTuple(args, "O", &s_obj)) return NULL;
    if (!PyUnicode_Check(s_obj)) {
        PyObject *tp_name = PyObject_GetAttrString((PyObject *)Py_TYPE(s_obj), "__name__");
        if (!tp_name) PyErr_Clear();
        PyErr_Format(PyExc_TypeError, "parse_or_nan() argument must be str, not %S", tp_name ? tp_name : Py_None);
        Py_XDECREF(tp_name);
        return NULL;
    }
    PyObject *ascii = PyUnicode_AsASCIIString(s_obj);
    if (!ascii) return NULL;
    const char *s = PyBytes_AsString(ascii);
    D128 out = d128_parseOrNaN(s);
    Py_DECREF(ascii);
    return _wrap(out);
}

#define STATIC_MINMAX(name, c_func) static PyObject *Decimal128_##name(PyObject *cls, PyObject *args) {     PyObject *a_obj, *b_obj;     if (!PyArg_ParseTuple(args, "OO", &a_obj, &b_obj)) return NULL;     D128 av, bv;     if (!_vof(a_obj, &av) || !_vof(b_obj, &bv)) return NULL;     return _wrap(c_func(av, bv)); }

STATIC_MINMAX(minimum, d128_minimum)
STATIC_MINMAX(maximum, d128_maximum)
STATIC_MINMAX(minimum_number, d128_minimumNumber)
STATIC_MINMAX(maximum_number, d128_maximumNumber)
STATIC_MINMAX(minimum_magnitude, d128_minimumMagnitude)
STATIC_MINMAX(maximum_magnitude, d128_maximumMagnitude)
STATIC_MINMAX(minimum_magnitude_number, d128_minimumMagnitudeNumber)
STATIC_MINMAX(maximum_magnitude_number, d128_maximumMagnitudeNumber)

/* Class methods */
static PyObject *Decimal128_from_bid128(PyObject *cls, PyObject *pattern) {
    U128 u;
    if (!_u128_from_int(pattern, &u)) return NULL;
    return _wrap(d128_from_bid128(u));
}

static PyObject *Decimal128_from_dpd128(PyObject *cls, PyObject *pattern) {
    U128 u;
    if (!_u128_from_int(pattern, &u)) return NULL;
    return _wrap(d128_from_dpd128(u));
}

/* Decode a 64-bit IEEE 754 decimal64 BID pattern. decimal64 is a strict subset
 * of decimal128, so this widening decode is exact (never rounds or signals). The
 * argument is the raw 64-bit pattern as a non-negative int (0 <= n < 2**64). */
static PyObject *Decimal128_from_bid64(PyObject *cls, PyObject *pattern) {
    if (!PyLong_Check(pattern) || PyBool_Check(pattern)) {
        PyErr_SetString(PyExc_TypeError, "bit pattern must be an int");
        return NULL;
    }
    unsigned long long bits = PyLong_AsUnsignedLongLong(pattern);
    if (bits == (unsigned long long)-1 && PyErr_Occurred()) {
        PyErr_Clear();
        PyErr_SetString(PyExc_ValueError,
            "bit pattern must be a 64-bit unsigned integer (0 <= n < 2**64)");
        return NULL;
    }
    return _wrap(d128_from_bid64((int64_t)bits));
}

/* Decode a 64-bit IEEE 754 decimal64 DPD pattern. decimal64 is a strict subset
 * of decimal128, so this widening decode is exact (never rounds or signals). The
 * argument is the raw 64-bit pattern as a non-negative int (0 <= n < 2**64). */
static PyObject *Decimal128_from_dpd64(PyObject *cls, PyObject *pattern) {
    if (!PyLong_Check(pattern) || PyBool_Check(pattern)) {
        PyErr_SetString(PyExc_TypeError, "bit pattern must be an int");
        return NULL;
    }
    unsigned long long bits = PyLong_AsUnsignedLongLong(pattern);
    if (bits == (unsigned long long)-1 && PyErr_Occurred()) {
        PyErr_Clear();
        PyErr_SetString(PyExc_ValueError,
            "bit pattern must be a 64-bit unsigned integer (0 <= n < 2**64)");
        return NULL;
    }
    return _wrap(d128_from_dpd64((int64_t)bits));
}

static PyObject *Decimal128_to_bid128(Decimal128Object *self, PyObject *Py_UNUSED(ignored)) {
    return _u128_to_int(d128_to_bid128(self->_v));
}

static PyObject *Decimal128_to_dpd128(Decimal128Object *self, PyObject *Py_UNUSED(ignored)) {
    return _u128_to_int(d128_to_dpd128(self->_v));
}

static PyObject *Decimal128_to_string(Decimal128Object *self, PyObject *args) {
    PyObject *style_obj = NULL;
    if (!PyArg_ParseTuple(args, "|O", &style_obj)) return NULL;
    int style = 0;
    if (style_obj) {
        PyObject *val = PyObject_GetAttrString(style_obj, "value");
        if (val) {
            style = (int)PyLong_AsLong(val);
            Py_DECREF(val);
        } else {
            PyErr_Clear();
            style = (int)PyLong_AsLong(style_obj);
        }
        if (PyErr_Occurred()) return NULL;
    }
    char buf[64];
    int n = d128_format(self->_v, style, buf);
    return PyUnicode_FromStringAndSize(buf, n);
}

static PyObject *Decimal128_int(Decimal128Object *self) {
    Flags f = flags_make();
    Context c = context_make(2, &f); /* ROUND_TOWARD_ZERO */
    int64_t r = d128_toInt64TowardZero_ctxnull(self->_v, &c);
    if (f.bits & 1) { /* invalidOperation */
        if (d128_isNAN(self->_v)) {
            PyErr_SetString(PyExc_ValueError, "cannot convert Decimal128 NaN to integer");
        } else {
            PyErr_SetString(PyExc_OverflowError, "Decimal128 out of int64 range for int()");
        }
        return NULL;
    }
    return PyLong_FromLongLong(r);
}

/* Value-level EXACT integer conversions (WrapperLayer.md 4.8(b)): the value must
   already be an exact integer in range, else it is a hard failure -- a fractional
   value or NaN raises ValueError, an out-of-range value raises OverflowError. No
   rounding, no truncation. (int() remains the Pythonic truncating conversion; a
   rounded conversion uses Rounding.<dir>.convert_to_integer.) */
static int _require_exact_integer(D128 x) {
    /* x == trunc(x) is false for any fractional part and for NaN; Infinity
       passes here but is caught by the range check in the caller. */
    if (!d128_isEqual(x, d128_roundToIntegralTowardZero(x))) {
        if (d128_isNAN(x)) {
            PyErr_SetString(PyExc_ValueError, "cannot convert Decimal128 NaN to integer");
        } else {
            PyErr_SetString(PyExc_ValueError, "Decimal128 has a fractional part; not an exact integer");
        }
        return -1;
    }
    return 0;
}

static PyObject *Decimal128_to_int64(Decimal128Object *self, PyObject *Py_UNUSED(ignored)) {
    if (_require_exact_integer(self->_v) < 0) return NULL;
    Flags f = flags_make();
    Context c = context_make(2, &f); /* toward zero; value is already integral */
    int64_t r = d128_toInt64TowardZero_ctxnull(self->_v, &c);
    if (f.bits & 1) { /* invalidOperation: out of int64 range (or Infinity) */
        PyErr_SetString(PyExc_OverflowError, "Decimal128 out of int64 range for to_int64()");
        return NULL;
    }
    return PyLong_FromLongLong(r);
}

static PyObject *Decimal128_to_uint64(Decimal128Object *self, PyObject *Py_UNUSED(ignored)) {
    if (_require_exact_integer(self->_v) < 0) return NULL;
    Flags f = flags_make();
    Context c = context_make(2, &f); /* toward zero; value is already integral */
    uint64_t r = d128_toUInt64TowardZero_ctxnull(self->_v, &c);
    if (f.bits & 1) { /* invalidOperation: out of uint64 range, negative, or Infinity */
        PyErr_SetString(PyExc_OverflowError, "Decimal128 out of uint64 range for to_uint64()");
        return NULL;
    }
    return PyLong_FromUnsignedLongLong(r);
}

/* Directed conversion helpers */
static int64_t _toint_dispatch(int rnd, D128 x) {
    if (rnd == 1) return d128_toInt64TiesToAway_ctxnull(x, NULL);
    else if (rnd == 2) return d128_toInt64TowardZero_ctxnull(x, NULL);
    else if (rnd == 3) return d128_toInt64TowardPositive_ctxnull(x, NULL);
    else if (rnd == 4) return d128_toInt64TowardNegative_ctxnull(x, NULL);
    else if (rnd == 0) return d128_toInt64TiesToEven_ctxnull(x, NULL);
    else return d128_toInt64_rnd_ctxnull(x, (Round)rnd, NULL);
}

static int64_t _toint_dispatch_ctx(int rnd, D128 x, Context *c) {
    if (rnd == 1) return d128_toInt64TiesToAway_ctxnull(x, c);
    else if (rnd == 2) return d128_toInt64TowardZero_ctxnull(x, c);
    else if (rnd == 3) return d128_toInt64TowardPositive_ctxnull(x, c);
    else if (rnd == 4) return d128_toInt64TowardNegative_ctxnull(x, c);
    else if (rnd == 0) return d128_toInt64TiesToEven_ctxnull(x, c);
    else return d128_toInt64_rnd_ctxnull(x, (Round)rnd, c);
}

static int64_t _toint_signal_dispatch(int rnd, D128 x, Context *c) {
    if (rnd == 1) return d128_toInt64TiesToAwaySignalInexact_ctxnull(x, c);
    else if (rnd == 2) return d128_toInt64TowardZeroSignalInexact_ctxnull(x, c);
    else if (rnd == 3) return d128_toInt64TowardPositiveSignalInexact_ctxnull(x, c);
    else if (rnd == 4) return d128_toInt64TowardNegativeSignalInexact_ctxnull(x, c);
    else if (rnd == 0) return d128_toInt64TiesToEvenSignalInexact_ctxnull(x, c);
    else return d128_toInt64SignalInexact_rnd_ctxnull(x, (Round)rnd, c);
}

/* Directed unsigned conversion helpers (mirror of the signed _toint_* family) */
static uint64_t _touint_dispatch(int rnd, D128 x) {
    if (rnd == 1) return d128_toUInt64TiesToAway_ctxnull(x, NULL);
    else if (rnd == 2) return d128_toUInt64TowardZero_ctxnull(x, NULL);
    else if (rnd == 3) return d128_toUInt64TowardPositive_ctxnull(x, NULL);
    else if (rnd == 4) return d128_toUInt64TowardNegative_ctxnull(x, NULL);
    else if (rnd == 0) return d128_toUInt64TiesToEven_ctxnull(x, NULL);
    else return d128_toUInt64_rnd_ctxnull(x, (Round)rnd, NULL);
}

static uint64_t _touint_dispatch_ctx(int rnd, D128 x, Context *c) {
    if (rnd == 1) return d128_toUInt64TiesToAway_ctxnull(x, c);
    else if (rnd == 2) return d128_toUInt64TowardZero_ctxnull(x, c);
    else if (rnd == 3) return d128_toUInt64TowardPositive_ctxnull(x, c);
    else if (rnd == 4) return d128_toUInt64TowardNegative_ctxnull(x, c);
    else if (rnd == 0) return d128_toUInt64TiesToEven_ctxnull(x, c);
    else return d128_toUInt64_rnd_ctxnull(x, (Round)rnd, c);
}

static uint64_t _touint_signal_dispatch(int rnd, D128 x, Context *c) {
    if (rnd == 1) return d128_toUInt64TiesToAwaySignalInexact_ctxnull(x, c);
    else if (rnd == 2) return d128_toUInt64TowardZeroSignalInexact_ctxnull(x, c);
    else if (rnd == 3) return d128_toUInt64TowardPositiveSignalInexact_ctxnull(x, c);
    else if (rnd == 4) return d128_toUInt64TowardNegativeSignalInexact_ctxnull(x, c);
    else if (rnd == 0) return d128_toUInt64TiesToEvenSignalInexact_ctxnull(x, c);
    else return d128_toUInt64SignalInexact_rnd_ctxnull(x, (Round)rnd, c);
}

/* Directed arithmetic helpers called by Rounding enum methods */
static PyObject *_add_rnd(PyObject *self, PyObject *args) {
    PyObject *a_obj, *b_obj;
    int rnd;
    if (!PyArg_ParseTuple(args, "OOi", &a_obj, &b_obj, &rnd)) return NULL;
    D128 av, bv;
    if (!_vof(a_obj, &av) || !_vof(b_obj, &bv)) return NULL;
    return _wrap(d128_add_rnd(av, bv, rnd));
}

static PyObject *_subtract_rnd(PyObject *self, PyObject *args) {
    PyObject *a_obj, *b_obj;
    int rnd;
    if (!PyArg_ParseTuple(args, "OOi", &a_obj, &b_obj, &rnd)) return NULL;
    D128 av, bv;
    if (!_vof(a_obj, &av) || !_vof(b_obj, &bv)) return NULL;
    return _wrap(d128_subtract_rnd(av, bv, rnd));
}

static PyObject *_multiply_rnd(PyObject *self, PyObject *args) {
    PyObject *a_obj, *b_obj;
    int rnd;
    if (!PyArg_ParseTuple(args, "OOi", &a_obj, &b_obj, &rnd)) return NULL;
    D128 av, bv;
    if (!_vof(a_obj, &av) || !_vof(b_obj, &bv)) return NULL;
    return _wrap(d128_multiply_rnd(av, bv, rnd));
}

static PyObject *_divide_rnd(PyObject *self, PyObject *args) {
    PyObject *a_obj, *b_obj;
    int rnd;
    if (!PyArg_ParseTuple(args, "OOi", &a_obj, &b_obj, &rnd)) return NULL;
    D128 av, bv;
    if (!_vof(a_obj, &av) || !_vof(b_obj, &bv)) return NULL;
    return _wrap(d128_divide_rnd(av, bv, rnd));
}

static PyObject *_quantize_rnd(PyObject *self, PyObject *args) {
    PyObject *a_obj, *b_obj;
    int rnd;
    if (!PyArg_ParseTuple(args, "OOi", &a_obj, &b_obj, &rnd)) return NULL;
    D128 av, bv;
    if (!_vof(a_obj, &av) || !_vof(b_obj, &bv)) return NULL;
    return _wrap(d128_quantize_rnd(av, bv, rnd));
}

static PyObject *_rti_rnd(PyObject *self, PyObject *args) {
    PyObject *a_obj;
    int rnd;
    if (!PyArg_ParseTuple(args, "Oi", &a_obj, &rnd)) return NULL;
    D128 av;
    if (!_vof(a_obj, &av)) return NULL;
    return _wrap(d128_roundToIntegral_rnd(av, rnd));
}

static PyObject *_toint_rnd(PyObject *self, PyObject *args) {
    PyObject *a_obj;
    int rnd;
    if (!PyArg_ParseTuple(args, "Oi", &a_obj, &rnd)) return NULL;
    D128 av;
    if (!_vof(a_obj, &av)) return NULL;
    return PyLong_FromLongLong(_toint_dispatch(rnd, av));
}

static PyObject *_touint_rnd(PyObject *self, PyObject *args) {
    PyObject *a_obj;
    int rnd;
    if (!PyArg_ParseTuple(args, "Oi", &a_obj, &rnd)) return NULL;
    D128 av;
    if (!_vof(a_obj, &av)) return NULL;
    return PyLong_FromUnsignedLongLong(_touint_dispatch(rnd, av));
}

/* Directed (flag-free) math family: module-level `_<op>_rnd` functions that take
 * the operand(s) plus a rounding code and forward to the core `d128_<op>_rnd`
 * rung. `__init__.py` binds these onto the Rounding enum (modifier-as-receiver,
 * WrapperLayer.md §11). The core rungs already exist in the vendored engine. */
#define UNARY_RND(name, c_func) \
    static PyObject *_##name##_rnd(PyObject *self, PyObject *args) { \
        PyObject *a_obj; int rnd; \
        if (!PyArg_ParseTuple(args, "Oi", &a_obj, &rnd)) return NULL; \
        D128 av; \
        if (!_vof(a_obj, &av)) return NULL; \
        return _wrap(c_func(av, rnd)); \
    }
#define BINARY_RND(name, c_func) \
    static PyObject *_##name##_rnd(PyObject *self, PyObject *args) { \
        PyObject *a_obj, *b_obj; int rnd; \
        if (!PyArg_ParseTuple(args, "OOi", &a_obj, &b_obj, &rnd)) return NULL; \
        D128 av, bv; \
        if (!_vof(a_obj, &av) || !_vof(b_obj, &bv)) return NULL; \
        return _wrap(c_func(av, bv, rnd)); \
    }
#define INTARG_RND(name, c_func) \
    static PyObject *_##name##_rnd(PyObject *self, PyObject *args) { \
        PyObject *a_obj; long n; int rnd; \
        if (!PyArg_ParseTuple(args, "Oli", &a_obj, &n, &rnd)) return NULL; \
        D128 av; \
        if (!_vof(a_obj, &av)) return NULL; \
        return _wrap(c_func(av, _sat_int(n), rnd)); \
    }

UNARY_RND(sqrt, d128_sqrt_rnd)
UNARY_RND(square, d128_square_rnd)
UNARY_RND(exp, d128_exp_rnd)
UNARY_RND(exp2, d128_exp2_rnd)
UNARY_RND(exp10, d128_exp10_rnd)
UNARY_RND(log, d128_log_rnd)
UNARY_RND(log2, d128_log2_rnd)
UNARY_RND(log10, d128_log10_rnd)
UNARY_RND(logp1, d128_logp1_rnd)
UNARY_RND(log2p1, d128_log2p1_rnd)
UNARY_RND(log10p1, d128_log10p1_rnd)
UNARY_RND(expm1, d128_expm1_rnd)
UNARY_RND(exp2m1, d128_exp2m1_rnd)
UNARY_RND(exp10m1, d128_exp10m1_rnd)
UNARY_RND(rSqrt, d128_rSqrt_rnd)
BINARY_RND(hypot, d128_hypot_rnd)
BINARY_RND(pow, d128_pow_rnd)
BINARY_RND(powr, d128_powr_rnd)
UNARY_RND(sinh, d128_sinh_rnd)
UNARY_RND(cosh, d128_cosh_rnd)
UNARY_RND(tanh, d128_tanh_rnd)
UNARY_RND(asinh, d128_asinh_rnd)
UNARY_RND(acosh, d128_acosh_rnd)
UNARY_RND(atanh, d128_atanh_rnd)
UNARY_RND(sinPi, d128_sinPi_rnd)
UNARY_RND(cosPi, d128_cosPi_rnd)
UNARY_RND(tanPi, d128_tanPi_rnd)
UNARY_RND(sin, d128_sin_rnd)
UNARY_RND(cos, d128_cos_rnd)
UNARY_RND(tan, d128_tan_rnd)
UNARY_RND(asin, d128_asin_rnd)
UNARY_RND(acos, d128_acos_rnd)
UNARY_RND(atan, d128_atan_rnd)
BINARY_RND(atan2, d128_atan2_rnd)
UNARY_RND(asinPi, d128_asinPi_rnd)
UNARY_RND(acosPi, d128_acosPi_rnd)
UNARY_RND(atanPi, d128_atanPi_rnd)
BINARY_RND(atan2Pi, d128_atan2Pi_rnd)
INTARG_RND(pown, d128_pown_rnd)
INTARG_RND(rootn, d128_rootn_rnd)
INTARG_RND(compound, d128_compound_rnd)

/* fma(a, b, c) = a*b + c, rounded in the given direction. */
static PyObject *_fma_rnd(PyObject *self, PyObject *args) {
    PyObject *a_obj, *b_obj, *c_obj;
    int rnd;
    if (!PyArg_ParseTuple(args, "OOOi", &a_obj, &b_obj, &c_obj, &rnd)) return NULL;
    D128 av, bv, cv;
    if (!_vof(a_obj, &av) || !_vof(b_obj, &bv) || !_vof(c_obj, &cv)) return NULL;
    return _wrap(d128_fma_rnd(av, bv, cv, rnd));
}

/* ---------------------------------------------------------------- Docstrings
 * Each public member's doc is the reference (Swift) wrapper's, with names in
 * Python's spelling; the C8W parity check compares them word for word
 * (PortParityCheckWorkOrder.md). Operators and __init__ are slot wrappers,
 * whose docs CPython fixes; the type docs carry the rest. */

typedef struct { const char *name; long value; const char *doc; } EnumMember;
typedef struct { const char *name; const char *doc; } FieldDoc;

PyDoc_STRVAR(AmortizationRow_type_doc,
    "One row in an amortization schedule.");
PyDoc_STRVAR(Decimal128_type_doc,
    "An IEEE 754-2019 decimal128 floating-point value. `Decimal128` is the public face of the "
    "library: it wraps the internal engine value and adapts it to the language's conventions. The "
    "bare arithmetic operations (`+ - * /`) round ties-to-even with no flag tracking. For an explicit "
    "rounding direction use the `Rounding` methods; to also record IEEE 754 exception flags use the "
    "`DecimalContext` methods.");
PyDoc_STRVAR(DecimalClass_type_doc,
    "The IEEE 754 class of a `Decimal128` value, as `Decimal128.decimal_class` reports it.");
PyDoc_STRVAR(DecimalComparison_type_doc,
    "The outcome of an IEEE 754 comparison of two `Decimal128` values. `UNORDERED` arises only from "
    "the quiet/signaling numeric comparisons when an operand is NaN; the total-order comparisons "
    "never produce it.");
PyDoc_STRVAR(DecimalContext_type_doc,
    "An IEEE 754 arithmetic context: a rounding direction plus an accumulating sink of raised "
    "exception flags. An operation called on a context (a) rounds by the context's `rounding` and (b) "
    "records any IEEE exceptions into `raised_flags`. Flags accumulate across operations until "
    "`clear_flags()`. A `DecimalContext` is a mutable reference type and is not thread-safe: it is "
    "for use within a single task, matching the core's contract. `Decimal128` values themselves are "
    "immutable and safe to share; only the flag-tracking context is not. Use one context per task and "
    "read `raised_flags` (a value snapshot) when done.");
PyDoc_STRVAR(DecimalException_type_doc,
    "Base class of the exceptions a `DecimalContext` raises for a trapped flag (see "
    "`DecimalContext.traps`). A subclass of `ArithmeticError`.");
PyDoc_STRVAR(DecimalFlags_type_doc,
    "The set of IEEE 754-2019 exceptions raised by an operation. A value-type snapshot read from a "
    "`DecimalContext`. The bit positions are identical to the core's `Exception754` ordering, so a "
    "snapshot crosses the wrapper/core boundary as a single integer with no translation "
    "(CrossPlatformArchitecture.md Section 6.4).");
PyDoc_STRVAR(DecimalStyle_type_doc,
    "A textual-rendering style for `Decimal128.to_string`. The wrapper face of the core's `FORMAT_*` "
    "codes (CrossPlatformArchitecture.md Section 6.4, where the concept is named `FormatStyle`); the "
    "raw values mirror the core ordering.");
PyDoc_STRVAR(DivisionByZero_type_doc,
    "Raised when an operation through a `DecimalContext` signals a trapped `DIVISION_BY_ZERO`. Also a "
    "`ZeroDivisionError`.");
PyDoc_STRVAR(Finance_type_doc,
    "Financial calculations built on `Decimal128` (IEEE 754-2019 decimal128).");
PyDoc_STRVAR(Inexact_type_doc,
    "Raised when an operation through a `DecimalContext` signals a trapped `INEXACT`.");
PyDoc_STRVAR(InvalidOperation_type_doc,
    "Raised when an operation through a `DecimalContext` signals a trapped `INVALID_OPERATION`.");
PyDoc_STRVAR(Overflow_type_doc,
    "Raised when an operation through a `DecimalContext` signals a trapped `OVERFLOW`.");
PyDoc_STRVAR(Rounding_type_doc,
    "A rounding direction for inexact results: the five IEEE 754-2019 directions plus two from the "
    "General Decimal Arithmetic Specification (GDAS), round-up (`AWAY_FROM_ZERO`) and round-05up "
    "(`ROUND_05_UP`). The wrapper face of the core's "
    "`Round` codes (CrossPlatformArchitecture.md Section 6.4); the raw values mirror the core "
    "ordering exactly.");
PyDoc_STRVAR(Underflow_type_doc,
    "Raised when an operation through a `DecimalContext` signals a trapped `UNDERFLOW`.");
PyDoc_STRVAR(localcontext_type_doc,
    "A context manager that makes a context the current thread's context for the `with` block and "
    "restores the previous one on exit. With no argument it uses a copy of the current context; given "
    "a `DecimalContext`, it uses that context itself.");

PyDoc_STRVAR(module_getcontext_doc,
    "The current thread's context. A thread's first call creates its own default context "
    "(ties-to-even, no flags, traps `INVALID_OPERATION | DIVISION_BY_ZERO | OVERFLOW`); `setcontext` "
    "replaces it.");
PyDoc_STRVAR(module_setcontext_doc,
    "Makes the given `DecimalContext` the current thread's context.");
PyDoc_STRVAR(Decimal128_compare_doc,
    "The quiet IEEE 754 partial comparison of `self` to `other`. NaN operands yield `UNORDERED`; a "
    "signaling-NaN operand additionally raises `INVALID_OPERATION` -- use `context.compare` to "
    "capture that flag.");
PyDoc_STRVAR(Decimal128_compound_doc,
    "`(1 + self)` raised to the integer power `n` (IEEE 754 `compound`), rounded ties-to-even -- the "
    "compound growth of a rate `self` over `n` periods. `self` must be >= -1 (else NaN, "
    "`INVALID_OPERATION`).");
PyDoc_STRVAR(Decimal128_copy_sign_doc,
    "A value with the magnitude of `self` and the sign of `sign` (IEEE `copySign`).");
PyDoc_STRVAR(Decimal128_decimal_class_doc,
    "The IEEE 754 class of this value.");
PyDoc_STRVAR(Decimal128_exp_doc,
    "e raised to this value (`e^x`), rounded ties-to-even. Correctly rounded.");
PyDoc_STRVAR(Decimal128_exp2_doc,
    "2 raised to this value (`2^x`), rounded ties-to-even (IEEE 754 `exp2`). Correctly rounded.");
PyDoc_STRVAR(Decimal128_exp10_doc,
    "10 raised to this value (`10^x`), rounded ties-to-even. Correctly rounded.");
PyDoc_STRVAR(Decimal128_exp10m1_doc,
    "10 raised to this value, minus one (`10^x - 1`), rounded ties-to-even (IEEE 754 `exp10m1`). "
    "Correctly rounded.");
PyDoc_STRVAR(Decimal128_exp2m1_doc,
    "2 raised to this value, minus one (`2^x - 1`), rounded ties-to-even (IEEE 754 `exp2m1`). "
    "Correctly rounded.");
PyDoc_STRVAR(Decimal128_expm1_doc,
    "`e` raised to this value, minus one (`e^x - 1`), accurate for x near 0 where computing `exp(x) "
    "- 1` would cancel, rounded ties-to-even (IEEE 754 `expm1`). Correctly rounded.");
PyDoc_STRVAR(Decimal128_fits_int64_doc,
    "`True` if this value is finite and lies in `Int64.min...Int64.max` -- the rounding-independent "
    "guarantee that an `Int64` conversion under any direction cannot overflow. This is a *range* test "
    "only; it does not check integrality (`3.7` fits). NaN and infinity are `False`.");
PyDoc_STRVAR(Decimal128_fits_uint64_doc,
    "`True` if this value is finite, non-negative in value, and lies in `0...UInt64.max`. `-0` fits "
    "(it converts to `0`); a negative nonzero value does not. Like `fits_int64`, a range test only -- "
    "it does not check integrality. NaN and infinity are `False`.");
PyDoc_STRVAR(Decimal128_from_int64_qexp_doc,
    "`n * 10^qexp` from a signed 64-bit coefficient `n` and a quantum exponent `qexp` (a SQL or "
    "Parquet `DECIMAL(p, s)` value gives `qexp = -s`). A `qexp` in -6176..6111 packs exactly, keeping "
    "`qexp` as the quantum, and signals nothing; outside that range the result is `scaleb(n, qexp)`, "
    "rounded ties-to-even. A zero `n` gives +0, never -0. Use `context.from_int64_qexp` for another "
    "rounding direction or flag tracking.");
PyDoc_STRVAR(Decimal128_fma_doc,
    "`self * a + b` computed with a single rounding (ties-to-even).");
PyDoc_STRVAR(Decimal128_from_bid128_doc,
    "Decodes a value from its BID128 interchange encoding (128-bit IEEE 754).");
PyDoc_STRVAR(Decimal128_from_bid64_doc,
    "Decodes a value from its BID64 interchange encoding (64-bit IEEE 754 decimal64). Every decimal64 "
    "value is a subset of decimal128, so this widening decode is exact -- never rounding or "
    "signaling.");
PyDoc_STRVAR(Decimal128_from_dpd128_doc,
    "Decodes a value from its DPD128 interchange encoding (128-bit IEEE 754).");
PyDoc_STRVAR(Decimal128_from_dpd64_doc,
    "Decodes a value from its DPD64 interchange encoding (64-bit IEEE 754 decimal64). Every decimal64 "
    "value is a subset of decimal128, so this widening decode is exact -- never rounding or "
    "signaling.");
PyDoc_STRVAR(Decimal128_hypot_doc,
    "`sqrt(self^2 + other^2)`, rounded ties-to-even (IEEE 754 `hypot`). Correctly rounded.");
PyDoc_STRVAR(Decimal128_is_canonical_doc,
    "`True` if this value is in canonical encoding (always `True` for the library's internal "
    "representation).");
PyDoc_STRVAR(Decimal128_is_finite_doc,
    "`True` if this value is finite (neither infinite nor NaN).");
PyDoc_STRVAR(Decimal128_is_infinite_doc,
    "`True` if this value is positive or negative infinity.");
PyDoc_STRVAR(Decimal128_is_nan_doc,
    "`True` if this value is a quiet or signaling NaN.");
PyDoc_STRVAR(Decimal128_is_negative_doc,
    "`True` if the sign of this value is negative. NaN and zero carry a sign like any other value.");
PyDoc_STRVAR(Decimal128_is_normal_doc,
    "`True` if this value is finite, nonzero, and not subnormal.");
PyDoc_STRVAR(Decimal128_is_signaling_nan_doc,
    "`True` if this value is a signaling NaN.");
PyDoc_STRVAR(Decimal128_is_subnormal_doc,
    "`True` if this value is finite, nonzero, and below the normal range (reduced precision).");
PyDoc_STRVAR(Decimal128_is_totally_ordered_below_or_equal_to_doc,
    "The IEEE 754 total-ordering predicate: a single, reflexive ordering over *all* values including "
    "NaNs, signed zeros, and cohort members. Unlike `<`, this never returns \"unordered\".");
PyDoc_STRVAR(Decimal128_is_totally_ordered_by_magnitude_below_or_equal_to_doc,
    "The magnitude form of `is_totally_ordered_below_or_equal_to` (signs ignored).");
PyDoc_STRVAR(Decimal128_is_zero_doc,
    "`True` if this value is positive or negative zero.");
PyDoc_STRVAR(Decimal128_log_doc,
    "The natural logarithm (`log x`), rounded ties-to-even (IEEE 754 `log`). Correctly rounded.");
PyDoc_STRVAR(Decimal128_log2_doc,
    "The base-2 logarithm (`log2 x`), rounded ties-to-even (IEEE 754 `log2`). Correctly rounded.");
PyDoc_STRVAR(Decimal128_logp1_doc,
    "The natural logarithm of one plus this value (`log(1 + x)`), accurate for x near 0 where "
    "computing `log` of `1 + x` would lose digits, rounded ties-to-even (IEEE 754 `logp1`). Correctly "
    "rounded.");
PyDoc_STRVAR(Decimal128_log10_doc,
    "The base-10 logarithm (`log10 x`), rounded ties-to-even. Correctly rounded.");
PyDoc_STRVAR(Decimal128_log10p1_doc,
    "The base-10 logarithm of one plus this value (`log10(1 + x)`), rounded ties-to-even (IEEE 754 "
    "`log10p1`). Correctly rounded.");
PyDoc_STRVAR(Decimal128_log2p1_doc,
    "The base-2 logarithm of one plus this value (`log2(1 + x)`), rounded ties-to-even (IEEE 754 "
    "`log2p1`). Correctly rounded.");
PyDoc_STRVAR(Decimal128_logb_doc,
    "The adjusted (scientific) exponent of this value as a `Decimal128` (IEEE 754 `logb`): "
    "`floor(log10|self|)` for finite nonzero values, `-inf` for zero, `+inf` for infinity, NaN for "
    "NaN.");
PyDoc_STRVAR(Decimal128_maximum_doc,
    "The greater of `x` and `y`; NaN if either is NaN.");
PyDoc_STRVAR(Decimal128_maximum_magnitude_doc,
    "The operand with the greater magnitude (NaN if either is NaN).");
PyDoc_STRVAR(Decimal128_maximum_magnitude_number_doc,
    "The greater-magnitude operand, ignoring a single NaN operand.");
PyDoc_STRVAR(Decimal128_maximum_number_doc,
    "The greater of `x` and `y`, ignoring a single NaN operand.");
PyDoc_STRVAR(Decimal128_minimum_doc,
    "The lesser of `x` and `y`; NaN if either is NaN.");
PyDoc_STRVAR(Decimal128_minimum_magnitude_doc,
    "The operand with the lesser magnitude (NaN if either is NaN).");
PyDoc_STRVAR(Decimal128_minimum_magnitude_number_doc,
    "The lesser-magnitude operand, ignoring a single NaN operand.");
PyDoc_STRVAR(Decimal128_minimum_number_doc,
    "The lesser of `x` and `y`, ignoring a single NaN operand.");
PyDoc_STRVAR(Decimal128_next_down_doc,
    "The greatest representable value less than this one (IEEE `nextDown`).");
PyDoc_STRVAR(Decimal128_next_up_doc,
    "The least representable value greater than this one (IEEE `nextUp`).");
PyDoc_STRVAR(Decimal128_parse_doc,
    "Parses a decimal string (e.g. `\"3.14\"`, `\"-1E+10\"`, `\"Infinity\"`, `\"NaN\"`). Returns "
    "`None` if the text is not a valid decimal128 string.");
PyDoc_STRVAR(Decimal128_parse_or_nan_doc,
    "Parses a decimal string, returning a quiet NaN instead of `None` when the text is not a valid "
    "decimal128 string. Rounds ties-to-even and raises no flags -- the only difference from "
    "`parse` is that failure is reported in-band as a NaN rather than as `None`. For IEEE/GDAS "
    "parse semantics (rounding + flags) use `DecimalContext.parse_or_nan`.");
PyDoc_STRVAR(Decimal128_pow_doc,
    "This value raised to the decimal power `exponent` (`self^exponent`), rounded ties-to-even (IEEE "
    "754 `pow`). A negative base with a non-integer exponent yields NaN (`INVALID_OPERATION`). "
    "Correctly rounded.");
PyDoc_STRVAR(Decimal128_powr_doc,
    "This value raised to the decimal power `exponent`, defined as `exp(exponent * log(self))` "
    "(IEEE 754 `powr`), rounded ties-to-even. A negative base yields NaN (`INVALID_OPERATION`). "
    "Correctly rounded.");
PyDoc_STRVAR(Decimal128_sinh_doc,
    "The hyperbolic sine (`sinh x`), rounded ties-to-even (IEEE 754 `sinh`). Correctly rounded.");
PyDoc_STRVAR(Decimal128_cosh_doc,
    "The hyperbolic cosine (`cosh x`), rounded ties-to-even (IEEE 754 `cosh`). Correctly rounded.");
PyDoc_STRVAR(Decimal128_tanh_doc,
    "The hyperbolic tangent (`tanh x`), rounded ties-to-even (IEEE 754 `tanh`). Correctly rounded.");
PyDoc_STRVAR(Decimal128_asinh_doc,
    "The inverse hyperbolic sine (`asinh x`), rounded ties-to-even (IEEE 754 `asinh`). Correctly rounded.");
PyDoc_STRVAR(Decimal128_acosh_doc,
    "The inverse hyperbolic cosine (`acosh x`), rounded ties-to-even (IEEE 754 `acosh`). An argument below 1 "
    "yields NaN (`INVALID_OPERATION`). Correctly rounded.");
PyDoc_STRVAR(Decimal128_atanh_doc,
    "The inverse hyperbolic tangent (`atanh x`), rounded ties-to-even (IEEE 754 `atanh`). An argument of "
    "magnitude above 1 yields NaN (`INVALID_OPERATION`); +-1 yields an infinity (`DIVISION_BY_ZERO`). "
    "Correctly rounded.");
PyDoc_STRVAR(Decimal128_sinPi_doc,
    "The sine of pi times this value (`sin(pi x)`, x in half-revolutions), rounded ties-to-even "
    "(IEEE 754 `sinPi`). An infinite argument yields NaN (`INVALID_OPERATION`). Correctly "
    "rounded.");
PyDoc_STRVAR(Decimal128_cosPi_doc,
    "The cosine of pi times this value (`cos(pi x)`, x in half-revolutions), rounded ties-to-even "
    "(IEEE 754 `cosPi`). An infinite argument yields NaN (`INVALID_OPERATION`). Correctly "
    "rounded.");
PyDoc_STRVAR(Decimal128_tanPi_doc,
    "The tangent of pi times this value (`tan(pi x)`, x in half-revolutions), rounded "
    "ties-to-even (IEEE 754 `tanPi`). An infinite argument yields NaN (`INVALID_OPERATION`). An "
    "odd multiple of 1/2 yields an infinity (`DIVISION_BY_ZERO`). Correctly rounded.");
PyDoc_STRVAR(Decimal128_sin_doc,
    "The sine (`sin x`, x in radians), rounded ties-to-even (IEEE 754 `sin`). An infinite "
    "argument yields NaN (`INVALID_OPERATION`). Correctly rounded.");
PyDoc_STRVAR(Decimal128_cos_doc,
    "The cosine (`cos x`, x in radians), rounded ties-to-even (IEEE 754 `cos`). An infinite "
    "argument yields NaN (`INVALID_OPERATION`). Correctly rounded.");
PyDoc_STRVAR(Decimal128_tan_doc,
    "The tangent (`tan x`, x in radians), rounded ties-to-even (IEEE 754 `tan`). An infinite "
    "argument yields NaN (`INVALID_OPERATION`). Correctly rounded.");
PyDoc_STRVAR(Decimal128_asin_doc,
    "The inverse sine in radians (`asin x`), rounded ties-to-even (IEEE 754 `asin`). An argument "
    "of magnitude above 1 yields NaN (`INVALID_OPERATION`). Correctly rounded.");
PyDoc_STRVAR(Decimal128_acos_doc,
    "The inverse cosine in radians (`acos x`), rounded ties-to-even (IEEE 754 `acos`). An "
    "argument of magnitude above 1 yields NaN (`INVALID_OPERATION`). Correctly rounded.");
PyDoc_STRVAR(Decimal128_atan_doc,
    "The inverse tangent in radians (`atan x`), rounded ties-to-even (IEEE 754 `atan`). Correctly "
    "rounded.");
PyDoc_STRVAR(Decimal128_atan2_doc,
    "The angle in radians of the point (`x`, self) (`atan2(self, x)`, IEEE 754 `atan2` with this "
    "value as y), rounded ties-to-even. Correctly rounded.");
PyDoc_STRVAR(Decimal128_asinPi_doc,
    "The inverse sine in half-revolutions (`asin(x) / pi`), rounded ties-to-even (IEEE 754 "
    "`asinPi`). An argument of magnitude above 1 yields NaN (`INVALID_OPERATION`). Correctly "
    "rounded.");
PyDoc_STRVAR(Decimal128_acosPi_doc,
    "The inverse cosine in half-revolutions (`acos(x) / pi`), rounded ties-to-even (IEEE 754 "
    "`acosPi`). An argument of magnitude above 1 yields NaN (`INVALID_OPERATION`). Correctly "
    "rounded.");
PyDoc_STRVAR(Decimal128_atanPi_doc,
    "The inverse tangent in half-revolutions (`atan(x) / pi`), rounded ties-to-even (IEEE 754 "
    "`atanPi`). Correctly rounded.");
PyDoc_STRVAR(Decimal128_atan2Pi_doc,
    "The angle in half-revolutions of the point (`x`, self) (`atan2(self, x) / pi`, IEEE 754 "
    "`atan2Pi` with this value as y), rounded ties-to-even. Correctly rounded.");
PyDoc_STRVAR(Decimal128_pown_doc,
    "This value raised to the integer power `n` (`self^n`), rounded ties-to-even (IEEE 754 `pown`). "
    "Correctly rounded.");
PyDoc_STRVAR(Decimal128_rSqrt_doc,
    "The reciprocal square root (`1 / sqrt(x)`), rounded ties-to-even (IEEE 754 `rSqrt`). Correctly "
    "rounded.");
PyDoc_STRVAR(Decimal128_quantize_doc,
    "This value re-expressed to have the same quantum (exponent) as `other`, rounding the coefficient "
    "as needed (IEEE `quantize`).");
PyDoc_STRVAR(Decimal128_quantum_exponent_doc,
    "This value's quantum exponent `q` (its quantum is `1 * 10^q`), with no flag tracking. "
    "NaN/infinite operands raise `ValueError`; use `context.quantum_exponent` to capture "
    "`INVALID_OPERATION` instead.");
PyDoc_STRVAR(Decimal128_remainder_near_doc,
    "The IEEE 754 near remainder of `self / other` -- quotient rounded to nearest, ties to even.");
PyDoc_STRVAR(Decimal128_remainder_trunc_doc,
    "The truncating remainder of `self / other` -- quotient truncated toward zero (fmod / C `%` "
    "semantics).");
PyDoc_STRVAR(Decimal128_rootn_doc,
    "The `n`th root of this value (`self^(1/n)`), rounded ties-to-even (IEEE 754 `rootn`). An "
    "even-degree root of a negative value yields NaN (`INVALID_OPERATION`); `n` must be non-zero. "
    "Correctly rounded.");
PyDoc_STRVAR(Decimal128_round_to_integral_doc,
    "This value rounded to an integral (no fractional digits), ties-to-even, quiet -- raises no "
    "flags. For a different direction use a `Rounding` value's `round_to_integral`; for flag tracking "
    "use `context.round_to_integral`.");
PyDoc_STRVAR(Decimal128_same_quantum_doc,
    "`True` if this value and `other` already share the same quantum (exponent).");
PyDoc_STRVAR(Decimal128_scaleb_doc,
    "This value multiplied by `10^n` by adjusting the exponent (IEEE `scaleb`), without changing the "
    "coefficient when it stays in range.");
PyDoc_STRVAR(Decimal128_sqrt_doc,
    "The square root, rounded ties-to-even.");
PyDoc_STRVAR(Decimal128_square_doc,
    "This value squared (`self * self`), rounded ties-to-even.");
PyDoc_STRVAR(Decimal128_strip_trailing_zeros_doc,
    "This value with all trailing decimal zeros removed from the coefficient (exponent raised to "
    "match), preserving the numeric value (IEEE 754 `stripTrailingZeros`). Zeros collapse to "
    "canonical `0E+0`.");
PyDoc_STRVAR(Decimal128_to_bid128_doc,
    "This value's BID128 interchange encoding (128-bit IEEE 754).");
PyDoc_STRVAR(Decimal128_to_dpd128_doc,
    "This value's DPD128 interchange encoding (128-bit IEEE 754).");
PyDoc_STRVAR(Decimal128_to_int64_doc,
    "Converts the value to `Int64` only when it is an *exact integer* in range, raising otherwise: a "
    "fractional part or NaN raises `ValueError`, and infinity or an out-of-range magnitude raises "
    "`OverflowError` -- there is no truncation or clamping. To round a fraction, use a directed "
    "`Rounding`/`DecimalContext` form; to test range only, use `fits_int64`.");
PyDoc_STRVAR(Decimal128_to_string_doc,
    "Renders this value in the given style.");
PyDoc_STRVAR(Decimal128_to_uint64_doc,
    "Converts the value to `UInt64` only when it is an *exact integer* in range, raising otherwise: a "
    "fractional part or NaN raises `ValueError`, and a negative nonzero value, infinity, or an "
    "out-of-range magnitude raises `OverflowError` -- no truncation or clamping. `-0` converts to "
    "`0`. To test range only, use `fits_uint64`.");
PyDoc_STRVAR(Decimal128_total_magnitude_ordering_doc,
    "Total ordering of magnitudes (signs ignored). Never `UNORDERED`.");
PyDoc_STRVAR(Decimal128_total_ordering_doc,
    "The IEEE 754 total-ordering comparison: a reflexive ordering over *all* values -- NaNs, signed "
    "zeros, and distinct cohorts included -- so it never returns `UNORDERED`.");
PyDoc_STRVAR(DecimalContext_add_doc,
    "`a + b`, rounded and flag-tracked through this context.");
PyDoc_STRVAR(DecimalContext_clear_flags_doc,
    "Resets the accumulated flags to empty, keeping the rounding direction.");
PyDoc_STRVAR(DecimalContext_compare_doc,
    "The quiet IEEE 754 comparison of `a` to `b`, recording any raised flag (`INVALID_OPERATION` on a "
    "signaling-NaN operand) into this context. NaN operands yield `UNORDERED`.");
PyDoc_STRVAR(DecimalContext_compare_signaling_doc,
    "The signaling IEEE 754 comparison of `a` to `b`: *any* NaN operand (quiet or signaling) raises "
    "`INVALID_OPERATION` into this context. Returns `UNORDERED` for NaN.");
PyDoc_STRVAR(DecimalContext_compound_doc,
    "`(1 + x)^n` (IEEE 754 `compound`), flag-tracked.");
PyDoc_STRVAR(DecimalContext_convert_to_integer_doc,
    "Converts `x` to `Int64`, discarding any fraction by this context's `rounding`. Raises "
    "`INVALID_OPERATION` into the context for a NaN/infinite/out-of-range operand; does not raise "
    "`INEXACT` for a discarded fraction -- use `convert_to_integer_signaling_inexact` for that.");
PyDoc_STRVAR(DecimalContext_convert_to_integer_signaling_inexact_doc,
    "Like `convert_to_integer`, but additionally raises `INEXACT` into the context when a fractional "
    "part is discarded (IEEE convertToIntegerExact).");
PyDoc_STRVAR(DecimalContext_convert_to_unsigned_integer_doc,
    "Converts `x` to `UInt64`, discarding any fraction by this context's `rounding`. Raises "
    "`INVALID_OPERATION` into the context for a NaN/infinite/negative/out-of-range operand; does not "
    "raise `INEXACT` for a discarded fraction -- use `convert_to_unsigned_integer_signaling_inexact` "
    "for that.");
PyDoc_STRVAR(DecimalContext_convert_to_unsigned_integer_signaling_inexact_doc,
    "Like `convert_to_unsigned_integer`, but additionally raises `INEXACT` into the context when a "
    "fractional part is discarded (IEEE convertToIntegerExact).");
PyDoc_STRVAR(DecimalContext_copy_doc,
    "A new context with this context's rounding, flags and traps.");
PyDoc_STRVAR(DecimalContext_divide_doc,
    "`a / b`, rounded and flag-tracked through this context.");
PyDoc_STRVAR(DecimalContext_exp_doc,
    "`e^x`, flag-tracked through this context. Correctly rounded in every rounding direction.");
PyDoc_STRVAR(DecimalContext_exp2_doc,
    "`2^x`, flag-tracked through this context. Correctly rounded in every rounding direction.");
PyDoc_STRVAR(DecimalContext_exp10_doc,
    "`10^x`, flag-tracked through this context. Correctly rounded in every rounding direction.");
PyDoc_STRVAR(DecimalContext_exp10m1_doc,
    "`10^x - 1`, flag-tracked through this context. Correctly rounded in every rounding direction.");
PyDoc_STRVAR(DecimalContext_exp2m1_doc,
    "`2^x - 1`, flag-tracked through this context. Correctly rounded in every rounding direction.");
PyDoc_STRVAR(DecimalContext_expm1_doc,
    "`e^x - 1`, flag-tracked through this context. Correctly rounded in every rounding direction.");
PyDoc_STRVAR(DecimalContext_flags_doc,
    "The exception flags raised so far through this context, as a settable `DecimalFlags` (reading it "
    "is `raised_flags`; assigning it replaces the accumulated flags).");
PyDoc_STRVAR(DecimalContext_fma_doc,
    "`a * b + c` (fused multiply-add) with a single rounding, flag-tracked through this context. "
    "Matches Python `decimal.Context.fma` / GDAS `fusedMultiplyAdd`.");
PyDoc_STRVAR(DecimalContext_hypot_doc,
    "`sqrt(x^2 + y^2)` (IEEE 754 `hypot`), flag-tracked through this context. Correctly rounded in "
    "every rounding direction.");
PyDoc_STRVAR(DecimalContext_integer_divide_doc,
    "The integer part of `a / b`, truncated toward zero (IEEE 754 `divideInteger`), flag-tracked.");
PyDoc_STRVAR(DecimalContext_log_doc,
    "`log x` (the natural logarithm), flag-tracked through this context. Correctly rounded in every "
    "rounding direction.");
PyDoc_STRVAR(DecimalContext_log2_doc,
    "`log2 x`, flag-tracked through this context. Correctly rounded in every rounding direction.");
PyDoc_STRVAR(DecimalContext_logp1_doc,
    "`log(1 + x)`, flag-tracked through this context. Correctly rounded in every rounding direction.");
PyDoc_STRVAR(DecimalContext_log10_doc,
    "`log10 x`, flag-tracked through this context. Correctly rounded in every rounding direction.");
PyDoc_STRVAR(DecimalContext_log10p1_doc,
    "`log10(1 + x)`, flag-tracked through this context. Correctly rounded in every rounding "
    "direction.");
PyDoc_STRVAR(DecimalContext_log2p1_doc,
    "`log2(1 + x)`, flag-tracked through this context. Correctly rounded in every rounding direction.");
PyDoc_STRVAR(DecimalContext_logb_doc,
    "The adjusted (scientific) exponent of `x` as a `Decimal128` (IEEE 754 `logb`), flag-tracked "
    "(`DIVISION_BY_ZERO` for a zero operand, `INVALID_OPERATION` for a signaling NaN).");
PyDoc_STRVAR(DecimalContext_maximum_doc,
    "The greater of `x` and `y`; NaN if either is NaN. Flag-tracked.");
PyDoc_STRVAR(DecimalContext_maximum_magnitude_doc,
    "The greater-magnitude operand; NaN if either is NaN. Flag-tracked.");
PyDoc_STRVAR(DecimalContext_maximum_magnitude_number_doc,
    "The greater-magnitude operand, ignoring a single NaN operand; flag-tracked.");
PyDoc_STRVAR(DecimalContext_maximum_number_doc,
    "The greater of `x` and `y`, ignoring a single NaN operand; flag-tracked.");
PyDoc_STRVAR(DecimalContext_minimum_doc,
    "The lesser of `x` and `y`; NaN if either is NaN. Flag-tracked (a signaling NaN raises "
    "`INVALID_OPERATION`).");
PyDoc_STRVAR(DecimalContext_minimum_magnitude_doc,
    "The lesser-magnitude operand; NaN if either is NaN. Flag-tracked.");
PyDoc_STRVAR(DecimalContext_minimum_magnitude_number_doc,
    "The lesser-magnitude operand, ignoring a single NaN operand; flag-tracked.");
PyDoc_STRVAR(DecimalContext_minimum_number_doc,
    "The lesser of `x` and `y`, ignoring a single NaN operand; flag-tracked.");
PyDoc_STRVAR(DecimalContext_multiply_doc,
    "`a * b`, rounded and flag-tracked through this context.");
PyDoc_STRVAR(DecimalContext_parse_or_nan_doc,
    "Parses a decimal string the IEEE 754 / GDAS way: an over-precision literal is rounded to 34 "
    "digits by this context's `rounding` (raising `INEXACT`), and a malformed string yields a quiet "
    "NaN with `INVALID_OPERATION` raised -- never a trap or `None`. Flags accumulate into this "
    "context. Contrast `Decimal128(parsing:)`, which is context-free and reports unparseable input as "
    "a failure rather than a NaN. Use `parse_or_nan` when you want IEEE conversion semantics and flag "
    "visibility.");
PyDoc_STRVAR(DecimalContext_pow_doc,
    "`x^exponent` for a decimal power `exponent` (IEEE 754 `pow`), flag-tracked. Correctly rounded "
    "in every rounding direction.");
PyDoc_STRVAR(DecimalContext_powr_doc,
    "`x^exponent` defined as `exp(exponent * log(x))` (IEEE 754 `powr`), flag-tracked. Correctly "
    "rounded in every rounding direction.");
PyDoc_STRVAR(DecimalContext_sinh_doc,
    "`sinh x` (IEEE 754 `sinh`), flag-tracked through this context. Correctly rounded in "
    "every rounding direction.");
PyDoc_STRVAR(DecimalContext_cosh_doc,
    "`cosh x` (IEEE 754 `cosh`), flag-tracked through this context. Correctly rounded in "
    "every rounding direction.");
PyDoc_STRVAR(DecimalContext_tanh_doc,
    "`tanh x` (IEEE 754 `tanh`), flag-tracked through this context. Correctly rounded in "
    "every rounding direction.");
PyDoc_STRVAR(DecimalContext_asinh_doc,
    "`asinh x` (IEEE 754 `asinh`), flag-tracked through this context. Correctly rounded in "
    "every rounding direction.");
PyDoc_STRVAR(DecimalContext_acosh_doc,
    "`acosh x` (IEEE 754 `acosh`), flag-tracked through this context. Correctly rounded in "
    "every rounding direction.");
PyDoc_STRVAR(DecimalContext_atanh_doc,
    "`atanh x` (IEEE 754 `atanh`), flag-tracked through this context. Correctly rounded in "
    "every rounding direction.");
PyDoc_STRVAR(DecimalContext_sinPi_doc,
    "`sin(pi x)` (IEEE 754 `sinPi`), flag-tracked through this context. Correctly rounded in "
    "every rounding direction.");
PyDoc_STRVAR(DecimalContext_cosPi_doc,
    "`cos(pi x)` (IEEE 754 `cosPi`), flag-tracked through this context. Correctly rounded in "
    "every rounding direction.");
PyDoc_STRVAR(DecimalContext_tanPi_doc,
    "`tan(pi x)` (IEEE 754 `tanPi`), flag-tracked through this context. Correctly rounded in "
    "every rounding direction.");
PyDoc_STRVAR(DecimalContext_sin_doc,
    "`sin x` (IEEE 754 `sin`), flag-tracked through this context. Correctly rounded in every "
    "rounding direction.");
PyDoc_STRVAR(DecimalContext_cos_doc,
    "`cos x` (IEEE 754 `cos`), flag-tracked through this context. Correctly rounded in every "
    "rounding direction.");
PyDoc_STRVAR(DecimalContext_tan_doc,
    "`tan x` (IEEE 754 `tan`), flag-tracked through this context. Correctly rounded in every "
    "rounding direction.");
PyDoc_STRVAR(DecimalContext_asin_doc,
    "`asin x` (IEEE 754 `asin`), flag-tracked through this context. Correctly rounded in every "
    "rounding direction.");
PyDoc_STRVAR(DecimalContext_acos_doc,
    "`acos x` (IEEE 754 `acos`), flag-tracked through this context. Correctly rounded in every "
    "rounding direction.");
PyDoc_STRVAR(DecimalContext_atan_doc,
    "`atan x` (IEEE 754 `atan`), flag-tracked through this context. Correctly rounded in every "
    "rounding direction.");
PyDoc_STRVAR(DecimalContext_atan2_doc,
    "`atan2(y, x)` (IEEE 754 `atan2`), flag-tracked through this context. Correctly rounded in "
    "every rounding direction.");
PyDoc_STRVAR(DecimalContext_asinPi_doc,
    "`asin(x) / pi` (IEEE 754 `asinPi`), flag-tracked through this context. Correctly rounded in "
    "every rounding direction.");
PyDoc_STRVAR(DecimalContext_acosPi_doc,
    "`acos(x) / pi` (IEEE 754 `acosPi`), flag-tracked through this context. Correctly rounded in "
    "every rounding direction.");
PyDoc_STRVAR(DecimalContext_atanPi_doc,
    "`atan(x) / pi` (IEEE 754 `atanPi`), flag-tracked through this context. Correctly rounded in "
    "every rounding direction.");
PyDoc_STRVAR(DecimalContext_atan2Pi_doc,
    "`atan2(y, x) / pi` (IEEE 754 `atan2Pi`), flag-tracked through this context. Correctly "
    "rounded in every rounding direction.");
PyDoc_STRVAR(DecimalContext_pown_doc,
    "`x^n` for an integer power `n` (IEEE 754 `pown`), flag-tracked. Correctly rounded in every "
    "rounding direction.");
PyDoc_STRVAR(DecimalContext_rSqrt_doc,
    "`1 / sqrt(x)` (IEEE 754 `rSqrt`), flag-tracked through this context. Correctly rounded in every "
    "rounding direction.");
PyDoc_STRVAR(DecimalContext_quantize_doc,
    "`x` re-expressed to share `other`'s quantum (IEEE `quantize`), flag-tracked through this "
    "context.");
PyDoc_STRVAR(DecimalContext_quantum_exponent_doc,
    "`x`'s quantum exponent `q` (its quantum is `1 * 10^q`). NaN/infinite operands raise "
    "`INVALID_OPERATION` into this context and return an unspecified sentinel.");
PyDoc_STRVAR(DecimalContext_raised_flags_doc,
    "A snapshot of the exception flags raised so far through this context.");
PyDoc_STRVAR(DecimalContext_remainder_near_doc,
    "The IEEE 754 remainder of `a / b` (quotient to nearest, ties to even), flag-tracked.");
PyDoc_STRVAR(DecimalContext_remainder_trunc_doc,
    "The remainder of `a / b` with the quotient truncated toward zero, flag-tracked (e.g. "
    "`INVALID_OPERATION` for a zero divisor).");
PyDoc_STRVAR(DecimalContext_rootn_doc,
    "The `n`th root of `x` (IEEE 754 `rootn`), flag-tracked. Correctly rounded in every rounding "
    "direction.");
PyDoc_STRVAR(DecimalContext_round_to_integral_doc,
    "`x` rounded to an integral by this context's direction, recording `INEXACT` into the context if "
    "rounding discarded a fraction.");
PyDoc_STRVAR(DecimalContext_rounding_doc,
    "The rounding direction applied to inexact results. Setting it preserves any flags already "
    "accumulated (the underlying sink is shared across the rounding change).");
PyDoc_STRVAR(DecimalContext_scaleb_doc,
    "`x` multiplied by `10^n` (IEEE `scaleb`), flag-tracked through this context.");
PyDoc_STRVAR(DecimalContext_from_int64_qexp_doc,
    "`n * 10^qexp` from a signed 64-bit coefficient and a quantum exponent, flag-tracked through this "
    "context: a `qexp` in -6176..6111 packs exactly and signals nothing; outside it the result is "
    "`scaleb(n, qexp)` rounded in this context's direction, with its overflow, underflow and inexact.");
PyDoc_STRVAR(DecimalContext_square_doc,
    "`x^2` (`x * x`), rounded and flag-tracked through this context.");
PyDoc_STRVAR(DecimalContext_square_root_doc,
    "The square root of `x`, rounded and flag-tracked through this context.");
PyDoc_STRVAR(DecimalContext_strip_trailing_zeros_doc,
    "`x` with trailing zeros stripped (IEEE `stripTrailingZeros`), flag-tracked through this "
    "context.");
PyDoc_STRVAR(DecimalContext_subtract_doc,
    "`a - b`, rounded and flag-tracked through this context.");
PyDoc_STRVAR(DecimalContext_traps_doc,
    "The flags that raise an exception when an operation through this context signals them: a trapped "
    "flag is still recorded, and then its exception (`InvalidOperation`, `DivisionByZero`, "
    "`Overflow`, `Underflow` or `Inexact`) is raised. Default `INVALID_OPERATION | DIVISION_BY_ZERO | "
    "OVERFLOW`, as in Python's `decimal`.");
PyDoc_STRVAR(Finance_amortization_schedule_doc,
    "Full amortization schedule -- one `AmortizationRow` per payment period.");
PyDoc_STRVAR(Finance_cagr_doc,
    "Compound annual growth rate: (futureValue/presentValue)^(1/numPeriods) - 1. `present_value` and "
    "`future_value` must be positive.");
PyDoc_STRVAR(Finance_compound_interest_doc,
    "Future value with compound interest: principal * (1 + rate)^numPeriods.");
PyDoc_STRVAR(Finance_effective_annual_rate_doc,
    "Effective annual rate: (1 + nominalRate / timesPerYear)^timesPerYear - 1.");
PyDoc_STRVAR(Finance_future_value_doc,
    "Future value of a single present cash flow: presentValue * (1+rate)^numPeriods.");
PyDoc_STRVAR(Finance_future_value_annuity_doc,
    "Future value of an ordinary annuity. `periodic_rate` = 0 -> payment * numPeriods.");
PyDoc_STRVAR(Finance_irr_doc,
    "Internal rate of return -- the rate making NPV(cashFlows) = 0, via Newton-Raphson. Returns "
    "`None` if it does not converge. Needs >= 2 cash flows.");
PyDoc_STRVAR(Finance_irr_default_doc,
    "`irr` with the default guess (0.1), tolerance (1e-10) and iteration limit (200).");
PyDoc_STRVAR(Finance_mirr_doc,
    "Modified IRR -- positive flows reinvested at `reinvest_rate`, negative flows discounted at "
    "`finance_rate`. Needs at least one negative cash flow.");
PyDoc_STRVAR(Finance_mortgage_payment_doc,
    "Fixed-rate mortgage / annuity payment. `periodic_rate` = 0 -> principal / numPayments.");
PyDoc_STRVAR(Finance_npv_doc,
    "Net present value of `cash_flows` discounted at `rate`. `cash_flows[0]` is the immediate (t = 0, "
    "undiscounted) flow.");
PyDoc_STRVAR(Finance_present_value_doc,
    "Present value of a single future cash flow: futureValue / (1+rate)^numPeriods.");
PyDoc_STRVAR(Finance_present_value_annuity_doc,
    "Present value of an ordinary annuity. `periodic_rate` = 0 -> payment * numPeriods.");
PyDoc_STRVAR(Finance_simple_interest_doc,
    "Simple interest earned over `periods` periods: principal * rate * periods.");

static const EnumMember Rounding_members[] = {
    {"TIES_TO_EVEN", 0,
        "Round to nearest, ties to even."},
    {"TIES_TO_AWAY", 1,
        "Round to nearest, ties away from zero."},
    {"TOWARD_ZERO", 2,
        "Round toward zero (truncate)."},
    {"TOWARD_POSITIVE", 3,
        "Round toward positive infinity (ceiling)."},
    {"TOWARD_NEGATIVE", 4,
        "Round toward negative infinity (floor)."},
    {"AWAY_FROM_ZERO", 5,
        "Round away from zero whenever any discarded digit is nonzero (GDAS round-up)."},
    {"ROUND_05_UP", 6,
        "Round away from zero only when the kept last digit is 0 or 5, otherwise truncate (GDAS "
        "round-05up). Rounding at a longer precision this way and then rounding again to a shorter "
        "one gives the same result as rounding once, without double rounding."},
    {NULL, 0, NULL}
};

static const EnumMember DecimalFlags_members[] = {
    {"INVALID_OPERATION", 1 << 0,
        "An operand or operation was mathematically undefined (e.g. `0/0`, `inf - inf`, a signaling NaN "
        "operand)."},
    {"DIVISION_BY_ZERO", 1 << 1,
        "A finite nonzero value was divided by zero."},
    {"OVERFLOW", 1 << 2,
        "The result's magnitude exceeded the largest representable finite value."},
    {"UNDERFLOW", 1 << 3,
        "The result was tiny and lost precision to subnormal representation."},
    {"INEXACT", 1 << 4,
        "The result had to be rounded; it is not exactly the true value."},
    {NULL, 0, NULL}
};

static const EnumMember DecimalComparison_members[] = {
    {"ASCENDING", 0,
        "The receiver is less than the operand."},
    {"EQUAL", 1,
        "The two compare equal (numerically, or -- for total order -- identically)."},
    {"DESCENDING", 2,
        "The receiver is greater than the operand."},
    {"UNORDERED", 3,
        "At least one operand is NaN, so the two are not numerically ordered."},
    {NULL, 0, NULL}
};

static const EnumMember DecimalClass_members[] = {
    {"SIGNALING_NAN", 0,
        "A signaling NaN."},
    {"QUIET_NAN", 1,
        "A quiet NaN."},
    {"NEGATIVE_INFINITY", 2,
        "Negative infinity."},
    {"NEGATIVE_NORMAL", 3,
        "A negative normal value."},
    {"NEGATIVE_SUBNORMAL", 4,
        "A negative subnormal value."},
    {"NEGATIVE_ZERO", 5,
        "Negative zero."},
    {"POSITIVE_ZERO", 6,
        "Positive zero."},
    {"POSITIVE_SUBNORMAL", 7,
        "A positive subnormal value."},
    {"POSITIVE_NORMAL", 8,
        "A positive normal value."},
    {"POSITIVE_INFINITY", 9,
        "Positive infinity."},
    {NULL, 0, NULL}
};

static const EnumMember DecimalStyle_members[] = {
    {"AUTOMATIC", 0,
        "GDAS \"to-scientific-string\": plain decimal when the adjusted exponent allows, scientific "
        "otherwise. This is what `str` uses."},
    {"EXPONENTIAL", 1,
        "Always exponential notation."},
    {"ENGINEERING", 2,
        "GDAS \"to-engineering-string\": exponent constrained to a multiple of 3."},
    {"COEFFICIENT_EXPONENT", 3,
        "Raw cohort form, `coefficient * 10^qExp` -- preserves exact internal state."},
    {"INTEL_LIBBID", 4,
        "The text of Intel libbid's `bid128_to_string`: the coefficient and qExp form with a sign "
        "always (`+123E-2`, `-0E+0`), and `+Inf`, `-Inf`, `+NaN`, `-NaN`, `+SNaN`, `-SNaN` with no "
        "NaN payload."},
    {NULL, 0, NULL}
};

static const FieldDoc AmortizationRow_fields[] = {
    {"period",
        "The 1-based payment period."},
    {"payment",
        "The fixed payment made this period."},
    {"interest",
        "The interest portion of this period's payment."},
    {"principal_paid",
        "The principal portion of this period's payment."},
    {"balance",
        "The remaining balance after this period's payment."},
    {NULL, NULL}
};

/* obj.__doc__ = doc */
static int set_doc(PyObject *obj, const char *doc) {
    PyObject *s = PyUnicode_FromString(doc);
    if (!s) return -1;
    int r = PyObject_SetAttrString(obj, "__doc__", s);
    Py_DECREF(s);
    return r;
}

/* An IntEnum / IntFlag (`base`) named `name` from a member table, each member and
 * the class documented; added to module `m`. Returns a new reference. */
static PyObject *make_enum(PyObject *m, PyObject *base, const char *name, const EnumMember *members,
                           const char *doc) {
    PyObject *dict = PyDict_New();
    if (!dict) return NULL;
    for (const EnumMember *em = members; em->name != NULL; em++) {
        PyObject *v = PyLong_FromLong(em->value);
        if (!v || PyDict_SetItemString(dict, em->name, v) < 0) {
            Py_XDECREF(v);
            Py_DECREF(dict);
            return NULL;
        }
        Py_DECREF(v);
    }
    PyObject *cls = PyObject_CallFunction(base, "sO", name, dict);
    Py_DECREF(dict);
    if (!cls) return NULL;
    if (set_doc(cls, doc) < 0) {
        Py_DECREF(cls);
        return NULL;
    }
    for (const EnumMember *em = members; em->name != NULL; em++) {
        PyObject *member = PyObject_GetAttrString(cls, em->name);
        if (!member || set_doc(member, em->doc) < 0) {
            Py_XDECREF(member);
            Py_DECREF(cls);
            return NULL;
        }
        Py_DECREF(member);
    }
    Py_INCREF(cls);
    PyModule_AddObject(m, name, cls);
    return cls;
}


/* Method Tables */
static PyMethodDef Decimal128_methods[] = {
    {"compare", (PyCFunction)Decimal128_compare, METH_O, Decimal128_compare_doc},
    {"total_ordering", (PyCFunction)Decimal128_total_ordering, METH_O, Decimal128_total_ordering_doc},
    {"total_magnitude_ordering", (PyCFunction)Decimal128_total_magnitude_ordering, METH_O, Decimal128_total_magnitude_ordering_doc},
    {"is_totally_ordered_below_or_equal_to", (PyCFunction)Decimal128_is_totally_ordered_below_or_equal_to, METH_O, Decimal128_is_totally_ordered_below_or_equal_to_doc},
    {"is_totally_ordered_by_magnitude_below_or_equal_to", (PyCFunction)Decimal128_is_totally_ordered_by_magnitude_below_or_equal_to, METH_O, Decimal128_is_totally_ordered_by_magnitude_below_or_equal_to_doc},
    {"copy_sign", (PyCFunction)Decimal128_copy_sign, METH_O, Decimal128_copy_sign_doc},
    {"remainder_near", (PyCFunction)Decimal128_remainder_near, METH_O, Decimal128_remainder_near_doc},
    {"remainder_trunc", (PyCFunction)Decimal128_remainder_trunc, METH_O, Decimal128_remainder_trunc_doc},
    {"same_quantum", (PyCFunction)Decimal128_same_quantum, METH_O, Decimal128_same_quantum_doc},
    {"quantum_exponent", (PyCFunction)Decimal128_quantum_exponent, METH_NOARGS, Decimal128_quantum_exponent_doc},
    {"next_up", (PyCFunction)Decimal128_next_up, METH_NOARGS, Decimal128_next_up_doc},
    {"next_down", (PyCFunction)Decimal128_next_down, METH_NOARGS, Decimal128_next_down_doc},
    {"round_to_integral", (PyCFunction)Decimal128_round_to_integral, METH_NOARGS, Decimal128_round_to_integral_doc},
    {"quantize", (PyCFunction)Decimal128_quantize, METH_O, Decimal128_quantize_doc},
    {"logb", (PyCFunction)Decimal128_logb, METH_NOARGS, Decimal128_logb_doc},
    {"scaleb", (PyCFunction)Decimal128_scaleb, METH_VARARGS, Decimal128_scaleb_doc},
    {"strip_trailing_zeros", (PyCFunction)Decimal128_strip_trailing_zeros, METH_NOARGS, Decimal128_strip_trailing_zeros_doc},
    {"sqrt", (PyCFunction)Decimal128_sqrt, METH_NOARGS, Decimal128_sqrt_doc},
    {"square", (PyCFunction)Decimal128_square, METH_NOARGS, Decimal128_square_doc},
    {"fma", (PyCFunction)Decimal128_fma, METH_VARARGS, Decimal128_fma_doc},
    {"exp", (PyCFunction)Decimal128_exp, METH_NOARGS, Decimal128_exp_doc},
    {"exp2", (PyCFunction)Decimal128_exp2, METH_NOARGS, Decimal128_exp2_doc},
    {"exp10", (PyCFunction)Decimal128_exp10, METH_NOARGS, Decimal128_exp10_doc},
    {"log", (PyCFunction)Decimal128_log, METH_NOARGS, Decimal128_log_doc},
    {"log2", (PyCFunction)Decimal128_log2, METH_NOARGS, Decimal128_log2_doc},
    {"log10", (PyCFunction)Decimal128_log10, METH_NOARGS, Decimal128_log10_doc},
    {"logp1", (PyCFunction)Decimal128_logp1, METH_NOARGS, Decimal128_logp1_doc},
    {"log2p1", (PyCFunction)Decimal128_log2p1, METH_NOARGS, Decimal128_log2p1_doc},
    {"log10p1", (PyCFunction)Decimal128_log10p1, METH_NOARGS, Decimal128_log10p1_doc},
    {"expm1", (PyCFunction)Decimal128_expm1, METH_NOARGS, Decimal128_expm1_doc},
    {"exp2m1", (PyCFunction)Decimal128_exp2m1, METH_NOARGS, Decimal128_exp2m1_doc},
    {"exp10m1", (PyCFunction)Decimal128_exp10m1, METH_NOARGS, Decimal128_exp10m1_doc},
    {"rSqrt", (PyCFunction)Decimal128_rSqrt, METH_NOARGS, Decimal128_rSqrt_doc},
    {"hypot", (PyCFunction)Decimal128_hypot, METH_O, Decimal128_hypot_doc},
    {"pow", (PyCFunction)Decimal128_pow, METH_O, Decimal128_pow_doc},
    {"powr", (PyCFunction)Decimal128_powr, METH_O, Decimal128_powr_doc},
    {"sinh", (PyCFunction)Decimal128_sinh, METH_NOARGS, Decimal128_sinh_doc},
    {"cosh", (PyCFunction)Decimal128_cosh, METH_NOARGS, Decimal128_cosh_doc},
    {"tanh", (PyCFunction)Decimal128_tanh, METH_NOARGS, Decimal128_tanh_doc},
    {"asinh", (PyCFunction)Decimal128_asinh, METH_NOARGS, Decimal128_asinh_doc},
    {"acosh", (PyCFunction)Decimal128_acosh, METH_NOARGS, Decimal128_acosh_doc},
    {"atanh", (PyCFunction)Decimal128_atanh, METH_NOARGS, Decimal128_atanh_doc},
    {"sinPi", (PyCFunction)Decimal128_sinPi, METH_NOARGS, Decimal128_sinPi_doc},
    {"cosPi", (PyCFunction)Decimal128_cosPi, METH_NOARGS, Decimal128_cosPi_doc},
    {"tanPi", (PyCFunction)Decimal128_tanPi, METH_NOARGS, Decimal128_tanPi_doc},
    {"sin", (PyCFunction)Decimal128_sin, METH_NOARGS, Decimal128_sin_doc},
    {"cos", (PyCFunction)Decimal128_cos, METH_NOARGS, Decimal128_cos_doc},
    {"tan", (PyCFunction)Decimal128_tan, METH_NOARGS, Decimal128_tan_doc},
    {"asin", (PyCFunction)Decimal128_asin, METH_NOARGS, Decimal128_asin_doc},
    {"acos", (PyCFunction)Decimal128_acos, METH_NOARGS, Decimal128_acos_doc},
    {"atan", (PyCFunction)Decimal128_atan, METH_NOARGS, Decimal128_atan_doc},
    {"atan2", (PyCFunction)Decimal128_atan2, METH_O, Decimal128_atan2_doc},
    {"asinPi", (PyCFunction)Decimal128_asinPi, METH_NOARGS, Decimal128_asinPi_doc},
    {"acosPi", (PyCFunction)Decimal128_acosPi, METH_NOARGS, Decimal128_acosPi_doc},
    {"atanPi", (PyCFunction)Decimal128_atanPi, METH_NOARGS, Decimal128_atanPi_doc},
    {"atan2Pi", (PyCFunction)Decimal128_atan2Pi, METH_O, Decimal128_atan2Pi_doc},
    {"pown", (PyCFunction)Decimal128_pown, METH_VARARGS, Decimal128_pown_doc},
    {"rootn", (PyCFunction)Decimal128_rootn, METH_VARARGS, Decimal128_rootn_doc},
    {"compound", (PyCFunction)Decimal128_compound, METH_VARARGS, Decimal128_compound_doc},
    {"to_string", (PyCFunction)Decimal128_to_string, METH_VARARGS, Decimal128_to_string_doc},
    {"to_bid128", (PyCFunction)Decimal128_to_bid128, METH_NOARGS, Decimal128_to_bid128_doc},
    {"to_dpd128", (PyCFunction)Decimal128_to_dpd128, METH_NOARGS, Decimal128_to_dpd128_doc},
    {"to_int64", (PyCFunction)Decimal128_to_int64, METH_NOARGS, Decimal128_to_int64_doc},
    {"to_uint64", (PyCFunction)Decimal128_to_uint64, METH_NOARGS, Decimal128_to_uint64_doc},
    {"__format__", (PyCFunction)Decimal128_format, METH_VARARGS, NULL},
    
    /* Static methods */
    {"parse", (PyCFunction)Decimal128_parse, METH_VARARGS | METH_STATIC, Decimal128_parse_doc},
    {"parse_or_nan", (PyCFunction)Decimal128_parse_or_nan, METH_VARARGS | METH_STATIC, Decimal128_parse_or_nan_doc},
    {"minimum", (PyCFunction)Decimal128_minimum, METH_VARARGS | METH_STATIC, Decimal128_minimum_doc},
    {"maximum", (PyCFunction)Decimal128_maximum, METH_VARARGS | METH_STATIC, Decimal128_maximum_doc},
    {"minimum_number", (PyCFunction)Decimal128_minimum_number, METH_VARARGS | METH_STATIC, Decimal128_minimum_number_doc},
    {"maximum_number", (PyCFunction)Decimal128_maximum_number, METH_VARARGS | METH_STATIC, Decimal128_maximum_number_doc},
    {"minimum_magnitude", (PyCFunction)Decimal128_minimum_magnitude, METH_VARARGS | METH_STATIC, Decimal128_minimum_magnitude_doc},
    {"maximum_magnitude", (PyCFunction)Decimal128_maximum_magnitude, METH_VARARGS | METH_STATIC, Decimal128_maximum_magnitude_doc},
    {"minimum_magnitude_number", (PyCFunction)Decimal128_minimum_magnitude_number, METH_VARARGS | METH_STATIC, Decimal128_minimum_magnitude_number_doc},
    {"maximum_magnitude_number", (PyCFunction)Decimal128_maximum_magnitude_number, METH_VARARGS | METH_STATIC, Decimal128_maximum_magnitude_number_doc},
    
    /* Class methods */
    {"from_bid128", (PyCFunction)Decimal128_from_bid128, METH_O | METH_CLASS, Decimal128_from_bid128_doc},
    {"from_bid64", (PyCFunction)Decimal128_from_bid64, METH_O | METH_CLASS, Decimal128_from_bid64_doc},
    {"from_dpd128", (PyCFunction)Decimal128_from_dpd128, METH_O | METH_CLASS, Decimal128_from_dpd128_doc},
    {"from_dpd64", (PyCFunction)Decimal128_from_dpd64, METH_O | METH_CLASS, Decimal128_from_dpd64_doc},
    {"from_int64_qexp", (PyCFunction)Decimal128_from_int64_qexp, METH_VARARGS | METH_CLASS, Decimal128_from_int64_qexp_doc},
    {NULL, NULL, 0, NULL}
};

static PyGetSetDef Decimal128_getset[] = {
    {"is_nan", (getter)Decimal128_is_nan, NULL, Decimal128_is_nan_doc, NULL},
    {"is_signaling_nan", (getter)Decimal128_is_signaling_nan, NULL, Decimal128_is_signaling_nan_doc, NULL},
    {"is_finite", (getter)Decimal128_is_finite, NULL, Decimal128_is_finite_doc, NULL},
    {"is_infinite", (getter)Decimal128_is_infinite, NULL, Decimal128_is_infinite_doc, NULL},
    {"is_zero", (getter)Decimal128_is_zero, NULL, Decimal128_is_zero_doc, NULL},
    {"is_normal", (getter)Decimal128_is_normal, NULL, Decimal128_is_normal_doc, NULL},
    {"is_subnormal", (getter)Decimal128_is_subnormal, NULL, Decimal128_is_subnormal_doc, NULL},
    {"is_canonical", (getter)Decimal128_is_canonical, NULL, Decimal128_is_canonical_doc, NULL},
    {"is_negative", (getter)Decimal128_is_negative, NULL, Decimal128_is_negative_doc, NULL},
    {"fits_int64", (getter)Decimal128_fits_int64, NULL, Decimal128_fits_int64_doc, NULL},
    {"fits_uint64", (getter)Decimal128_fits_uint64, NULL, Decimal128_fits_uint64_doc, NULL},
    {"decimal_class", (getter)Decimal128_decimal_class, NULL, Decimal128_decimal_class_doc, NULL},
    {NULL, NULL, NULL, NULL, NULL}
};


/* DecimalContext class slots */
static PyObject *DecimalContext_new(PyTypeObject *type, PyObject *args, PyObject *kwds) {
    DecimalContextObject *self = (DecimalContextObject *)PyType_GenericAlloc(type, 0);
    if (self) {
        self->rounding = 0;
        self->flags = 0;
        self->traps = (1 << 0) | (1 << 1) | (1 << 2); /* Default traps: invalid, divbyzero, overflow */
    }
    return (PyObject *)self;
}

static int DecimalContext_init(DecimalContextObject *self, PyObject *args, PyObject *kwds) {
    PyObject *prec_obj = NULL, *rounding_obj = NULL, *flags_obj = NULL, *traps_obj = NULL, *clamp_obj = NULL;
    static char *kwlist[] = {"prec", "rounding", "flags", "traps", "clamp", NULL};
    if (!PyArg_ParseTupleAndKeywords(args, kwds, "|OOOOO", kwlist,
                                     &prec_obj, &rounding_obj, &flags_obj, &traps_obj, &clamp_obj)) {
        return -1;
    }
    if (rounding_obj) {
        PyObject *val = PyObject_GetAttrString(rounding_obj, "value");
        if (val) {
            self->rounding = (int)PyLong_AsLong(val);
            Py_DECREF(val);
        } else {
            PyErr_Clear();
            self->rounding = (int)PyLong_AsLong(rounding_obj);
        }
        if (PyErr_Occurred()) return -1;
    }
    if (flags_obj) {
        self->flags = (int)PyLong_AsLong(flags_obj);
        if (PyErr_Occurred()) return -1;
    }
    if (traps_obj) {
        self->traps = (int)PyLong_AsLong(traps_obj);
        if (PyErr_Occurred()) return -1;
    }
    return 0;
}

static PyObject *DecimalContext_get_rounding(DecimalContextObject *self, void *closure) {
    return PyObject_CallFunction(RoundingClass, "i", self->rounding);
}

static int DecimalContext_set_rounding(DecimalContextObject *self, PyObject *value, void *closure) {
    PyObject *val = PyObject_GetAttrString(value, "value");
    if (val) {
        self->rounding = (int)PyLong_AsLong(val);
        Py_DECREF(val);
    } else {
        PyErr_Clear();
        self->rounding = (int)PyLong_AsLong(value);
    }
    if (PyErr_Occurred()) return -1;
    return 0;
}

static PyObject *DecimalContext_get_flags(DecimalContextObject *self, void *closure) {
    return PyObject_CallFunction(DecimalFlagsClass, "i", self->flags);
}

static int DecimalContext_set_flags(DecimalContextObject *self, PyObject *value, void *closure) {
    self->flags = (int)PyLong_AsLong(value);
    if (PyErr_Occurred()) return -1;
    return 0;
}

static PyObject *DecimalContext_get_traps(DecimalContextObject *self, void *closure) {
    return PyObject_CallFunction(DecimalFlagsClass, "i", self->traps);
}

static int DecimalContext_set_traps(DecimalContextObject *self, PyObject *value, void *closure) {
    self->traps = (int)PyLong_AsLong(value);
    if (PyErr_Occurred()) return -1;
    return 0;
}

static PyObject *DecimalContext_get_raised_flags(DecimalContextObject *self, void *closure) {
    return PyObject_CallFunction(DecimalFlagsClass, "i", self->flags);
}

static PyObject *DecimalContext_clear_flags(DecimalContextObject *self, PyObject *Py_UNUSED(ignored)) {
    self->flags = 0;
    Py_RETURN_NONE;
}

static PyObject *DecimalContext_copy(DecimalContextObject *self, PyObject *Py_UNUSED(ignored)) {
    DecimalContextObject *c = (DecimalContextObject *)PyType_GenericAlloc((PyTypeObject *)DecimalContextType, 0);
    if (!c) return NULL;
    c->rounding = self->rounding;
    c->flags = self->flags;
    c->traps = self->traps;
    return (PyObject *)c;
}

static PyObject *DecimalContext_repr(DecimalContextObject *self) {
    PyObject *round_enum = PyObject_CallFunction(RoundingClass, "i", self->rounding);
    if (!round_enum) return NULL;
    PyObject *round_name = PyObject_GetAttrString(round_enum, "name");
    Py_DECREF(round_enum);
    if (!round_name) return NULL;
    
    PyObject *traps_enum = PyObject_CallFunction(DecimalFlagsClass, "i", self->traps);
    if (!traps_enum) {
        Py_DECREF(round_name);
        return NULL;
    }
    
    PyObject *repr = PyUnicode_FromFormat("DecimalContext(rounding=%S, traps=%R)", round_name, traps_enum);
    Py_DECREF(round_name);
    Py_DECREF(traps_enum);
    return repr;
}

static PyGetSetDef DecimalContext_getset[] = {
    {"rounding", (getter)DecimalContext_get_rounding, (setter)DecimalContext_set_rounding, DecimalContext_rounding_doc, NULL},
    {"flags", (getter)DecimalContext_get_flags, (setter)DecimalContext_set_flags, DecimalContext_flags_doc, NULL},
    {"traps", (getter)DecimalContext_get_traps, (setter)DecimalContext_set_traps, DecimalContext_traps_doc, NULL},
    {"raised_flags", (getter)DecimalContext_get_raised_flags, NULL, DecimalContext_raised_flags_doc, NULL},
    {NULL, NULL, NULL, NULL, NULL}
};

/* Context dispatch helpers */
typedef D128 (*binop_ctx_t)(D128, D128, Context *);
typedef D128 (*unop_ctx_t)(D128, Context *);

static PyObject *_ctx_binop(DecimalContextObject *self, binop_ctx_t fn, PyObject *a_obj, PyObject *b_obj) {
    D128 av, bv;
    if (!_vof(a_obj, &av) || !_vof(b_obj, &bv)) return NULL;
    Flags f = flags_make();
    Context c = context_make(self->rounding, &f);
    D128 r = fn(av, bv, &c);
    self->flags |= f.bits;
    int trapped = f.bits & self->traps;
    if (trapped) {
        _raise_traps(trapped);
        return NULL;
    }
    return _wrap(r);
}

static PyObject *_ctx_unop(DecimalContextObject *self, unop_ctx_t fn, PyObject *a_obj) {
    D128 av;
    if (!_vof(a_obj, &av)) return NULL;
    Flags f = flags_make();
    Context c = context_make(self->rounding, &f);
    D128 r = fn(av, &c);
    self->flags |= f.bits;
    int trapped = f.bits & self->traps;
    if (trapped) {
        _raise_traps(trapped);
        return NULL;
    }
    return _wrap(r);
}

#define CTX_BINOP(name, c_func) static PyObject *DecimalContext_##name(DecimalContextObject *self, PyObject *args) {     PyObject *a_obj, *b_obj;     if (!PyArg_ParseTuple(args, "OO", &a_obj, &b_obj)) return NULL;     return _ctx_binop(self, c_func, a_obj, b_obj); }

#define CTX_UNOP(name, c_func) static PyObject *DecimalContext_##name(DecimalContextObject *self, PyObject *args) {     PyObject *a_obj;     if (!PyArg_ParseTuple(args, "O", &a_obj)) return NULL;     return _ctx_unop(self, c_func, a_obj); }

CTX_BINOP(add, d128_add_ctx)
CTX_BINOP(subtract, d128_subtract_ctx)
CTX_BINOP(multiply, d128_multiply_ctx)
CTX_BINOP(divide, d128_divide_ctx)
CTX_UNOP(square_root, d128_sqrt_ctx)
CTX_UNOP(square, d128_square_ctx)
CTX_BINOP(integer_divide, d128_divideInteger_ctx)
CTX_BINOP(remainder_trunc, d128_remainderTrunc_ctx)
CTX_BINOP(remainder_near, d128_remainderNear_ctx)

static PyObject *DecimalContext_fma(DecimalContextObject *self, PyObject *args) {
    PyObject *a_obj, *b_obj, *c_obj;
    if (!PyArg_ParseTuple(args, "OOO", &a_obj, &b_obj, &c_obj)) return NULL;
    D128 av, bv, cv;
    if (!_vof(a_obj, &av) || !_vof(b_obj, &bv) || !_vof(c_obj, &cv)) return NULL;
    Flags f = flags_make();
    Context c = context_make(self->rounding, &f);
    D128 r = d128_fma_ctx(av, bv, cv, &c);
    self->flags |= f.bits;
    int trapped = f.bits & self->traps;
    if (trapped) {
        _raise_traps(trapped);
        return NULL;
    }
    return _wrap(r);
}

static PyObject *DecimalContext_compare(DecimalContextObject *self, PyObject *args) {
    PyObject *a_obj, *b_obj;
    if (!PyArg_ParseTuple(args, "OO", &a_obj, &b_obj)) return NULL;
    D128 av, bv;
    if (!_vof(a_obj, &av) || !_vof(b_obj, &bv)) return NULL;
    Flags f = flags_make();
    Context c = context_make(self->rounding, &f);
    int cmp = d128_comparePartial_ctx(av, bv, &c);
    self->flags |= f.bits;
    int trapped = f.bits & self->traps;
    if (trapped) {
        _raise_traps(trapped);
        return NULL;
    }
    return PyObject_CallFunction(DecimalComparisonClass, "i", cmp);
}

static PyObject *DecimalContext_compare_signaling(DecimalContextObject *self, PyObject *args) {
    PyObject *a_obj, *b_obj;
    if (!PyArg_ParseTuple(args, "OO", &a_obj, &b_obj)) return NULL;
    D128 av, bv;
    if (!_vof(a_obj, &av) || !_vof(b_obj, &bv)) return NULL;
    Flags f = flags_make();
    Context c = context_make(self->rounding, &f);
    int cmp = d128_comparePartialSignaling_ctx(av, bv, &c);
    self->flags |= f.bits;
    int trapped = f.bits & self->traps;
    if (trapped) {
        _raise_traps(trapped);
        return NULL;
    }
    return PyObject_CallFunction(DecimalComparisonClass, "i", cmp);
}

#define CTX_MINMAX(name, c_func) static PyObject *DecimalContext_##name(DecimalContextObject *self, PyObject *args) {     PyObject *a_obj, *b_obj;     if (!PyArg_ParseTuple(args, "OO", &a_obj, &b_obj)) return NULL;     D128 av, bv;     if (!_vof(a_obj, &av) || !_vof(b_obj, &bv)) return NULL;     Flags f = flags_make();     Context c = context_make(self->rounding, &f);     D128 r = c_func(av, bv, &c);     self->flags |= f.bits;     int trapped = f.bits & self->traps;     if (trapped) {         _raise_traps(trapped);         return NULL;     }     return _wrap(r); }

CTX_MINMAX(minimum, d128_minimum_ctx)
CTX_MINMAX(maximum, d128_maximum_ctx)
CTX_MINMAX(minimum_number, d128_minimumNumber_ctx)
CTX_MINMAX(maximum_number, d128_maximumNumber_ctx)
CTX_MINMAX(minimum_magnitude, d128_minimumMagnitude_ctx)
CTX_MINMAX(maximum_magnitude, d128_maximumMagnitude_ctx)
CTX_MINMAX(minimum_magnitude_number, d128_minimumMagnitudeNumber_ctx)
CTX_MINMAX(maximum_magnitude_number, d128_maximumMagnitudeNumber_ctx)

static PyObject *DecimalContext_round_to_integral(DecimalContextObject *self, PyObject *args) {
    PyObject *a_obj;
    if (!PyArg_ParseTuple(args, "O", &a_obj)) return NULL;
    D128 av;
    if (!_vof(a_obj, &av)) return NULL;
    Flags f = flags_make();
    Context c = context_make(self->rounding, &f);
    D128 r = d128_roundToIntegralSignalInexact(av, &c);
    self->flags |= f.bits;
    int trapped = f.bits & self->traps;
    if (trapped) {
        _raise_traps(trapped);
        return NULL;
    }
    return _wrap(r);
}

static PyObject *DecimalContext_convert_to_integer(DecimalContextObject *self, PyObject *args) {
    PyObject *a_obj;
    if (!PyArg_ParseTuple(args, "O", &a_obj)) return NULL;
    D128 av;
    if (!_vof(a_obj, &av)) return NULL;
    Flags f = flags_make();
    Context c = context_make(self->rounding, &f);
    int64_t r = _toint_dispatch_ctx(self->rounding, av, &c);
    self->flags |= f.bits;
    int trapped = f.bits & self->traps;
    if (trapped) {
        _raise_traps(trapped);
        return NULL;
    }
    return PyLong_FromLongLong(r);
}

static PyObject *DecimalContext_convert_to_integer_signaling_inexact(DecimalContextObject *self, PyObject *args) {
    PyObject *a_obj;
    if (!PyArg_ParseTuple(args, "O", &a_obj)) return NULL;
    D128 av;
    if (!_vof(a_obj, &av)) return NULL;
    Flags f = flags_make();
    Context c = context_make(self->rounding, &f);
    int64_t r = _toint_signal_dispatch(self->rounding, av, &c);
    self->flags |= f.bits;
    int trapped = f.bits & self->traps;
    if (trapped) {
        _raise_traps(trapped);
        return NULL;
    }
    return PyLong_FromLongLong(r);
}

static PyObject *DecimalContext_convert_to_unsigned_integer(DecimalContextObject *self, PyObject *args) {
    PyObject *a_obj;
    if (!PyArg_ParseTuple(args, "O", &a_obj)) return NULL;
    D128 av;
    if (!_vof(a_obj, &av)) return NULL;
    Flags f = flags_make();
    Context c = context_make(self->rounding, &f);
    uint64_t r = _touint_dispatch_ctx(self->rounding, av, &c);
    self->flags |= f.bits;
    int trapped = f.bits & self->traps;
    if (trapped) {
        _raise_traps(trapped);
        return NULL;
    }
    return PyLong_FromUnsignedLongLong(r);
}

static PyObject *DecimalContext_convert_to_unsigned_integer_signaling_inexact(DecimalContextObject *self, PyObject *args) {
    PyObject *a_obj;
    if (!PyArg_ParseTuple(args, "O", &a_obj)) return NULL;
    D128 av;
    if (!_vof(a_obj, &av)) return NULL;
    Flags f = flags_make();
    Context c = context_make(self->rounding, &f);
    uint64_t r = _touint_signal_dispatch(self->rounding, av, &c);
    self->flags |= f.bits;
    int trapped = f.bits & self->traps;
    if (trapped) {
        _raise_traps(trapped);
        return NULL;
    }
    return PyLong_FromUnsignedLongLong(r);
}

CTX_BINOP(quantize, d128_quantize_ctx)

static PyObject *DecimalContext_strip_trailing_zeros(DecimalContextObject *self, PyObject *args) {
    PyObject *a_obj;
    if (!PyArg_ParseTuple(args, "O", &a_obj)) return NULL;
    D128 av;
    if (!_vof(a_obj, &av)) return NULL;
    Flags f = flags_make();
    Context c = context_make(self->rounding, &f);
    D128 r = d128_stripTrailingZeros_ctx(av, 34, &c);
    self->flags |= f.bits;
    int trapped = f.bits & self->traps;
    if (trapped) {
        _raise_traps(trapped);
        return NULL;
    }
    return _wrap(r);
}

CTX_UNOP(logb, d128_logB_ctxnull)

static PyObject *DecimalContext_scaleb(DecimalContextObject *self, PyObject *args) {
    PyObject *a_obj, *n_obj;
    if (!PyArg_ParseTuple(args, "OO", &a_obj, &n_obj)) return NULL;
    D128 av;
    if (!_vof(a_obj, &av)) return NULL;
    long n = PyLong_AsLong(n_obj);
    if (PyErr_Occurred()) return NULL;
    Flags f = flags_make();
    Context c = context_make(self->rounding, &f);
    D128 r = d128_scaleB_ctxnull(av, _sat_int(n), &c);
    self->flags |= f.bits;
    int trapped = f.bits & self->traps;
    if (trapped) {
        _raise_traps(trapped);
        return NULL;
    }
    return _wrap(r);
}

static PyObject *DecimalContext_from_int64_qexp(DecimalContextObject *self, PyObject *args) {
    int64_t n;
    int q;
    if (!_int64_qexp_args(args, &n, &q)) return NULL;
    Flags f = flags_make();
    Context c = context_make(self->rounding, &f);
    D128 r = d128_fromInt64QExp_ctxnull(n, q, &c);
    self->flags |= f.bits;
    int trapped = f.bits & self->traps;
    if (trapped) {
        _raise_traps(trapped);
        return NULL;
    }
    return _wrap(r);
}

CTX_UNOP(exp, d128_exp_ctx)
CTX_UNOP(exp2, d128_exp2_ctx)
CTX_UNOP(exp10, d128_exp10_ctx)
CTX_UNOP(log, d128_log_ctx)
CTX_UNOP(log2, d128_log2_ctx)
CTX_UNOP(log10, d128_log10_ctx)
CTX_UNOP(logp1, d128_logp1_ctx)
CTX_UNOP(log2p1, d128_log2p1_ctx)
CTX_UNOP(log10p1, d128_log10p1_ctx)
CTX_UNOP(expm1, d128_expm1_ctx)
CTX_UNOP(exp2m1, d128_exp2m1_ctx)
CTX_UNOP(exp10m1, d128_exp10m1_ctx)
CTX_UNOP(rSqrt, d128_rSqrt_ctx)
CTX_BINOP(hypot, d128_hypot_ctx)
CTX_BINOP(pow, d128_pow_ctx)
CTX_BINOP(powr, d128_powr_ctx)
CTX_UNOP(sinh, d128_sinh_ctx)
CTX_UNOP(cosh, d128_cosh_ctx)
CTX_UNOP(tanh, d128_tanh_ctx)
CTX_UNOP(asinh, d128_asinh_ctx)
CTX_UNOP(acosh, d128_acosh_ctx)
CTX_UNOP(atanh, d128_atanh_ctx)
CTX_UNOP(sinPi, d128_sinPi_ctx)
CTX_UNOP(cosPi, d128_cosPi_ctx)
CTX_UNOP(tanPi, d128_tanPi_ctx)
CTX_UNOP(sin, d128_sin_ctx)
CTX_UNOP(cos, d128_cos_ctx)
CTX_UNOP(tan, d128_tan_ctx)
CTX_UNOP(asin, d128_asin_ctx)
CTX_UNOP(acos, d128_acos_ctx)
CTX_UNOP(atan, d128_atan_ctx)
CTX_BINOP(atan2, d128_atan2_ctx)
CTX_UNOP(asinPi, d128_asinPi_ctx)
CTX_UNOP(acosPi, d128_acosPi_ctx)
CTX_UNOP(atanPi, d128_atanPi_ctx)
CTX_BINOP(atan2Pi, d128_atan2Pi_ctx)

static PyObject *DecimalContext_pown(DecimalContextObject *self, PyObject *args) {
    PyObject *a_obj, *n_obj;
    if (!PyArg_ParseTuple(args, "OO", &a_obj, &n_obj)) return NULL;
    D128 av;
    if (!_vof(a_obj, &av)) return NULL;
    long n = PyLong_AsLong(n_obj);
    if (PyErr_Occurred()) return NULL;
    Flags f = flags_make();
    Context c = context_make(self->rounding, &f);
    D128 r = d128_pown_ctx(av, _sat_int(n), &c);
    self->flags |= f.bits;
    int trapped = f.bits & self->traps;
    if (trapped) {
        _raise_traps(trapped);
        return NULL;
    }
    return _wrap(r);
}

static PyObject *DecimalContext_rootn(DecimalContextObject *self, PyObject *args) {
    PyObject *a_obj, *n_obj;
    if (!PyArg_ParseTuple(args, "OO", &a_obj, &n_obj)) return NULL;
    D128 av;
    if (!_vof(a_obj, &av)) return NULL;
    long n = PyLong_AsLong(n_obj);
    if (PyErr_Occurred()) return NULL;
    Flags f = flags_make();
    Context c = context_make(self->rounding, &f);
    D128 r = d128_rootn_ctx(av, _sat_int(n), &c);
    self->flags |= f.bits;
    int trapped = f.bits & self->traps;
    if (trapped) {
        _raise_traps(trapped);
        return NULL;
    }
    return _wrap(r);
}

static PyObject *DecimalContext_compound(DecimalContextObject *self, PyObject *args) {
    PyObject *a_obj, *n_obj;
    if (!PyArg_ParseTuple(args, "OO", &a_obj, &n_obj)) return NULL;
    D128 av;
    if (!_vof(a_obj, &av)) return NULL;
    long n = PyLong_AsLong(n_obj);
    if (PyErr_Occurred()) return NULL;
    Flags f = flags_make();
    Context c = context_make(self->rounding, &f);
    D128 r = d128_compound_ctx(av, _sat_int(n), &c);
    self->flags |= f.bits;
    int trapped = f.bits & self->traps;
    if (trapped) {
        _raise_traps(trapped);
        return NULL;
    }
    return _wrap(r);
}

static PyObject *DecimalContext_quantum_exponent(DecimalContextObject *self, PyObject *args) {
    PyObject *a_obj;
    if (!PyArg_ParseTuple(args, "O", &a_obj)) return NULL;
    D128 av;
    if (!_vof(a_obj, &av)) return NULL;
    Flags f = flags_make();
    Context c = context_make(self->rounding, &f);
    int64_t r = d128_quantumInt_ctxnull(av, &c);
    self->flags |= f.bits;
    int trapped = f.bits & self->traps;
    if (trapped) {
        _raise_traps(trapped);
        return NULL;
    }
    return PyLong_FromLongLong(r);
}

static PyObject *DecimalContext_parse_or_nan(DecimalContextObject *self, PyObject *args) {
    PyObject *s_obj;
    if (!PyArg_ParseTuple(args, "O", &s_obj)) return NULL;
    if (!PyUnicode_Check(s_obj)) {
        PyObject *tp_name = PyObject_GetAttrString((PyObject *)Py_TYPE(s_obj), "__name__");
        if (!tp_name) PyErr_Clear();
        PyErr_Format(PyExc_TypeError, "parse_or_nan() argument must be str, not %S", tp_name ? tp_name : Py_None);
        Py_XDECREF(tp_name);
        return NULL;
    }
    PyObject *ascii = PyUnicode_AsASCIIString(s_obj);
    if (!ascii) return NULL;
    const char *s = PyBytes_AsString(ascii);
    D128 out;
    Flags f = flags_make();
    Context c = context_make(self->rounding, &f);
    if (!d128_parse_ctx(s, &c, &out)) {
        out = D128_QNAN0;
    }
    Py_DECREF(ascii);
    self->flags |= f.bits;
    int trapped = f.bits & self->traps;
    if (trapped) {
        _raise_traps(trapped);
        return NULL;
    }
    return _wrap(out);
}

static PyMethodDef DecimalContext_methods[] = {
    {"add", (PyCFunction)DecimalContext_add, METH_VARARGS, DecimalContext_add_doc},
    {"subtract", (PyCFunction)DecimalContext_subtract, METH_VARARGS, DecimalContext_subtract_doc},
    {"multiply", (PyCFunction)DecimalContext_multiply, METH_VARARGS, DecimalContext_multiply_doc},
    {"divide", (PyCFunction)DecimalContext_divide, METH_VARARGS, DecimalContext_divide_doc},
    {"fma", (PyCFunction)DecimalContext_fma, METH_VARARGS, DecimalContext_fma_doc},
    {"square_root", (PyCFunction)DecimalContext_square_root, METH_VARARGS, DecimalContext_square_root_doc},
    {"square", (PyCFunction)DecimalContext_square, METH_VARARGS, DecimalContext_square_doc},
    {"integer_divide", (PyCFunction)DecimalContext_integer_divide, METH_VARARGS, DecimalContext_integer_divide_doc},
    {"remainder_trunc", (PyCFunction)DecimalContext_remainder_trunc, METH_VARARGS, DecimalContext_remainder_trunc_doc},
    {"remainder_near", (PyCFunction)DecimalContext_remainder_near, METH_VARARGS, DecimalContext_remainder_near_doc},
    {"compare", (PyCFunction)DecimalContext_compare, METH_VARARGS, DecimalContext_compare_doc},
    {"compare_signaling", (PyCFunction)DecimalContext_compare_signaling, METH_VARARGS, DecimalContext_compare_signaling_doc},
    {"minimum", (PyCFunction)DecimalContext_minimum, METH_VARARGS, DecimalContext_minimum_doc},
    {"maximum", (PyCFunction)DecimalContext_maximum, METH_VARARGS, DecimalContext_maximum_doc},
    {"minimum_number", (PyCFunction)DecimalContext_minimum_number, METH_VARARGS, DecimalContext_minimum_number_doc},
    {"maximum_number", (PyCFunction)DecimalContext_maximum_number, METH_VARARGS, DecimalContext_maximum_number_doc},
    {"minimum_magnitude", (PyCFunction)DecimalContext_minimum_magnitude, METH_VARARGS, DecimalContext_minimum_magnitude_doc},
    {"maximum_magnitude", (PyCFunction)DecimalContext_maximum_magnitude, METH_VARARGS, DecimalContext_maximum_magnitude_doc},
    {"minimum_magnitude_number", (PyCFunction)DecimalContext_minimum_magnitude_number, METH_VARARGS, DecimalContext_minimum_magnitude_number_doc},
    {"maximum_magnitude_number", (PyCFunction)DecimalContext_maximum_magnitude_number, METH_VARARGS, DecimalContext_maximum_magnitude_number_doc},
    {"round_to_integral", (PyCFunction)DecimalContext_round_to_integral, METH_VARARGS, DecimalContext_round_to_integral_doc},
    {"convert_to_integer", (PyCFunction)DecimalContext_convert_to_integer, METH_VARARGS, DecimalContext_convert_to_integer_doc},
    {"convert_to_integer_signaling_inexact", (PyCFunction)DecimalContext_convert_to_integer_signaling_inexact, METH_VARARGS, DecimalContext_convert_to_integer_signaling_inexact_doc},
    {"convert_to_unsigned_integer", (PyCFunction)DecimalContext_convert_to_unsigned_integer, METH_VARARGS, DecimalContext_convert_to_unsigned_integer_doc},
    {"convert_to_unsigned_integer_signaling_inexact", (PyCFunction)DecimalContext_convert_to_unsigned_integer_signaling_inexact, METH_VARARGS, DecimalContext_convert_to_unsigned_integer_signaling_inexact_doc},
    {"quantize", (PyCFunction)DecimalContext_quantize, METH_VARARGS, DecimalContext_quantize_doc},
    {"strip_trailing_zeros", (PyCFunction)DecimalContext_strip_trailing_zeros, METH_VARARGS, DecimalContext_strip_trailing_zeros_doc},
    {"logb", (PyCFunction)DecimalContext_logb, METH_VARARGS, DecimalContext_logb_doc},
    {"scaleb", (PyCFunction)DecimalContext_scaleb, METH_VARARGS, DecimalContext_scaleb_doc},
    {"from_int64_qexp", (PyCFunction)DecimalContext_from_int64_qexp, METH_VARARGS, DecimalContext_from_int64_qexp_doc},
    {"exp", (PyCFunction)DecimalContext_exp, METH_VARARGS, DecimalContext_exp_doc},
    {"exp2", (PyCFunction)DecimalContext_exp2, METH_VARARGS, DecimalContext_exp2_doc},
    {"exp10", (PyCFunction)DecimalContext_exp10, METH_VARARGS, DecimalContext_exp10_doc},
    {"log", (PyCFunction)DecimalContext_log, METH_VARARGS, DecimalContext_log_doc},
    {"log2", (PyCFunction)DecimalContext_log2, METH_VARARGS, DecimalContext_log2_doc},
    {"log10", (PyCFunction)DecimalContext_log10, METH_VARARGS, DecimalContext_log10_doc},
    {"logp1", (PyCFunction)DecimalContext_logp1, METH_VARARGS, DecimalContext_logp1_doc},
    {"log2p1", (PyCFunction)DecimalContext_log2p1, METH_VARARGS, DecimalContext_log2p1_doc},
    {"log10p1", (PyCFunction)DecimalContext_log10p1, METH_VARARGS, DecimalContext_log10p1_doc},
    {"expm1", (PyCFunction)DecimalContext_expm1, METH_VARARGS, DecimalContext_expm1_doc},
    {"exp2m1", (PyCFunction)DecimalContext_exp2m1, METH_VARARGS, DecimalContext_exp2m1_doc},
    {"exp10m1", (PyCFunction)DecimalContext_exp10m1, METH_VARARGS, DecimalContext_exp10m1_doc},
    {"rSqrt", (PyCFunction)DecimalContext_rSqrt, METH_VARARGS, DecimalContext_rSqrt_doc},
    {"hypot", (PyCFunction)DecimalContext_hypot, METH_VARARGS, DecimalContext_hypot_doc},
    {"pow", (PyCFunction)DecimalContext_pow, METH_VARARGS, DecimalContext_pow_doc},
    {"powr", (PyCFunction)DecimalContext_powr, METH_VARARGS, DecimalContext_powr_doc},
    {"sinh", (PyCFunction)DecimalContext_sinh, METH_VARARGS, DecimalContext_sinh_doc},
    {"cosh", (PyCFunction)DecimalContext_cosh, METH_VARARGS, DecimalContext_cosh_doc},
    {"tanh", (PyCFunction)DecimalContext_tanh, METH_VARARGS, DecimalContext_tanh_doc},
    {"asinh", (PyCFunction)DecimalContext_asinh, METH_VARARGS, DecimalContext_asinh_doc},
    {"acosh", (PyCFunction)DecimalContext_acosh, METH_VARARGS, DecimalContext_acosh_doc},
    {"atanh", (PyCFunction)DecimalContext_atanh, METH_VARARGS, DecimalContext_atanh_doc},
    {"sinPi", (PyCFunction)DecimalContext_sinPi, METH_VARARGS, DecimalContext_sinPi_doc},
    {"cosPi", (PyCFunction)DecimalContext_cosPi, METH_VARARGS, DecimalContext_cosPi_doc},
    {"tanPi", (PyCFunction)DecimalContext_tanPi, METH_VARARGS, DecimalContext_tanPi_doc},
    {"sin", (PyCFunction)DecimalContext_sin, METH_VARARGS, DecimalContext_sin_doc},
    {"cos", (PyCFunction)DecimalContext_cos, METH_VARARGS, DecimalContext_cos_doc},
    {"tan", (PyCFunction)DecimalContext_tan, METH_VARARGS, DecimalContext_tan_doc},
    {"asin", (PyCFunction)DecimalContext_asin, METH_VARARGS, DecimalContext_asin_doc},
    {"acos", (PyCFunction)DecimalContext_acos, METH_VARARGS, DecimalContext_acos_doc},
    {"atan", (PyCFunction)DecimalContext_atan, METH_VARARGS, DecimalContext_atan_doc},
    {"atan2", (PyCFunction)DecimalContext_atan2, METH_VARARGS, DecimalContext_atan2_doc},
    {"asinPi", (PyCFunction)DecimalContext_asinPi, METH_VARARGS, DecimalContext_asinPi_doc},
    {"acosPi", (PyCFunction)DecimalContext_acosPi, METH_VARARGS, DecimalContext_acosPi_doc},
    {"atanPi", (PyCFunction)DecimalContext_atanPi, METH_VARARGS, DecimalContext_atanPi_doc},
    {"atan2Pi", (PyCFunction)DecimalContext_atan2Pi, METH_VARARGS, DecimalContext_atan2Pi_doc},
    {"pown", (PyCFunction)DecimalContext_pown, METH_VARARGS, DecimalContext_pown_doc},
    {"rootn", (PyCFunction)DecimalContext_rootn, METH_VARARGS, DecimalContext_rootn_doc},
    {"compound", (PyCFunction)DecimalContext_compound, METH_VARARGS, DecimalContext_compound_doc},
    {"quantum_exponent", (PyCFunction)DecimalContext_quantum_exponent, METH_VARARGS, DecimalContext_quantum_exponent_doc},
    {"parse_or_nan", (PyCFunction)DecimalContext_parse_or_nan, METH_VARARGS, DecimalContext_parse_or_nan_doc},
    {"clear_flags", (PyCFunction)DecimalContext_clear_flags, METH_NOARGS, DecimalContext_clear_flags_doc},
    {"copy", (PyCFunction)DecimalContext_copy, METH_NOARGS, DecimalContext_copy_doc},
    {NULL, NULL, 0, NULL}
};


/* localcontext class slots */
static PyObject *LocalContext_new(PyTypeObject *type, PyObject *args, PyObject *kwds) {
    LocalContextObject *self = (LocalContextObject *)PyType_GenericAlloc(type, 0);
    if (self) {
        self->old_ctx = NULL;
        self->new_ctx = NULL;
    }
    return (PyObject *)self;
}

static int LocalContext_init(LocalContextObject *self, PyObject *args, PyObject *kwds) {
    PyObject *ctx = Py_None;
    if (!PyArg_ParseTuple(args, "|O", &ctx)) {
        return -1;
    }
    PyObject *old = get_current_context();
    Py_INCREF(old);
    self->old_ctx = old;
    
    PyObject *new_c;
    if (ctx == Py_None) {
        DecimalContextObject *old_dc = (DecimalContextObject *)old;
        DecimalContextObject *new_dc = (DecimalContextObject *)PyType_GenericAlloc((PyTypeObject *)DecimalContextType, 0);
        if (!new_dc) return -1;
        new_dc->rounding = old_dc->rounding;
        new_dc->flags = old_dc->flags;
        new_dc->traps = old_dc->traps;
        new_c = (PyObject *)new_dc;
    } else {
        if (!Py_IS_TYPE(ctx, (PyTypeObject *)DecimalContextType)) {
            PyErr_SetString(PyExc_TypeError, "expected DecimalContext");
            return -1;
        }
        Py_INCREF(ctx);
        new_c = ctx;
    }
    self->new_ctx = new_c;
    return 0;
}

static void LocalContext_dealloc(LocalContextObject *self) {
    PyTypeObject *tp = Py_TYPE(self);
    Py_XDECREF(self->old_ctx);
    Py_XDECREF(self->new_ctx);
    PyObject_Free(self);
    Py_DECREF(tp);
}

static PyObject *LocalContext_enter(LocalContextObject *self, PyObject *Py_UNUSED(ignored)) {
    PyObject *r = decimal128_setcontext(NULL, self->new_ctx);
    if (r == NULL) {
        return NULL;
    }
    Py_DECREF(r);   /* setcontext returns a new ref to Py_None */
    Py_INCREF(self->new_ctx);
    return self->new_ctx;
}

static PyObject *LocalContext_exit(LocalContextObject *self, PyObject *args) {
    PyObject *r = decimal128_setcontext(NULL, self->old_ctx);
    if (r == NULL) {
        return NULL;
    }
    Py_DECREF(r);   /* setcontext returns a new ref to Py_None */
    Py_RETURN_FALSE;
}

static PyMethodDef LocalContext_methods[] = {
    {"__enter__", (PyCFunction)LocalContext_enter, METH_NOARGS, NULL},
    {"__exit__", (PyCFunction)LocalContext_exit, METH_VARARGS, NULL},
    {NULL, NULL, 0, NULL}
};


/* Finance helper */
static D128 *_to_d128_array(PyObject *cash_flows, int *count_out) {
    Py_ssize_t n = PySequence_Length(cash_flows);
    if (n < 0) {
        PyErr_SetString(PyExc_TypeError, "cash_flows must be a sequence");
        return NULL;
    }
    D128 *arr = (D128 *)malloc((n > 0 ? n : 1) * sizeof(D128));
    if (!arr) {
        PyErr_NoMemory();
        return NULL;
    }
    for (Py_ssize_t i = 0; i < n; i++) {
        PyObject *item = PySequence_GetItem(cash_flows, i);
        if (!item) {
            free(arr);
            return NULL;
        }
        D128 val;
        if (!_vof(item, &val)) {
            Py_DECREF(item);
            free(arr);
            return NULL;
        }
        arr[i] = val;
        Py_DECREF(item);
    }
    *count_out = (int)n;
    return arr;
}

/* Finance Namespace Static Methods */
static PyObject *Finance_simple_interest(PyObject *self, PyObject *args) {
    PyObject *p_obj, *r_obj, *n_obj;
    if (!PyArg_ParseTuple(args, "OOO", &p_obj, &r_obj, &n_obj)) return NULL;
    D128 p, r, n;
    if (!_vof(p_obj, &p) || !_vof(r_obj, &r) || !_vof(n_obj, &n)) return NULL;
    return _wrap(d128_simpleInterest_tte(p, r, n));
}

static PyObject *Finance_compound_interest(PyObject *self, PyObject *args) {
    PyObject *p_obj, *r_obj, *n_obj;
    if (!PyArg_ParseTuple(args, "OOO", &p_obj, &r_obj, &n_obj)) return NULL;
    D128 p, r;
    if (!_vof(p_obj, &p) || !_vof(r_obj, &r)) return NULL;
    long n = PyLong_AsLong(n_obj);
    if (PyErr_Occurred()) return NULL;
    return _wrap(d128_compoundInterest_tte(p, r, (int)n));
}

static PyObject *Finance_effective_annual_rate(PyObject *self, PyObject *args) {
    PyObject *r_obj, *n_obj;
    if (!PyArg_ParseTuple(args, "OO", &r_obj, &n_obj)) return NULL;
    D128 r;
    if (!_vof(r_obj, &r)) return NULL;
    long n = PyLong_AsLong(n_obj);
    if (PyErr_Occurred()) return NULL;
    return _wrap(d128_effectiveAnnualRate_tte(r, (int)n));
}

static PyObject *Finance_mortgage_payment(PyObject *self, PyObject *args) {
    PyObject *p_obj, *r_obj, *n_obj;
    if (!PyArg_ParseTuple(args, "OOO", &p_obj, &r_obj, &n_obj)) return NULL;
    D128 p, r;
    if (!_vof(p_obj, &p) || !_vof(r_obj, &r)) return NULL;
    long n = PyLong_AsLong(n_obj);
    if (PyErr_Occurred()) return NULL;
    return _wrap(d128_mortgagePayment_tte(p, r, (int)n));
}

/* Upper bound on numPayments. Far beyond any real amortization schedule
 * (a century of daily payments is ~36,500), while keeping the count within
 * `int` for the core API and bounding the malloc size and loop index so a
 * large caller-supplied count cannot overflow them into a hang/crash. */
#define MAX_AMORTIZATION_PAYMENTS 100000

static PyObject *Finance_amortization_schedule(PyObject *self, PyObject *args) {
    PyObject *p_obj, *r_obj, *n_obj;
    if (!PyArg_ParseTuple(args, "OOO", &p_obj, &r_obj, &n_obj)) return NULL;
    D128 p, r;
    if (!_vof(p_obj, &p) || !_vof(r_obj, &r)) return NULL;
    long n = PyLong_AsLong(n_obj);
    if (PyErr_Occurred()) return NULL;
    if (n <= 0) return PyList_New(0);
    if (n > MAX_AMORTIZATION_PAYMENTS) {
        PyErr_Format(PyExc_ValueError, "numPayments too large (max %d)", MAX_AMORTIZATION_PAYMENTS);
        return NULL;
    }

    AmortizationRow *rows = (AmortizationRow *)malloc((size_t)n * sizeof(AmortizationRow));
    if (!rows) {
        PyErr_NoMemory();
        return NULL;
    }
    d128_amortizationSchedule_tte(p, r, (int)n, rows);

    PyObject *list = PyList_New(n);
    if (!list) {
        free(rows);
        return NULL;
    }
    for (long i = 0; i < n; i++) {
        PyObject *period_obj = PyLong_FromLong(rows[i].period);
        PyObject *payment_obj = _wrap(rows[i].payment);
        PyObject *interest_obj = _wrap(rows[i].interest);
        PyObject *principal_paid_obj = _wrap(rows[i].principalPaid);
        PyObject *balance_obj = _wrap(rows[i].balance);
        
        PyObject *row = PyObject_CallFunction(AmortizationRowClass, "iOOOO",
                                             rows[i].period, payment_obj, interest_obj,
                                             principal_paid_obj, balance_obj);
        Py_DECREF(period_obj);
        Py_DECREF(payment_obj);
        Py_DECREF(interest_obj);
        Py_DECREF(principal_paid_obj);
        Py_DECREF(balance_obj);
        
        if (!row) {
            Py_DECREF(list);
            free(rows);
            return NULL;
        }
        PyList_SetItem(list, i, row);
    }
    free(rows);
    return list;
}

static PyObject *Finance_present_value_annuity(PyObject *self, PyObject *args) {
    PyObject *p_obj, *r_obj, *n_obj;
    if (!PyArg_ParseTuple(args, "OOO", &p_obj, &r_obj, &n_obj)) return NULL;
    D128 p, r;
    if (!_vof(p_obj, &p) || !_vof(r_obj, &r)) return NULL;
    long n = PyLong_AsLong(n_obj);
    if (PyErr_Occurred()) return NULL;
    return _wrap(d128_presentValueAnnuity_tte(p, r, (int)n));
}

static PyObject *Finance_future_value_annuity(PyObject *self, PyObject *args) {
    PyObject *p_obj, *r_obj, *n_obj;
    if (!PyArg_ParseTuple(args, "OOO", &p_obj, &r_obj, &n_obj)) return NULL;
    D128 p, r;
    if (!_vof(p_obj, &p) || !_vof(r_obj, &r)) return NULL;
    long n = PyLong_AsLong(n_obj);
    if (PyErr_Occurred()) return NULL;
    return _wrap(d128_futureValueAnnuity_tte(p, r, (int)n));
}

static PyObject *Finance_present_value(PyObject *self, PyObject *args) {
    PyObject *f_obj, *r_obj, *n_obj;
    if (!PyArg_ParseTuple(args, "OOO", &f_obj, &r_obj, &n_obj)) return NULL;
    D128 f, r;
    if (!_vof(f_obj, &f) || !_vof(r_obj, &r)) return NULL;
    long n = PyLong_AsLong(n_obj);
    if (PyErr_Occurred()) return NULL;
    return _wrap(d128_presentValue_tte(f, r, (int)n));
}

static PyObject *Finance_future_value(PyObject *self, PyObject *args) {
    PyObject *p_obj, *r_obj, *n_obj;
    if (!PyArg_ParseTuple(args, "OOO", &p_obj, &r_obj, &n_obj)) return NULL;
    D128 p, r;
    if (!_vof(p_obj, &p) || !_vof(r_obj, &r)) return NULL;
    long n = PyLong_AsLong(n_obj);
    if (PyErr_Occurred()) return NULL;
    return _wrap(d128_futureValue_tte(p, r, (int)n));
}

static PyObject *Finance_cagr(PyObject *self, PyObject *args) {
    PyObject *p_obj, *f_obj, *n_obj;
    if (!PyArg_ParseTuple(args, "OOO", &p_obj, &f_obj, &n_obj)) return NULL;
    D128 p, f;
    if (!_vof(p_obj, &p) || !_vof(f_obj, &f)) return NULL;
    long n = PyLong_AsLong(n_obj);
    if (PyErr_Occurred()) return NULL;
    /* Precondition the core asserts via verify()->abort(): both values must be
     * positive (n-th root of a ratio). Check here so a bad call raises a
     * catchable ValueError instead of aborting the interpreter. */
    D128 zero = d128_zero(false, 0);
    if (!d128_isGreater(p, zero)) {
        PyErr_SetString(PyExc_ValueError, "cagr: presentValue must be positive");
        return NULL;
    }
    if (!d128_isGreater(f, zero)) {
        PyErr_SetString(PyExc_ValueError, "cagr: futureValue must be positive");
        return NULL;
    }
    return _wrap(d128_cagr_tte(p, f, (int)n));
}

static PyObject *Finance_npv(PyObject *self, PyObject *args) {
    PyObject *r_obj, *cf_obj;
    if (!PyArg_ParseTuple(args, "OO", &r_obj, &cf_obj)) return NULL;
    D128 r;
    if (!_vof(r_obj, &r)) return NULL;
    int n;
    D128 *arr = _to_d128_array(cf_obj, &n);
    if (!arr) return NULL;
    D128 res = d128_npv_tte(r, arr, n);
    free(arr);
    return _wrap(res);
}

static PyObject *Finance_irr(PyObject *self, PyObject *args) {
    PyObject *cf_obj, *guess_obj, *tol_obj, *max_obj;
    if (!PyArg_ParseTuple(args, "OOOO", &cf_obj, &guess_obj, &tol_obj, &max_obj)) return NULL;
    D128 guess, tol;
    if (!_vof(guess_obj, &guess) || !_vof(tol_obj, &tol)) return NULL;
    long max_iter = PyLong_AsLong(max_obj);
    if (PyErr_Occurred()) return NULL;
    int n;
    D128 *arr = _to_d128_array(cf_obj, &n);
    if (!arr) return NULL;
    /* Core asserts count >= 2 via verify()->abort(); raise instead. */
    if (n < 2) {
        free(arr);
        PyErr_SetString(PyExc_ValueError, "irr: need at least 2 cash flows");
        return NULL;
    }
    D128 r = d128_irr_tte(arr, n, guess, tol, (int)max_iter);
    free(arr);
    PyObject *res = _wrap(r);
    if (d128_isNAN(r)) {
        Py_DECREF(res);
        Py_RETURN_NONE;
    }
    return res;
}

static PyObject *Finance_irr_default(PyObject *self, PyObject *cf_obj) {
    D128 guess = d128_parseOrNaN("0.1");
    D128 tol = d128_parseOrNaN("1e-10");
    int n;
    D128 *arr = _to_d128_array(cf_obj, &n);
    if (!arr) return NULL;
    /* Core asserts count >= 2 via verify()->abort(); raise instead. */
    if (n < 2) {
        free(arr);
        PyErr_SetString(PyExc_ValueError, "irr: need at least 2 cash flows");
        return NULL;
    }
    D128 r = d128_irr_tte(arr, n, guess, tol, 200);
    free(arr);
    PyObject *res = _wrap(r);
    if (d128_isNAN(r)) {
        Py_DECREF(res);
        Py_RETURN_NONE;
    }
    return res;
}

static PyObject *Finance_mirr(PyObject *self, PyObject *args) {
    PyObject *cf_obj, *f_obj, *re_obj;
    if (!PyArg_ParseTuple(args, "OOO", &cf_obj, &f_obj, &re_obj)) return NULL;
    D128 f_rate, re_rate;
    if (!_vof(f_obj, &f_rate) || !_vof(re_obj, &re_rate)) return NULL;
    int n;
    D128 *arr = _to_d128_array(cf_obj, &n);
    if (!arr) return NULL;
    /* Core asserts at least one negative flow via verify()->abort() (else
     * |PV_neg| = 0, divide by zero). Raise a catchable error instead. */
    D128 zero = d128_zero(false, 0);
    int has_negative = 0;
    for (int i = 0; i < n; i++) {
        if (d128_isLess(arr[i], zero)) { has_negative = 1; break; }
    }
    if (!has_negative) {
        free(arr);
        PyErr_SetString(PyExc_ValueError, "mirr: need at least one negative cash flow");
        return NULL;
    }
    D128 res = d128_mirr_tte(arr, n, f_rate, re_rate);
    free(arr);
    return _wrap(res);
}

static PyObject *Finance_init(PyObject *self, PyObject *args, PyObject *kwds) {
    PyErr_SetString(PyExc_TypeError, "Finance is a namespace and cannot be instantiated");
    return NULL;
}

static PyMethodDef Finance_methods[] = {
    {"simple_interest", Finance_simple_interest, METH_VARARGS, Finance_simple_interest_doc},
    {"compound_interest", Finance_compound_interest, METH_VARARGS, Finance_compound_interest_doc},
    {"effective_annual_rate", Finance_effective_annual_rate, METH_VARARGS, Finance_effective_annual_rate_doc},
    {"mortgage_payment", Finance_mortgage_payment, METH_VARARGS, Finance_mortgage_payment_doc},
    {"amortization_schedule", Finance_amortization_schedule, METH_VARARGS, Finance_amortization_schedule_doc},
    {"present_value_annuity", Finance_present_value_annuity, METH_VARARGS, Finance_present_value_annuity_doc},
    {"future_value_annuity", Finance_future_value_annuity, METH_VARARGS, Finance_future_value_annuity_doc},
    {"present_value", Finance_present_value, METH_VARARGS, Finance_present_value_doc},
    {"future_value", Finance_future_value, METH_VARARGS, Finance_future_value_doc},
    {"cagr", Finance_cagr, METH_VARARGS, Finance_cagr_doc},
    {"npv", Finance_npv, METH_VARARGS, Finance_npv_doc},
    {"irr", Finance_irr, METH_VARARGS, Finance_irr_doc},
    {"irr_default", Finance_irr_default, METH_O, Finance_irr_default_doc},
    {"mirr", Finance_mirr, METH_VARARGS, Finance_mirr_doc},
    {NULL, NULL, 0, NULL}
};

/* Module methods */
static PyMethodDef module_methods[] = {
    {"getcontext", decimal128_getcontext, METH_NOARGS, module_getcontext_doc},
    {"setcontext", decimal128_setcontext, METH_O, module_setcontext_doc},
    {"_add_rnd", _add_rnd, METH_VARARGS, NULL},
    {"_subtract_rnd", _subtract_rnd, METH_VARARGS, NULL},
    {"_multiply_rnd", _multiply_rnd, METH_VARARGS, NULL},
    {"_divide_rnd", _divide_rnd, METH_VARARGS, NULL},
    {"_quantize_rnd", _quantize_rnd, METH_VARARGS, NULL},
    {"_rti_rnd", _rti_rnd, METH_VARARGS, NULL},
    {"_toint_rnd", _toint_rnd, METH_VARARGS, NULL},
    {"_touint_rnd", _touint_rnd, METH_VARARGS, NULL},
    {"_sqrt_rnd", _sqrt_rnd, METH_VARARGS, NULL},
    {"_square_rnd", _square_rnd, METH_VARARGS, NULL},
    {"_fma_rnd", _fma_rnd, METH_VARARGS, NULL},
    {"_exp_rnd", _exp_rnd, METH_VARARGS, NULL},
    {"_exp2_rnd", _exp2_rnd, METH_VARARGS, NULL},
    {"_exp10_rnd", _exp10_rnd, METH_VARARGS, NULL},
    {"_log_rnd", _log_rnd, METH_VARARGS, NULL},
    {"_log2_rnd", _log2_rnd, METH_VARARGS, NULL},
    {"_log10_rnd", _log10_rnd, METH_VARARGS, NULL},
    {"_logp1_rnd", _logp1_rnd, METH_VARARGS, NULL},
    {"_log2p1_rnd", _log2p1_rnd, METH_VARARGS, NULL},
    {"_log10p1_rnd", _log10p1_rnd, METH_VARARGS, NULL},
    {"_expm1_rnd", _expm1_rnd, METH_VARARGS, NULL},
    {"_exp2m1_rnd", _exp2m1_rnd, METH_VARARGS, NULL},
    {"_exp10m1_rnd", _exp10m1_rnd, METH_VARARGS, NULL},
    {"_rSqrt_rnd", _rSqrt_rnd, METH_VARARGS, NULL},
    {"_hypot_rnd", _hypot_rnd, METH_VARARGS, NULL},
    {"_pow_rnd", _pow_rnd, METH_VARARGS, NULL},
    {"_powr_rnd", _powr_rnd, METH_VARARGS, NULL},
    {"_sinh_rnd", _sinh_rnd, METH_VARARGS, NULL},
    {"_cosh_rnd", _cosh_rnd, METH_VARARGS, NULL},
    {"_tanh_rnd", _tanh_rnd, METH_VARARGS, NULL},
    {"_asinh_rnd", _asinh_rnd, METH_VARARGS, NULL},
    {"_acosh_rnd", _acosh_rnd, METH_VARARGS, NULL},
    {"_atanh_rnd", _atanh_rnd, METH_VARARGS, NULL},
    {"_sinPi_rnd", _sinPi_rnd, METH_VARARGS, NULL},
    {"_cosPi_rnd", _cosPi_rnd, METH_VARARGS, NULL},
    {"_tanPi_rnd", _tanPi_rnd, METH_VARARGS, NULL},
    {"_sin_rnd", _sin_rnd, METH_VARARGS, NULL},
    {"_cos_rnd", _cos_rnd, METH_VARARGS, NULL},
    {"_tan_rnd", _tan_rnd, METH_VARARGS, NULL},
    {"_asin_rnd", _asin_rnd, METH_VARARGS, NULL},
    {"_acos_rnd", _acos_rnd, METH_VARARGS, NULL},
    {"_atan_rnd", _atan_rnd, METH_VARARGS, NULL},
    {"_atan2_rnd", _atan2_rnd, METH_VARARGS, NULL},
    {"_asinPi_rnd", _asinPi_rnd, METH_VARARGS, NULL},
    {"_acosPi_rnd", _acosPi_rnd, METH_VARARGS, NULL},
    {"_atanPi_rnd", _atanPi_rnd, METH_VARARGS, NULL},
    {"_atan2Pi_rnd", _atan2Pi_rnd, METH_VARARGS, NULL},
    {"_pown_rnd", _pown_rnd, METH_VARARGS, NULL},
    {"_rootn_rnd", _rootn_rnd, METH_VARARGS, NULL},
    {"_compound_rnd", _compound_rnd, METH_VARARGS, NULL},
    {NULL, NULL, 0, NULL}
};

/* Slots and specs for dynamic type initialization (Limited API compliant) */
static PyType_Slot Decimal128_slots[] = {
    {Py_tp_doc, (void *)Decimal128_type_doc},
    {Py_tp_new, Decimal128_new},
    {Py_tp_init, Decimal128_init},
    {Py_tp_dealloc, Decimal128_dealloc},
    {Py_tp_repr, Decimal128_repr},
    {Py_tp_str, Decimal128_str},
    {Py_tp_methods, Decimal128_methods},
    {Py_tp_getset, Decimal128_getset},
    {Py_tp_richcompare, Decimal128_richcmp},
    {Py_tp_hash, Decimal128_hash},
    {Py_nb_add, Decimal128_add},
    {Py_nb_subtract, Decimal128_sub},
    {Py_nb_multiply, Decimal128_mul},
    {Py_nb_true_divide, Decimal128_div},
    {Py_nb_remainder, Decimal128_mod},
    {Py_nb_negative, Decimal128_neg},
    {Py_nb_positive, Decimal128_pos},
    {Py_nb_absolute, Decimal128_abs_slot},
    {Py_nb_power, Decimal128_pow_slot},
    {Py_nb_int, Decimal128_int},
    {0, NULL}
};

static PyType_Spec Decimal128_spec = {
    "decimal128._decimal128.Decimal128",
    sizeof(Decimal128Object),
    0,
    Py_TPFLAGS_DEFAULT,
    Decimal128_slots
};

static PyType_Slot DecimalContext_slots[] = {
    {Py_tp_doc, (void *)DecimalContext_type_doc},
    {Py_tp_new, DecimalContext_new},
    {Py_tp_init, DecimalContext_init},
    {Py_tp_repr, DecimalContext_repr},
    {Py_tp_methods, DecimalContext_methods},
    {Py_tp_getset, DecimalContext_getset},
    {0, NULL}
};

static PyType_Spec DecimalContext_spec = {
    "decimal128._decimal128.DecimalContext",
    sizeof(DecimalContextObject),
    0,
    Py_TPFLAGS_DEFAULT,
    DecimalContext_slots
};

static PyType_Slot LocalContext_slots[] = {
    {Py_tp_doc, (void *)localcontext_type_doc},
    {Py_tp_new, LocalContext_new},
    {Py_tp_init, LocalContext_init},
    {Py_tp_dealloc, LocalContext_dealloc},
    {Py_tp_methods, LocalContext_methods},
    {0, NULL}
};

static PyType_Spec LocalContext_spec = {
    "decimal128._decimal128.localcontext",
    sizeof(LocalContextObject),
    0,
    Py_TPFLAGS_DEFAULT,
    LocalContext_slots
};

/* Module definition */
static struct PyModuleDef _decimal128_module_def = {
    PyModuleDef_HEAD_INIT
};

PyMODINIT_FUNC PyInit__decimal128(void) {
    PyObject *m;
    
    _decimal128_module_def.m_name = "_decimal128";
    _decimal128_module_def.m_doc = "decimal128 core C extension module";
    _decimal128_module_def.m_size = -1;
    _decimal128_module_def.m_methods = module_methods;

    m = PyModule_Create(&_decimal128_module_def);
    if (!m) return NULL;

    Decimal128Type = PyType_FromSpec(&Decimal128_spec);
    if (!Decimal128Type) return NULL;
    DecimalContextType = PyType_FromSpec(&DecimalContext_spec);
    if (!DecimalContextType) return NULL;
    LocalContextType = PyType_FromSpec(&LocalContext_spec);
    if (!LocalContextType) return NULL;

    /* Create enums dynamically */
    PyObject *enum_mod = PyImport_ImportModule("enum");
    if (!enum_mod) return NULL;
    PyObject *IntEnum = PyObject_GetAttrString(enum_mod, "IntEnum");
    PyObject *IntFlag = PyObject_GetAttrString(enum_mod, "IntFlag");
    
    RoundingClass = make_enum(m, IntEnum, "Rounding", Rounding_members, Rounding_type_doc);
    DecimalFlagsClass = make_enum(m, IntFlag, "DecimalFlags", DecimalFlags_members, DecimalFlags_type_doc);
    DecimalComparisonClass = make_enum(m, IntEnum, "DecimalComparison", DecimalComparison_members,
                                       DecimalComparison_type_doc);
    DecimalClassClass = make_enum(m, IntEnum, "DecimalClass", DecimalClass_members, DecimalClass_type_doc);
    DecimalStyleClass = make_enum(m, IntEnum, "DecimalStyle", DecimalStyle_members, DecimalStyle_type_doc);
    if (!RoundingClass || !DecimalFlagsClass || !DecimalComparisonClass || !DecimalClassClass
        || !DecimalStyleClass) return NULL;

    Py_DECREF(enum_mod);
    Py_DECREF(IntEnum);
    Py_DECREF(IntFlag);

    /* AmortizationRow NamedTuple */
    PyObject *collections_mod = PyImport_ImportModule("collections");
    if (!collections_mod) return NULL;
    PyObject *namedtuple_func = PyObject_GetAttrString(collections_mod, "namedtuple");
    PyObject *fields_list = PyList_New(0);
    for (const FieldDoc *fd = AmortizationRow_fields; fd->name != NULL; fd++) {
        PyObject *s = PyUnicode_FromString(fd->name);
        PyList_Append(fields_list, s);
        Py_DECREF(s);
    }
    PyObject *nt_args = PyTuple_Pack(2, PyUnicode_FromString("AmortizationRow"), fields_list);
    AmortizationRowClass = PyObject_CallObject(namedtuple_func, nt_args);
    Py_DECREF(collections_mod);
    Py_DECREF(namedtuple_func);
    Py_DECREF(fields_list);
    Py_DECREF(nt_args);
    if (!AmortizationRowClass) return NULL;
    if (set_doc(AmortizationRowClass, AmortizationRow_type_doc) < 0) return NULL;
    for (const FieldDoc *fd = AmortizationRow_fields; fd->name != NULL; fd++) {
        PyObject *field = PyObject_GetAttrString(AmortizationRowClass, fd->name);
        if (!field || set_doc(field, fd->doc) < 0) { Py_XDECREF(field); return NULL; }
        Py_DECREF(field);
    }
    PyModule_AddObject(m, "AmortizationRow", AmortizationRowClass);

    /* Exceptions */
    DecimalException = PyErr_NewExceptionWithDoc("decimal128.DecimalException", DecimalException_type_doc, PyExc_ArithmeticError, NULL);
    InvalidOperation = PyErr_NewExceptionWithDoc("decimal128.InvalidOperation", InvalidOperation_type_doc, DecimalException, NULL);
    PyObject *dbz_bases = PyTuple_Pack(2, DecimalException, PyExc_ZeroDivisionError);
    DivisionByZero = PyErr_NewExceptionWithDoc("decimal128.DivisionByZero", DivisionByZero_type_doc, dbz_bases, NULL);
    Py_DECREF(dbz_bases);
    Overflow = PyErr_NewExceptionWithDoc("decimal128.Overflow", Overflow_type_doc, DecimalException, NULL);
    Underflow = PyErr_NewExceptionWithDoc("decimal128.Underflow", Underflow_type_doc, DecimalException, NULL);
    Inexact = PyErr_NewExceptionWithDoc("decimal128.Inexact", Inexact_type_doc, DecimalException, NULL);

    PyModule_AddObject(m, "DecimalException", DecimalException);
    PyModule_AddObject(m, "InvalidOperation", InvalidOperation);
    PyModule_AddObject(m, "DivisionByZero", DivisionByZero);
    PyModule_AddObject(m, "Overflow", Overflow);
    PyModule_AddObject(m, "Underflow", Underflow);
    PyModule_AddObject(m, "Inexact", Inexact);

    /* Finance Object (Namespace) */
    PyObject *finance_dict = PyDict_New();
    for (PyMethodDef *def = Finance_methods; def->ml_name != NULL; def++) {
        PyObject *func = PyCFunction_New(def, NULL);
        PyDict_SetItemString(finance_dict, def->ml_name, func);
        Py_DECREF(func);
    }
    static PyMethodDef Finance_init_def = {"__init__", (PyCFunction)Finance_init, METH_VARARGS | METH_KEYWORDS, NULL};
    PyObject *init_func = PyCFunction_New(&Finance_init_def, NULL);
    PyDict_SetItemString(finance_dict, "__init__", init_func);
    Py_DECREF(init_func);
    PyObject *finance_doc = PyUnicode_FromString(Finance_type_doc);
    PyDict_SetItemString(finance_dict, "__doc__", finance_doc);
    Py_DECREF(finance_doc);

    PyObject *finance_type_args = PyTuple_Pack(3, PyUnicode_FromString("Finance"), PyTuple_New(0), finance_dict);
    PyObject *FinanceClass = PyObject_CallObject((PyObject *)&PyType_Type, finance_type_args);
    Py_DECREF(finance_dict);
    Py_DECREF(finance_type_args);
    PyModule_AddObject(m, "Finance", FinanceClass);

    /* Add types to module */
    Py_INCREF(Decimal128Type);
    PyModule_AddObject(m, "Decimal128", Decimal128Type);
    Py_INCREF(DecimalContextType);
    PyModule_AddObject(m, "DecimalContext", DecimalContextType);
    Py_INCREF(LocalContextType);
    PyModule_AddObject(m, "localcontext", LocalContextType);

    /* Initialize threading.local */
    PyObject *threading_mod = PyImport_ImportModule("threading");
    if (threading_mod) {
        PyObject *local_class = PyObject_GetAttrString(threading_mod, "local");
        if (local_class) {
            threading_local_ctx = PyObject_CallObject(local_class, NULL);
            Py_DECREF(local_class);
        }
        Py_DECREF(threading_mod);
    }

    /* Initialize default context. Fatal if it fails: get_current_context()
     * falls back to it and returns it as a guaranteed-non-NULL borrowed ref, so
     * a NULL here would crash at runtime far from import. Fail the import
     * cleanly (the OOM error is already set) instead. */
    default_context = PyType_GenericAlloc((PyTypeObject *)DecimalContextType, 0);
    if (!default_context) return NULL;
    ((DecimalContextObject *)default_context)->rounding = 0;
    ((DecimalContextObject *)default_context)->flags = 0;
    ((DecimalContextObject *)default_context)->traps = (1 << 0) | (1 << 1) | (1 << 2);

    return m;
}
