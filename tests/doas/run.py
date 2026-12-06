#!/usr/bin/env python3
"""Install OpenDoas from the signed local mirror and drive a guest tty."""
import os
from pathlib import Path
import re
import subprocess
import sys

os.chdir(Path(__file__).resolve().parents[2])
sys.path.insert(0, str(Path("tests/lib").resolve()))
from sha512crypt import sha512_crypt
from tuipty import ESC, Guest, put

PASSWORD = "doas-test-password"
WRONG = "doas-wrong-password"


def exercise(guest):
    def at(keys, pattern, timeout=40):
        guest.step(keys, pattern, timeout=timeout)

    def command(text, marker, status=0, output=None, timeout=40):
        # Split the marker in the input so the terminal echo cannot match it.
        pattern = "" if output is None else output + r"\n(?:[^\n]*\n)*"
        at(f"{text}; echo {marker[:3]}\"\"{marker[3:]}-$?\n",
           rf"(?m)^{pattern}{marker}-{status}$", timeout)

    at(None, r"(?m)^root[^\n]*# ", 120)
    command("pkg update && pkg install doas", "INSTALL", timeout=240)
    command("ls -lnL /pkg/bin/doas", "FILEMODE",
            output=r"-rwsr-xr-x\s+\d+\s+0\s+0\s+[^\n]* /pkg/bin/doas")
    command("man -w 1 doas && man -w 5 doas.conf", "MANPAGES",
            output=r"/pkg/share/man/man1/doas\.md\n/pkg/share/man/man5/doas\.conf\.md")
    command("adduser other", "ACCOUNTS")
    command("service syslogd status > /dev/null || service syslogd onestart", "SYSLOG")   # it starts at boot by default
    print("ok   doas: package installed with mode 4755, root ownership and both manual pages",
          flush=True)

    at("su user\n", r"(?m)^user[^\n]*\$ ")
    command("id -u", "CALLER", output="1000")
    command("doas -C /etc/doas.conf id -u", "CONFIG", output="permit")
    command("doas -C /etc/doas.conf id -g", "CONFIGDENY", status=1, output="deny")
    command("doas -n env", "ENVIRONMENT", output="DOAS_TEST=a value")
    command("doas -C /etc/shadow", "CHECKUNPRIV", status=1,
            output=r"doas: could not open config file /etc/shadow: [^\n]+")
    print("ok   doas: -C checks policy as the caller and nopass sets the environment", flush=True)

    at('doas id -u; echo AUTH""-ok-$?\n', r"doas \(user@[^\n]+\) password: ")
    at(PASSWORD + "\n", r"(?m)^0\nAUTH-ok-0$")
    at('doas id -u; echo AUTH""-wrong-$?\n', r"doas \(user@[^\n]+\) password: ")
    at(WRONG + "\n", r"(?m)^doas: Authentication failed\nAUTH-wrong-1$")
    command("ls -lL /pkg/bin/sudo | cut -c1-10", "SUDOMODE", output="-rwsr-xr-x")
    command("sudo -n env", "SUDOENV", output="DOAS_TEST=a value")
    command("doas -n id -u", "NOINTERACTIVE", status=1,
            output=r"doas: Authentication required")
    at('doas id -u root; echo PERSIST""-auth-$?\n', r"doas \(user@[^\n]+\) password: ")
    at(PASSWORD + "\n", r"(?m)^0\nPERSIST-auth-0$")
    command("doas -n id -u root", "PERSISTAGAIN", output="0")
    command("cc -o /tmp/newsession /tmp/newsession.c && /tmp/newsession", "OTHERSESSION", status=1,
            output=r"doas: Authentication required")
    at('doas -u other id -u; echo TARGET""-ok-$?\n', r"doas \(user@[^\n]+\) password: ")
    at(PASSWORD + "\n", r"(?m)^1001\nTARGET-ok-0$")
    assert PASSWORD.encode() not in guest.buf and WRONG.encode() not in guest.buf
    print("ok   doas: pty authentication, wrong password, -n and alternate target", flush=True)

    at("exit\n", r"(?m)^root[^\n]*# ")
    command("cc -o /tmp/expire /tmp/expire.c && /tmp/expire", "EXPIREWRITE")
    at("su user\n", r"(?m)^user[^\n]*\$ ")
    command("doas -n id -u root", "PERSISTEXPIRED", status=1,
            output=r"doas: Authentication required")
    at('doas id -u root; echo PERSIST""-reauth-$?\n', r"doas \(user@[^\n]+\) password: ")
    at(PASSWORD + "\n", r"(?m)^0\nPERSIST-reauth-0$")
    command("doas -L", "PERSISTCLEAR")
    command("doas -n id -u root", "PERSISTCLEARED", status=1,
            output=r"doas: Authentication required")
    print("ok   doas: persist reuses, another session and expiry do not, -L clears", flush=True)
    at("exit\n", r"(?m)^root[^\n]*# ")
    command("su other -c 'doas id -u'", "DENIED", status=1,
            output=r"doas: [^\n]+")
    # Delivery is asynchronous. Wait for the specific message, with a deadline.
    command(
        'for wait in 1 2 3 4 5 6 7 8 9 10; do '
        'grep "command not permitted for other: id -u" /var/log/messages && break; sleep 1; done',
        "DENIALLOG", output=r"[^\n]*doas[^\n]*command not permitted for other: id -u")
    command("chmod 0666 /etc/doas.conf && su user -c 'doas -n id -u'",
            "WRITABLE", status=1, output=r"doas: /etc/doas.conf is writable by group or other")
    # without /etc/doas.conf the package's default lets wheel (user is in
    # it) in after a password: -n says so instead of "not enabled"
    command("rm /etc/doas.conf && su user -c 'doas -n id -u'",
            "DEFAULTPOLICY", status=1, output=r"doas: Authentication required")
    command("su other -c 'doas -n id -u'", "DEFAULTDENY", status=1,
            output=r"doas: Operation not permitted")
    print("ok   doas: unauthorized user denied and logged, writable policy refused, the default policy",
          flush=True)
    at("shutdown 0\n", r"trinix: shutdown", 60)


def install_mirror(image, work, machine):
    # Copy the signed index and the one archive needed by this suite.
    # pkg still fetches the index and package through its file: mirror.
    release = Path("os/release").read_text().strip()
    index_dir = Path("releases") / release / machine
    mirror = Path("out/mirror")
    index = index_dir / "index"
    package = re.search(r"(?ms)^package doas\n.*?^end$",
                        (mirror / index).read_text())
    if not package:
        raise AssertionError("doas is missing from the signed mirror (make pkgmirror)")
    digest = re.search(r"(?m)^file (\S+) \d+$", package[0])[1]
    conf = work / "pkg.conf"
    conf.write_text("mirror file:/mirror/\n")
    put(image, str(conf), "/etc/pkg.conf")
    for directory in ("/mirror", "/mirror/releases", f"/mirror/releases/{release}",
                      f"/mirror/{index_dir}", "/mirror/files"):
        subprocess.run(["out/tfs", "mkdir", image, directory], check=True, timeout=30,
                       stdout=subprocess.DEVNULL)
    for rel in (index, index.with_suffix(".sig"), Path("files") / f"{digest}.tpk"):
        subprocess.run(["out/tfs", "putb", image, str(mirror / rel), f"/mirror/{rel}"],
                       check=True, timeout=30, stdout=subprocess.DEVNULL)



def main():
    machine = sys.argv[1]
    name = {"trivm": "doas", "riscv64": "rv64doas"}[machine]
    work = Path(f"out/test-{name}")
    work.mkdir(exist_ok=True)
    image = str(work / "guest.img")
    with (work / "mkdisk.log").open("w") as log:
        subprocess.run(["sh", "os/mkdisk.sh", image], check=True, timeout=240,
                       env={**os.environ, "MACHINE": machine, "TRINIX_NO_TRILM": "1"},
                       stdout=log, stderr=subprocess.STDOUT)
    put(image, "tests/lib/autologin", "/etc/autologin")
    fixtures = {
        "/etc/doas.conf": (
            "# The caller matches wheel via the real account.\n"
            "permit :wheel as root cmd id args -u\n"
            "permit persist user as root cmd id args -u root\n"
            "permit user as other cmd id args -u\n"
            "permit nopass user as root cmd id args -g\n"
            "deny user cmd id args -g\n"
            'permit nopass setenv { DOAS_TEST="a value" } user as root cmd env args\n'
        ),
        "/etc/shadow": Path("os/etc/shadow").read_text().replace(
            "user::", f"user:{sha512_crypt(PASSWORD, 'doastest', 1000)}:", 1),
    }
    helper = work / "newsession.c"
    helper.write_text(
        "#include <sys/wait.h>\n"
        "#include <unistd.h>\n"
        "int main(void) {\n"
        "    int pid = fork();\n"
        "    if (pid > 0) { int st; wait(&st); return st ? 1 : 0; }\n"
        "    if (pid == 0) {\n"
        "        setsid();\n"
        "        execl(\"/bin/sh\", \"sh\", \"-c\", \"doas -n id -u root\", (char *)0);\n"
        "    }\n"
        "    return 1;\n"
        "}\n")
    put(image, str(helper), "/tmp/newsession.c")
    expire = work / "expire.c"
    # the timestamp holds its boot-time and wall-time expiries: put both
    # in the past
    expire.write_text(r"""#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>
int main(void) {
    char n[128], path[160];
    FILE *f = popen("ls /run/doas", "r");
    if (!f || !fgets(n, sizeof n, f)) return 1;
    int i = 0;
    while (n[i] && n[i] != '\n') i++;
    n[i] = 0;
    snprintf(path, sizeof path, "/run/doas/%s", n);
    int fd = open(path, O_WRONLY | O_TRUNC);
    if (fd < 0) return 2;
    return write(fd, "1\n1\n", 4) == 4 ? 0 : 3;
}
""")
    put(image, str(expire), "/tmp/expire.c")
    for dest, content in fixtures.items():
        source = work / Path(dest).name
        source.write_text(content)
        put(image, str(source), dest)
    subprocess.run(["out/tfs", "chmod", image, "600", "/etc/shadow"], check=True)

    install_mirror(image, work, machine)
    guest = Guest(machine, image, work / "console.raw")
    try:
        exercise(guest)
    except Exception:
        print(ESC.sub(b"", guest.buf).decode(errors="replace")[-6000:], file=sys.stderr)
        raise
    finally:
        guest.close()
    Path(image).unlink()
    print(f"ok   {name}: OpenDoas package and policy")


if __name__ == "__main__":
    main()
