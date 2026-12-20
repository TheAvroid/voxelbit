"""The developers' copy of voxelbit: main as committed, with none of its history.

    python tools\\developer_copy.py                 # into C:\\voxelbit-source (made on the first run)
    python tools\\developer_copy.py D:\\elsewhere

Every run adds ONE commit to the copy holding main's tree exactly (the same files, bytes and modes: the
copy's tree hash equals main's), so developers see a plain line of updates and nothing of this repository's
past -- no commit authors or their emails, no branches, no tags. Uncommitted work here is not copied: commit
it on main first.

How: a parentless commit of main's tree is made here under a scratch ref, the copy fetches that one commit
(its tree and files, nothing older), the scratch ref is dropped, and the copy commits the tree on top of its
own last update under the voxelbit name. Nothing is pushed: the copy has no remote until one is added.
"""
import datetime
import os
import subprocess
import sys

SRC = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DST = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 else r"C:\voxelbit-source"
BRANCH = "main"
NAME, EMAIL = "voxelbit", "noreply@voxelbit.net"
TMP_REF = "refs/developer-copy/tmp"
ENV = dict(os.environ, GIT_AUTHOR_NAME=NAME, GIT_AUTHOR_EMAIL=EMAIL, GIT_COMMITTER_NAME=NAME, GIT_COMMITTER_EMAIL=EMAIL)


def git(repo, *args, inp=None):
    r = subprocess.run(["git", "-C", repo, *args], input=inp, capture_output=True, text=True, env=ENV)
    if r.returncode:
        sys.exit("git %s failed:\n%s" % (" ".join(args), r.stderr.strip()))
    return r.stdout.strip()


def main():
    head = git(SRC, "rev-parse", BRANCH)
    tree = git(SRC, "rev-parse", BRANCH + "^{tree}")
    if git(SRC, "status", "--porcelain", "--untracked-files=no"):
        print("note: this checkout has uncommitted changes; they are not in the copy (main as committed is)")

    if not os.path.isdir(os.path.join(DST, ".git")):
        if os.path.exists(DST) and os.listdir(DST):
            sys.exit("%s exists and is not a git repository: not touching it" % DST)
        os.makedirs(DST, exist_ok=True)
        git(DST, "init", "-q", "-b", BRANCH)
        git(DST, "config", "user.name", NAME)
        git(DST, "config", "user.email", EMAIL)

    have = subprocess.run(["git", "-C", DST, "rev-parse", "-q", "--verify", BRANCH], capture_output=True, text=True)
    parent = have.stdout.strip() if have.returncode == 0 else None
    if parent and git(DST, "rev-parse", parent + "^{tree}") == tree:
        print("the copy already holds main %s: nothing to do" % head[:9])
        return

    carrier = git(SRC, "commit-tree", tree, "-m", "developer copy carrier")   # (parentless: fetching it brings no history)
    git(SRC, "update-ref", TMP_REF, carrier)
    try:
        git(DST, "fetch", "-q", "--no-tags", SRC, TMP_REF)
    finally:
        git(SRC, "update-ref", "-d", TMP_REF)

    msg = "voxelbit source, %s (main %s)\n\nCo-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>\n" % (
        datetime.date.today().isoformat(), head[:9])
    args = ["commit-tree", tree] + (["-p", parent] if parent else [])
    commit = git(DST, *args, inp=msg)
    git(DST, "update-ref", "refs/heads/" + BRANCH, commit)
    git(DST, "symbolic-ref", "HEAD", "refs/heads/" + BRANCH)
    git(DST, "reset", "-q", "--hard", BRANCH)
    git(DST, "gc", "-q", "--prune=now")

    assert git(DST, "rev-parse", BRANCH + "^{tree}") == tree
    print("%s: %s %s = main %s's tree, %d commit(s)" % (
        DST, BRANCH, commit[:9], head[:9], int(git(DST, "rev-list", "--count", BRANCH))))


if __name__ == "__main__":
    main()
