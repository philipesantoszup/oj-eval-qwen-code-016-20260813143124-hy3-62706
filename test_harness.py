#!/usr/bin/env python3
import random, subprocess, os, sys

CODE = "./code"
DB = "bpt.dat"

def gen_commands(rng, n, npool, valrange):
    # index pool: produce npool distinct base strings, then pick from them + occasional random
    pool = []
    for i in range(npool):
        L = rng.randint(1, 12)
        s = "".join(rng.choice("abcXYZ0123_") for _ in range(L))
        pool.append(s)
    cmds = []
    for _ in range(n):
        r = rng.random()
        idx = rng.choice(pool) if rng.random() < 0.8 else "".join(rng.choice("abcXYZ0123_") for _ in range(rng.randint(1,8)))
        if r < 0.45:
            v = rng.randint(*valrange)
            cmds.append(("insert", idx, v))
        elif r < 0.75:
            v = rng.randint(*valrange)
            cmds.append(("delete", idx, v))
        else:
            cmds.append(("find", idx, None))
    return cmds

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
        else:  # find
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

def run_single(cmds):
    if os.path.exists(DB): os.remove(DB)
    inp = to_input(cmds)
    p = subprocess.run([CODE], input=inp, capture_output=True, text=True)
    if p.returncode != 0:
        print("NONZERO EXIT", p.returncode, p.stderr)
        return None
    return p.stdout.split("\n")

def run_multirun(cmds, nchunks):
    if os.path.exists(DB): os.remove(DB)
    # contiguous chunks: chunk i runs after chunk i-1, state persists via bpt.dat
    k = (len(cmds) + nchunks - 1) // nchunks
    all_out = []
    for i in range(0, len(cmds), k):
        ch = cmds[i:i+k]
        if not ch: continue
        inp = to_input(ch)
        p = subprocess.run([CODE], input=inp, capture_output=True, text=True)
        if p.returncode != 0:
            print("MULTIRUN NONZERO", p.returncode, p.stderr)
            return None
        all_out.extend(p.stdout.split("\n"))
    return all_out

def check(name, got_lines, expected):
    # got_lines may have trailing empty strings
    got = [l for l in got_lines if l != ""]
    if len(got) != len(expected):
        print(f"[{name}] LENGTH MISMATCH got={len(got)} exp={len(expected)}")
        print(" first got:", got[:5])
        print(" first exp:", expected[:5])
        return False
    bad = 0
    for i, (g, e) in enumerate(zip(got, expected)):
        if g != e:
            if bad < 5:
                print(f"[{name}] LINE {i} MISMATCH\n  got: {g!r}\n  exp: {e!r}")
            bad += 1
    if bad:
        print(f"[{name}] {bad} mismatches")
        return False
    print(f"[{name}] OK ({len(expected)} find outputs)")
    return True

def main():
    rng = random.Random(12345)
    fails = 0
    for t in range(40):
        n = rng.randint(1, 600)
        npool = rng.randint(1, 8)
        valrange = (-50, 50) if rng.random()<0.5 else (-100000, 100000)
        cmds = gen_commands(rng, n, npool, valrange)
        exp = reference(cmds)
        # single run
        g1 = run_single(cmds)
        if g1 is None: fails += 1; continue
        if not check(f"single t{t}", g1, exp): fails += 1
        # multi-run (state persisted across invocations)
        if os.path.exists(DB): os.remove(DB)
        g2 = run_multirun(cmds, rng.randint(2, 6))
        if g2 is None: fails += 1; continue
        if not check(f"multirun t{t}", g2, exp): fails += 1
    print("FAILS:", fails)

if __name__ == "__main__":
    main()
