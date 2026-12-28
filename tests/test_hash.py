# SPDX-FileCopyrightText: 2026 MiguelDecimal128
# SPDX-License-Identifier: MIT

"""Hashing consistent with IEEE == (WrapperLayer.md Section 4.2).

Values equal under == hash equal (cohort members, both zeros), every NaN hashes
alike, and the hash is decimal128-c's d128_hash64 -- a fixed function of the
value, so its pinned values are C's. == stays IEEE: a NaN is unequal to itself,
so a dict or set finds a NaN only by identity, as it does a float NaN.
"""

import random

from decimal128 import Decimal128 as D


GROUPS = [
    ["1", "1.0", "1.00", "100E-2", "0.1E1", "1000000000000000000000000000000000E-33"],
    ["-1", "-1.000", "-10E-1"],
    ["0", "-0", "0E+10", "-0.000", "0E-6176", "-0E+6111"],
    ["Inf", "+Infinity"],
    ["-Inf"],
    ["NaN", "-NaN", "sNaN", "NaN123", "-sNaN7"],
    ["123456789012345678901234567890000", "12345678901234567890123456789E4", "1.2345678901234567890123456789E32"],
    ["10000000000000000000", "1E19", "1.0000000000000000000E19"],
    ["18446744073709551615"],
    ["18446744073709551620", "1844674407370955162E1"],
    ["9999999999999999999999999999999999"],
    ["9999999999999999999999999999999990", "999999999999999999999999999999999E1"],
    ["5E6144", "50E6143", "5000000000000000000000000000000000E6111"],
    ["1E-6176"],
]


def test_hash_equal_values_hash_equal():
    hashes = []
    for g in GROUPS:
        first = D(g[0])
        h0 = hash(first)
        for s in g[1:]:
            x = D(s)
            if not first.is_nan:
                assert first == x, f"test premise: {g[0]} != {s}"
            assert hash(x) == h0, f"hash {s} != hash {g[0]}"
        assert h0 not in hashes, f"group {g[0]} shares a hash with an earlier group"
        hashes.append(h0)


def test_hash_cohort_members_hash_alike():
    r = random.Random(20261128)
    for _ in range(20_000):
        n = 1 + r.randrange(34)
        zeros = r.randrange(35 - n)
        m = str(1 + r.randrange(9))
        for j in range(1, n):
            m += str(1 + r.randrange(9)) if j == n - 1 else str(r.randrange(10))
        exp = r.randrange(12000) - 6000
        sign = "-" if r.randrange(2) else ""
        text = f"{sign}{m}{'0' * zeros}E{exp}"
        if n + zeros < 34:
            shift = 1 + r.randrange(34 - n - zeros)
            other = f"{sign}{m}{'0' * (zeros + shift)}E{exp - shift}"
            assert hash(D(text)) == hash(D(other)), f"{text} and cohort member {other} hash apart"


def test_hash_distinguishes_sign_and_exponent():
    pairs = [("1", "-1"), ("1", "10"), ("Inf", "-Inf"), ("Inf", "NaN"), ("0", "NaN"), ("1E-6176", "0")]
    for a, b in pairs:
        assert hash(D(a)) != hash(D(b)), f"{a} and {b} hash alike"


def test_hash_is_fixed():
    # decimal128-c's pinned d128_hash64 values (all below 2^63, so the 64-bit
    # Py_hash_t is the value itself).
    pins = [
        ("1", 0x5AB6_3AD5_4535_5D6A),
        ("-1", 0x65C1_4DD9_19AD_0E1F),
        ("0", 0x0000_0000_0000_0000),
        ("Inf", 0x3ABF_2A20_6506_83E7),
        ("NaN", 0x4790_0468_A8F0_1875),
        ("9999999999999999999999999999999999E-6176", 0x6207_159F_CDB5_1949),
    ]
    for text, want in pins:
        assert hash(D(text)) == want, f"{text}: hash {hash(D(text)):#x}"


def test_dict_and_set_key_by_value():
    s = {D("1.0"), D("1.00"), D("-0"), D("0E+5")}
    assert len(s) == 2
    assert D("100E-2") in s
    assert D("0") in s
    assert {D("1.0"): "one"}[D("1")] == "one"
    # == stays IEEE: a NaN is found by identity only, as a float NaN is.
    nan = D("NaN")
    assert nan != nan
    assert nan in {nan}
    assert D("NaN") not in {nan}
    assert hash(D("NaN")) == hash(nan)
