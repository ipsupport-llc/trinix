# GIT(1)

## NAME

git - a small git in Tryton: objects, the index and the smart HTTP protocol

## SYNOPSIS

    git init [DIR]
    git add [-A] FILE|DIR ...
    git rm [-f] [--cached] FILE ...
    git status
    git commit -m MSG
    git log [--oneline] [COMMIT]
    git diff [--cached] [COMMIT]
    git show [COMMIT]
    git cat-file -t|-p|-s OBJECT
    git hash-object [-w] FILE
    git branch [NAME] | git branch -d NAME
    git checkout [-b] NAME
    git config KEY [VALUE]
    git clone URL [DIR]
    git fetch [REMOTE]
    git pull [REMOTE]
    git push [REMOTE] [BRANCH]

## DESCRIPTION

**git** is a small git written in Tryton, in the spirit of the small
teaching implementations (pygit, "Write yourself a Git"), not a port of
the official one. It reads and writes git's own formats, so a
repository it makes is a repository the host's git reads, and the other
way round.

Objects (blobs, trees, commits, and tag objects when a clone carries
them) are zlib-compressed in packfiles under `.git/objects/pack/`,
named by the SHA-1 of their header and contents: a fetched pack is kept
as it came and each object made here gets a small pack of its own
(`pack-fN.pack`, `pack-lN.pack`). Git's loose `objects/xx/` + 38 hex
digits cannot exist: a trinix file name is at most 23 characters. A
repository read out of the filesystem (with tfs(1)) needs `git
index-pack` on each pack before the host's git sees it whole. A file's
hash is taken on its canonical byte view, so a blob's name in trinix
equals the host git's hash of the same file. The index is git's own
format (version 2) and `.git` has git's layout (`HEAD`, `refs/heads/`,
`config`, `index`, `packed-refs`).

`init` makes a repository on branch `main`. `add` stages files (a
directory stages it whole, `-A` or `.` the whole tree, and `-A` also
unstages files that vanished); `rm` unstages and removes them.
`rm --cached` leaves files on disk. Modified or staged files require
`rm -f`. Unsupported options and extra arguments are errors.
`status` prints staged (`A`/`M`/`D` in the first column), unstaged
(second column) and untracked (`??`) files. `commit` writes the index
as a commit; the author and committer come from `GIT_AUTHOR_NAME` and
`GIT_AUTHOR_EMAIL`, falling back to `user.name` and `user.email` in
`.git/config` (`git config user.name ...` sets them).

`log` walks the history newest-first (`--oneline` for
`SHORTHASH SUBJECT`). `diff` shows the worktree against the index,
`diff --cached` the index against HEAD, `diff COMMIT` the worktree
against a commit; output is unified, line-based. `show` prints a commit
and its diff. `cat-file` prints an object's kind, contents or size;
`hash-object` a file's blob name (`-w` also stores it). Objects can be
named by `HEAD`, a branch, a ref, a full SHA-1 or an unambiguous
prefix, with `~n` for the n-th ancestor.

`branch` lists, creates or deletes (`-d`) branches; `checkout` switches
branches, updating the worktree and the index, and `-b` makes the
branch without touching the index or worktree. Switching existing
branches and pulling refuse staged changes and files that would overwrite
local work, including untracked files. `config KEY` reads and `config KEY VALUE` writes keys in
`.git/config` (`SECTION.NAME`, `SECTION.SUB.NAME`).

`clone`, `fetch` and `pull` speak the smart HTTP protocol (version 0)
over `http://` and `https://`. `clone` asks for every branch and tag,
keeps the pack it gets (both delta kinds, ofs-delta and ref-delta,
are read), checks out the remote's HEAD branch and
records the remote as `origin`. `fetch` updates the remote-tracking
refs (`refs/remotes/NAME/*`) and tags, refusing to replace a different
local tag. Short tag names resolve too; annotated tags are peeled when
reading commits and their targets are included in object traversal.
`pull` fast-forwards the current
branch to its remote-tracking ref; anything else is refused.

`push` speaks receive-pack over the same protocol. It refuses
non-fast-forwards and remote tips it has not fetched, sends the objects
the remote lacks as one whole pack (no deltas), and updates the
remote-tracking ref. Credentials come from the URL
(`http://user:pass@host/repo`), the `GIT_CREDENTIALS` environment
variable (`user:pass`), or `http.credentials` in `.git/config`; they
are not stored in `remote.NAME.url`.

## LIMITS

A ref-delta in a pack must have its base in the same pack (git sends
such packs to a client that asks for no thin packs, as this one); an
object's inflated size is checked after it is inflated, so a pack whose
header lies about a size can take memory before it is refused. A
writer that was stopped half way leaves its lock directory
(`.git-write-lock`, `.pack-lock`): git names it, and it is removed by
hand when no git runs.

No merges, rebase, stash, tags of its own (tag objects are read),
detached-HEAD checkout of a commit, SSH transport, protocol v2, or
binary delta generation on push (whole objects only). The diff is
line-based with three lines of context; `.gitignore` is not read.

Commands run at the repository root; `.git` is not searched for upwards.
Paths must be relative and canonical: no empty, `.` or `..` components,
or `.git` components (case-insensitive). `add .` selects the whole tree.
Checkout refuses symlinked parent directories rather than following them.

On trivm, binary blobs need not round-trip: the byte view maps bytes that
start no valid UTF-8 sequence to trytes that re-encode differently.
Use valid UTF-8 text; riscv64 preserves arbitrary bytes. This restriction
also applies to symlink targets. Each fetch requests all tips again and
keeps another full pack; object lookup scans packs, so large repositories
and repeated pulls are slow. Objects and delta results are limited to
16 MiB; delta and tag chains and tree nesting are bounded at 64.

## SEE ALSO

pkg(8), the zlib module in docs/TRYTON-LIB.md
