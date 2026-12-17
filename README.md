# decimal128-python

A first-class, immutable `Decimal128` Python type that **wraps the C core**
([`decimal128-c`](https://github.com/migueldecimal128/decimal128-c)) through its
public umbrella header `decimal128.h` via a **hand-written C extension** (CPython
Limited API / `abi3`) — not a reimplementation.

IEEE 754-2019 decimal128: 34 significant digits, exponent range 10⁻⁶¹⁴³…10⁶¹⁴⁴,
correctly-rounded arithmetic and elementary functions.

## Install

```sh
pip install decimal128
```

Wheels are published for manylinux/musllinux (x86-64 + aarch64) and macOS
(x86-64 + arm64). Windows is not yet supported (MSVC has no `unsigned __int128`,
which the C core requires — see below).

## Quick start

```python
from decimal128 import Decimal128, DecimalContext, Rounding, Finance

# Bare arithmetic: ties-to-even, no flags (like float)
Decimal128("1.5") + Decimal128("0.25")          # Decimal128('1.75')
Decimal128("1") / Decimal128("3")               # 34 correctly-rounded digits
Decimal128("2").sqrt()                           # 1.41421356...

# Comparisons use IEEE semantics (+0 == -0, NaN != NaN); values are immutable
Decimal128("1.0") == Decimal128("1.00")          # True (numeric equality)

# Rounding/flags live on the context (the Python decimal.Context model)
ctx = DecimalContext(rounding=Rounding.TOWARD_POSITIVE)
ctx.divide(Decimal128("1"), Decimal128("3"))     # rounded up
ctx.raised_flags                                  # DecimalFlags.INEXACT

# Trapping contexts raise; non-trapping return NaN/Inf
DecimalContext().divide(Decimal128("1"), Decimal128("0"))   # raises DivisionByZero

# Interchange (IEEE BID / DPD), and a Finance facade
Decimal128("1").to_bid128()                  # 0x30400...001
Finance.compound_interest(Decimal128("1000"), Decimal128("0.1"), 2)   # 1210.00
```

The surface mirrors `WrapperLayer.md`: bare `+ - * /`, comparisons, sign ops,
classification, quantum, `quantize`/`round_to_integral`/`scaleb`/`logb`,
min/max, `next_up`/`next_down`, integer conversion, the §9.2 elementary
functions under their IEEE 754-2019 Table 9.1 names (`exp`, `expm1`, `exp2`,
`exp2m1`, `exp10`, `exp10m1`, `log`, `log2`, `log10`, `logp1`, `log2p1`,
`log10p1`, `hypot`, `rSqrt`, `compound`, `rootn`, `pown`, `pow`, `powr`,
`sinh`, `cosh`, `tanh`, `asinh`, `acosh`, `atanh`, `sin`, `cos`, `tan`,
`sinPi`, `cosPi`, `tanPi`, `asin`, `acos`, `atan`, `atan2`, `asinPi`,
`acosPi`, `atanPi`, `atan2Pi`; `atan2` and `atan2Pi` take `(y, x)`),
BID/DPD interchange, and a `Finance` namespace. The rounding/context forms of arithmetic are receiver methods on
`Rounding` / `DecimalContext` (§11 modifier-as-receiver).

`Rounding` has the five IEEE 754 directions (`TIES_TO_EVEN`, `TIES_TO_AWAY`,
`TOWARD_ZERO`, `TOWARD_POSITIVE`, `TOWARD_NEGATIVE`) plus two modes from the
General Decimal Arithmetic Specification: `AWAY_FROM_ZERO` (the standard
library's `ROUND_UP`) and `ROUND_05_UP` (`ROUND_05UP`).

## Differences from the standard library `decimal`

- **`%` never raises DivisionImpossible.** `%` is `remainder_trunc` (the
  dividend's sign, like `decimal`), and both `remainder_trunc` and
  `remainder_near` are exact for every finite operand pair, however many digits
  the integer quotient has (IEEE 754-2019 §5.3.1). `decimal` raises
  `InvalidOperation` (DivisionImpossible) once the quotient exceeds the context
  precision: `Decimal("1E+40") % Decimal("3")` raises, while
  `Decimal128("1E+40") % Decimal128("3")` is `1`. Integer division
  (`DecimalContext.integer_divide`) still signals invalid when the quotient needs
  more than 34 digits (raises `InvalidOperation` under a trapping context, NaN
  otherwise).

## Status

Validated by the public-API **Rosetta** suite — the three conformance corpora
(IBM/Cowlishaw dectest, IBM fptest, Intel) driven through the public surface:
**46,507 vectors pass, 0 mismatches** — exact parity with the Swift, Kotlin,
Java, and Rust ports. Plus a pytest suite for the Pythonic behavior.

## Building from source

The C engine is a git submodule, vendored into the sdist at build time.

```sh
git clone --recurse-submodules https://github.com/migueldecimal128/decimal128-python
cd decimal128-python
python -m venv .venv && . .venv/bin/activate
pip install -e ".[test]"
pytest
```

Wheels build with a **portable CPU baseline**. A *source* build may opt into a
CPU-tuned build (do not redistribute the result):

```sh
DECIMAL128_BUILD_NATIVE=1 pip install --no-binary decimal128 decimal128
```

## Platform note (Windows)

The C core uses `unsigned __int128`, a GCC/Clang extension MSVC lacks, so the
extension does not compile under MSVC. Windows support is gated on building with
clang-cl / LLVM; until then Windows is a documented gap.

## License

MIT.
