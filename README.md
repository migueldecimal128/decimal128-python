# decimal128-python

A first-class, immutable `Decimal128` Python type that **wraps the C core**
([`decimal128-c`](https://github.com/migueldecimal128/decimal128-c)) through its
public umbrella header `decimal128.h` via **Cython** — not a reimplementation.

Plan: `decimal128-www/PythonWrapperPort.md`. Surface: `WrapperLayer.md`.

## Status

**Phase 0 (build spike).** One extension compiles the `.pyx` plus the vendored
`core/` + `primitive/` C sources (`-O3 -DVERIFY_ENABLED=0`). Bound so far:
`d128_parse`, `d128_add_tte`, `d128_format`. Gate:

```python
from decimal128 import Decimal128
Decimal128("1.5") + Decimal128("0.25")   # Decimal128('1.75')
```

## Build (from a checkout)

```sh
git submodule update --init --recursive
python -m venv .venv && . .venv/bin/activate
pip install Cython setuptools wheel
pip install -e .
pytest
```
