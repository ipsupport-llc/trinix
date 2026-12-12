#!/bin/sh
# install.sh - install trinix on macOS or Linux:
#
#     curl -fsSL https://trinixos.com/install.sh | sh
#
# It finds this machine's system and processor, the newest release
# (https://mirror.trinixos.com/dist/latest, or $TRINIX_VERSION), fetches
# that release's emulator archive and its SHA256SUMS, checks the archive
# against them (and SHA256SUMS against the release key, when minisign is
# installed), unpacks it into ~/.trinix/VERSION, links ~/.local/bin/trinix
# to its launcher, and runs `trinix init`, which fetches and checks the
# disk. Run it again, or `trinix update`, for a newer release; the disk
# (in the launcher's TRINIX_HOME) stays: `trinix init --force` replaces
# it. A download made with curl carries no quarantine mark, so macOS runs
# the emulator as it is.
#
# $TRINIX_PREFIX (default ~/.trinix) and $TRINIX_BIN (default
# ~/.local/bin) move it; TRINIX_NO_INIT=1 skips the disk.
#
# Everything runs from main, called on the last line: a download cut
# short runs nothing. The functions between the "shared" lines are the
# launcher's (trinix) too, the same text; tests/launcher checks that.

set -eu

# the release key (deploy/publish/release.pub), filled in by the site
RELEASE_PUB='@RELEASE_PUB@'

#--- shared: the same text in install.sh and trinix (tests/launcher checks) ---
SITE=${TRINIX_DOWNLOADS:-https://trinixos.com/get}
MIRROR=${TRINIX_MIRROR:-https://mirror.trinixos.com}

say() { printf 'trinix: %s\n' "$*" >&2; }
fail() { say "$*"; exit 1; }

fetch_https() {   # fetch_https URL FILE
    # --retry: the edge's 5xx (524: the origin was slow) and dropped connections are tried again
    curl -fsSL --proto '=https' --tlsv1.2 --retry 4 --retry-delay 5 --retry-connrefused -A trinix-install \
        -o "$2" "$1" || fail "cannot fetch $1"
}

file_sha256() {
    if command -v sha256sum > /dev/null; then sha256sum "$1" | cut -d' ' -f1
    elif command -v shasum > /dev/null; then shasum -a 256 "$1" | cut -d' ' -f1
    else fail "no sha256sum or shasum here to check the download"; fi
}

host() {   # os and arch: the build for this machine
    case $(uname -s) in
    Darwin) os=macos ;;
    Linux) os=linux ;;
    *) fail "no trinix build for $(uname -s): on Windows, irm https://trinixos.com/install.ps1 | iex" ;;
    esac
    case $(uname -m) in
    arm64|aarch64) arch=arm64 ;;
    x86_64|amd64) arch=x86_64 ;;
    *) fail "no trinix build for $(uname -m) on $os" ;;
    esac
}

pick_version() {   # pick_version TMP: $ver, the newest release when empty
    if [ -z "$ver" ]; then
        fetch_https "$MIRROR/dist/latest" "$1/latest"
        ver=$(tr -d ' \r\n' < "$1/latest")
    fi
    echo "$ver" | grep -Eqx '[0-9]+\.[0-9]+\.[0-9]+(-rc\.[0-9]+)?' || fail "not a version: $ver"
}

get_release() {   # get_release TMP: release $ver for $os-$arch into TMP/$name.tar.gz, checked
    name=trinix-$ver-$os-$arch
    fetch_https "$MIRROR/dist/$ver/SHA256SUMS" "$1/SHA256SUMS"
    if ! command -v minisign > /dev/null; then
        say "the release's signature NOT checked (no minisign here): the archive is checked against SHA256SUMS from the same server"
    elif ! echo "$RELEASE_PUB" | grep -Eqx 'RW[A-Za-z0-9+/=]{54}'; then
        say "the release's signature NOT checked (no release key here): the archive is checked against SHA256SUMS from the same server"
    else
        fetch_https "$MIRROR/dist/$ver/SHA256SUMS.minisig" "$1/SHA256SUMS.minisig"
        minisign -Vqm "$1/SHA256SUMS" -P "$RELEASE_PUB" > /dev/null ||
            fail "SHA256SUMS is not signed by the release key: not installing"
        say "SHA256SUMS signed by the release key"
    fi
    want=$(awk -v f="$name.tar.gz" '$2 == f || $2 == "*" f { print $1 }' "$1/SHA256SUMS")
    [ -n "$want" ] || fail "$name.tar.gz is not in the release's SHA256SUMS"
    fetch_https "$SITE/$ver/$name.tar.gz" "$1/$name.tar.gz"
    [ "$(file_sha256 "$1/$name.tar.gz")" = "$want" ] || fail "$name.tar.gz does not match SHA256SUMS: not installing"
    say "SHA-256 checked against SHA256SUMS"
}

put_release() {   # put_release TMP PREFIX: unpack it into PREFIX/$ver, point PREFIX/current at it
    mkdir -p "$2"
    rm -rf "$2/$ver.new"
    mkdir "$2/$ver.new"
    tar -xzf "$1/$name.tar.gz" -C "$2/$ver.new"
    [ -x "$2/$ver.new/$name/trinix" ] || fail "the archive has no launcher"
    rm -rf "$2/$ver"
    mv "$2/$ver.new/$name" "$2/$ver"
    rmdir "$2/$ver.new"
    ln -sfn "$ver" "$2/current"
}
#--- end of the shared part ---

main() {
    command -v curl > /dev/null || fail "this needs curl"
    command -v tar > /dev/null || fail "this needs tar"
    host

    tmp=$(mktemp -d "${TMPDIR:-/tmp}/trinix-install.XXXXXX")
    trap 'rm -rf "$tmp"' EXIT INT TERM

    ver=${TRINIX_VERSION:-}
    pick_version "$tmp"
    say "installing trinix $ver for $os-$arch"
    get_release "$tmp"

    prefix=${TRINIX_PREFIX:-$HOME/.trinix}
    bin=${TRINIX_BIN:-$HOME/.local/bin}
    put_release "$tmp" "$prefix"
    mkdir -p "$bin"
    ln -sf "$prefix/current/trinix" "$bin/trinix"
    say "installed in $prefix/$ver; $bin/trinix runs it"

    if [ -n "${TRINIX_NO_INIT:-}" ]; then
        :
    elif "$bin/trinix" where | grep -q '(none yet'; then
        "$bin/trinix" init
    else                                  # an install over an older one: the disk holds the user's files
        say "your disk stays as it is ($("$bin/trinix" where | sed -n 's/^disk: *//p')); trinix init --force replaces it with $ver's"
    fi
    case ":$PATH:" in
    *":$bin:"*) say "done: run trinix" ;;
    *) say "done: $bin is not on your PATH; add it (export PATH=\"$bin:\$PATH\" in your shell's profile), or run $bin/trinix" ;;
    esac
}

main "$@"
