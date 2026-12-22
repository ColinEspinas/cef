#!/usr/bin/env python3
"""Builds, packs and publishes the CEF that Navi ships. One script for macOS,
Windows and Linux; see README.md beside it.

  python3 navi/build.py setup      a new machine: depot_tools, Chromium, this fork
  python3 navi/build.py sync       an existing checkout: fit Chromium to the patches
  python3 navi/build.py build      generate, build and make CEF's distribution
  python3 navi/build.py package    lay it out as Navi's build expects and pack it
  python3 navi/build.py all        build, then package
  python3 navi/build.py publish <tag>   upload the archive to a release of the fork
  python3 navi/build.py status     what this machine has
  python3 navi/build.py resave <patch> [file...]   write one of our patches again
  python3 navi/build.py check-patches   that the patches give the files as they are
  python3 navi/build.py port <branch>   our commits onto another release branch of CEF

The work folder holds depot_tools, download/chromium/src (with this fork as
src/cef), navi-cef/ (the layout) and dist/ (the archives). It is the folder
three levels above src/cef when the script runs from there, else NAVI_CEF_WORK,
else ~/cef (C:\\cef on Windows: Chromium needs a short path there).
"""
import datetime, hashlib, json, os, platform, shutil, subprocess, sys, tarfile

HERE = os.path.dirname(os.path.abspath(__file__))
CEF = os.path.dirname(HERE)
RECIPE = json.load(open(os.path.join(HERE, 'recipe.json'), encoding='utf-8'))
VERSION = RECIPE['cef_version']

SYSTEM = {'Darwin': 'macos', 'Windows': 'windows', 'Linux': 'linux'}[platform.system()]
MACHINE = platform.machine().lower()
ARM = MACHINE in ('arm64', 'aarch64')
# CEF's name for the processor, the crate's, and the profile Chromium names.
GN_CPU = 'arm64' if ARM else 'x64'
CRATE_CPU = 'aarch64' if ARM else 'x86_64'
PGO_TARGET = {('macos', True): 'mac-arm', ('macos', False): 'mac',
              ('windows', True): 'win-arm64', ('windows', False): 'win64',
              ('linux', True): 'linux', ('linux', False): 'linux'}[(SYSTEM, ARM)]
OUT = 'Release_GN_' + GN_CPU
PLATFORM = '%s-%s' % (SYSTEM, 'arm64' if ARM else 'x64')
ARCHIVE = 'navi-cef-%s-%s.tar.bz2' % (VERSION, PLATFORM)


def in_tree():
  return os.path.basename(CEF) == 'cef' and \
      os.path.isdir(os.path.join(os.path.dirname(CEF), 'chrome'))


def work_dir():
  if in_tree():
    return os.path.abspath(os.path.join(CEF, '..', '..', '..', '..'))
  default = 'C:\\cef' if SYSTEM == 'windows' else os.path.expanduser('~/cef')
  return os.environ.get('NAVI_CEF_WORK', default)


WORK = work_dir()
DEPOT = os.path.join(WORK, 'depot_tools')
SRC = os.path.join(WORK, 'download', 'chromium', 'src')
SRC_CEF = os.path.join(SRC, 'cef')
LAYOUT = os.path.join(WORK, 'navi-cef', VERSION, 'cef_%s_%s' % (SYSTEM, CRATE_CPU))
DIST = os.path.join(WORK, 'dist')


def env():
  e = dict(os.environ)
  e['PATH'] = DEPOT + os.pathsep + e.get('PATH', '')
  e['GN_DEFINES'] = ' '.join(gn_args())
  e['GN_OUT_CONFIGS'] = OUT
  if SYSTEM == 'windows':
    e['DEPOT_TOOLS_WIN_TOOLCHAIN'] = '0'
  # Git settings Chromium wants, for these processes only.
  e['GIT_CONFIG_COUNT'] = '1'
  e['GIT_CONFIG_KEY_0'] = 'core.precomposeUnicode'
  e['GIT_CONFIG_VALUE_0'] = 'true'
  return e


def gn_args():
  return RECIPE['gn_args']['common'] + RECIPE['gn_args'].get(SYSTEM, [])


def run(cmd, cwd, check=True):
  print('\n-> %s\n   (in %s)' % (' '.join(cmd), cwd), flush=True)
  # depot_tools' programs are .bat files on Windows: found through the shell.
  r = subprocess.run(' '.join('"%s"' % c if ' ' in c else c for c in cmd) if SYSTEM == 'windows' else cmd,
                     cwd=cwd, env=env(), shell=(SYSTEM == 'windows'))
  if check and r.returncode != 0:
    sys.exit('failed (%d): %s' % (r.returncode, ' '.join(cmd)))
  return r.returncode


def out(cmd, cwd):
  return subprocess.run(cmd, cwd=cwd, env=env(), capture_output=True, text=True).stdout.strip()


def need_tree():
  if not os.path.isdir(SRC_CEF):
    sys.exit('no checkout in %s: run "setup" first' % SRC)


def setup():
  """A machine that has nothing: CEF's own script downloads depot_tools and
  Chromium, and takes this fork at the commit this script is at."""
  commit = out(['git', 'rev-parse', 'HEAD'], CEF)
  os.makedirs(WORK, exist_ok=True)
  arch = '--arm64-build' if ARM else '--x64-build'
  run([sys.executable, os.path.join(CEF, 'tools', 'automate', 'automate-git.py'),
       '--download-dir=' + os.path.join(WORK, 'download'), '--depot-tools-dir=' + DEPOT,
       '--url=' + RECIPE['fork'], '--branch=' + RECIPE['cef_branch'], '--checkout=' + commit,
       arch, '--no-chromium-history', '--with-pgo-profiles', '--no-build', '--no-distrib'], WORK)
  print('\nNow work in %s (its "origin" is the fork), and run "build" from there.' % SRC_CEF)


def revert():
  """Every file a patch names, back to Chromium's own. CEF's --reapply
  would apply on top of what is there; --revert only undoes."""
  run([sys.executable, os.path.join('tools', 'patch_updater.py'), '--revert'], SRC_CEF)


def patched_files():
  """Every file a patch changes, in Chromium's tree or the repository the
  patch names."""
  scope = {}
  exec(open(os.path.join(SRC_CEF, 'patch', 'patch.cfg'), encoding='utf-8').read(), scope)
  for p in scope['patches']:
    root = os.path.join(SRC, p.get('path', ''))
    for f in patch_files(p['name']):
      yield os.path.join(root, f)


def patched_times():
  """What each patched file holds, and when it last changed."""
  times = {}
  for f in patched_files():
    if os.path.isfile(f):
      times[f] = (hashlib.sha256(open(f, 'rb').read()).digest(), os.stat(f).st_mtime_ns)
  return times


def keep_times(before):
  """Undoing the patches and applying them again writes every file they
  change, and the build would then make again all that reads one: about half
  of Chromium. A file that holds what it held before gets its time back, so
  only what a change of the patches reaches is built again."""
  kept = 0
  for f, (digest, mtime) in before.items():
    if os.path.isfile(f) and hashlib.sha256(open(f, 'rb').read()).digest() == digest:
      os.utime(f, ns=(mtime, mtime))
      kept += 1
  print('%d of %d patched files are as they were.' % (kept, len(before)), flush=True)


def sync():
  """Chromium's files made to match the patches of the commit checked out in
  src/cef: each patched file is reverted, then every patch applied again."""
  need_tree()
  before = patched_times()
  revert()
  run([sys.executable, os.path.join('tools', 'patcher.py')], SRC_CEF)
  keep_times(before)


def profiles():
  """The profiles an optimised build reads. A checkout does not have them."""
  run([sys.executable, os.path.join('tools', 'update_pgo_profiles.py'), '--target=' + PGO_TARGET,
       'update', '--gs-url-base=chromium-optimization-profiles/pgo_profiles'], SRC)
  run([sys.executable, os.path.join('v8', 'tools', 'builtins-pgo', 'download_profiles.py'),
       'download', '--depot-tools', DEPOT], SRC)


def build():
  need_tree()
  if any(a.startswith('chrome_pgo_phase=2') for a in gn_args()):
    profiles()
  # The hook applies every patch, on top of what is there: undone first, a
  # build can run again over one before it, or after "sync".
  before = patched_times()
  revert()
  # Applies the patches and writes the build files.
  run([sys.executable, os.path.join('tools', 'gclient_hook.py')], SRC_CEF)
  keep_times(before)
  out_dir = os.path.join(SRC, 'out', OUT)
  if SYSTEM == 'macos':
    # A bundle keeps the files an earlier build put in it.
    for stale in ('Chromium Embedded Framework.framework', 'cefclient.app'):
      shutil.rmtree(os.path.join(out_dir, stale), ignore_errors=True)
  targets = ['cefclient'] + (['bootstrap', 'bootstrapc'] if SYSTEM == 'windows' else []) + \
      (['chrome_sandbox'] if SYSTEM == 'linux' else [])
  run(['autoninja', '-C', os.path.join('out', OUT)] + targets, SRC)
  run([sys.executable, 'make_distrib.py', '--output-dir=' + os.path.join(SRC_CEF, 'binary_distrib'),
       '--ninja-build', '--%s-build' % GN_CPU, '--minimal', '--no-docs', '--no-symbols',
       '--no-archive'], os.path.join(SRC_CEF, 'tools'))


def distribution():
  root = os.path.join(SRC_CEF, 'binary_distrib')
  found = [os.path.join(root, d) for d in os.listdir(root) if d.endswith('_minimal')] \
      if os.path.isdir(root) else []
  if not found:
    sys.exit('no distribution in %s: run "build" first' % root)
  return max(found, key=os.path.getmtime)


def sha256(path):
  h = hashlib.sha256()
  with open(path, 'rb') as f:
    for block in iter(lambda: f.read(1 << 20), b''):
      h.update(block)
  return h.hexdigest()


def package():
  """The layout the `cef` crate makes of an archive of CEF's own: what is in
  Release (and, but on macOS, in Resources) at the top, with include, cmake,
  libcef_dll, CMakeLists.txt, CREDITS.html and archive.json."""
  need_tree()
  dist = distribution()
  shutil.rmtree(LAYOUT, ignore_errors=True)
  shutil.copytree(os.path.join(dist, 'Release'), LAYOUT, symlinks=True)
  if SYSTEM != 'macos':
    shutil.copytree(os.path.join(dist, 'Resources'), LAYOUT, symlinks=True, dirs_exist_ok=True)
  for name in ('include', 'cmake', 'libcef_dll'):
    shutil.copytree(os.path.join(dist, name), os.path.join(LAYOUT, name), symlinks=True)
  for name in ('CMakeLists.txt', 'CREDITS.html'):
    shutil.copy2(os.path.join(dist, name), LAYOUT)
  # The crate reads the version from the name, and refuses a later one.
  json.dump({'type': 'minimal', 'name': 'cef_binary_%s+navi_%s_minimal.tar.bz2' % (VERSION, PLATFORM),
             'sha1': 'local-build'}, open(os.path.join(LAYOUT, 'archive.json'), 'w', encoding='utf-8'), indent=2)
  made = {
      'cef_version': VERSION,
      'platform': PLATFORM,
      'cef_commit': out(['git', 'rev-parse', 'HEAD'], SRC_CEF),
      'cef_tree_clean': out(['git', 'status', '--porcelain', '--untracked-files=no'], SRC_CEF) == '',
      'chromium': out(['git', 'describe', '--tags', '--always'], SRC),
      'gn_args': gn_args(),
      'distribution': os.path.basename(dist),
      'built': datetime.datetime.now(datetime.timezone.utc).strftime('%Y-%m-%dT%H:%MZ'),
  }
  json.dump(made, open(os.path.join(LAYOUT, 'navi-cef.json'), 'w', encoding='utf-8'), indent=2)
  os.makedirs(DIST, exist_ok=True)
  archive = os.path.join(DIST, ARCHIVE)
  print('packing %s' % archive, flush=True)
  with tarfile.open(archive, 'w:bz2') as tar:
    for name in sorted(os.listdir(LAYOUT)):
      tar.add(os.path.join(LAYOUT, name), arcname=name)
  digest = sha256(archive)
  open(archive + '.sha256', 'w', encoding='utf-8').write('%s  %s\n' % (digest, ARCHIVE))
  shutil.copy2(os.path.join(LAYOUT, 'navi-cef.json'), archive[:-len('.tar.bz2')] + '.json')
  print('%s\n  %d bytes\n  sha256 %s' % (archive, os.path.getsize(archive), digest))
  if not made['cef_tree_clean']:
    print('NOTE: src/cef has changes that are not committed: not an archive to publish.')


def publish(tag):
  """The archive, its checksum and what it was made from, on a release of the
  fork named `tag`, made at the commit that was built if it is not there."""
  archive = os.path.join(DIST, ARCHIVE)
  made = json.load(open(archive[:-len('.tar.bz2')] + '.json', encoding='utf-8'))
  if not made['cef_tree_clean'] or made['cef_commit'] != out(['git', 'rev-parse', 'HEAD'], SRC_CEF):
    sys.exit('the archive was not built from the commit checked out, clean: build and package again')
  repo = RECIPE['fork_repo']
  if out(['git', 'branch', '-r', '--contains', made['cef_commit']], SRC_CEF) == '':
    sys.exit('commit %s is on no branch of a remote: push it first' % made['cef_commit'])
  files = [archive, archive + '.sha256', archive[:-len('.tar.bz2')] + '.json']
  if run(['gh', 'release', 'view', tag, '--repo', repo], SRC_CEF, check=False) != 0:
    run(['gh', 'release', 'create', tag, '--repo', repo, '--target', made['cef_commit'],
         '--title', 'CEF %s for Navi (%s)' % (VERSION, tag),
         '--notes', 'Built with navi/build.py from the commit this tag is at. '
                    'Each archive has a .json beside it that says what it was built with.'], SRC_CEF)
  run(['gh', 'release', 'upload', tag, '--repo', repo, '--clobber'] + files, SRC_CEF)
  print('\nFor cef.lock.json in Navi, under "archives":\n  "%s": {\n    "url": '
        '"https://github.com/%s/releases/download/%s/%s",\n    "sha256": "%s"\n  }' %
        (PLATFORM, repo, tag, ARCHIVE, sha256(archive)))


def patch_names():
  scope = {}
  exec(open(os.path.join(SRC_CEF, 'patch', 'patch.cfg'), encoding='utf-8').read(), scope)
  # A patch with a path is for another repository than Chromium's own.
  return [p['name'] for p in scope['patches'] if 'path' not in p]


def patch_path(name):
  return os.path.join(SRC_CEF, 'patch', 'patches', name + '.patch')


def patch_files(name):
  if not os.path.exists(patch_path(name)):
    return []
  return [l.split()[2] for l in open(patch_path(name), encoding='utf-8') if l.startswith('diff --git ')]


def patched_base(files, upto, scratch):
  """In `scratch`, a repository of `files` as Chromium has them with the
  patches that come before `upto` applied (all of them when it is None)."""
  shutil.rmtree(scratch, ignore_errors=True)
  os.makedirs(scratch)
  subprocess.run(['git', 'init', '-q', '.'], cwd=scratch, check=True)
  for f in files:
    os.makedirs(os.path.dirname(os.path.join(scratch, f)), exist_ok=True)
    data = subprocess.run(['git', 'show', 'HEAD:' + f], cwd=SRC, capture_output=True, check=True).stdout
    open(os.path.join(scratch, f), 'wb').write(data)
  for name in patch_names():
    if name == upto:
      break
    for f in set(files) & set(patch_files(name)):
      r = subprocess.run(['git', 'apply', '-p0', '--include=' + f, patch_path(name)], cwd=scratch)
      if r.returncode != 0:
        sys.exit('%s does not apply to %s' % (name, f))
  subprocess.run(['git', 'add', '-A'], cwd=scratch, check=True)
  subprocess.run(['git', '-c', 'user.name=navi', '-c', 'user.email=navi@localhost', 'commit', '-q',
                  '-m', 'base'], cwd=scratch, check=True)


def resave(name, more):
  """Our patches are a layer over CEF's: where both change a file, ours holds
  what it adds to the file as CEF's patches leave it. CEF's patch_updater.py
  writes whole files, so it is not to be used on them. A patch written here
  is to come after every patch of CEF's that touches its files in patch.cfg."""
  need_tree()
  if name not in patch_names():
    sys.exit('%s is not in patch/patch.cfg: add it there first, after CEF\'s' % name)
  files = sorted(set(patch_files(name)) | set(more))
  if not files:
    sys.exit('name the Chromium files of a new patch')
  scratch = os.path.join(WORK, 'patch-scratch')
  patched_base(files, name, scratch)
  for f in files:
    shutil.copy2(os.path.join(SRC, f), os.path.join(scratch, f))
  diff = subprocess.run(['git', 'diff', '--no-prefix'], cwd=scratch, capture_output=True, check=True).stdout
  open(patch_path(name), 'wb').write(diff)
  print(subprocess.run(['git', 'diff', '--no-prefix', '--stat'], cwd=scratch, capture_output=True,
                       text=True).stdout)
  shutil.rmtree(scratch, ignore_errors=True)
  print('wrote %s' % patch_path(name))


def check_patches():
  """Every file a patch names is, in the checkout, what Chromium's file gives
  with the patches applied in order: nothing changed that no patch holds."""
  need_tree()
  files = sorted({f for name in patch_names() for f in patch_files(name)})
  scratch = os.path.join(WORK, 'patch-scratch')
  patched_base(files, None, scratch)
  wrong = [f for f in files if not os.path.exists(os.path.join(SRC, f)) or
           open(os.path.join(SRC, f), 'rb').read() != open(os.path.join(scratch, f), 'rb').read()]
  shutil.rmtree(scratch, ignore_errors=True)
  if wrong:
    sys.exit('not what the patches give (run "sync", or "resave" the patch):\n  ' + '\n  '.join(wrong))
  print('%d files are what the %d patches give' % (len(files), len(patch_names())))


def git(*args, check=True):
  r = subprocess.run(['git'] + list(args), cwd=CEF, capture_output=True, text=True)
  if check and r.returncode != 0:
    sys.exit('git %s: %s' % (' '.join(args), r.stderr.strip()))
  return r


def our_patch_entries(text):
  """The entries of patch.cfg for the patches recipe.json says are ours."""
  blocks = []
  for name in RECIPE['patches']:
    end = text.index("'name': '%s'" % name)
    blocks.append(text[text.rindex('\n  {\n', 0, end) + 1:text.index('\n  }', end) + 4])
  return blocks


def port(branch):
  """Makes navi-<branch> from CEF's release branch <branch> with our commits
  on it, in order. patch.cfg is the one file both sides change at the same
  place, at its end: it is taken as CEF has it, with our entries after. What
  is left is to fit our patches to the new Chromium (see README.md)."""
  old = RECIPE['cef_branch']
  if git('status', '--porcelain', '--untracked-files=no').stdout.strip():
    sys.exit('commit or put away what is changed first')
  upstream = 'https://github.com/chromiumembedded/cef.git'
  git('fetch', '-q', upstream, old, branch)
  base_old = git('rev-parse', 'FETCH_HEAD').stdout.split()[0]
  git('fetch', '-q', upstream, branch)
  commits = git('rev-list', '--reverse', '%s..HEAD' % base_old).stdout.split()
  entries = our_patch_entries(open(os.path.join(CEF, 'patch', 'patch.cfg'), encoding='utf-8').read())
  git('checkout', '-q', '-b', 'navi-' + branch, 'FETCH_HEAD')
  cfg = os.path.join(CEF, 'patch', 'patch.cfg')
  for commit in commits:
    title = git('log', '-1', '--format=%s', commit).stdout.strip()
    if git('cherry-pick', commit, check=False).returncode == 0:
      print('carried over: %s' % title)
      continue
    conflicts = git('diff', '--name-only', '--diff-filter=U').stdout.split()
    if conflicts != ['patch/patch.cfg']:
      sys.exit('"%s" does not apply to %s: %s\nFix them, `git add`, `git cherry-pick --continue`, '
               'and carry the commits after it over by hand.' % (title, branch, ', '.join(conflicts)))
    # CEF's file, then every entry of ours that this commit and those before it brought.
    git('checkout', '--ours', 'patch/patch.cfg')
    theirs = git('show', '%s:patch/patch.cfg' % commit).stdout
    text = open(cfg, encoding='utf-8').read().rstrip()
    assert text.endswith(']')
    text = text[:-1].rstrip()
    for entry in entries:
      name = entry.split("'name': '")[1].split("'")[0]
      if "'name': '%s'" % name in theirs and "'name': '%s'" % name not in text:
        text = text.rstrip(',') + ',\n' + entry.rstrip(',')
    open(cfg, 'w', encoding='utf-8').write(text + '\n]\n')
    git('add', 'patch/patch.cfg')
    git('-c', 'core.editor=true', 'cherry-pick', '--continue')
    print('carried over: %s (patch.cfg: CEF\'s, with our entries after)' % title)
  recipe_path = os.path.join(HERE, 'recipe.json')
  recipe = json.load(open(recipe_path, encoding='utf-8'))
  recipe['cef_branch'] = branch
  recipe['fork_branch'] = 'navi-' + branch
  json.dump(recipe, open(recipe_path, 'w', encoding='utf-8'), indent=2)
  open(recipe_path, 'a', encoding='utf-8').write('\n')
  print('\nOn navi-%s. recipe.json names the branch, not committed: set "cef_version" in it to '
        'the CEF version of this branch, then commit. Next: a checkout of its Chromium, and our '
        'patches fitted to it.' % branch)


def status():
  print('system        %s' % PLATFORM)
  print('work folder   %s' % WORK)
  print('checkout      %s' % ('yes, at ' + out(['git', 'log', '--oneline', '-1'], SRC_CEF)
                                if os.path.isdir(SRC_CEF) else 'none: run "setup"'))
  print('build         %s' % ('out/' + OUT if os.path.isdir(os.path.join(SRC, 'out', OUT)) else 'none'))
  print('GN arguments  %s' % ' '.join(gn_args()))
  archive = os.path.join(DIST, ARCHIVE)
  print('archive       %s' % (archive if os.path.exists(archive) else 'none'))


def main():
  steps = {'setup': setup, 'sync': sync, 'build': build, 'package': package, 'status': status,
           'check-patches': check_patches, 'all': lambda: (build(), package())}
  step = sys.argv[1] if len(sys.argv) > 1 else ''
  if step == 'publish' and len(sys.argv) == 3:
    publish(sys.argv[2])
  elif step == 'port' and len(sys.argv) == 3:
    port(sys.argv[2])
  elif step == 'resave' and len(sys.argv) >= 3:
    resave(sys.argv[2], sys.argv[3:])
  elif step in steps and len(sys.argv) == 2:
    steps[step]()
  else:
    sys.exit(__doc__)


if __name__ == '__main__':
  main()
