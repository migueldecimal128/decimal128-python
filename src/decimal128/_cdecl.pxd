# _cdecl.pxd -- C declarations for the decimal128-c public umbrella header.
#
# Mirrors exactly the subset of `decimal128.h` the wrapper binds; grows per phase.
# Phases 0-1: value struct, parse, `_tte` ops, quiet IEEE predicates, sign, format.
# Phase 2: Round/Flags/Context facade, `_rnd`/`_ctx` arithmetic, fma/sqrt/
#   integer-divide/remainder, ctx-parse, QNAN.
# Phase 3: three-way compare, min/max family, next up/down, round-to-integral,
#   logb/scaleb/quantize/quantum, strip-trailing-zeros, int conversion,
#   classification, the format styles.

from libc.stdint cimport int64_t


cdef extern from "decimal128.h":

    # The 16-byte value struct (two int64 limbs); embedded inline in Decimal128.
    ctypedef struct D128:
        int64_t ubdLo64
        int64_t ubdHi64

    const D128 D128_QNAN0

    # 128-bit magnitude (dw0 least significant); the interchange bit-pattern type.
    ctypedef struct U128:
        int64_t dw0
        int64_t dw1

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
    bint d128_parse(const char *s, D128 *out)
    bint d128_parse_ctx(const char *s, Context *ctx, D128 *out)
    D128 d128_parseOrNaN(const char *s)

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

    # --- Comparison: tri-state (CMP754_* codes) ------------------------------
    int d128_compare(D128 x, D128 y)
    int d128_compare_ctx(D128 x, D128 y, Context *ctx)
    int d128_compareSignaling_ctx(D128 x, D128 y, Context *ctx)

    # --- Total order (IEEE 754 Section 5.10; never signals) ------------------
    bint d128_isTotallyOrdered(D128 x, D128 other)
    bint d128_isTotallyOrderedMag(D128 x, D128 other)
    int compareTotalOrder(D128 x, D128 y)      # memcmp-style: neg / 0 / pos
    int compareTotalOrderMag(D128 x, D128 y)

    # --- copySign (bit-level: magnitude of x, sign of signDonor) -------------
    D128 d128_copySign(D128 x, D128 signDonor)

    # --- Selection: min/max family (8 quiet + 8 ctx) -------------------------
    D128 d128_minimum(D128 x, D128 y)
    D128 d128_maximum(D128 x, D128 y)
    D128 d128_minimumNumber(D128 x, D128 y)
    D128 d128_maximumNumber(D128 x, D128 y)
    D128 d128_minimumMagnitude(D128 x, D128 y)
    D128 d128_maximumMagnitude(D128 x, D128 y)
    D128 d128_minimumMagnitudeNumber(D128 x, D128 y)
    D128 d128_maximumMagnitudeNumber(D128 x, D128 y)
    D128 d128_minimum_ctx(D128 x, D128 y, Context *ctx)
    D128 d128_maximum_ctx(D128 x, D128 y, Context *ctx)
    D128 d128_minimumNumber_ctx(D128 x, D128 y, Context *ctx)
    D128 d128_maximumNumber_ctx(D128 x, D128 y, Context *ctx)
    D128 d128_minimumMagnitude_ctx(D128 x, D128 y, Context *ctx)
    D128 d128_maximumMagnitude_ctx(D128 x, D128 y, Context *ctx)
    D128 d128_minimumMagnitudeNumber_ctx(D128 x, D128 y, Context *ctx)
    D128 d128_maximumMagnitudeNumber_ctx(D128 x, D128 y, Context *ctx)

    # --- nextUp / nextDown ---------------------------------------------------
    D128 d128_nextUp(D128 x, Context *ctxnull)
    D128 d128_nextDown(D128 x, Context *ctxnull)

    # --- roundToIntegral -----------------------------------------------------
    D128 d128_roundedToIntegral(D128 x)
    D128 d128_roundedToIntegralRnd(D128 x, Round rounding)
    D128 d128_roundToIntegralTiesToEven_ctx(D128 x, Context *ctx)
    D128 d128_roundToIntegralTiesToAway_ctx(D128 x, Context *ctx)
    D128 d128_roundToIntegralTowardZero_ctx(D128 x, Context *ctx)
    D128 d128_roundToIntegralTowardPositive_ctx(D128 x, Context *ctx)
    D128 d128_roundToIntegralTowardNegative_ctx(D128 x, Context *ctx)
    D128 d128_roundToIntegralSignalInexact(D128 x, Context *ctx)

    # --- logB / scaleB / quantize / quantum ----------------------------------
    D128 d128_logB(D128 x, Context *ctxnull)
    D128 d128_scaleB(D128 x, int pow10Delta, Context *ctxnull)
    bint d128_isSameQuantum(D128 x, D128 other)
    int64_t d128_quantumInt(D128 x, Context *ctxnull)
    D128 d128_quantize(D128 x, D128 y, Context *ctxnull)

    # --- stripTrailingZeros --------------------------------------------------
    D128 d128_stripTrailingZeros(D128 x, int maxToStrip)
    D128 d128_stripTrailingZeros_ctx(D128 x, int maxToStrip, Context *ctx)

    # --- convertToInteger64 (10 directed variants) ---------------------------
    int64_t d128_toInt64TiesToEven(D128 x, Context *ctxnull)
    int64_t d128_toInt64TiesToAway(D128 x, Context *ctxnull)
    int64_t d128_toInt64TowardZero(D128 x, Context *ctxnull)
    int64_t d128_toInt64TowardPositive(D128 x, Context *ctxnull)
    int64_t d128_toInt64TowardNegative(D128 x, Context *ctxnull)
    int64_t d128_toInt64TiesToEvenSignalInexact(D128 x, Context *ctxnull)
    int64_t d128_toInt64TiesToAwaySignalInexact(D128 x, Context *ctxnull)
    int64_t d128_toInt64TowardZeroSignalInexact(D128 x, Context *ctxnull)
    int64_t d128_toInt64TowardPositiveSignalInexact(D128 x, Context *ctxnull)
    int64_t d128_toInt64TowardNegativeSignalInexact(D128 x, Context *ctxnull)

    # --- Elementary functions (IEEE 754-2019 Section 9.2) --------------------
    # Bare ties-to-even + context forms (no `_rnd` receiver, per Section 11.2.3).
    D128 d128_sqrt_tte(D128 x)
    D128 d128_exp_tte(D128 x)
    D128 d128_exp10_tte(D128 x)
    D128 d128_ln_tte(D128 x)
    D128 d128_log10_tte(D128 x)
    D128 d128_pow_tte(D128 x, D128 y)
    D128 d128_pown_tte(D128 x, int n)
    D128 d128_rootn_tte(D128 x, int n)
    D128 d128_compound_tte(D128 x, int n)

    D128 d128_exp_ctx(D128 x, Context *ctx)
    D128 d128_exp10_ctx(D128 x, Context *ctx)
    D128 d128_ln_ctx(D128 x, Context *ctx)
    D128 d128_log10_ctx(D128 x, Context *ctx)
    D128 d128_pow_ctx(D128 x, D128 y, Context *ctx)
    D128 d128_pown_ctx(D128 x, int n, Context *ctx)
    D128 d128_rootn_ctx(D128 x, int n, Context *ctx)
    D128 d128_compound_ctx(D128 x, int n, Context *ctx)

    # --- Interchange: BID / DPD 128-bit encodings (lossless, never signals) ---
    U128 d128_toBID(D128 x)
    D128 d128_fromBID(U128 bid)
    U128 d128_toDPD(D128 x)
    D128 d128_fromDPD(U128 dpd)

    # --- Sign manipulation (bit-level, never signals; static inline) ----------
    D128 d128_negate(D128 x)
    D128 d128_abs(D128 x)

    # --- Classification (static inline + extern) -----------------------------
    bint d128_isNAN(D128 x)
    bint d128_isSNAN(D128 x)
    bint d128_isFinite(D128 x)
    bint d128_isINF(D128 x)
    bint d128_isZER(D128 x)
    bint d128_isNegative(D128 x)
    bint d128_isNormal(D128 x)
    bint d128_isSubnormal(D128 x)
    bint d128_isCanonical(D128 x)
    int d128_ieeeClass(D128 x)

    # --- Finance (compositions over the core; all ties-to-even, quiet) -------
    ctypedef struct AmortizationRow:
        int period
        D128 payment
        D128 interest
        D128 principalPaid
        D128 balance

    D128 d128_simpleInterest_tte(D128 principal, D128 rate, D128 periods)
    D128 d128_compoundInterest_tte(D128 principal, D128 rate, int numPeriods)
    D128 d128_effectiveAnnualRate_tte(D128 nominalRate, int timesPerYear)
    D128 d128_mortgagePayment_tte(D128 principal, D128 periodicRate, int numPayments)
    void d128_amortizationSchedule_tte(D128 principal, D128 periodicRate, int numPayments, AmortizationRow *out)
    D128 d128_presentValueAnnuity_tte(D128 payment, D128 periodicRate, int numPeriods)
    D128 d128_futureValueAnnuity_tte(D128 payment, D128 periodicRate, int numPeriods)
    D128 d128_presentValue_tte(D128 futureValue, D128 rate, int numPeriods)
    D128 d128_futureValue_tte(D128 presentValue, D128 rate, int numPeriods)
    D128 d128_cagr_tte(D128 presentValue, D128 futureValue, int numPeriods)
    D128 d128_npv_tte(D128 rate, const D128 *cashFlows, int count)
    D128 d128_irr_tte(const D128 *cashFlows, int count, D128 guess, D128 tolerance, int maxIter)
    D128 d128_mirr_tte(const D128 *cashFlows, int count, D128 financeRate, D128 reinvestRate)

    # --- Formatting ----------------------------------------------------------
    int d128_format(D128 x, int formatStyle, char *out)
    int FORMAT_AUTO
    int FORMAT_EXPONENTIAL
    int FORMAT_ENGINEERING
    int FORMAT_COEFFICIENT_QEXP
