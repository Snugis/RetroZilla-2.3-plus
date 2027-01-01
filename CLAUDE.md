# Notes for coding agents working on this repo

This is a fork of **RetroZilla 2.3** (Gecko **1.8.1.24** / SpiderMonkey **1.7**, win32,
**MSVC 6** build) that backports modern web-platform APIs (ES5/ES6 JS, DOM4/HTML5, CSS3,
media queries, flexbox, `var()`, `calc()`, `getBoundingClientRect()`).
Baseline (stock RetroZilla 2.3 + altpc patch) is commit **`f8bbe14f`**; everything above
it is our work (~55 commits, 91 files, +10k lines). `readme.md` is the user-facing
feature list; `git log f8bbe14f..HEAD` lists every change with a detailed message.

## This machine (paths matter — build environment is local)

| What | Where |
|---|---|
| source tree (this repo, branch `master`) | `C:\rz\RetroZilla` (directory name must stay `RetroZilla`) |
| object dir (`MOZ_OBJDIR`) | `C:\rz\obj` |
| build output | `C:\rz\obj\dist\bin` |
| runtime used for testing and for the release ZIP | `C:\Users\alex\Desktop\RetroZilla-2.3-neu\retrozilla` |
| test pages (`*.html`) | `C:\Users\alex\Desktop\RetroZilla-2.3-neu\` |
| helper scripts / logs / notes | `C:\rz` — **`C:\rz\HANDOFF.md` (start here)** and `C:\rz\NOTES.md` (full journal, Russian) |
| release ZIP + GitHub release text | `C:\rz\release` |
| MSVC6 + MozillaBuild | `C:\rz\msvc6`, `C:\mozilla-build`, entry point `C:\rz\run-msys.cmd` |

`C:\rz` is *not* a git repo; only `C:\rz\RetroZilla` is.

## Commands

```powershell
# incremental build of one objdir subdir (99% of the time), then relink gklayout.dll
C:\rz\run-msys.cmd /c/rz/build.sh inc content/base/src
C:\rz\run-msys.cmd /c/rz/build.sh inc layout/build

# deploy obj\dist\bin into the runtime (kills retrozilla, drops xpti.dat/compreg.dat)
powershell -NoProfile -ExecutionPolicy Bypass -File C:\rz\deploy-all.ps1

# regression: all counting test pages -> C:\rz\runtests.txt; -acid also takes an
# Acid3 (81/100) screenshot. Uses its own profile and leaves a running RetroZilla alone.
powershell -NoProfile -ExecutionPolicy Bypass -File C:\rz\runtests.ps1 -acid
# some pages only (file names from the test folder, or URLs)
powershell -NoProfile -ExecutionPolicy Bypass -File C:\rz\runtests.ps1 -pages flex-test.html

# release: rebuild ZIP (prints sha256), then update readme.md / release-body.md, commit, re-tag
powershell -NoProfile -ExecutionPolicy Bypass -File C:\rz\mk-release.ps1
```

Execution policy is `Restricted`: always `powershell -NoProfile -ExecutionPolicy Bypass -File …`.
Anything that takes more than ~20 s must be started with `Start-Process … -WindowStyle Hidden`
and polled through its log file (foreground commands get killed when the next one starts).
This build has no `-profile` or `-no-remote` switch: both are silently ignored. To run a
test copy, set `MOZ_APPDATA_DIR=<empty folder>` and `MOZ_NO_REMOTE=1` (as `runtests.ps1`
does). Without them it uses the user's own profile, or hands the URL to their open window.
The older `runpage.ps1`, `rzpages.ps1`, `rzcheck.ps1` and `cleanprof.ps1` do that and stop
every `retrozilla.exe`; do not use them.

## Hard rules (each one has already cost hours)

1. **IDL edits** → regenerate the xpt of *all* modules (`C:\rz\regen-xpt.sh`), not just the
   one you touched: other `.xpt` files embed copies of `nsIDOMElement`/`nsIDOMDocument`, and
   a stale copy makes the browser hang at startup. Append new methods to the **end** of an
   interface. Grep a new UUID across the whole tree (an IID clash with
   `nsIDOMCSS2Properties` caused a startup crash with EIP in `.rdata`; `xpt_link` only
   detects duplicates inside one xpt).
2. **Out params returning an interface must be owned (+1 ref)**: XPConnect Releases them
   after wrapping. `*aReturn = obj; NS_ADDREF(*aReturn);`.
3. **New `eDOMClassInfo_*_id` go at the end of the enum** (and the matching
   `NS_DEFINE_CLASSINFO_DATA` at the end of `sClassInfoData`): the numeric id is compiled
   into every DLL.
4. **Adding a virtual method to `nsIDOMElement`/`nsGenericElement` moves the vtable of every
   element class.** Then `make` in `obj/content` + `obj/layout` is *not* enough — all
   objdirs whose `.deps/*.pp` mention those headers must be rebuilt
   (`C:\rz\scandeps.ps1` → `C:\rz\rect-dirs.txt`, then `C:\rz\rect-rebuild2.sh`). Otherwise
   the browser crashes on startup (`0xC0000005` in `.rdata`, or `0xC0000002`).
5. **Indexed access (`list[0]`) needs a scriptable helper** (`ARRAY_SCRIPTABLE_FLAGS` +
   `GetItemAt`, see `nsClientRectListSH` / `nsCSSRuleListSH` in `dom/src/base/nsDOMClassInfo.*`);
   1.8 IDL has no index getters.
6. **Measure geometry only after `doc->FlushPendingNotifications(Flush_Layout)`** — a frame
   that has not been reflowed yet has size 0 (see `RZGetPrimaryFrameFor` in
   `content/base/src/nsGenericElement.cpp`).
7. **JS shims live as C++ strings** in `dom/src/base/nsDOMClassInfo.cpp`
   (`kDOM4ShimSource`, `kPromiseShimSource`, installed by `nsWindowSH::InstallDOM4Shims`).
8. Crash triage: relink with a map first (`C:\rz\relink-map.sh`), then
   `powershell -File C:\rz\sym.ps1 -hex <0x10000000 + RVA from the Windows event log>`.
9. Do not run `make -f client.mk build` for iteration (it wipes `dist/include`, ~1 h).
   After editing a `Makefile.in`: `cd /c/rz/obj && ./config.status <path>/Makefile`.

Details, numbers and the full list of traps: **`C:\rz\HANDOFF.md`** (§6 "Грабли") and
`C:\rz\NOTES.md` (iterations 1–15).
