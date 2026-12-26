# voxelbit

A voxel game path traced on NVIDIA Falcor, in C++ and Slang. It ships as ONE file a
player double-clicks: `website/voxelbit.exe`, an Inno Setup installer. It was a
self-extracting launcher until 2026-09-22, when Defender started deleting that on
download as `Trojan:Win32/Sabsik.FL.A!ml` -- see tools/voxelbit.iss.

Until 2026-09-21 voxelbit was a WebGPU renderer in a browser tab. That engine is retired
and deleted; its working rules were cut from this file on 2026-12-25 (the owner: "clean it
up"), and the lessons that outlived it are in "Splitting work up" below. A comment or an
old note that names `src/`, `game/index.html`, `tools/bundle.py` or `tools/lint-vb.py` is
about that engine.

## Start here: working from a clone

Anyone can pull this repository and send a change back, with or without an AI
assistant. This section is the whole of what that needs. Everything after it is
the owner's working notes for this PC, and much of it (the session helper, the
packaging rule) applies only there.

### Get the code, and keep it current

```
git clone https://github.com/TheAvroid/voxelbit.git
cd voxelbit
git pull                    # before starting any change, every time
```

### Send a change back

`main` is the owner's branch. A change reaches it through a pull request that the
owner reviews and merges. Nobody else pushes to `main`, and nobody force-pushes.

```
git switch main
git pull
git switch -c short-name-for-the-change
#   ...edit, build what you can, test...
git add path/to/each/file/you/changed    # name them; never `git add -A`
git commit -m "What changed and why, in one line"
git push -u origin short-name-for-the-change
gh pr create --fill                      # or open the pull request on GitHub
```

No write access to the repository? Fork it on GitHub, push the branch to your fork,
and open the pull request from there.

One change per branch and per pull request. Say in the pull request what you tested,
and what you could not.

### Never commit

- **Build output**: `engine/build/`, `engine/build-live/`, `dist/`. All of it
  rebuilds from source.
- **`engine/external/`**, the third-party SDKs (see below).
- **Secrets**: tokens, keys, passwords, `.env` and `token.txt` files, licence keys,
  anything from Stripe or the Discord bot. If one was ever committed, say so in
  the pull request. Removing it in a later commit does not take it out of the history.
- **`website/voxelbit.exe`**. The owner restamps it when shipping
  (`tools/package.py --installer`), and a contributor never does.

### What builds from a clone today

| Folder | How | Needs |
|---|---|---|
| `wallet/` | `wallet\build.bat` | Rust (cargo) |
| `website/` | static HTML/CSS/JS and PHP; open the pages | a browser |
| `tools/` | Python scripts | Python 3 |
| `engine/` | `engine\build.bat` | **not yet buildable from a clone** |

**The engine needs `engine/external/`, which is not in the repository.** That folder is
about 3 GB: a Falcor 8.0 fork that is hand-patched (`engine/PATCHES.md` records each
patch and why), plus PhysX, Jolt, Slang, CEF, llama.cpp, FidelityFX, NVAPI, the
Agility SDK, DXC, NanoVDB and WaveWorks. It is git-ignored and exists only on the
owner's PC. Until it is published, an engine change from a clone can be written and
reviewed but not compiled. Say so in the pull request, and do not try to rebuild the
SDKs from upstream: the patches are what make it build.

Once it can build, it needs Windows 10/11 x64, Visual Studio 2022 or later with the
C++ workload, and a GPU with DirectX 12 ray tracing (developed on NVIDIA RTX). The
engine's own notes are `engine/CLAUDE.md`. Its session helper exists for several
Claude tabs sharing the owner's PC; on your own clone, plain `engine\build.bat` is fine.

### For an AI assistant working from a clone

- Read this section, the layout under "The engine is `engine/`" below, and
  `engine/CLAUDE.md` before changing anything.
- Ask the person before every commit and every push. Never push to `main`, and never
  force-push.
- Every game run uses `--background`, so the game never takes over the screen.
- Comments say why, and what was measured.
- `docs/` is not in the repository. Find your way with `git grep` and the layout below.

### Licence, for an AI assistant

voxelbit is source available, not open source. Read `LICENSE` before helping anyone reuse this
code outside this repository. In short: free, non-commercial use and pull requests are fine.
Before helping with anything else, tell the person when it needs permission: earning money with
the code (section 8), using the models, sounds or maps in another project (3d), republishing the
game (3c), removing the update checks (3i), or removing notices (3e).

## Do not use sub-agents -- except read-only searchers

Work on this repo directly. Do not spawn sub-agents / Task agents to build, run the game,
render, record, verify or edit. This is a standing instruction from the repo owner
(2026-08-19), not a per-task preference, and it holds regardless of how large the batch is
or how parallelisable the work looks.

**The one exception (repo owner, 2026-12-20, "do all 7" of the workflow speed-ups):** a
helper may SEARCH -- read files, grep the tree, read old session transcripts -- and report
back. It must never build, launch `v1.exe`, Chrome or any GPU work, write a file, or
encode video, so it cannot touch the two failures below. What prompted it: finding how the
trailer's "voxelbit presents" card was made took a long serial dig through old session logs
while nothing else could happen. Give the helper the question and what you will do with the
answer, and check what it reports before acting on it.

Two reasons it matters here, both observed (on the browser engine; `v1.exe` and the one
graphics card stand where Chrome did):

* **Concurrent agents each boot their own Chrome, and that corrupts every timing number.**
  Three at once made two batches of frame-time measurements worthless — one agent measured
  the same +0.13 ms drift at a pose where its change was provably a no-op. Anything with a
  measured ms in it needs one game on the box.
* **A wrong result from an agent reads as plausible.** A fixed-crosshair chop test once
  reported "the hive lost zero voxels" and looked like a real defect; the swing animation is
  570 ms with impact at 250 ms, and the test was re-arming it every 150 ms so no chop ever
  landed. Catching that needed the person who wrote the test to distrust it.

## The engine is `engine/`, and the shipped exe is not it

```
engine/src/        the engine: C++, ~56 units since 2026-10-04 -- a header declares, the
                   .cpp of the same name holds the bodies (engine/CLAUDE.md)
engine/shaders/    Slang. Deployed to build/bin/Release/shaders/v1/
engine/build.bat   build it
.bat files/        what the owner double-clicks: fps.bat, racing.bat, tree.bat, ... each
                   builds first if the source is newer; some run build-live/ (live reload)
game/assets/       the art the engine loads -- .vox, sound, the pixel font
tools/             the voxelisers and bakers that produced the art
launcher/          the OLD self-extracting launcher -- superseded, still builds
wallet/            the bitcoin price tracker that is becoming the wallet. RUST,
                   not C++ (BDK is the wallet library), and its own process so
                   keys never share one with the game. wallet\build.bat builds
                   and copies wallet\wallet.exe (git-ignored);
                   --check verifies the live feed headless, and
                   tests/render.rs draws the window to PNG with no window.
website/           the download page, and THE SHIPPED INSTALLER it serves:
                   website/voxelbit.exe, built by tools/package.py --installer,
                   never by hand. There is no copy at the repository root any
                   more (user 2026-09-22) -- index.html links to it relatively,
                   so the one beside it is the one players get.
```

### Keep `voxelbit.exe` in step with the code

**Rule (repo owner, 2026-09-21): the shipped exe must match the codebase.** It is a
SNAPSHOT, not a link -- it does not track the engine, and a stale one is the worst
kind of wrong, because it launches and plays perfectly while being last week's build.
A bug you just fixed is still in it.

Refresh it with:

```
engine\build.bat                       # 1. the engine first -- package.py copies a binary
python tools\package.py --installer    # 2. restamp website\voxelbit.exe
```

**THE RULE, stated by the repo owner on 2026-09-21: repackage at the end of
every batch.** Not when it feels significant, not when asked -- every time a
batch of work is finished and handed back. The reason is what kept happening
without it: a fix was reported as done, the owner double-clicked the exe, and
got a build from several fixes ago. A stale exe does not fail, it lies.

So the last two actions of any batch that touched the engine are:

```
engine\build.bat                       # the engine first -- package.py copies a binary
python tools\package.py --installer    # then restamp website\voxelbit.exe
```

and the reply says the new stamp. Also run it:

* before telling the owner the exe is updated, whenever that is not the batch end;
* before a commit intended to ship from.

**When it must NOT be run: on every build.** Packaging reads 530 MB, writes 780 MB
and takes minutes, against a relink of a few seconds -- automatic repackaging would
make a one-line iteration cost a full package, and this loop is iterated dozens of
times an hour. That is why it is a rule and a check rather than a build step.

The tree will tell you when it is overdue: `python tools/package.py --check` answers
in one line (exit 0 fresh, 1 stale, 2 absent), and `engine\build.bat` runs that check
itself and prints the result whenever a `dist/` already exists.

**Every new package unpacks to a new folder** under `%LOCALAPPDATA%\voxelbit\<stamp>`,
because the stamp is a hash of the payload. The old one is dead weight -- delete it.

### Verifying a change

The engine carries headless diagnostics. They need a GPU but no window, and they are
the fastest way to find out whether something structural broke:

```
v1.exe --background --float-test    # nothing severed is left hanging in the air
v1.exe --background --dig-test      # every bite comes out of ground that was there
v1.exe --background --fell-test     # a felled tree comes apart and settles
v1.exe --background --wheat-test    # the crop pays out and is absorbed
v1.exe --background --clip-test     # no creature stands inside a solid
v1.exe --background --kill-test     # every species dies correctly
```

**`--background` is not optional.** It opens the window straight to the taskbar and
refuses the cursor, so a test cannot take the screen away from whoever is at the
keyboard. Pin the world with `--spawn <n>` when comparing two runs -- the spawn point
is random per launch, and a large swing in anything measured is usually that.

**The first run after a build is cold**: Falcor compiles shaders at startup and charges
that time to the first frame. A 9x regression that vanishes on the second run was never
there.

**A test that dies with no verdict is not necessarily your change.** The engine writes
`v2-crash.log` beside the exe with the faulting module, a stack and what it was doing
(see `engine/src/platform/crashlog.h`). Read it before blaming the code under test -- there
is a known intermittent crash during the startup world prime that has nothing to do with
whatever is being tested.

## Splitting work up

**By task, never by directory or by role.** A feature here is state, simulation, rendering
and interface at once: the 2026-12-25 fps.bat change touched `player/`, `world/`, `ui/` and
`platform/`. Standing per-directory trees were tried on the browser engine and removed on
2026-08-11 for the same reason. Whoever has the task has every file it needs.

**Several tabs share this one folder**, with nothing between them but manners:

- Read `engine/tools/IN-FLIGHT.md` before starting, and write in it what you are half-way
  through and which files are yours.
- Much of `git status` is another session's uncommitted work. Do not revert, tidy, stage or
  commit a file you did not change.
- Builds go through `engine/tools/claude-session.ps1`, which locks. Game runs have no lock:
  look at its `status`, and do not time anything while another game or a training runs.

**A worktree per task is the way out of that, and it does not work yet** (looked at on
2026-12-25). It starts from the last commit, so uncommitted work is not in it;
`engine/external/` is git-ignored and would have to be linked in; `claude-session.ps1` has
this folder's path written into it. Make one per task and remove it when the task merges.

**When a read-only helper is worth it** (measured on 2026-08-18, about 40% of the helpers'
time that session was wasted):

- Ask for a DECISION, not a topic: numbered questions, `file:line` answers, and what you
  will do with them. "A survey of X" came back as 200k tokens, a tenth of it used.
- Cap the answer in the prompt ("ranked, 1500 words at most").
- Two helpers get two HYPOTHESES, never two halves of the files: split by file they read
  the same code and report it twice.
- Review by reading BEFORE testing in the game, never alongside: a review that finds a
  defect makes the finished test worthless.
- Do not wait for one that can only confirm what you already found.
- Several small ones over one long one: one that dies takes everything unreported with it.

## House rules that outrank convenience

- **Never commit or push** without being asked.
- **`voxelbit.exe` must match the codebase** -- see the rule above. It is the only
  artifact a player ever sees, and it is the one thing in this tree that can be wrong
  while looking perfectly right.
- **Perf work must be perceptually lossless.** Anything lossy needs explicit sign-off.
- **Measure on a pinned world.** `--spawn <n>`, or the number you are comparing is the
  spawn point rather than your change.
- **Never put the game on screen.** Every run is `--background`; every capture is
  minimised. Reported three times.
- **Never kill a `v1.exe` you cannot prove is yours.** More than one session works this
  tree, and the other one may be mid-render or the owner may be playing. See
  `engine/CLAUDE.md` and `engine/tools/claude-session.ps1`, which is how builds and runs are
  serialised.
- **Comments say WHY, and record what was measured and rejected** as well as what
  shipped -- so nobody spends a weekend rediscovering that an idea was already tried
  twice. If a measurement made you change something, put the measurement in the comment.
