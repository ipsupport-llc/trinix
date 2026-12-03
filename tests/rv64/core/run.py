"""tests/rv64/core/run.py - the rv64 suite: trivm's RV64 core (`trivm -m rv64`).

1. Our programs in tests/rv64/core/progs/*.s: host calls, the device window,
   the boot information, traps and delegation, Sv39, the CLINT timer.
   Each one's expected stdout is NAME.out next to it; a first line
   `# exit: N` gives its exit status (0 by default), a line `# disk`
   attaches a scratch disk, `# stdin: TEXT` feeds TEXT and a newline,
   `# stdin-eof-after: MS` closes stdin only MS milliseconds later,
   `# args: ...` adds options for trivm.
2. riscv-tests (BSD-3-Clause, the Regents of the University of
   California) at the pinned revision below, fetched into out/ on the
   first run and never kept in the repository: every rv64ui, rv64um,
   rv64ua, rv64uf, rv64ud, rv64mi and rv64si test of their Makefrag
   lists, as -p- tests,
   except the few in EXCLUDED (each with its reason). The host's C
   preprocessor expands them with our env/riscv_test.h and rvasm.py
   assembles them (docs/ISA-RV64.md "Tests"). Without network on the
   first run this part is skipped with a message.
3. A negative control: rv64ui/add.S with one expected value changed
   must fail, with the number of that test.
"""
import concurrent.futures
import os
import re
import subprocess
import sys
import tarfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from rvasm import assemble, AsmError  # noqa: E402

# the tree with out/trivm: three levels up here, or $TRIVM_ROOT (the
# emulator's own repository keeps this suite at another depth)
ROOT = os.environ.get("TRIVM_ROOT") or os.path.dirname(os.path.dirname(os.path.dirname(HERE)))
OUT = os.path.join(ROOT, "out", "test-rv64")
TRIVM = os.path.join(ROOT, "out", "trivm")
REV = "1b3f8bd665d79e5985753a558dae4e3718e2edc8"
URL = f"https://github.com/riscv-software-src/riscv-tests/archive/{REV}.tar.gz"
CACHE = os.path.join(ROOT, "out", "riscv-tests")
SRC = os.path.join(CACHE, f"riscv-tests-{REV}")
SUITES = ["rv64ui", "rv64um", "rv64ua", "rv64uf", "rv64ud", "rv64mi", "rv64si"]
EXCLUDED = {
    "rv64mi-ma_fetch": "needs the C extension, which the core does not have",
    "rv64si-ma_fetch": "needs the C extension, which the core does not have",
    "rv64mi-pmpaddr": "PMP registers are storage only (no granularity, no checks)",
}


def cpp(path, extra=()):
    r = subprocess.run(["cc", "-E", "-P", "-x", "assembler-with-cpp", "-D__riscv_xlen=64",
                        "-D__riscv_flen=64",
                        "-I", os.path.join(HERE, "env"), *extra, path],
                       capture_output=True, text=True)
    if r.returncode:
        raise AsmError("cpp: " + r.stderr.strip())
    return r.stdout


def run_elf(elf, stdin=b"", disk=None, extra=(), eof_after=0):
    args = [TRIVM, "-m", "rv64", "-v", *extra] + (["-d", disk] if disk else []) + [elf]
    if eof_after:                       # the input now, its end later
        import time
        p = subprocess.Popen(args, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        p.stdin.write(stdin)
        p.stdin.flush()
        time.sleep(eof_after / 1000)
        p.stdin.close()
        try:
            out, err = p.communicate(timeout=60)
        except subprocess.TimeoutExpired:
            p.kill()
            p.communicate()
            return None, b"", "timeout"
        return p.returncode, out, err.decode(errors="replace")
    try:
        r = subprocess.run(args, input=stdin, capture_output=True, timeout=60)
    except subprocess.TimeoutExpired:
        return None, b"", "timeout"
    return r.returncode, r.stdout, r.stderr.decode(errors="replace")


def build(src_text, name):
    elf = os.path.join(OUT, name + ".elf")
    with open(elf, "wb") as f:
        f.write(assemble(src_text))
    return elf


def prog(path):
    name = os.path.basename(path)[:-2]
    head = open(path).read().split("\n", 1)[0]
    m = re.match(r"#\s*exit:\s*(\d+)", head)
    want_rc = int(m.group(1)) if m else 0
    want = open(path[:-2] + ".out", "rb").read()
    disk = None
    if "# disk" in open(path).read():
        disk = os.path.join(OUT, name + ".disk")
        with open(disk, "wb") as f:
            f.write(bytes(range(256)) * 32)          # two 4096-byte sectors
    try:
        elf = build(cpp(path), "prog-" + name)
    except AsmError as e:
        return f"FAIL {name} (build: {e})"
    m = re.search(r"^# stdin: (.*)$", open(path).read(), re.M)
    stdin = (m.group(1) + "\n").encode() if m else b""
    e = re.search(r"^# stdin-eof-after: (\d+)$", open(path).read(), re.M)
    m = re.search(r"^# args: (.*)$", open(path).read(), re.M)
    rc, out, err = run_elf(elf, stdin, disk, m.group(1).split() if m else (), int(e.group(1)) if e else 0)
    if rc != want_rc or out != want:
        return f"FAIL {name} (rc={rc}, want {want_rc})\n  got:  {out!r}\n  want: {want!r}\n  {err.strip()}"
    return f"ok   {name}"


def fetch():
    if os.path.isdir(SRC):
        return True
    os.makedirs(CACHE, exist_ok=True)
    tgz = os.path.join(CACHE, REV + ".tar.gz")
    r = subprocess.run(["curl", "-sSfL", "--max-time", "120", "-o", tgz + ".part", URL],
                       capture_output=True, text=True)
    if r.returncode:
        print(f"skip riscv-tests: cannot fetch {URL} ({r.stderr.strip()})")
        return False
    os.replace(tgz + ".part", tgz)
    with tarfile.open(tgz) as t:
        try:
            t.extractall(CACHE, filter="data")
        except TypeError:                            # Python before 3.12
            t.extractall(CACHE)
    return os.path.isdir(SRC)


def makefrag_list(suite):
    text = open(os.path.join(SRC, "isa", suite, "Makefrag")).read()
    m = re.search(rf"^{suite}_sc_tests\s*=((?:.*\\\n)*.*)$", text, re.M)
    names = m.group(1).replace("\\\n", " ").split() if m else []
    if not names:
        raise SystemExit(f"FAIL {suite}: no test list in its Makefrag")
    return names


def riscv_test(suite, name, text=None, tag=None):
    """(ok, line, a0): pass means exit status 0 with a0 = 0 and no output"""
    tag = tag or f"{suite}-p-{name}"
    path = os.path.join(SRC, "isa", suite, name + ".S")
    try:
        if text is None:
            text = cpp(path, ["-I", os.path.join(SRC, "isa", "macros", "scalar")])
        elf = build(text, tag)
    except AsmError as e:
        return False, f"FAIL {tag} (build: {e})", None
    rc, out, err = run_elf(elf)
    m = re.search(r"\[halt: code=(-?\d+) a0=(-?\d+)", err)
    a0 = int(m.group(2)) if m else None
    if rc == 0 and a0 == 0 and out == b"":
        return True, f"ok   {tag}", a0
    return False, f"FAIL {tag} (rc={rc}, a0={a0}) {err.strip()[-200:]}", a0


def negative_control():
    path = os.path.join(SRC, "isa", "rv64ui", "add.S")
    src = open(path).read()
    bad = src.replace("TEST_RR_OP( 3,  add, 0x00000002,", "TEST_RR_OP( 3,  add, 0x00000003,")
    if bad == src:
        return False, "FAIL negative control (test 3 of add.S not found)"
    tmp = os.path.join(OUT, "add-wrong.S")
    with open(tmp, "w") as f:
        f.write(bad)
    text = cpp(tmp, ["-I", os.path.join(SRC, "isa", "macros", "scalar")])
    ok, line, a0 = riscv_test("rv64ui", "add", text, "negative-add")
    if not ok and a0 == 3:
        return True, "ok   negative control (a wrong expected value fails test 3)"
    return False, f"FAIL negative control: {line}"


def main():
    os.makedirs(OUT, exist_ok=True)
    fail = 0
    progs = sorted(f for f in os.listdir(os.path.join(HERE, "progs")) if f.endswith(".s"))
    for p in progs:
        line = prog(os.path.join(HERE, "progs", p))
        print(line)
        fail |= not line.startswith("ok")
    if not fetch():
        return fail
    jobs = [(s, n) for s in SUITES for n in makefrag_list(s) if f"{s}-{n}" not in EXCLUDED]
    with concurrent.futures.ThreadPoolExecutor(8) as ex:
        results = list(ex.map(lambda j: riscv_test(*j), jobs))
    count = {s: [0, 0] for s in SUITES}
    for (s, _), (ok, line, _) in zip(jobs, results):
        count[s][1] += 1
        count[s][0] += ok
        if not ok:
            print(line)
            fail = 1
    print("riscv-tests " + REV[:12] + ": " +
          ", ".join(f"{s} {c[0]}/{c[1]}" for s, c in count.items()) +
          f" ({len(EXCLUDED)} excluded: {', '.join(sorted(EXCLUDED))})")
    ok, line = negative_control()
    print(line)
    fail |= not ok
    return fail


if __name__ == "__main__":
    sys.exit(main())
