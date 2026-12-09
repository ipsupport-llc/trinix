#!/usr/bin/env python3
"""Exercise the guest's SCP client against a loopback-only host sshd."""
import os
from pathlib import Path
import pwd
import shlex
import shutil
import socket
import subprocess
import sys
import tempfile


def check(log_dir, ssh):
    sshd = shutil.which("sshd") or shutil.which("sshd", path="/usr/sbin:/sbin")
    if not sshd:
        raise RuntimeError("host sshd is required for guest-to-host SCP")

    user = pwd.getpwuid(os.getuid()).pw_name
    payload = bytes(range(256)) * 257
    with tempfile.TemporaryDirectory(prefix="trinix-scp-", dir="/tmp") as name:
        work = Path(name)
        key = work / "host_key"
        subprocess.run(["ssh-keygen", "-q", "-t", "ed25519", "-N", "", "-f", str(key)],
                       check=True, timeout=30)
        public_key = subprocess.check_output(
            [*ssh, "dropbearkey -y -f /root/.ssh/id_dropbear | grep '^ssh-'"], timeout=120,
        )
        (work / "authorized_keys").write_bytes(public_key)
        (work / "sshd_config").write_text(
            f"HostKey {key}\n"
            f"AuthorizedKeysFile {work / 'authorized_keys'}\n"
            f"AllowUsers {user}\n"
            "AuthenticationMethods publickey\n"
            "PermitRootLogin prohibit-password\n"
            "StrictModes no\n"
            "DisableForwarding yes\n"
        )
        (work / "source").write_bytes(payload)
        with socket.socket() as listener, (log_dir / "sshd.log").open("wb") as child_log, \
                (work / "source").open("rb") as source:
            listener.bind(("127.0.0.1", 0))
            listener.listen(1)
            listener.settimeout(120)
            port = listener.getsockname()[1]
            host_key = key.with_suffix(".pub").read_text().split()
            known_host = f"10.0.2.2 {' '.join(host_key[:2])}"
            remote = shlex.quote(f"{user}@10.0.2.2:{work / 'upload'}")
            scp = f"scp -P {port} -o BatchMode=yes -o StrictHostKeyChecking=yes"
            command = (f"printf '%s\\n' {shlex.quote(known_host)} >> /root/.ssh/known_hosts && "
                       "cat > /tmp/scp-source && "
                       f"{scp} /tmp/scp-source {remote} && "
                       f"{scp} {remote} /tmp/scp-received && "
                       "cmp /tmp/scp-source /tmp/scp-received")
            with subprocess.Popen([*ssh, command], stdin=source) as client:
                try:
                    for _ in range(2):
                        conn, _ = listener.accept()
                        with conn:
                            subprocess.run(
                                [sshd, "-i", "-e", "-f", str(work / "sshd_config")],
                                stdin=conn, stdout=conn, stderr=child_log, check=True, timeout=120,
                            )
                    if client.wait(timeout=30) != 0:
                        raise RuntimeError("the guest SCP commands failed")
                finally:
                    if client.poll() is None:
                        client.kill()
            if (work / "upload").read_bytes() != payload:
                raise RuntimeError("guest-to-host SCP changed the payload")


if __name__ == "__main__":
    try:
        check(Path(sys.argv[1]), sys.argv[2:])
    except (OSError, RuntimeError, subprocess.SubprocessError) as error:
        sys.exit(str(error))
