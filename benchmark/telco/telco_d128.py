# SPDX-FileCopyrightText: 2026 MiguelDecimal128
# SPDX-License-Identifier: MIT
import sys
import time
import struct
import os
import tempfile
from decimal128 import Decimal128, DecimalContext, Rounding

INNUMLEN = 8
MAXFILE = 255

def main():
    sumT = Decimal128("0")
    sumB = Decimal128("0")
    sumD = Decimal128("0")

    baserate = Decimal128("0.0013")
    distrate = Decimal128("0.00894")
    basetax = Decimal128("0.0675")
    disttax = Decimal128("0.0341")
    quantum_hundredth = Decimal128("0.01")

    ctx_half_even = DecimalContext(rounding=Rounding.TIES_TO_EVEN)
    ctx_toward_zero = DecimalContext(rounding=Rounding.TOWARD_ZERO)

    # Default input: the 1e6 primary workload from the decimal128-resources
    # submodule, resolved relative to this source file (cwd-independent).
    _resources = os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))), "resources")
    filein = os.path.join(_resources, "telco", "expon180.1e6b")
    fileou = os.path.join(tempfile.gettempdir(), "benchmark", "telco", "out", "python", "telco.out")
    calc = True
    tax = True

    args = sys.argv[1:]
    j = 0
    for arg in args:
        if arg.startswith("-"):
            if arg == "-nocalc":
                calc = False
            elif arg == "-notax":
                tax = False
            else:
                print(f"Flag '{arg}' ignored")
        else:
            j += 1
            if j == 1:
                filein = arg
            elif j == 2:
                fileou = arg
            else:
                print(f"Extra parameter '{arg}' ignored")

    print(f"telco decimal128-python benchmark; processing '{filein}'")

    if os.path.exists(fileou):
        try:
            os.remove(fileou)
        except OSError:
            pass

    try:
        inp = open(filein, "rb")
    except OSError:
        print(f"Error: file '{filein}' not found")
        sys.exit(1)

    try:
        os.makedirs(os.path.dirname(fileou), exist_ok=True)
        oup = open(fileou, "wb")
    except OSError:
        inp.close()
        print(f"Error: file '{fileou}' could not be opened")
        sys.exit(1)

    numbers = 0
    t_start = time.perf_counter()

    try:
        while True:
            chunk = inp.read(INNUMLEN)
            if len(chunk) < INNUMLEN:
                break
            numbers += 1

            if calc:
                duration = struct.unpack(">Q", chunk)[0]
                calltype = duration & 0x01

                n = Decimal128(str(duration))
                rate = baserate if calltype == 0 else distrate
                p = rate * n

                # Round price to 2 decimal places using round-half-even
                p = ctx_half_even.quantize(p, quantum_hundredth)

                t = p
                if tax:
                    # Truncate basic tax to 2 decimal places (round toward zero)
                    b = p * basetax
                    b = ctx_toward_zero.quantize(b, quantum_hundredth)
                    sumB += b
                    t += b

                    if calltype != 0:
                        # Truncate distance tax to 2 decimal places (round toward zero)
                        d = p * disttax
                        d = ctx_toward_zero.quantize(d, quantum_hundredth)
                        sumD += d
                        t += d

                sumT += t
                out_str = str(t)
            else:
                out_str = "0.77"

            oup.write((out_str + "\r\n").encode("ascii"))
    finally:
        inp.close()
        oup.close()

    t_finis = time.perf_counter()
    total_us = (t_finis - t_start) * 1e6

    print("-- telco Python benchmark result --")
    print(f"   {numbers} numbers read from '{filein}'")
    print(f"   Time per number: {total_us / numbers:7.3f}us [{numbers}]")
    print("--")
    print(f"   sumT = {sumT}")
    print(f"   sumB = {sumB}")
    print(f"   sumD = {sumD}")

if __name__ == "__main__":
    main()
