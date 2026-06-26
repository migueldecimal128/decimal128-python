# SPDX-License-Identifier: MIT
#
# Build script: one extension module `decimal128._decimal128` compiled from the
# Cython `.pyx` PLUS every C source under the vendored decimal128-c submodule
# (core/ + primitive/). Built -O3 with VERIFY_ENABLED=0 (production: no
# assertions), include paths = core/include + primitive/include. See
# PythonWrapperPort.md Section 4.

import glob
import os

from setuptools import Extension, setup
from Cython.Build import cythonize

# setuptools requires every source/include path to be relative to setup.py.
C = os.path.join("vendor", "decimal128-c")

core_inc = os.path.join(C, "core", "include")
prim_inc = os.path.join(C, "primitive", "include")

if not os.path.isfile(os.path.join(core_inc, "decimal128.h")):
    raise SystemExit(
        "vendor/decimal128-c not populated -- run "
        "`git submodule update --init --recursive`"
    )

c_sources = sorted(glob.glob(os.path.join(C, "core", "src", "*.c"))) + sorted(
    glob.glob(os.path.join(C, "primitive", "src", "*.c"))
)

ext = Extension(
    name="decimal128._decimal128",
    sources=[os.path.join("src", "decimal128", "_decimal128.pyx")] + c_sources,
    include_dirs=[core_inc, prim_inc],
    define_macros=[("VERIFY_ENABLED", "0")],
    extra_compile_args=["-O3"],
    libraries=["m"],  # U256Sqrt uses sqrt()
)

setup(
    ext_modules=cythonize(
        [ext],
        language_level=3,
        include_path=[os.path.join("src", "decimal128")],
    ),
)
