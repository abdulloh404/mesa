#!/usr/bin/env python3
#
# Copyright 2026 Sercan Firat, Nivogli
# SPDX-License-Identifier: MIT
#
"""GPU fixtures for the KosmicKrisp AIR emitter.

  fix.py <loader> <icd.json> <out_dir> [fixture ...]

<loader> is a Vulkan loader (libvulkan.1.dylib), <icd.json> the KosmicKrisp ICD
manifest of the build under test, <out_dir> a new folder for the results.

Build the two runners first, from this folder:
  for p in fixrun texrun; do cc -O2 -I../../../../../include -o $p $p.c; done

Each fixture is glsl/<name>.comp (run ./mkspv.sh first to build the SPIR-V).
It runs twice, in separate processes, on the same driver: the MSL arm (AIR off)
and the AIR arm (MESA_KK_AIR=1, MESA_KK_AIR_EMIT_DUMP=<out_dir>/<name>.emit),
both with MESA_SHADER_CACHE_DISABLE=1. A fixture passes when:
  - the AIR arm's stderr has exactly one `KKAIR h=<h> len=<n> from=emitter`
    line, no `KKAIR fallback` line, and <h> names the one dumped metallib; the
    MSL arm has no emitter line;
  - integers are bit-exact against the MSL arm;
  - floats have the same NaN/inf class as the MSL arm and finite values within
    4 ulp of it (f16: 4 half ulps);
  - against the CPU reference (finite cases, per-column tolerance), an integer
    miss on either arm fails; a float miss counts only where the MSL arm meets
    the reference (otherwise it is reported as shared);
  - every emitted metallib passes `xcrun air-validate`.
Fixtures with their own CPU check (msl_optional) still pass when the MSL arm
fails to build; the summary says so.
FIX_AIR_ENV="K=V ..." adds variables to the AIR arm only.
"""
import math, os, re, subprocess, sys
import numpy as np

FIX = os.path.dirname(os.path.abspath(__file__))
N = 256
F32 = np.float32
INT_MIN = 0x80000000


# ---------------------------------------------------------------- inputs
def fspecial():
    return np.array([0.0, -0.0, 1.0, -1.0, 0.5, -0.5, np.inf, -np.inf, np.nan,
                     1e-40, -1e-40, 3.4028235e38, -3.4028235e38, 1.1754944e-38,
                     3.1415927, -2.7182817, 1e10, -1e10, 65504.0, 70000.0, 2.5,
                     -2.5, 3.5, 1e-8, 0.49999997, 1.5, -1.5, 100.0, 8.0, -8.0,
                     0.1, 7.0], F32)


def floats(seed, scale=None):
    r = np.random.default_rng(seed)
    if scale is None:  # wide exponents
        v = (r.uniform(-1, 1, N) * np.exp2(r.integers(-30, 31, N))).astype(F32)
    else:
        v = r.uniform(-scale, scale, N).astype(F32)
    s = fspecial()
    v[:len(s)] = np.roll(s, seed % len(s))
    return v


def ints(seed):
    r = np.random.default_rng(seed)
    v = r.integers(0, 2**32, N, dtype=np.uint64).astype(np.uint32)
    v[64:128] = r.integers(0, 64, 64).astype(np.uint32)  # small values
    sp = [0, 1, 0xFFFFFFFF, INT_MIN, 0x7FFFFFFF, 2, 0xFFFFFFFE, 7, 31, 32,
          33, 0x80000001, 0xFFFF, 0x10000, 3, 1000]
    v[:len(sp)] = sp
    return v


def int_pairs():
    a, b = ints(11), ints(12)
    # zero divisors, INT_MIN / -1, -x / 1
    for i, (x, y) in enumerate([(5, 0), (INT_MIN, 0xFFFFFFFF), (0, 0),
                                (0xFFFFFFFF, 0), (INT_MIN, 1), (7, 0xFFFFFFFF),
                                (0xFFFFFFF9, 2), (7, 0xFFFFFFFE), (INT_MIN, 0),
                                (0x7FFFFFFF, 0xFFFFFFFF)]):
        a[200 + i], b[200 + i] = x, y
    return a, b


# ---------------------------------------------------------------- helpers
def ordered(bits, nbits):
    """Map float bit patterns to integers ordered like the floats."""
    bits = bits.astype(np.int64)
    sign = 1 << (nbits - 1)
    return np.where(bits & sign, -(bits & (sign - 1)), bits)


def fclass(f):
    return np.where(np.isnan(f), 3, np.where(np.isposinf(f), 1,
                    np.where(np.isneginf(f), 2, 0)))


def ulp_tol(ref, n):
    with np.errstate(all='ignore'):
        return n * np.spacing(np.abs(ref.astype(F32))).astype(np.float64)


class Col:
    """One output column: kind 'i' (u32), 'f' (f32 bits), 'h' (f16 in the low
    16 bits), ref = array or None, tol = absolute tolerance array, mask = where
    the reference applies."""

    def __init__(self, kind, ref=None, tol=None, mask=None):
        self.kind, self.ref, self.tol, self.mask = kind, ref, tol, mask


def fcol(ref=None, ulps=4, mask=None, tol=None):
    if ref is not None:
        ref = np.asarray(ref, np.float64)
        if tol is None:
            tol = ulp_tol(ref, ulps)
        m = np.isfinite(ref) & (mask if mask is not None else True)
        return Col('f', ref, tol, m)
    return Col('f')


def icol(ref=None, mask=None):
    if ref is not None:
        ref = (np.asarray(ref, np.int64) & 0xFFFFFFFF).astype(np.uint64)
        return Col('i', ref, None, mask if mask is not None else np.ones(N, bool))
    return Col('i')


# ---------------------------------------------------------------- fixtures
def fx_f32_arith():
    x, y = floats(1), floats(2)
    with np.errstate(all='ignore'):
        X, Y = x.astype(np.float64), y.astype(np.float64)
        fin = np.isfinite(x) & np.isfinite(y)
        i = np.arange(N)
        cols = [
            fcol(x + y, mask=fin), fcol(x - y, mask=fin), fcol(x * y, mask=fin),
            fcol(x / y, mask=fin & (y != 0)), fcol(-x, mask=fin), fcol(np.abs(x), mask=fin),
            fcol(np.minimum(x, y), mask=fin), fcol(np.maximum(x, y), mask=fin),
            fcol((X * Y + 1.5).astype(F32), mask=fin), fcol(np.floor(x), mask=fin),
            fcol(np.ceil(x), mask=fin), fcol((X - np.floor(X)).astype(F32), mask=fin & (np.abs(x) < 1e7)),
            fcol(np.trunc(x), mask=fin), fcol(np.rint(x), mask=fin), fcol(np.sign(x), mask=fin),
            fcol(np.clip(x, -1, 1), mask=fin), fcol((X + (Y - X) * 0.25).astype(F32), mask=fin),
            fcol(np.sqrt(X).astype(F32), mask=fin & (x >= 0)),
            fcol((1 / np.sqrt(X)).astype(F32), mask=fin & (x > 0)),
            fcol((1 / X).astype(F32), mask=fin & (x != 0)), fcol(x * F32(0), mask=fin),
            fcol(np.where(y < x, 0.0, 1.0), mask=fin),
            fcol((X - Y * np.floor(X / Y)).astype(F32), mask=fin & (y != 0) & (np.abs(X / Y) < 1e4),
                 tol=np.abs(Y) * 1e-6 + 1e-30),
            fcol(np.ldexp(X, (i & 7) - 3).astype(F32), mask=fin),
        ]
    return dict(inputs=[x, y], cols=cols)


def fx_f32_math():
    x, y = floats(3, scale=10.0), floats(4, scale=3.0)
    with np.errstate(all='ignore'):
        X, Y = x.astype(np.float64), y.astype(np.float64)
        fin = np.isfinite(x) & np.isfinite(y)
        inpi = fin & (np.abs(x) <= math.pi)
        e_ulps = 3 + 2 * np.abs(X)
        lg_in = (x >= 0.5) & (x <= 2.0)
        lg_tol = lambda r: np.where(lg_in, 2.0**-21, ulp_tol(r, 3))
        l2, ln = np.log2(X), np.log(X)
        cols = [
            fcol(np.sin(X), mask=inpi, tol=np.full(N, 2.0**-11)),
            fcol(np.cos(X), mask=inpi, tol=np.full(N, 2.0**-11)),
            fcol(np.exp2(X), mask=fin, tol=ulp_tol(np.exp2(X), 1) * e_ulps),
            fcol(l2, mask=fin & (x > 0), tol=lg_tol(l2)),
            fcol(np.power(np.abs(X), Y), mask=fin & (x != 0),
                 tol=np.abs(np.power(np.abs(X), Y)) * 1e-5 + 1e-37),
            fcol(np.exp(X), mask=fin, tol=ulp_tol(np.exp(X), 1) * e_ulps),
            fcol(ln, mask=fin & (x > 0), tol=lg_tol(ln)),
            fcol(np.sqrt(np.abs(X)) * Y, mask=fin),
        ]
    return dict(inputs=[x, y], cols=cols)


def fx_f32_cmp():
    x, y = floats(5), floats(6)
    y[40:60] = x[40:60]  # equal pairs
    tiny = np.finfo(F32).tiny  # denormal inputs may be flushed to zero
    nd = ~((x != 0) & (np.abs(x) < tiny)) & ~((y != 0) & (np.abs(y) < tiny))
    with np.errstate(all='ignore'):
        cols = [icol(x < y, nd), icol(x <= y, nd), icol(x > y, nd), icol(x >= y, nd),
                icol(x == y, nd), icol(x != y, nd), icol(np.isnan(x)), icol(np.isinf(x)), icol(x == x),
                icol(x != x)]
        fin = np.isfinite(x) & np.isfinite(y)
        cols += [fcol(np.where(x < y, x, y * F32(2)), mask=fin),
                 fcol(np.where((x > 0) & (y > 0), x + y, x - y), mask=fin)]
    return dict(inputs=[x, y], cols=cols)


def nan_inputs():
    r = np.random.default_rng(41)
    sp = np.array([np.nan, np.inf, -np.inf, 0.5, 2, 0, -3, np.nan], F32)
    return r.choice(sp, N), r.choice(sp, N)


def fx_nan_sel():
    """NANs that come out of selects and phis must stay visible to compares."""
    x, y = nan_inputs()
    i, n = np.arange(N), np.isnan
    s, t = np.where(i & 1, x, y), np.where(i & 2, x, F32(0))
    u = np.where(i & 4, x, F32(1))
    return dict(inputs=[x, y], cols=[
        icol(n(s)), icol(n(t)), icol(n(u)), icol(np.isinf(s)), icol(~n(s)), icol(~n(t)),
        icol(s.view(np.uint32)), icol(n(x)), icol(n(u)),
        icol(np.where(n(s), F32(7), s).view(np.uint32)), icol(n(np.where(i % 3 == 0, s, t)))])


def fx_nan_safe():
    """NANs that come out of float ops, with SignedZeroInfNanPreserve. Metal's
    front end flags the math calls and negations "fast" here, so the compares of
    their results are only checked on the AIR arm."""
    x, y = nan_inputs()
    n = np.isnan
    with np.errstate(all='ignore'):
        v = [-x, x * 3, x + y, x * y + 2, y / 3 + x, np.abs(x), np.sqrt(x),
             np.floor(x), np.sin(x), np.exp2(x), x - np.floor(x)]
    return dict(inputs=[x, y], cols=[icol(n(c)) for c in v] + [icol(~n(c)) if 1 <= i <= 4 else
                 Col('a', (~n(c)).astype(np.uint64), None, np.ones(N, bool))
                 for i, c in enumerate(v)])


def s32(v):
    v = np.asarray(v, np.int64) & 0xFFFFFFFF
    return np.where(v >= 2**31, v - 2**32, v)


def fx_i32_arith():
    a, b = int_pairs()
    A, B = a.astype(np.int64), b.astype(np.int64)
    sa, sb = s32(A), s32(B)
    nz = B != 0
    ok_s = nz & ~((A == INT_MIN) & (B == 0xFFFFFFFF))
    Bs = np.where(nz, B, 1)
    sbs = np.where(ok_s, sb, 1)
    sh = B & 31
    q = np.trunc(sa / sbs).astype(np.int64)
    pos = (sa >= 0) & (sb > 0)
    cols = [
        icol(A + B), icol(A - B), icol(A * B), icol(A // Bs, nz), icol(q, ok_s),
        icol(A % Bs, nz), icol(sa - q * sbs, ok_s & pos), icol(A << sh), icol(A >> sh),
        icol(sa >> sh), icol(A & B), icol(A | B), icol(A ^ B), icol(~A), icol(-sa),
        icol(np.abs(sa)), icol(np.minimum(sa, sb)), icol(np.maximum(sa, sb)),
        icol(np.minimum(A, B)), icol(np.maximum(A, B)),
        icol([bin(int(v)).count('1') for v in A]),
        icol([int(v).bit_length() - 1 for v in A]),
        icol(np.sign(sa)),
        icol((sa < sb) | ((A < B) << 1) | ((A == B) << 2) | ((sa >= sb) << 3)),
        icol(A * 7 + (B >> 3)), icol(np.where(sa < 0, sa, sb)),
    ]
    return dict(inputs=[a, b], cols=cols)


def fx_conv():
    x, u = floats(7, scale=None), ints(8)
    x[100:140] = np.random.default_rng(9).uniform(-3e9, 3e9, 40).astype(F32)
    with np.errstate(all='ignore'):
        U = u.astype(np.int64)
        fin = np.isfinite(x)
        ub = u.view(F32)
        normal = np.isfinite(ub) & ((np.abs(ub) >= 1.1754944e-38) | (ub == 0))
        half = lambda v: np.asarray(v, F32).astype(np.float16).view(np.uint16).astype(np.int64)
        fits16 = fin & (np.abs(x) <= 65504)
        cols = [
            fcol(s32(U).astype(F32), ulps=0), fcol(u.astype(F32), ulps=0),
            icol(np.trunc(np.clip(x, -1e9, 1e9)).astype(np.int64), fin),
            icol(np.trunc(np.clip(x, 0, 4e9)).astype(np.int64), fin),
            fcol(ub, ulps=0, mask=normal), fcol((u & 1).astype(F32), ulps=0),
            icol(x.view(np.uint32).astype(np.int64) ^ U), icol((U & 2) != 0),
            icol(half(x) | (half(-x) << 16), fits16),
            icol(np.trunc(x.astype(np.float64) * 0.5).astype(np.int64), fin & (np.abs(x) < 4e9)),
        ]
    return dict(inputs=[x, u], cols=cols)


def fx_p16():
    x, u = floats(10, scale=300.0), ints(13)
    u[128:160] = 0  # zero divisors (guarded in the shader)
    U = u.astype(np.int64) & 0xFFFF
    V = np.roll(U, -3)
    s16 = lambda v: np.where(v >= 2**15, v - 2**16, v)
    S, T = s16(U), s16(V)
    sh = V & 15
    cols = [Col('h') for _ in range(8)] + [
        icol((U + V) & 0xFFFF), icol((U * V) & 0xFFFF), icol((U << sh) & 0xFFFF),
        icol(U >> sh), icol((S >> (T & 15)) & 0xFFFF),
        icol(np.where(V == 0, 0, U // np.where(V == 0, 1, V))),
        icol(np.minimum(S, T) & 0xFFFF), Col('i')]
    return dict(inputs=[x, u], cols=cols)


def fx_shift_small():
    a, n = ints(40), ints(41)
    A, M = a.astype(np.int64), n.astype(np.int64)
    n16, n8, n32 = M & 15, M & 7, M & 31
    U, C = A & 0xFFFF, A & 0xFF
    S = np.where(U >= 2**15, U - 2**16, U)
    D = np.where(C >= 2**7, C - 2**8, C)
    cols = [icol((U << n16) & 0xFFFF), icol(U >> n16), icol((S >> n16) & 0xFFFF),
            icol((C << n8) & 0xFF), icol(C >> n8), icol((D >> n8) & 0xFF),
            icol((A << n32) & 0xFFFFFFFF), icol((S >> n32) & 0xFFFF)]
    return dict(inputs=[a, n], cols=cols)


def fx_vec():
    a, b = floats(14, scale=50.0).reshape(64, 4), floats(15, scale=50.0).reshape(64, 4)
    a, b = np.nan_to_num(a, posinf=7, neginf=-7), np.nan_to_num(b, posinf=3, neginf=-3)
    a = np.clip(a, -1e6, 1e6).astype(F32)
    b = np.clip(b, -1e6, 1e6).astype(F32)
    A, B = np.tile(a, (4, 1)).astype(np.float64), np.tile(b, (4, 1)).astype(np.float64)
    def dot(p, q):
        r = (p * q).sum(1)
        return r, np.abs(p * q).sum(1) * 2.0**-20 + 1e-38
    d4, t4 = dot(A, B)
    d3, t3 = dot(A[:, :3], B[:, :3])
    d2, t2 = dot(A[:, :2], B[:, 2:])
    rows = [A + B[:, ::-1], A * B - [1, 2, 3, 4],
            np.stack([d4, d3, d2, np.maximum(A[:, 0], B[:, 1])], 1),
            A + (B - A) * 0.5 + (A < B)]
    cols = []
    for v in range(4):
        for c in range(4):
            if v == 2 and c < 3:
                cols.append(fcol(rows[v][:, c], tol=[t4, t3, t2][c]))
            else:
                cols.append(fcol(rows[v][:, c]))
    return dict(inputs=[a.reshape(-1), b.reshape(-1)], cols=cols)


def fx_cfg():
    a, f = ints(16), floats(17, scale=30.0)
    steps, accs, g, last = [], [], [], []
    for i in range(N):
        n, s = int(a[i]) & 1023, 0
        while n > 1 and s < 200:
            n = 3 * n + 1 if n & 1 else n >> 1
            s += 1
        acc = 0
        for j in range(int(a[i]) & 15):
            if (j ^ i) % 3 == 0:
                continue
            acc += j * i
            if acc > 5000:
                break
        x = np.float64(f[i])
        if x > 0:
            gg = x * 2
        elif x < -10:
            gg = -x
        else:
            gg = x * 0 + x * 1 + x * 2 + x * 3
        steps.append(s); accs.append(acc); g.append(gg)
        last.append(gg if i > 100 else x)
    fin = np.isfinite(f)
    return dict(inputs=[a, f], cols=[icol(steps), icol(accs), fcol(g, mask=fin),
                                     fcol(last, mask=fin)])


def fx_mem():
    a = ints(18)
    s = (np.arange(64, dtype=np.uint32) * 3 + 1).astype(np.uint32)
    tbl = [3, 1, 4, 1, 5, 9, 2, 6]
    A = a.astype(np.int64)
    loc = lambda i, j: int(A[(i + j) & 255]) ^ j
    c0 = [loc(i, int(A[i]) & 15) + loc(i, (int(A[i]) >> 4) & 15) for i in range(N)]
    c1 = [tbl[int(A[i]) & 7] * 10 + tbl[(int(A[i]) >> 3) & 7] for i in range(N)]
    get = lambda k: int(s[k]) if k < 64 else 0
    c2 = [get(i) for i in range(N)]
    c3 = [get(int(A[i]) & 127) for i in range(N)]
    return dict(inputs=[a, s], cols=[icol(c0), icol(c1), icol(c2), icol(c3)])


def fx_builtins():
    a = ints(19)
    rows = []
    for g in range(4):
        for li in range(64):
            lx, ly = li % 8, li // 8
            rows.append([g * 8 + lx, ly, g, lx | (ly << 8), li, li % 32])
    r = np.array(rows, np.int64)
    return dict(inputs=[a], cols=[icol(r[:, c]) for c in range(6)])


def fx_sync():
    a = ints(20)
    return dict(inputs=[a], zero=True, words=3 + N, custom=check_sync)


def check_sync(air, msl, a):
    errs = []
    want = {0: N, 1: 0xFFFFFFFF, 2: N // 32}
    for arm, o in (('air', air), ('msl', msl)):
        for k, v in want.items():
            if o[k] != v:
                errs.append(f'{arm} o[{k}]={o[k]:#x} want {v:#x}')
        r = o[3:3 + N]
        bad = np.nonzero(r != (0xFFFFFFFF ^ a))[0]
        if len(bad):
            errs.append(f'{arm} subgroupOr wrong at {len(bad)} lanes, first {bad[0]}')
    if not np.array_equal(air, msl):
        errs.append('air != msl')
    return errs


TU = [0x9e3779b9, 0x7f4a7c15, 0xf39cc060, 0x5ced1b35, 0x85ebca6b, 0xc2b2ae35,
      0x27d4eb2f, 0x165667b1, 0xd3a2646c, 0xfd7046c5, 0xb55a4f09, 0x8f1bbcdc, 0x6ed9eba1, 0x5a827999,
      0xca62c1d6, 0x01000193, 0x811c9dc5, 0x1b873593, 0xcc9e2d51, 0xe6546b64, 0x3c6ef372, 0xa54ff53a,
      0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19, 0x6a09e667, 0xbb67ae85, 0x428a2f98, 0x71374491,
      0xb5c0fbcf, 0xe9b5dba5]
TF = np.array([0.5, -1.25, 3.0, 1e-3, -7.5, 100.0, 0.125, -0.0625, 9.0, 2.5, -3.75, 6.0, 0.2,
               -0.3, 0.7, 11.0, -13.0, 0.9, 1.1, -1.9, 4.5, 8.25, -16.0, 32.0, 0.01, -0.02, 64.5, 0.33,
               -0.66, 5.5, 7.0, 1.0], F32)


def fx_cdata():
    a = ints(21)
    A = a.astype(np.int64)
    tu = np.array(TU, np.int64)
    c0 = tu[A & 31] ^ tu[(A >> 5) & 31]
    c1 = TF[A & 31] * TF[(A >> 10) & 31]
    c2 = tu[(A >> 15) & 31] + np.trunc(TF[(A >> 20) & 31].astype(np.float64) * 4).astype(np.int64)
    # uint() of a negative float is undefined: reference only where tf >= 0
    return dict(inputs=[a], cols=[icol(c0), fcol(c1, ulps=0), icol(c2, TF[(A >> 20) & 31] >= 0)])


# ---------------------------------------------------------------- atomics, subgroups, textures
A5 = 0xA5A5A5A5


def fx_shared():
    a = ints(22)
    A = a.astype(np.int64)
    cols = [[] for _ in range(14)]
    for g in range(N // 64):
        x = A[g * 64:(g + 1) * 64]
        sx = s32(x)
        orx = 0
        for v in x:
            orx |= 1 << int(v & 31)
        xr = 0
        for v in x:
            xr ^= int(v)
        for l in range(64):
            n = int(x[l ^ 3])
            vals = [int(x[(l + 1) & 63]), (n + (n ^ 0x55) + (~n & 0xFFFFFFFF)),
                    None, int((x & 15).sum()), 0xFFFFFFFF, 0xFFFFFFFF & ~orx,
                    min(0xFFFFFFFF, int((x >> 1).min())), int(x.max()), xr, 1, 1, 2080,
                    min(0, int(sx.min())), max(0, int(sx.max()))]
            for c, v in enumerate(vals):
                if c == 2:
                    cols[c].append(float(int(x[63 - l]) & 255) + float(l))
                else:
                    cols[c].append(v)
    out = [icol(cols[c]) if c != 2 else fcol(cols[c], ulps=0) for c in range(14)]
    return dict(inputs=[a], cols=out)


def fx_gatomic():
    a = ints(23)
    return dict(inputs=[a], words=16 + N, custom=check_gatomic)


def check_gatomic(air, msl, a):
    A = a.astype(np.int64)
    orx = xr = 0
    for v in A:
        orx |= 1 << int(v & 31)
        xr ^= int(v)
    sA5 = int(s32(A5))
    want = {0: min(A5, int(A.min())), 1: max(A5, int(A.max())),
            2: min(sA5, int(s32(A).min())) & 0xFFFFFFFF, 3: max(sA5, int(s32(A).max())) & 0xFFFFFFFF,
            4: A5 & ~orx & 0xFFFFFFFF, 5: 0xFFFFFFFF, 6: A5 ^ xr, 8: A5 + 1,
            11: (A5 + N) & 0xFFFFFFFF, 12: A5, 13: A5, 14: A5, 15: A5}
    ex = (2 * A5 + N * (N + 1) // 2) & 0xFFFFFFFF
    perm = (A5 + np.arange(N, dtype=np.int64)) & 0xFFFFFFFF
    errs = []
    for arm, o in (('air', air), ('msl', msl)):
        for k, v in want.items():
            if int(o[k]) != v:
                errs.append(f'{arm} o[{k}]={int(o[k]):#x} want {v:#x}')
        if not 1 <= int(o[7]) <= N:
            errs.append(f'{arm} compSwap winner value {int(o[7]):#x}')
        if (int(o[9]) + int(o[10])) & 0xFFFFFFFF != ex:
            errs.append(f'{arm} exchange final + sum of previous = {(int(o[9]) + int(o[10])) & 0xFFFFFFFF:#x} want {ex:#x}')
        if not np.array_equal(np.sort(o[16:16 + N].astype(np.int64)), np.sort(perm)):
            errs.append(f'{arm} returned add values are not a permutation')
    return errs


def fx_gatomic64():
    a = ints(24)
    return dict(inputs=[a], words=4, custom=check_gatomic64, msl_optional=True)


def check_gatomic64(air, msl, a):
    A = a.astype(np.uint64)
    v = (A << np.uint64(32)) | np.roll(A, -7)
    init = np.uint64(0xA5A5A5A5A5A5A5A5)
    want = [min(init, v.min()), max(init, v.max())]
    errs = []
    for arm, o in (('air', air), ('msl', msl)):
        if o is None:
            continue
        got = o.view(np.uint64)
        for k in range(2):
            if got[k] != want[k]:
                errs.append(f'{arm} o64[{k}]={int(got[k]):#x} want {int(want[k]):#x}')
    return errs


def fx_subgroup():
    a = ints(25)
    f = np.random.default_rng(26).uniform(-10, 10, N).astype(F32)
    A = a.astype(np.int64)
    G = f.astype(np.float64)
    c = [[] for _ in range(24)]
    for sg in range(N // 32):
        x, g = A[sg * 32:(sg + 1) * 32], G[sg * 32:(sg + 1) * 32]
        x0, g0 = int(x[0]), f[sg * 32]
        bal = sum(1 << j for j in range(32) if x[j] & 1)
        prod = 1
        for v in x:
            prod = (prod * (int(v) | 1)) & 0xFFFFFFFF
        an, orr, xr = 0xFFFFFFFF, 0, 0
        for v in x:
            an &= int(v) | 0x10
            orr |= int(v) & 0xF0F0
            xr ^= int(v)
        sx = s32(x)
        for j in range(32):
            xi = int(x[j])
            row = [bal, 0, x0, float(np.float32(g0) * np.float32(2)), x0 ^ ((x0 + 1) & 0xFFFFFFFF) ^ ((x0 * 3) & 0xFFFFFFFF),
                   float(np.float32(g0) + np.float32(1)), (x0 >> 3) & 0xFFFF, float(g0),
                   int(x.sum()) & 0xFFFFFFFF, prod, int(x.min()), int(x.max()), int(sx.min()), int(sx.max()),
                   an, orr, xr, int((x >> 4).min()), int((x >> 4).max()),
                   int((x >> 8).sum()) & 0xFFFFFFFF, xr ^ 0,
                   float(xi & 0xFFFF), float(s32(xi >> 16 << 16) >> 16), float((xi >> 5) & 0xFFFF) * 0.5]
            for k, v in enumerate(row):
                c[k].append(v)
    fk = {3, 5, 7, 21, 22, 23}
    cols = []
    for k in range(24):
        if k in fk:
            cols.append(fcol(c[k], ulps=0))
        else:
            cols.append(icol(c[k]))
    return dict(inputs=[a, f], cols=cols)


def fx_vote():
    a = ints(35)
    A = a.astype(np.int64)
    c = [[] for _ in range(5)]
    for sg in range(N // 32):
        x = [int(v) for v in A[sg * 32:(sg + 1) * 32]]
        odd = [v for v in x if v & 1]
        w = [int(any((v & 63) == 0 for v in x)), int(all((v & 63) != 0 for v in x)),
             int(any(v > 0xF0000000 for v in x)), int(all(v > 0x01000000 for v in x))]
        dv = int(all(v < 0x40000000 for v in odd))
        for v in x:
            for k in range(4):
                c[k].append(w[k])
            c[4].append(dv if v & 1 else 7)
    return dict(inputs=[a], cols=[icol(c[k]) for k in range(5)])


def fx_shuffle():
    a = ints(27)
    f = np.random.default_rng(28).uniform(-10, 10, N).astype(F32)
    A, G = a.astype(np.int64), f.astype(np.float64)
    c = [[] for _ in range(8)]
    t4, t5 = [], []
    for sg in range(N // 32):
        x, g, ff = A[sg * 32:(sg + 1) * 32], G[sg * 32:(sg + 1) * 32], f[sg * 32:(sg + 1) * 32]
        fp = np.prod(1.0 + g * 0.01)
        for j in range(32):
            ln = (int(x[j]) >> 7) & 31
            q = int(x[ln])
            c[0].append(q)
            c[1].append(float(ff[ln ^ 5]))
            c[2].append(float(ff[31 - ln] * F32(3)))
            c[3].append(q ^ (~q & 0xFFFFFFFF) ^ (q >> 3) ^ 7)
            c[4].append(g.sum()); c[5].append(fp); c[6].append(g.min()); c[7].append(g.max())
            t4.append(np.abs(g).sum() * 2.0**-20 + 1e-30); t5.append(abs(fp) * 1e-5)
    cols = [icol(c[0]), fcol(c[1], ulps=0), fcol(c[2], ulps=0), icol(c[3]),
            fcol(c[4], tol=np.array(t4)), fcol(c[5], tol=np.array(t5)),
            fcol(c[6], ulps=0), fcol(c[7], ulps=0)]
    return dict(inputs=[a, f], cols=cols)


def tex_exact(air, msl, _):
    """Texture fixtures: no CPU reference (filtering is the hardware's); the
    whole output, storage images included, must be bit-identical to the MSL
    arm, and every invocation must have written its words."""
    errs = []
    if air.shape != msl.shape:
        return [f'size air={air.shape} msl={msl.shape}']
    bad = np.nonzero(air != msl)[0]
    if len(bad):
        i = bad[0]
        errs.append(f'{len(bad)} word diffs, first w={i} air={air[i]:#x} msl={msl[i]:#x}')
    return errs


def fx_tex_sample():
    r = np.random.default_rng(31)
    pa = r.uniform(-0.25, 1.25, (N, 8)).astype(F32)
    pa[:, 2] = r.uniform(-0.3, 1.0, N)          # 3D w, layer * 5
    pa[:, 3] = r.uniform(-1.0, 4.5, N)          # lod
    pa[:, 4] = r.uniform(0.0, 2.0, N)           # lod 2
    pa[:, 5] = r.uniform(-1.0, 4.9, N)          # float layer
    pa[:, 6] = r.uniform(-0.3, 0.3, N)          # grads, refs
    pa[:, 7] = r.uniform(-0.3, 1.0, N)
    pa[:8, 5] = [-0.5, 0.5, 1.5, 2.5, 3.49, 3.5, 7.0, -3.0]   # rint ties, clamps
    pa[:4, 3] = [0.0, 1.0, 2.5, 9.0]
    q = r.integers(-2, 10, (N, 4)).astype(np.int32)
    return dict(inputs=[pa, q], words=N * 48, custom=tex_exact, runner='texrun')


def fx_tex_image():
    q = np.random.default_rng(32).integers(0, 2**32, (N, 4), dtype=np.uint64).astype(np.uint32)
    return dict(inputs=[q], words=N * 16, custom=tex_exact, runner='texrun')


def fx_tex_gather():
    r = np.random.default_rng(33)
    pa = r.uniform(-0.25, 1.25, (N, 8)).astype(F32)
    pa[:, 2] = r.uniform(-0.3, 1.0, N)          # layer * 5
    pa[:, 5] = r.uniform(-1.0, 4.9, N)          # float layer
    pa[:, 6] = r.uniform(0.0, 1.0, N)           # compare refs
    pa[:, 7] = r.uniform(0.0, 1.0, N)
    pa[:8, 5] = [-0.5, 0.5, 1.5, 2.5, 3.49, 3.5, 7.0, -3.0]   # rint ties, clamps
    return dict(inputs=[pa], words=N * 48, custom=tex_exact, runner='texrun')


def fx_tex_atomic():
    q = np.random.default_rng(34).integers(0, 2**32, (N, 4), dtype=np.uint64).astype(np.uint32)
    return dict(inputs=[q], words=N * 16, custom=tex_exact, runner='texrun')


def fx_ubo():
    """Constant-offset uniform reads plus one dynamic read."""
    a = ints(36)
    U = (np.arange(64, dtype=np.uint64) * 0x9E3779B1 + 7).astype(np.uint32)
    A = a.astype(np.uint64)
    c0 = (U[3 * 4 + 1].astype(np.uint64) * A + U[0]) & 0xffffffff
    c1 = U[15 * 4 + 3] ^ a
    c2 = U[(a & 15).astype(np.int64) * 4 + 2]
    return dict(inputs=[U, a], cols=[icol(c0), icol(c1), icol(c2)], env={'FIXRUN_UBO': '2'})



FIXTURES = {
    'f32_arith': fx_f32_arith, 'f32_math': fx_f32_math, 'f32_cmp': fx_f32_cmp,
    'i32_arith': fx_i32_arith, 'conv': fx_conv, 'p16': fx_p16, 'vec': fx_vec,
    'shift_small': fx_shift_small, 'nan_sel': fx_nan_sel, 'nan_safe': fx_nan_safe,
    'cfg': fx_cfg, 'mem': fx_mem, 'builtins': fx_builtins, 'sync': fx_sync,
    'f32_safe': fx_f32_arith, 'cdata': fx_cdata,
    'shared': fx_shared, 'gatomic': fx_gatomic, 'gatomic64': fx_gatomic64,
    'subgroup': fx_subgroup, 'shuffle': fx_shuffle, 'vote': fx_vote,
    'tex_sample': fx_tex_sample, 'tex_image': fx_tex_image,
    'tex_gather': fx_tex_gather, 'tex_atomic': fx_tex_atomic, 'ubo': fx_ubo,
}


# ---------------------------------------------------------------- run
def run_arm(drv, name, spv, words, inputs, out_dir, air, zero, runner='fixrun', extra=None):
    tag = 'air' if air else 'msl'
    env = {k: v for k, v in os.environ.items()
           if not k.startswith(('MESA_', 'FIXRUN_', 'VK_ICD_', 'VK_DRIVER_'))}
    env['MESA_SHADER_CACHE_DISABLE'] = '1'
    if air:
        env.update(kv.split('=', 1) for kv in os.environ.get('FIX_AIR_ENV', '').split())
        dump = f'{out_dir}/{name}.emit'
        os.makedirs(dump, exist_ok=True)
        env.update(MESA_KK_AIR='1', MESA_KK_AIR_EMIT_DUMP=dump)
    if zero:
        env['FIXRUN_ZERO'] = '1'
    env.update(extra or {})
    out = f'{out_dir}/{name}.{tag}.bin'
    loader, icd = drv
    cmd = [f'{FIX}/{runner}', loader, icd, spv, str(N // 64), str(words * 4), out] + inputs
    p = subprocess.run(cmd, env=env, capture_output=True, text=True, timeout=120)
    open(f'{out_dir}/{name}.{tag}.err', 'w').write(p.stderr)
    if p.returncode or not os.path.exists(out):
        return None, p.stderr + f'\nexit {p.returncode}'
    return np.fromfile(out, np.uint32), p.stderr


def compare(cols, air, msl, k):
    errs, shared = [], []
    air, msl = air.reshape(N, k), msl.reshape(N, k)
    for c, col in enumerate(cols):
        ga, gm = air[:, c], msl[:, c]
        if col.kind == 'a':  # AIR only
            bad = np.nonzero(col.mask & (ga != col.ref))[0]
            if len(bad):
                errs.append(f'col {c}: {len(bad)} CPU-reference misses, i={bad[0]}')
            continue
        if col.kind == 'i':
            bad = np.nonzero(ga != gm)[0]
            if len(bad):
                i = bad[0]
                errs.append(f'col {c}: {len(bad)} int diffs, i={i} air={ga[i]:#x} msl={gm[i]:#x}')
        else:
            if col.kind == 'h':
                hi = np.nonzero((ga >> 16) != (gm >> 16))[0]
                if len(hi):
                    errs.append(f'col {c}: {len(hi)} high-half diffs, i={hi[0]}')
                fa = (ga & 0xFFFF).astype(np.uint16).view(np.float16).astype(np.float64)
                fm = (gm & 0xFFFF).astype(np.uint16).view(np.float16).astype(np.float64)
                oa, om = ordered(ga & 0xFFFF, 16), ordered(gm & 0xFFFF, 16)
            else:
                fa, fm = ga.view(F32).astype(np.float64), gm.view(F32).astype(np.float64)
                oa, om = ordered(ga, 32), ordered(gm, 32)
            cls = np.nonzero(fclass(fa) != fclass(fm))[0]
            if len(cls):
                i = cls[0]
                errs.append(f'col {c}: {len(cls)} NaN/inf class diffs, i={i} air={fa[i]!r} msl={fm[i]!r}')
            fin = (fclass(fa) == 0) & (fclass(fm) == 0)
            far = np.nonzero(fin & (np.abs(oa - om) > 4))[0]
            if len(far):
                i = far[0]
                errs.append(f'col {c}: {len(far)} beyond 4 ulp of msl, i={i} air={fa[i]!r} msl={fm[i]!r}')
        if col.ref is None:
            continue
        m = col.mask
        if col.kind == 'i':
            ra = m & (ga.astype(np.uint64) != col.ref)
            rm = m & (gm.astype(np.uint64) != col.ref)
            fmt = lambda v: f'{int(v):#x}'
        else:
            if col.kind == 'h':
                va, vm = fa, fm
            else:
                va, vm = ga.view(F32).astype(np.float64), gm.view(F32).astype(np.float64)
            with np.errstate(invalid='ignore'):
                ra = m & ~(np.abs(va - col.ref) <= col.tol)
                rm = m & ~(np.abs(vm - col.ref) <= col.tol)
            fmt = repr
        gate = np.nonzero(ra & ~rm)[0]
        if len(gate):
            i = gate[0]
            errs.append(f'col {c}: {len(gate)} CPU-reference misses (msl meets it), i={i} air={fmt(va[i] if col.kind != "i" else ga[i])} ref={fmt(col.ref[i])}')
        both = np.nonzero(ra & rm)[0]
        if len(both) and col.kind == 'i':
            errs.append(f'col {c}: {len(both)} CPU-reference misses on both arms, i={both[0]}')
        elif len(both):
            shared.append(f'col {c}: {len(both)} (i={both[0]})')
    return errs, shared


def main():
    if len(sys.argv) < 4:
        sys.exit(__doc__)
    drv = (os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2]))
    out_dir = os.path.abspath(sys.argv[3])
    names = sys.argv[4:] or list(FIXTURES)
    for n in names:
        if n not in FIXTURES:
            sys.exit(f'unknown fixture {n}')
    if os.path.exists(out_dir):
        sys.exit(f'{out_dir} exists')
    kkenv = [k for k in os.environ if k.startswith('MESA_KK_')]
    if kkenv:
        sys.exit(f'unset these first: {kkenv}')
    os.makedirs(out_dir)
    fails = 0
    log = open(f'{out_dir}/summary.txt', 'w')
    def say(s):
        print(s); log.write(s + '\n'); log.flush()
    say(f'driver {drv[1]}')
    for name in names:
        fx = FIXTURES[name]()
        ins = []
        for j, arr in enumerate(fx['inputs']):
            p = f'{out_dir}/{name}.in{j}.bin'
            np.ascontiguousarray(arr).tofile(p)
            ins.append(p)
        k = len(fx['cols']) if 'cols' in fx else None
        words = fx.get('words', N * (k or 0))
        spv = f'{FIX}/glsl/{name}.spv'
        zero = fx.get('zero', False)
        rn = fx.get('runner', 'fixrun')
        ex = fx.get('env')
        msl, emsl = run_arm(drv, name, spv, words, ins, out_dir, False, zero, rn, ex)
        air, eair = run_arm(drv, name, spv, words, ins, out_dir, True, zero, rn, ex)
        errs, shared, notes = [], [], []
        if msl is None and air is not None and fx.get('msl_optional'):
            notes.append('MSL arm failed (see .msl.err), AIR checked against the CPU only')
        elif msl is None or air is None:
            errs.append(f'run failed: msl={msl is not None} air={air is not None}')
        emitted = re.findall(r'^KKAIR h=([0-9a-f]{16}) len=\d+ from=emitter$', eair, re.M)
        fb = re.findall(r'^KKAIR fallback reason=.*$', eair, re.M)
        if len(emitted) != 1 or fb:
            errs.append(f'{len(emitted)} KKAIR from=emitter line(s), want 1'
                        + (f'; {len(fb)} fallback(s), first: {fb[0]}' if fb else ''))
        if 'from=emitter' in emsl or 'KKAIR' in emsl:
            errs.append('MSL arm printed a KKAIR line')
        if not errs:
            if 'custom' in fx:
                errs += fx['custom'](air, msl, fx['inputs'][0])
            else:
                e, shared = compare(fx['cols'], air, msl, k)
                errs += e
        libs = sorted(f for f in os.listdir(f'{out_dir}/{name}.emit') if f.endswith('.metallib')) \
            if os.path.isdir(f'{out_dir}/{name}.emit') else []
        for f in libs:
            v = subprocess.run(['xcrun', 'air-validate', f'{out_dir}/{name}.emit/{f}'],
                               capture_output=True, text=True)
            if v.returncode:
                errs.append(f'air-validate {f}: exit {v.returncode} {v.stdout.strip()[:200]} {v.stderr.strip()[:200]}')
        if not errs and libs != sorted(f'air-{h}.metallib' for h in emitted):
            errs.append(f'dumped {libs}, emitter line says {emitted}')
        verdict = 'FAIL' if errs else 'PASS'
        fails += bool(errs)
        say(f'{verdict} {name}: {len(libs)} metallib(s)' + (f'; CPU-ref misses shared with MSL: {", ".join(shared)}' if shared else '')
            + ''.join(f'; {n}' for n in notes))
        for e in errs:
            say(f'    {e}')
    say(f'{len(names) - fails}/{len(names)} PASS')
    sys.exit(1 if fails else 0)


if __name__ == '__main__':
    main()
