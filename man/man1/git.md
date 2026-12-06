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
    git branch [-a|-r] | git branch NAME | git branch -d NAME
    git tag NAME [COMMIT] | git tag -a NAME -m MSG
    git tag -l | git tag -d NAME
    git checkout [-b] NAME
    git checkout [--] FILE ...
    git restore [--staged] [--] FILE ...
    git config KEY [VALUE]
    git clone URL [DIR]
    git fetch [REMOTE]
    git merge BRANCH | git merge --abort
    git pull [REMOTE]
    git push [REMOTE] [BRANCH|TAG]

## DESCRIPTION

**git** is a small git written in Tryton, in the spirit of the small
teaching implementations (pygit, "Write yourself a Git"), not a port of
the official one. It reads and writes git's own formats, so a
repository it makes is a repository the host's git reads, and the other
way round.

Objects (blobs, trees, commits, and annotated tags) are zlib-compressed in packfiles under `.git/objects/pack/`,
named by the SHA-1 of their header and contents: a fetched pack is kept
as it came and each object made here gets a small pack of its own
(`pack-fN.pack`, `pack-lN.pack`), with a Git-format `.idx` per pack.
The host Git reads these indexes directly. Existing packs without an
index get one on first use; Git index versions 1 and 2 are read. A file's
hash is taken on its canonical byte view, so a blob's name in trinix
equals the host git's hash of the same file. The index is git's own
format (version 2) and `.git` has git's layout (`HEAD`, `refs/heads/`,
`config`, `index`, `packed-refs`).

`init` makes a repository on branch `main`. `add` stages files (a
directory stages its contents, `.` selects the current directory,
and `-A` without paths selects the whole tree; deleted files are removed
from the selected part of the index); `rm` unstages and removes them.
`rm --cached` leaves files on disk. Modified or staged files require
`rm -f`. Unsupported options and extra arguments are errors.
`status` prints staged (`A`/`M`/`D` in the first column), unstaged
(second column) and untracked (`??`) files. `commit` writes the index
as a commit; the author and committer come from `GIT_AUTHOR_NAME` and
`GIT_AUTHOR_EMAIL`, falling back to `user.name` and `user.email` in
`.git/config` (`git config user.name ...` sets them).

`status` and `add` read `.git/info/exclude` and each directory's
`.gitignore`. Rules support `!` negation, `/` anchors, directory-only
trailing `/`, `*`, `?`, bracket ranges and POSIX character classes,
escapes, and `**` across directories.
Later rules and deeper ignore files take precedence. Excluded parent
directories must be reopened before a child can be included. Already
tracked files remain tracked even if a new rule ignores their names.

`log` walks the history newest-first (`--oneline` for
`SHORTHASH SUBJECT`). `diff` shows the worktree against the index,
`diff --cached` the index against HEAD, `diff COMMIT` the worktree
against a commit; output is unified, line-based. `show` prints a commit
and its diff. `cat-file` prints an object's kind, contents or size;
`hash-object` a file's blob name (`-w` also stores it). Objects can be
named by `HEAD`, a branch, a ref, a full SHA-1 or an unambiguous
prefix, with `~n` for the n-th ancestor.

`branch` lists, creates or deletes (`-d`) local branches. `branch -r`
lists remote-tracking branches and `branch -a` lists both.
`checkout` switches branches and updates the worktree and index.
`checkout -b` makes a branch at HEAD and keeps the worktree and index. Switching existing
branches and pulling refuse staged changes and files that would overwrite
local work, including untracked files. `config KEY` reads and `config KEY VALUE` writes keys in
`.git/config` (`SECTION.NAME`, `SECTION.SUB.NAME`).

`checkout FILE ...`, `checkout -- FILE ...` and `restore FILE ...`
replace the named worktree files with their indexed contents, including
any staged edits. Use `--` for a path that could name a revision or starts
with a dash. `restore --staged FILE ...` resets the named index entries
to HEAD and leaves the worktree alone. A staged addition becomes
untracked. Paths select individual files.

`tag NAME [COMMIT]` creates a lightweight tag at COMMIT (default HEAD).
`tag -a NAME -m MSG [COMMIT]` writes an annotated tag with the configured
identity. `tag -l` (or just `tag`) lists tags; `tag -d NAME` deletes a local
tag. Existing tags are never replaced. `push REMOTE TAG` sends that tag
and its target objects; tags are fetched automatically. Full branch/tag
refnames can disambiguate push targets. `checkout TAG` or `checkout COMMIT`
detaches HEAD; new commits then advance HEAD without changing a branch.
`checkout BRANCH` returns to a branch, or `checkout -b NAME` saves the
current detached history in a new branch.

`clone`, `fetch` and `pull` use smart HTTP over `http://` and `https://`.
They request protocol version 2 with ref prefixes for HEAD, branches and
tags. With a version 0 server they stream its advertisement and retain
only those refs. `clone` asks for every branch and tag,
keeps the pack it gets (both delta kinds, ofs-delta and ref-delta,
are read), checks out the remote's HEAD branch and
records the remote as `origin`. `fetch` updates the remote-tracking
refs (`refs/remotes/NAME/*`) and tags, refusing to replace a different
local tag. Short tag names resolve too; annotated tags are peeled when
reading commits and their targets are included in object traversal.
`pull` fetches and merges the current branch's remote-tracking ref.

`merge BRANCH` fast-forwards when possible, otherwise finds a common
ancestor and merges files with three-way line merging, then writes a
commit with both parents. Conflicts leave markers in text files and Git
index stages 1/2/3 for base/ours/theirs; `status` prints `UU` and `diff`
shows the worktree against ours with an unmerged-path notice. Resolve files
and `git add` them (or remove them with `git add -A`), then `git commit -m`
finishes the merge. `merge --abort` restores the pre-merge tree and index.
A three-way merge requires clean tracked files. Symlink and non-text
conflicts retain our version and record all available index stages.
File/directory collisions and multiple merge bases are refused. Merge
base searches are limited to 10000 commits per side.

`push` speaks version 0 receive-pack over smart HTTP. It refuses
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

No rebase, stash, SSH transport, or binary delta generation on push
(whole objects only). The diff is
line-based with three lines of context. Files with more than one million
line-pair cells after common edges are removed use a whole-region diff
to bound memory; merging may conservatively report a conflict there.

Commands find `.git` upwards from the current directory. Paths are relative
to the current directory; `.` and `..` are normalized, and paths escaping
the repository or naming `.git` (case-insensitive) are refused. `add .`
stages the current directory; `add -A` without paths stages the whole tree.
Status paths are printed relative to the repository root.
Checkout refuses symlinked parent directories rather than following them.

On trivm, binary blobs need not round-trip. The byte view maps invalid
UTF-8 and code points above 9841 to trytes that can re-encode
differently. Checkout warns once for each file it writes in this form.
The original blob stays intact in Git. Status and diff use the checkout
stat stored in the index and treat the file as clean while that stat
matches. An in-place edit of the same size within the same timestamp
tick can leave the stat unchanged. When diff encounters text it cannot
display on trivm, it reports the file without printing a patch.
Riscv64 preserves arbitrary file bytes. Symlink targets must be
representable as text. Fetch advertises up to 512 local tips
and ancestors in breadth-first order and requests only missing tips. Unchanged fetches save no pack.
Object lookup uses the pack indexes and inflates only the requested
object and its delta bases; the containing pack is read into memory.
Objects and delta results are limited to 16 MiB; delta and tag chains and tree nesting are bounded at 64.

## SEE ALSO

pkg(8), the zlib module in docs/TRYTON-LIB.md
