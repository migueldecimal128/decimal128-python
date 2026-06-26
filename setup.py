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

# Portable baseline by default (so wheels run on any CPU of the target arch).
# A source build may opt into a CPU-tuned build with DECIMAL128_BUILD_NATIVE=1
# (do NOT use this for distributable wheels). See PythonWrapperPort.md Section 4.
extra_compile_args = ["-O3"]
if os.environ.get("DECIMAL128_BUILD_NATIVE") == "1":
    extra_compile_args.append("-march=native")

ext = Extension(
    name="decimal128._decimal128",
    sources=[os.path.join("src", "decimal128", "_decimal128.pyx")] + c_sources,
    include_dirs=[core_inc, prim_inc],
    define_macros=[("VERIFY_ENABLED", "0")],
    extra_compile_args=extra_compile_args,
    libraries=["m"],  # U256Sqrt uses sqrt()
)

ext_modules = cythonize(
    [ext],
    language_level=3,
    include_path=[os.path.join("src", "decimal128")],
)

# cythonize can absolutize source paths; setuptools' sdist/egg-info then rejects
# them ("setup script specifies an absolute path"). Force every source back to a
# path relative to setup.py so the sdist is portable and builds standalone.
for em in ext_modules:
    em.sources = [
        os.path.relpath(s) if os.path.isabs(s) else s for s in em.sources
    ]

setup(ext_modules=ext_modules)
