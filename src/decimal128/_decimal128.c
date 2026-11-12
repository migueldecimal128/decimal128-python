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

static PyObject *Decimal128_strip_trailing_zeros(Decimal128Object *self, PyObject *Py_UNUSED(ignored)) {
    return _wrap(d128_stripTrailingZeros(self->_v, 34));
}

UNARY_OP_TTE(sqrt, d128_sqrt_tte)
UNARY_OP_TTE(square, d128_square_tte)
UNARY_OP_TTE(exp, d128_exp_tte)
UNARY_OP_TTE(exp10, d128_exp10_tte)
UNARY_OP_TTE(ln, d128_ln_tte)
UNARY_OP_TTE(log10, d128_log10_tte)
UNARY_OP_TTE(lnp1, d128_lnp1_tte)
UNARY_OP_TTE(log2p1, d128_log2p1_tte)
UNARY_OP_TTE(log10p1, d128_log10p1_tte)
UNARY_OP_TTE(expm1, d128_expm1_tte)
UNARY_OP_TTE(exp10m1, d128_exp10m1_tte)
BINARY_OP_TTE(pow, d128_pow_tte)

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
    else return d128_toInt64TiesToEven_ctxnull(x, NULL);
}

static int64_t _toint_dispatch_ctx(int rnd, D128 x, Context *c) {
    if (rnd == 1) return d128_toInt64TiesToAway_ctxnull(x, c);
    else if (rnd == 2) return d128_toInt64TowardZero_ctxnull(x, c);
    else if (rnd == 3) return d128_toInt64TowardPositive_ctxnull(x, c);
    else if (rnd == 4) return d128_toInt64TowardNegative_ctxnull(x, c);
    else return d128_toInt64TiesToEven_ctxnull(x, c);
}

static int64_t _toint_signal_dispatch(int rnd, D128 x, Context *c) {
    if (rnd == 1) return d128_toInt64TiesToAwaySignalInexact_ctxnull(x, c);
    else if (rnd == 2) return d128_toInt64TowardZeroSignalInexact_ctxnull(x, c);
    else if (rnd == 3) return d128_toInt64TowardPositiveSignalInexact_ctxnull(x, c);
    else if (rnd == 4) return d128_toInt64TowardNegativeSignalInexact_ctxnull(x, c);
    else return d128_toInt64TiesToEvenSignalInexact_ctxnull(x, c);
}

/* Directed unsigned conversion helpers (mirror of the signed _toint_* family) */
static uint64_t _touint_dispatch(int rnd, D128 x) {
    if (rnd == 1) return d128_toUInt64TiesToAway_ctxnull(x, NULL);
    else if (rnd == 2) return d128_toUInt64TowardZero_ctxnull(x, NULL);
    else if (rnd == 3) return d128_toUInt64TowardPositive_ctxnull(x, NULL);
    else if (rnd == 4) return d128_toUInt64TowardNegative_ctxnull(x, NULL);
    else return d128_toUInt64TiesToEven_ctxnull(x, NULL);
}

static uint64_t _touint_dispatch_ctx(int rnd, D128 x, Context *c) {
    if (rnd == 1) return d128_toUInt64TiesToAway_ctxnull(x, c);
    else if (rnd == 2) return d128_toUInt64TowardZero_ctxnull(x, c);
    else if (rnd == 3) return d128_toUInt64TowardPositive_ctxnull(x, c);
    else if (rnd == 4) return d128_toUInt64TowardNegative_ctxnull(x, c);
    else return d128_toUInt64TiesToEven_ctxnull(x, c);
}

static uint64_t _touint_signal_dispatch(int rnd, D128 x, Context *c) {
    if (rnd == 1) return d128_toUInt64TiesToAwaySignalInexact_ctxnull(x, c);
    else if (rnd == 2) return d128_toUInt64TowardZeroSignalInexact_ctxnull(x, c);
    else if (rnd == 3) return d128_toUInt64TowardPositiveSignalInexact_ctxnull(x, c);
    else if (rnd == 4) return d128_toUInt64TowardNegativeSignalInexact_ctxnull(x, c);
    else return d128_toUInt64TiesToEvenSignalInexact_ctxnull(x, c);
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
UNARY_RND(exp10, d128_exp10_rnd)
UNARY_RND(ln, d128_ln_rnd)
UNARY_RND(log10, d128_log10_rnd)
UNARY_RND(lnp1, d128_lnp1_rnd)
UNARY_RND(log2p1, d128_log2p1_rnd)
UNARY_RND(log10p1, d128_log10p1_rnd)
UNARY_RND(expm1, d128_expm1_rnd)
UNARY_RND(exp10m1, d128_exp10m1_rnd)
BINARY_RND(pow, d128_pow_rnd)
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

/* Method Tables */
/* The documented accuracy gap of the transcendentals (D48CWorkOrder.md C-9; the
 * sentence every port's wrapper carries): docstring of exp, exp10, ln, log10,
 * pow, pown and rootn on Decimal128 and DecimalContext (Rounding: __init__.py). */
PyDoc_STRVAR(transcendental_gap_doc,
    "Correctly rounded, except that for arguments very close to 1 (for `exp` and `exp10`, very close to 0) the result can be 1 ulp off, almost always in a directed rounding mode (CrossPlatformArchitecture.md, \"Transcendental accuracy\").");

/* lnp1 / log2p1 / log10p1 / expm1 / exp10m1 (LogP1ExpM1WorkOrder.md): accurate for x
 * near 0, with their own form of the gap sentence. */
PyDoc_STRVAR(near_one_gap_doc,
    "Correctly rounded, except that a result very close to a rounding boundary can be 1 ulp off in a directed rounding mode (CrossPlatformArchitecture.md, \"Transcendental accuracy\").");

static PyMethodDef Decimal128_methods[] = {
    {"compare", (PyCFunction)Decimal128_compare, METH_O, NULL},
    {"total_ordering", (PyCFunction)Decimal128_total_ordering, METH_O, NULL},
    {"total_magnitude_ordering", (PyCFunction)Decimal128_total_magnitude_ordering, METH_O, NULL},
    {"is_totally_ordered_below_or_equal_to", (PyCFunction)Decimal128_is_totally_ordered_below_or_equal_to, METH_O, NULL},
    {"is_totally_ordered_by_magnitude_below_or_equal_to", (PyCFunction)Decimal128_is_totally_ordered_by_magnitude_below_or_equal_to, METH_O, NULL},
    {"copy_sign", (PyCFunction)Decimal128_copy_sign, METH_O, NULL},
    {"remainder_near", (PyCFunction)Decimal128_remainder_near, METH_O, NULL},
    {"remainder_trunc", (PyCFunction)Decimal128_remainder_trunc, METH_O, NULL},
    {"same_quantum", (PyCFunction)Decimal128_same_quantum, METH_O, NULL},
    {"quantum_exponent", (PyCFunction)Decimal128_quantum_exponent, METH_NOARGS, NULL},
    {"next_up", (PyCFunction)Decimal128_next_up, METH_NOARGS, NULL},
    {"next_down", (PyCFunction)Decimal128_next_down, METH_NOARGS, NULL},
    {"round_to_integral", (PyCFunction)Decimal128_round_to_integral, METH_NOARGS, NULL},
    {"quantize", (PyCFunction)Decimal128_quantize, METH_O, NULL},
    {"logb", (PyCFunction)Decimal128_logb, METH_NOARGS, NULL},
    {"scaleb", (PyCFunction)Decimal128_scaleb, METH_VARARGS, NULL},
    {"strip_trailing_zeros", (PyCFunction)Decimal128_strip_trailing_zeros, METH_NOARGS, NULL},
    {"sqrt", (PyCFunction)Decimal128_sqrt, METH_NOARGS, NULL},
    {"square", (PyCFunction)Decimal128_square, METH_NOARGS, NULL},
    {"fma", (PyCFunction)Decimal128_fma, METH_VARARGS, NULL},
    {"exp", (PyCFunction)Decimal128_exp, METH_NOARGS, transcendental_gap_doc},
    {"exp10", (PyCFunction)Decimal128_exp10, METH_NOARGS, transcendental_gap_doc},
    {"ln", (PyCFunction)Decimal128_ln, METH_NOARGS, transcendental_gap_doc},
    {"log10", (PyCFunction)Decimal128_log10, METH_NOARGS, transcendental_gap_doc},
    {"lnp1", (PyCFunction)Decimal128_lnp1, METH_NOARGS, near_one_gap_doc},
    {"log2p1", (PyCFunction)Decimal128_log2p1, METH_NOARGS, near_one_gap_doc},
    {"log10p1", (PyCFunction)Decimal128_log10p1, METH_NOARGS, near_one_gap_doc},
    {"expm1", (PyCFunction)Decimal128_expm1, METH_NOARGS, near_one_gap_doc},
    {"exp10m1", (PyCFunction)Decimal128_exp10m1, METH_NOARGS, near_one_gap_doc},
    {"pow", (PyCFunction)Decimal128_pow, METH_O, transcendental_gap_doc},
    {"pown", (PyCFunction)Decimal128_pown, METH_VARARGS, transcendental_gap_doc},
    {"rootn", (PyCFunction)Decimal128_rootn, METH_VARARGS, transcendental_gap_doc},
    {"compound", (PyCFunction)Decimal128_compound, METH_VARARGS, NULL},
    {"to_string", (PyCFunction)Decimal128_to_string, METH_VARARGS, NULL},
    {"to_bid128", (PyCFunction)Decimal128_to_bid128, METH_NOARGS, NULL},
    {"to_dpd128", (PyCFunction)Decimal128_to_dpd128, METH_NOARGS, NULL},
    {"to_int64", (PyCFunction)Decimal128_to_int64, METH_NOARGS, NULL},
    {"to_uint64", (PyCFunction)Decimal128_to_uint64, METH_NOARGS, NULL},
    {"__format__", (PyCFunction)Decimal128_format, METH_VARARGS, NULL},
    
    /* Static methods */
    {"parse", (PyCFunction)Decimal128_parse, METH_VARARGS | METH_STATIC, NULL},
    {"parse_or_nan", (PyCFunction)Decimal128_parse_or_nan, METH_VARARGS | METH_STATIC, NULL},
    {"minimum", (PyCFunction)Decimal128_minimum, METH_VARARGS | METH_STATIC, NULL},
    {"maximum", (PyCFunction)Decimal128_maximum, METH_VARARGS | METH_STATIC, NULL},
    {"minimum_number", (PyCFunction)Decimal128_minimum_number, METH_VARARGS | METH_STATIC, NULL},
    {"maximum_number", (PyCFunction)Decimal128_maximum_number, METH_VARARGS | METH_STATIC, NULL},
    {"minimum_magnitude", (PyCFunction)Decimal128_minimum_magnitude, METH_VARARGS | METH_STATIC, NULL},
    {"maximum_magnitude", (PyCFunction)Decimal128_maximum_magnitude, METH_VARARGS | METH_STATIC, NULL},
    {"minimum_magnitude_number", (PyCFunction)Decimal128_minimum_magnitude_number, METH_VARARGS | METH_STATIC, NULL},
    {"maximum_magnitude_number", (PyCFunction)Decimal128_maximum_magnitude_number, METH_VARARGS | METH_STATIC, NULL},
    
    /* Class methods */
    {"from_bid128", (PyCFunction)Decimal128_from_bid128, METH_O | METH_CLASS, NULL},
    {"from_bid64", (PyCFunction)Decimal128_from_bid64, METH_O | METH_CLASS, NULL},
    {"from_dpd128", (PyCFunction)Decimal128_from_dpd128, METH_O | METH_CLASS, NULL},
    {"from_dpd64", (PyCFunction)Decimal128_from_dpd64, METH_O | METH_CLASS, NULL},
    {NULL, NULL, 0, NULL}
};

static PyGetSetDef Decimal128_getset[] = {
    {"is_nan", (getter)Decimal128_is_nan, NULL, NULL, NULL},
    {"is_signaling_nan", (getter)Decimal128_is_signaling_nan, NULL, NULL, NULL},
    {"is_finite", (getter)Decimal128_is_finite, NULL, NULL, NULL},
    {"is_infinite", (getter)Decimal128_is_infinite, NULL, NULL, NULL},
    {"is_zero", (getter)Decimal128_is_zero, NULL, NULL, NULL},
    {"is_normal", (getter)Decimal128_is_normal, NULL, NULL, NULL},
    {"is_subnormal", (getter)Decimal128_is_subnormal, NULL, NULL, NULL},
    {"is_canonical", (getter)Decimal128_is_canonical, NULL, NULL, NULL},
    {"is_negative", (getter)Decimal128_is_negative, NULL, NULL, NULL},
    {"fits_int64", (getter)Decimal128_fits_int64, NULL, NULL, NULL},
    {"fits_uint64", (getter)Decimal128_fits_uint64, NULL, NULL, NULL},
    {"decimal_class", (getter)Decimal128_decimal_class, NULL, NULL, NULL},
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
    {"rounding", (getter)DecimalContext_get_rounding, (setter)DecimalContext_set_rounding, NULL, NULL},
    {"flags", (getter)DecimalContext_get_flags, (setter)DecimalContext_set_flags, NULL, NULL},
    {"traps", (getter)DecimalContext_get_traps, (setter)DecimalContext_set_traps, NULL, NULL},
    {"raised_flags", (getter)DecimalContext_get_raised_flags, NULL, NULL, NULL},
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

CTX_UNOP(exp, d128_exp_ctx)
CTX_UNOP(exp10, d128_exp10_ctx)
CTX_UNOP(ln, d128_ln_ctx)
CTX_UNOP(log10, d128_log10_ctx)
CTX_UNOP(lnp1, d128_lnp1_ctx)
CTX_UNOP(log2p1, d128_log2p1_ctx)
CTX_UNOP(log10p1, d128_log10p1_ctx)
CTX_UNOP(expm1, d128_expm1_ctx)
CTX_UNOP(exp10m1, d128_exp10m1_ctx)
CTX_BINOP(pow, d128_pow_ctx)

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
    {"add", (PyCFunction)DecimalContext_add, METH_VARARGS, NULL},
    {"subtract", (PyCFunction)DecimalContext_subtract, METH_VARARGS, NULL},
    {"multiply", (PyCFunction)DecimalContext_multiply, METH_VARARGS, NULL},
    {"divide", (PyCFunction)DecimalContext_divide, METH_VARARGS, NULL},
    {"fma", (PyCFunction)DecimalContext_fma, METH_VARARGS, NULL},
    {"square_root", (PyCFunction)DecimalContext_square_root, METH_VARARGS, NULL},
    {"square", (PyCFunction)DecimalContext_square, METH_VARARGS, NULL},
    {"integer_divide", (PyCFunction)DecimalContext_integer_divide, METH_VARARGS, NULL},
    {"remainder_trunc", (PyCFunction)DecimalContext_remainder_trunc, METH_VARARGS, NULL},
    {"remainder_near", (PyCFunction)DecimalContext_remainder_near, METH_VARARGS, NULL},
    {"compare", (PyCFunction)DecimalContext_compare, METH_VARARGS, NULL},
    {"compare_signaling", (PyCFunction)DecimalContext_compare_signaling, METH_VARARGS, NULL},
    {"minimum", (PyCFunction)DecimalContext_minimum, METH_VARARGS, NULL},
    {"maximum", (PyCFunction)DecimalContext_maximum, METH_VARARGS, NULL},
    {"minimum_number", (PyCFunction)DecimalContext_minimum_number, METH_VARARGS, NULL},
    {"maximum_number", (PyCFunction)DecimalContext_maximum_number, METH_VARARGS, NULL},
    {"minimum_magnitude", (PyCFunction)DecimalContext_minimum_magnitude, METH_VARARGS, NULL},
    {"maximum_magnitude", (PyCFunction)DecimalContext_maximum_magnitude, METH_VARARGS, NULL},
    {"minimum_magnitude_number", (PyCFunction)DecimalContext_minimum_magnitude_number, METH_VARARGS, NULL},
    {"maximum_magnitude_number", (PyCFunction)DecimalContext_maximum_magnitude_number, METH_VARARGS, NULL},
    {"round_to_integral", (PyCFunction)DecimalContext_round_to_integral, METH_VARARGS, NULL},
    {"convert_to_integer", (PyCFunction)DecimalContext_convert_to_integer, METH_VARARGS, NULL},
    {"convert_to_integer_signaling_inexact", (PyCFunction)DecimalContext_convert_to_integer_signaling_inexact, METH_VARARGS, NULL},
    {"convert_to_unsigned_integer", (PyCFunction)DecimalContext_convert_to_unsigned_integer, METH_VARARGS, NULL},
    {"convert_to_unsigned_integer_signaling_inexact", (PyCFunction)DecimalContext_convert_to_unsigned_integer_signaling_inexact, METH_VARARGS, NULL},
    {"quantize", (PyCFunction)DecimalContext_quantize, METH_VARARGS, NULL},
    {"strip_trailing_zeros", (PyCFunction)DecimalContext_strip_trailing_zeros, METH_VARARGS, NULL},
    {"logb", (PyCFunction)DecimalContext_logb, METH_VARARGS, NULL},
    {"scaleb", (PyCFunction)DecimalContext_scaleb, METH_VARARGS, NULL},
    {"exp", (PyCFunction)DecimalContext_exp, METH_VARARGS, transcendental_gap_doc},
    {"exp10", (PyCFunction)DecimalContext_exp10, METH_VARARGS, transcendental_gap_doc},
    {"ln", (PyCFunction)DecimalContext_ln, METH_VARARGS, transcendental_gap_doc},
    {"log10", (PyCFunction)DecimalContext_log10, METH_VARARGS, transcendental_gap_doc},
    {"lnp1", (PyCFunction)DecimalContext_lnp1, METH_VARARGS, near_one_gap_doc},
    {"log2p1", (PyCFunction)DecimalContext_log2p1, METH_VARARGS, near_one_gap_doc},
    {"log10p1", (PyCFunction)DecimalContext_log10p1, METH_VARARGS, near_one_gap_doc},
    {"expm1", (PyCFunction)DecimalContext_expm1, METH_VARARGS, near_one_gap_doc},
    {"exp10m1", (PyCFunction)DecimalContext_exp10m1, METH_VARARGS, near_one_gap_doc},
    {"pow", (PyCFunction)DecimalContext_pow, METH_VARARGS, transcendental_gap_doc},
    {"pown", (PyCFunction)DecimalContext_pown, METH_VARARGS, transcendental_gap_doc},
    {"rootn", (PyCFunction)DecimalContext_rootn, METH_VARARGS, transcendental_gap_doc},
    {"compound", (PyCFunction)DecimalContext_compound, METH_VARARGS, NULL},
    {"quantum_exponent", (PyCFunction)DecimalContext_quantum_exponent, METH_VARARGS, NULL},
    {"parse_or_nan", (PyCFunction)DecimalContext_parse_or_nan, METH_VARARGS, NULL},
    {"clear_flags", (PyCFunction)DecimalContext_clear_flags, METH_NOARGS, NULL},
    {"copy", (PyCFunction)DecimalContext_copy, METH_NOARGS, NULL},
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
    {"simple_interest", Finance_simple_interest, METH_VARARGS, NULL},
    {"compound_interest", Finance_compound_interest, METH_VARARGS, NULL},
    {"effective_annual_rate", Finance_effective_annual_rate, METH_VARARGS, NULL},
    {"mortgage_payment", Finance_mortgage_payment, METH_VARARGS, NULL},
    {"amortization_schedule", Finance_amortization_schedule, METH_VARARGS, NULL},
    {"present_value_annuity", Finance_present_value_annuity, METH_VARARGS, NULL},
    {"future_value_annuity", Finance_future_value_annuity, METH_VARARGS, NULL},
    {"present_value", Finance_present_value, METH_VARARGS, NULL},
    {"future_value", Finance_future_value, METH_VARARGS, NULL},
    {"cagr", Finance_cagr, METH_VARARGS, NULL},
    {"npv", Finance_npv, METH_VARARGS, NULL},
    {"irr", Finance_irr, METH_VARARGS, NULL},
    {"irr_default", Finance_irr_default, METH_O, NULL},
    {"mirr", Finance_mirr, METH_VARARGS, NULL},
    {NULL, NULL, 0, NULL}
};

/* Module methods */
static PyMethodDef module_methods[] = {
    {"getcontext", decimal128_getcontext, METH_NOARGS, "get thread-local context"},
    {"setcontext", decimal128_setcontext, METH_O, "set thread-local context"},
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
    {"_exp10_rnd", _exp10_rnd, METH_VARARGS, NULL},
    {"_ln_rnd", _ln_rnd, METH_VARARGS, NULL},
    {"_log10_rnd", _log10_rnd, METH_VARARGS, NULL},
    {"_lnp1_rnd", _lnp1_rnd, METH_VARARGS, NULL},
    {"_log2p1_rnd", _log2p1_rnd, METH_VARARGS, NULL},
    {"_log10p1_rnd", _log10p1_rnd, METH_VARARGS, NULL},
    {"_expm1_rnd", _expm1_rnd, METH_VARARGS, NULL},
    {"_exp10m1_rnd", _exp10m1_rnd, METH_VARARGS, NULL},
    {"_pow_rnd", _pow_rnd, METH_VARARGS, NULL},
    {"_pown_rnd", _pown_rnd, METH_VARARGS, NULL},
    {"_rootn_rnd", _rootn_rnd, METH_VARARGS, NULL},
    {"_compound_rnd", _compound_rnd, METH_VARARGS, NULL},
    {NULL, NULL, 0, NULL}
};

/* Slots and specs for dynamic type initialization (Limited API compliant) */
static PyType_Slot Decimal128_slots[] = {
    {Py_tp_new, Decimal128_new},
    {Py_tp_init, Decimal128_init},
    {Py_tp_dealloc, Decimal128_dealloc},
    {Py_tp_repr, Decimal128_repr},
    {Py_tp_str, Decimal128_str},
    {Py_tp_methods, Decimal128_methods},
    {Py_tp_getset, Decimal128_getset},
    {Py_tp_richcompare, Decimal128_richcmp},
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
    
    /* Rounding enum */
    PyObject *rounding_dict = PyDict_New();
    PyDict_SetItemString(rounding_dict, "TIES_TO_EVEN", PyLong_FromLong(0));
    PyDict_SetItemString(rounding_dict, "TIES_TO_AWAY", PyLong_FromLong(1));
    PyDict_SetItemString(rounding_dict, "TOWARD_ZERO", PyLong_FromLong(2));
    PyDict_SetItemString(rounding_dict, "TOWARD_POSITIVE", PyLong_FromLong(3));
    PyDict_SetItemString(rounding_dict, "TOWARD_NEGATIVE", PyLong_FromLong(4));
    PyObject *rounding_args = PyTuple_Pack(2, PyUnicode_FromString("Rounding"), rounding_dict);
    RoundingClass = PyObject_CallObject(IntEnum, rounding_args);
    Py_DECREF(rounding_dict);
    Py_DECREF(rounding_args);
    PyModule_AddObject(m, "Rounding", RoundingClass);

    /* DecimalFlags enum */
    PyObject *flags_dict = PyDict_New();
    PyDict_SetItemString(flags_dict, "INVALID_OPERATION", PyLong_FromLong(1 << 0));
    PyDict_SetItemString(flags_dict, "DIVISION_BY_ZERO", PyLong_FromLong(1 << 1));
    PyDict_SetItemString(flags_dict, "OVERFLOW", PyLong_FromLong(1 << 2));
    PyDict_SetItemString(flags_dict, "UNDERFLOW", PyLong_FromLong(1 << 3));
    PyDict_SetItemString(flags_dict, "INEXACT", PyLong_FromLong(1 << 4));
    PyObject *flags_args = PyTuple_Pack(2, PyUnicode_FromString("DecimalFlags"), flags_dict);
    DecimalFlagsClass = PyObject_CallObject(IntFlag, flags_args);
    Py_DECREF(flags_dict);
    Py_DECREF(flags_args);
    PyModule_AddObject(m, "DecimalFlags", DecimalFlagsClass);

    /* DecimalComparison enum */
    PyObject *cmp_dict = PyDict_New();
    PyDict_SetItemString(cmp_dict, "ASCENDING", PyLong_FromLong(0));
    PyDict_SetItemString(cmp_dict, "EQUAL", PyLong_FromLong(1));
    PyDict_SetItemString(cmp_dict, "DESCENDING", PyLong_FromLong(2));
    PyDict_SetItemString(cmp_dict, "UNORDERED", PyLong_FromLong(3));
    PyObject *cmp_args = PyTuple_Pack(2, PyUnicode_FromString("DecimalComparison"), cmp_dict);
    DecimalComparisonClass = PyObject_CallObject(IntEnum, cmp_args);
    Py_DECREF(cmp_dict);
    Py_DECREF(cmp_args);
    PyModule_AddObject(m, "DecimalComparison", DecimalComparisonClass);

    /* DecimalClass enum */
    PyObject *ieee_dict = PyDict_New();
    PyDict_SetItemString(ieee_dict, "SIGNALING_NAN", PyLong_FromLong(0));
    PyDict_SetItemString(ieee_dict, "QUIET_NAN", PyLong_FromLong(1));
    PyDict_SetItemString(ieee_dict, "NEGATIVE_INFINITY", PyLong_FromLong(2));
    PyDict_SetItemString(ieee_dict, "NEGATIVE_NORMAL", PyLong_FromLong(3));
    PyDict_SetItemString(ieee_dict, "NEGATIVE_SUBNORMAL", PyLong_FromLong(4));
    PyDict_SetItemString(ieee_dict, "NEGATIVE_ZERO", PyLong_FromLong(5));
    PyDict_SetItemString(ieee_dict, "POSITIVE_ZERO", PyLong_FromLong(6));
    PyDict_SetItemString(ieee_dict, "POSITIVE_SUBNORMAL", PyLong_FromLong(7));
    PyDict_SetItemString(ieee_dict, "POSITIVE_NORMAL", PyLong_FromLong(8));
    PyDict_SetItemString(ieee_dict, "POSITIVE_INFINITY", PyLong_FromLong(9));
    PyObject *ieee_args = PyTuple_Pack(2, PyUnicode_FromString("DecimalClass"), ieee_dict);
    DecimalClassClass = PyObject_CallObject(IntEnum, ieee_args);
    Py_DECREF(ieee_dict);
    Py_DECREF(ieee_args);
    PyModule_AddObject(m, "DecimalClass", DecimalClassClass);

    /* DecimalStyle enum */
    PyObject *style_dict = PyDict_New();
    PyDict_SetItemString(style_dict, "AUTOMATIC", PyLong_FromLong(0));
    PyDict_SetItemString(style_dict, "EXPONENTIAL", PyLong_FromLong(1));
    PyDict_SetItemString(style_dict, "ENGINEERING", PyLong_FromLong(2));
    PyDict_SetItemString(style_dict, "COEFFICIENT_EXPONENT", PyLong_FromLong(3));
    PyObject *style_args = PyTuple_Pack(2, PyUnicode_FromString("DecimalStyle"), style_dict);
    DecimalStyleClass = PyObject_CallObject(IntEnum, style_args);
    Py_DECREF(style_dict);
    Py_DECREF(style_args);
    PyModule_AddObject(m, "DecimalStyle", DecimalStyleClass);

    Py_DECREF(enum_mod);
    Py_DECREF(IntEnum);
    Py_DECREF(IntFlag);

    /* AmortizationRow NamedTuple */
    PyObject *collections_mod = PyImport_ImportModule("collections");
    if (!collections_mod) return NULL;
    PyObject *namedtuple_func = PyObject_GetAttrString(collections_mod, "namedtuple");
    PyObject *fields_list = PyList_New(5);
    PyList_SetItem(fields_list, 0, PyUnicode_FromString("period"));
    PyList_SetItem(fields_list, 1, PyUnicode_FromString("payment"));
    PyList_SetItem(fields_list, 2, PyUnicode_FromString("interest"));
    PyList_SetItem(fields_list, 3, PyUnicode_FromString("principal_paid"));
    PyList_SetItem(fields_list, 4, PyUnicode_FromString("balance"));
    PyObject *nt_args = PyTuple_Pack(2, PyUnicode_FromString("AmortizationRow"), fields_list);
    AmortizationRowClass = PyObject_CallObject(namedtuple_func, nt_args);
    Py_DECREF(collections_mod);
    Py_DECREF(namedtuple_func);
    Py_DECREF(fields_list);
    Py_DECREF(nt_args);
    PyModule_AddObject(m, "AmortizationRow", AmortizationRowClass);

    /* Exceptions */
    DecimalException = PyErr_NewException("decimal128.DecimalException", PyExc_ArithmeticError, NULL);
    InvalidOperation = PyErr_NewException("decimal128.InvalidOperation", DecimalException, NULL);
    PyObject *dbz_bases = PyTuple_Pack(2, DecimalException, PyExc_ZeroDivisionError);
    DivisionByZero = PyErr_NewException("decimal128.DivisionByZero", dbz_bases, NULL);
    Py_DECREF(dbz_bases);
    Overflow = PyErr_NewException("decimal128.Overflow", DecimalException, NULL);
    Underflow = PyErr_NewException("decimal128.Underflow", DecimalException, NULL);
    Inexact = PyErr_NewException("decimal128.Inexact", DecimalException, NULL);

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
