#!/usr/bin/env python3
import random, subprocess, os, sys, time

CODE = "./code"
DB = "bpt.dat"

def reference(cmds):
    store = {}
    out = []
    for c in cmds:
        if c[0] == "insert":
            store.setdefault(c[1], set()).add(c[2])
        elif c[0] == "delete":
            if c[1] in store:
                store[c[1]].discard(c[2])
                if not store[c[1]]:
                    del store[c[1]]
        else:
            if c[1] in store and store[c[1]]:
                out.append(" ".join(str(x) for x in sorted(store[c[1]])))
            else:
                out.append("null")
    return out

def to_input(cmds):
    lines = [str(len(cmds))]
    for c in cmds:
        if c[0] == "find":
            lines.append(f"find {c[1]}")
        else:
            lines.append(f"{c[0]} {c[1]} {c[2]}")
    return "\n".join(lines) + "\n"

def gen(rng, n, npool, vrange, ilen_range):
    pool = ["".join(rng.choice("abXZ09") for _ in range(rng.randint(*ilen_range))) for _ in range(npool)]
    cmds = []
    for _ in range(n):
        r = rng.random()
        idx = rng.choice(pool) if rng.random() < 0.85 else "".join(rng.choice("abXZ09") for _ in range(rng.randint(*ilen_range)))
        if r < 0.5:
            cmds.append(("insert", idx, rng.randint(*vrange)))
        elif r < 0.75:
            cmds.append(("delete", idx, rng.randint(*vrange)))
        else:
            cmds.append(("find", idx, None))
    return cmds

def check(name, got_lines, expected):
    got = [l for l in got_lines if l != ""]
    if len(got) != len(expected):
        print(f"[{name}] LEN MISMATCH got={len(got)} exp={len(expected)}")
        for i in range(min(5,len(got))): print(" got",got[i],"exp",expected[i])
        return False
    bad=0
    for i,(g,e) in enumerate(zip(got,expected)):
        if g!=e:
            if bad<5: print(f"[{name}] L{i} got={g!r} exp={e!r}")
            bad+=1
    if bad: print(f"[{name}] {bad} mismatches"); return False
    print(f"[{name}] OK ({len(expected)} finds)")
    return True

# 1) Large correctness test (single run)
rng = random.Random(7)
n = 300000
cmds = gen(rng, n, 200, (-1000000, 1000000), (1, 20))
exp = reference(cmds)
if os.path.exists(DB): os.remove(DB)
inp = to_input(cmds)
t0 = time.time()
p = subprocess.run([CODE], input=inp, capture_output=True, text=True)
dt = time.time()-t0
print(f"large single run: returncode={p.returncode} time={dt:.2f}s stderr={p.stderr[:200]}")
if p.returncode==0:
    check("large", p.stdout.split("\n"), exp)

# 2) Edge cases: extreme values + 64-byte index + one index with many values
rng = random.Random(99)
cmds=[]
idx_big = "I"*20
# insert many values for one index (spanning multiple leaves)
for v in range(-5000, 5000):
    cmds.append(("insert", "COMMON", v))
# interleave finds and deletes
for _ in range(200):
    cmds.append(("find","COMMON",None))
    cmds.append(("delete","COMMON", rng.randint(-5000,4999)))
    cmds.append(("find","COMMON",None))
# extreme value indices
cmds.append(("insert", "MIN", -2147483648))
cmds.append(("insert", "MAX", 2147483647))
cmds.append(("find", "MIN", None))
cmds.append(("find", "MAX", None))
cmds.append(("delete","MIN", -2147483648))
cmds.append(("find", "MIN", None))
# 64-byte index
idx64 = "x"*64
cmds.append(("insert", idx64, 42))
cmds.append(("insert", idx64, 7))
cmds.append(("find", idx64, None))
exp2 = reference(cmds)
if os.path.exists(DB): os.remove(DB)
p = subprocess.run([CODE], input=to_input(cmds), capture_output=True, text=True)
print("edge returncode=", p.returncode, "stderr=", p.stderr[:200])
if p.returncode==0:
    check("edge", p.stdout.split("\n"), exp2)

# 3) Multi-run large (contiguous) persistence stress
rng = random.Random(3)
cmds = gen(rng, 120000, 100, (-500000,500000), (1,15))
exp3 = reference(cmds)
if os.path.exists(DB): os.remove(DB)
k = 30000
allout=[]
t0=time.time()
for i in range(0, len(cmds), k):
    ch = cmds[i:i+k]
    p = subprocess.run([CODE], input=to_input(ch), capture_output=True, text=True)
    if p.returncode!=0:
        print("multirun large NONZERO", p.returncode, p.stderr[:200]); break
    allout.extend(p.stdout.split("\n"))
print(f"multirun large time={time.time()-t0:.2f}s")
check("multirun-large", allout, exp3)
