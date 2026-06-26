"""decimal128 -- a first-class Decimal128 type over the decimal128-c core.

Phase 0 (build spike): only ``Decimal128`` with parse / add / str / ==.
The full WrapperLayer.md surface lands in later phases.
"""

from ._decimal128 import Decimal128

__all__ = ["Decimal128"]
