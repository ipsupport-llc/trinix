#!/usr/bin/env python3
"""runner.py - run agent(1) sessions for tasks inside trinix
(README.md).

    python3 tools/sessions/runner.py --tasks tools/sessions/tasks \
        --proxy 8321 --out out/session-run

One emulator boots once with the NIC and dropbear (tests/ssh mechanics);
the host drives it over ssh, nothing is typed on the console. Inside it,
one jail `sess` (mkjail -n, pkg install agent once); per task a clean
/w/<id> in the jail gets the task's files, then

    timeout <limit> agent -y --log /w/<id>.jsonl \
        -u http://10.0.2.2:<proxy>/s/<id>/v1 "<task.txt>"

runs under the jail, then check.sh in the same directory (exit 0 = the
work is right). The host also bounds the whole ssh call at 2*limit.

Results land in --out: one line per session in results.txt
(task, session, agent status, check status, seconds of each), the
agent's own --log and the proxy's JSONL per session, and kept/<task>/
holding the proxy log of every session whose check passed (the training
set: only verified work, as MultiPL-T wants).

A task directory has task.txt (the instruction), files/ (optional, the
starting tree copied into /w/<id>) and check.sh (run in /w/<id>).

Needs: out/trivm, the machine's bios, and out/mirror (make toolchain
buildkernel buildworld pkgmirror). --machine riscv64 runs the same on
`out/trivm -m rv64`. Everything stays on 127.0.0.1; the guest's work
image is a scratch one under --out, never out/disk-*.img.
"""
import argparse, os, re, shutil, signal, subprocess, sys, tempfile, time

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
SID = re.compile(r"^[A-Za-z0-9_-]{1,64}$")


def sh(cmd, **kw):
    return subprocess.run(cmd, capture_output=True, text=True, **kw)


class Runner:
    def __init__(self, a):
        self.a = a
        self.out = os.path.abspath(a.out)
        os.makedirs(self.out, exist_ok=True)
        self.procs = []
        self.m = a.machine
        if self.m == "riscv64":
            self.emu = ["-m", "rv64", "--no-host-calls", "-n", "-N", "0:22"]
            self.bios = "out/riscv64/bios.elf"
        else:
            self.emu = ["-n", "-N", "0:22", "-c", "2"]
            self.bios = "out/bios.trx"

    def start(self, cmd, **kw):
        p = subprocess.Popen(cmd, **kw)
        self.procs.append(p)
        return p

    def ssh(self, remote, limit=120):
        return sh(["timeout", str(limit), "ssh"] + self.opts + ["-p", self.port,
                   "root@127.0.0.1", remote])

    def scp_to(self, src, dst, limit=120):
        return sh(["timeout", str(limit), "scp", "-O", "-r"] + self.opts + ["-P", self.port,
                   src, "root@127.0.0.1:" + dst])

    def scp_from(self, src, dst, limit=120):
        return sh(["timeout", str(limit), "scp", "-O"] + self.opts + ["-P", self.port,
                   "root@127.0.0.1:" + src, dst])

    def jexec(self, remote, limit=120):
        return self.ssh("jexec sess sh -c " + q(remote), limit)

    def boot(self):
        a = self.a
        key = os.path.join(self.out, "id")
        sh(["ssh-keygen", "-q", "-t", "ed25519", "-N", "", "-f", key]).check_returncode()
        env = dict(os.environ, TRINIX_NO_TRILM="1", MACHINE=self.m)
        disk = os.path.join(self.out, "guest.img")
        sh(["sh", "os/mkdisk.sh", disk], env=env).check_returncode()
        for src, dst in (("tests/lib/autologin", "/etc/autologin"),
                         ("tests/lib/rc.conf", "/etc/rc.conf"),
                         (key + ".pub", "/root/.ssh/authorized_keys")):
            if dst.startswith("/root/.ssh"):
                sh(["out/tfs", "mkdir", disk, "/root/.ssh"]).check_returncode()
            r = sh(["out/tfs", "put", disk, src, dst])
            r.check_returncode()
        sh(["out/tfs", "chmod", disk, "700", "/root/.ssh"]).check_returncode()
        sh(["out/tfs", "chmod", disk, "600", "/root/.ssh/authorized_keys"]).check_returncode()

        # the package mirror for `pkg install agent` inside the jail
        rel = open("os/release").read().strip()
        if not os.path.exists("out/mirror/releases/%s/%s/index" % (rel, self.m)):
            sys.exit("runner: no out/mirror (make pkgmirror)")
        mirror = self.start(["python3", "-I", "tests/lib/httpdir.py", "out/mirror"],
                            stdout=subprocess.PIPE, text=True)
        mport = mirror.stdout.readline().strip()
        conf = os.path.join(self.out, "pkg.conf")
        open(conf, "w").write("mirror http://mirror.trinixos.com:%s/\n" % mport)
        sh(["out/tfs", "put", disk, conf, "/etc/pkg.conf"]).check_returncode()

        fwd = os.path.join(self.out, "fwd")
        env = dict(os.environ, TRIVM_FORWARDS=fwd)
        self.console = open(os.path.join(self.out, "console.log"), "w")
        self.start([os.path.abspath("out/trivm")] + self.emu +
                   ["-d", disk, self.bios], env=env,
                   stdin=subprocess.DEVNULL, stdout=self.console, stderr=subprocess.STDOUT)
        deadline = time.time() + 60
        while not os.path.exists(fwd) or not open(fwd).read().strip():
            if time.time() > deadline:
                sys.exit("runner: no port forward (console %s)" % self.console.name)
            time.sleep(0.2)
        self.port = open(fwd).read().split()[0]
        self.opts = ["-F", "/dev/null", "-o", "IdentitiesOnly=yes", "-o", "IdentityAgent=none",
                     "-o", "StrictHostKeyChecking=no",
                     "-o", "UserKnownHostsFile=" + os.path.join(self.out, "known_hosts"),
                     "-o", "LogLevel=ERROR", "-o", "ConnectTimeout=10", "-i", key]

        deadline = time.time() + 600
        while True:
            if self.ssh("true", limit=15).returncode == 0:
                break
            if time.time() > deadline:
                sys.exit("runner: dropbear never answered (console %s)" % self.console.name)
            time.sleep(3)
        self.ssh("mkjail -n sess", limit=300).check_returncode()
        r = self.jexec("pkg update && pkg install agent && ls /pkg/bin && echo PATH=$PATH",
                       limit=300)
        sys.stderr.write(r.stdout + r.stderr)
        r.check_returncode()

    def run_task(self, tdir, run):
        a = self.a
        task = os.path.basename(tdir.rstrip("/"))
        sid = "%s-%d" % (task, run)
        assert SID.match(sid)
        url = "http://10.0.2.2:%s/s/%s/v1" % (a.proxy, sid)
        w = "/w/" + sid
        host_w = "/jails/sess" + w
        self.jexec("rm -rf %s; mkdir -p %s" % (w, w)).check_returncode()
        files = os.path.join(tdir, "files")
        for src, name in ((os.path.join(tdir, "task.txt"), "task.txt"),
                          (os.path.join(tdir, "check.sh"), "check.sh")):
            self.scp_to(src, host_w + "/" + name).check_returncode()
        if os.path.isdir(files):
            for f in os.listdir(files):
                self.scp_to(os.path.join(files, f), host_w + "/" + f).check_returncode()

        go = os.path.join(self.out, "go-%s.sh" % sid)
        open(go, "w").write(
            "cd %s\nexport PATH=/bin:/sbin:/usr/bin:/pkg/bin\nexec > agent.out 2>&1\n"
            "timeout %d agent -y --log %s.jsonl -u '%s' -m %s \"$(cat task.txt)\"\n"
            "echo $? > agent.status\n" % (w, a.limit, w, url, a.model))
        self.scp_to(go, host_w + "/go.sh").check_returncode()

        t0 = time.time()
        self.jexec("sh %s/go.sh" % w, limit=2 * a.limit + 60)
        agent_s = int(time.time() - t0)
        r = self.ssh("cat %s/agent.status" % host_w)
        agent_rc = int(r.stdout.strip() or 124)

        t0 = time.time()
        self.jexec("cd %s && sh check.sh > check.out 2>&1; echo $? > check.status" % w)
        check_s = int(time.time() - t0)
        r = self.ssh("cat %s/check.status" % host_w)
        check_rc = int(r.stdout.strip() or 1)

        dst = os.path.join(self.out, sid)
        os.makedirs(dst, exist_ok=True)
        self.scp_from(host_w + "/agent.out", dst + "/agent.out")
        self.scp_from(host_w + "/check.out", dst + "/check.out")
        self.scp_from(host_w + ".jsonl", dst + "/agent.jsonl")
        open(os.path.join(self.out, "results.txt"), "a").write(
            "%s %s agent=%d check=%d agent_s=%d check_s=%d\n"
            % (task, sid, agent_rc, check_rc, agent_s, check_s))
        plog = os.path.join(a.sessions, sid + ".jsonl")
        if check_rc == 0 and os.path.exists(plog):
            keep = os.path.join(self.out, "kept", task)
            os.makedirs(keep, exist_ok=True)
            shutil.copy(plog, os.path.join(keep, sid + ".jsonl"))
        print("%s: agent=%d check=%d (%ds)" % (sid, agent_rc, check_rc, agent_s), flush=True)

    def close(self):
        try:
            self.ssh("shutdown 0", limit=20)
        except Exception:
            pass
        for p in self.procs:
            try:
                p.terminate()
            except OSError:
                pass
        for p in self.procs:
            try:
                p.wait(timeout=15)
            except subprocess.TimeoutExpired:
                p.kill()


def q(s):
    return "'" + s.replace("'", "'\\''") + "'"


def main(argv):
    p = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    p.add_argument("--tasks", default=os.path.join(os.path.dirname(__file__), "tasks"))
    p.add_argument("--proxy", required=True, help="host port of tools/sessions/proxy.py")
    p.add_argument("--sessions", default="sessions", help="the proxy's --dir (its JSONL logs)")
    p.add_argument("--out", required=True, help="results directory")
    p.add_argument("--model", default="test")
    p.add_argument("--runs", type=int, default=1, help="sessions per task")
    p.add_argument("--limit", type=int, default=900, help="guest-side seconds per session")
    p.add_argument("--machine", choices=["trivm", "riscv64"], default="trivm")
    a = p.parse_args(argv)

    tasks = sorted(os.path.join(a.tasks, d) for d in os.listdir(a.tasks)
                   if os.path.isfile(os.path.join(a.tasks, d, "task.txt")))
    if not tasks:
        sys.exit("runner: no tasks in " + a.tasks)
    os.chdir(ROOT)
    r = Runner(a)
    try:
        r.boot()
        for tdir in tasks:
            for i in range(a.runs):
                r.run_task(tdir, i)
    finally:
        r.close()


if __name__ == "__main__":
    main(sys.argv[1:])
