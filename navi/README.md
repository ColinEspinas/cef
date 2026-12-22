# Navi's CEF

This branch is CEF's release branch 8127 (Chromium 158) with what
[Navi](https://github.com/ColinEspinas/navi) needs on top. Everything that
decides what a build is, is in this folder and in `patch/`:

| | |
|---|---|
| `navi/recipe.json` | The CEF version, the fork, and the arguments given to GN: for every system, and for each. |
| `navi/build.py` | Builds, packs and publishes. The same script on macOS, Windows and Linux. |
| `patch/patch.cfg`, `patch/patches/` | CEF's patches to Chromium, and ours after them. |

Why Navi has a CEF of its own, and what each choice in the recipe is for, is
in Navi's `docs/adr/0006-own-cef-build-for-extensions-on-macos.md`.

## What we change

A few commits of CEF's own code, and five patches to Chromium, last in
`patch/patch.cfg`:

- `views_widget_mac_embedded_3294`: on macOS, a browser in Chrome's style
  inside a view the application gives (CEF issue 3294).
- `build_swiftshader_optional`: a Mac bundle can be built without
  SwiftShader.
- `webauthn_mac_presentation_window`: on macOS, the system's passkey sheet
  opens on the window the page is in.
- `webauthn_passkeys_shown_by_embedder`: an application that lists a page's
  passkeys itself (`include/navi/cef_navi_passkeys.h`) keeps Chromium's
  popup from listing them too.
- `win_system_print_dialog_oop`: on Windows, the system's print dialog runs
  in a process of its own and does not hold up the browser; on every system
  a print asked for again while the dialog is awaited is not a second one.

A change goes in a patch only when CEF's own code cannot do it, one purpose
a patch, written as it would be offered upstream.
A new patch of ours is also named in `recipe.json`, under `patches`.

## Building

A build takes a machine with about 100 GB of disk free, 32 GB of memory
(linking takes about 20) and two to four hours. Run it in a terminal of its
own, with nothing else heavy running. What a system needs before
(Xcode and its Metal toolchain on a Mac, Visual Studio and the Windows SDK
on Windows) is what CEF's own instructions ask for:
<https://chromiumembedded.github.io/cef/branches_and_building>.

The first time on a machine, from a clone of this branch anywhere:

```
python3 navi/build.py setup
```

It downloads depot_tools and Chromium into the work folder (`~/cef`, or
`C:\cef` on Windows, or `NAVI_CEF_WORK`) and puts this fork at
`download/chromium/src/cef`. From then on that folder is the checkout to
work in, and the commands are run from it:

```
python3 navi/build.py all             # build, then pack
python3 navi/build.py publish <tag>   # upload to a release of the fork
```

`all` writes, in the work folder's `dist/`:

- `navi-cef-<version>-<system>.tar.bz2`: the framework or the libraries,
  with `include`, `cmake` and `libcef_dll`, laid out as the `cef` crate
  lays out an archive of CEF's own;
- the same name with `.tar.bz2.sha256`: its checksum;
- the same name with `.json`: the commit it was built from, the Chromium
  under it and the arguments given to GN. The archive holds it too, as
  `navi-cef.json`.

`publish` refuses an archive that was not built from the commit checked
out, with nothing uncommitted, and a commit that is on no branch of the
fork. It ends with the lines to put in Navi's `cef.lock.json`.

A release holds the archives of every system built from one commit. Its
tag is `navi-<CEF version>-<n>`, `n` counting up from 1 for each CEF
version: `navi-158.0.7-3`. The Mac builds and publishes the tag; Windows
checks the same commit out, builds, and publishes to the same tag.

## Changing something

- **An argument to GN.** Edit `recipe.json`, build, check what it gave
  (size, the page of tests in Navi's ADR), commit.
- **CEF's code.** Edit, build, commit.
- **Chromium's code.** Edit the files under `chromium/src`, build and try.
  Then write the patch again, and commit it:

  ```
  python3 navi/build.py resave <patch>            # a patch that exists
  python3 navi/build.py resave <patch> <file>...  # a new one, or new files
  ```

  A new patch is added to `patch/patch.cfg` first, at the end. Do not use
  CEF's `tools/patch_updater.py --resave` on our patches: it writes each
  file whole, and where a patch of CEF's changes the same file ours would
  then hold both. Ours hold only what they add.
- **Before a commit that touches patches**, `python3 navi/build.py
  check-patches` says whether Chromium's files are what the patches give.
- **A checkout moved to another commit of this branch**: `python3
  navi/build.py sync` reverts every patched file and applies the patches
  again.

## Following CEF and Chromium

Chromium fixes vulnerabilities in every release, so this is a routine and
not an occasion.

**CEF adds commits to the branch we are on** (the same Chromium version, a
later build of it). About once a week while the branch is the stable one.

1. `git fetch` CEF's repository and rebase this branch on its
   `origin/<branch>`. Our commits come last.
2. If the branch now names another Chromium
   (`CHROMIUM_BUILD_COMPATIBILITY.txt`), move the checkout to it with
   CEF's own script, which reverts the patched files, updates Chromium and
   applies the patches again: `python3 tools/automate/automate-git.py
   --download-dir=<work>/download --depot-tools-dir=<work>/depot_tools
   --branch=<branch> --fast-update --no-build --no-distrib`. Not done by us
   yet: read what it says. Otherwise `python3 navi/build.py sync` is
   enough.
3. If a patch of ours no longer applies, fix the file by hand and `resave`
   it.
4. `python3 navi/build.py all`, try it in Navi, `publish` under the next
   tag, and move Navi's `cef.lock.json`.

**Chromium moves to a new version** (a new CEF branch, about every four
weeks). The same, and more:

1. `python3 navi/build.py port <new branch>` makes `navi-<new branch>`
   from CEF's new release branch and carries our commits onto it. Where
   both sides added to the end of `patch/patch.cfg` it takes CEF's file
   and puts our entries after (the patches `recipe.json` lists as ours).
   Set `cef_version` in `recipe.json` and commit. Tried on 2026-12-20
   from 8127 to 8195: the four commits carried over.
2. A new Chromium is a new download: `setup` in a new work folder, or
   CEF's `automate-git.py` with `--force-clean` on the old one.
3. Our patches are the work. `build_swiftshader_optional` is a few lines
   of build files. `views_widget_mac_embedded_3294` is seven files of
   Chromium's window code for macOS: where it no longer applies, read what
   Chromium changed and fit it again, then `resave`.
4. In Navi, the `cef` crate is moved to the version that matches, and what
   its API changed is fixed.
5. Build on each system, run Navi's tests and the list of what was tried
   by hand in the ADR (typing, focus, dialogs, full screen, extensions,
   codecs), publish, and move `cef.lock.json`.

The old branch stays, for an older Navi to be built again and for a fix
to what is shipped while the next is fitted. The fork's default branch on
GitHub is moved to the new one when Navi ships with it.

## Why a branch for each version

CEF has a release branch for each Chromium version, and ours follow them
one for one: nothing is ever pushed over, a release's tag stays on a
branch, and the version that ships can be fixed while the next is made.
One `navi` branch moved from version to version would have to be
rewritten each time.
