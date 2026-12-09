"""Build the host C programs the tests run, once: one compiler lookup, one
AddressSanitizer probe and a content-hashed cache, shared by every test.

    import hostcc
    exe = hostcc.build("kbd_host", ["-std=c99", "-O1", "-I", SDK, *sources], asan=True)
    r = hostcc.run(self, [exe, "predict"], input=b"...")   # fails on an ASan report or rc != 0

The compiler is $CC, else clang, else gcc, else cc (never the gcc or cc of
devkitPro's MSYS2, which writes temporary files where Windows programs cannot).
CXX is $CXX, else the C compiler's partner (clang++, g++).

A build is looked up by a key over everything that can change its output:
the compiler (path, size, time, `--version`), the platform, the kind, the
arguments (paths in the repository made relative), the relevant environment,
the file names under every include folder, and the content of every file the
compiler read for it (its own `-MM` list, kept beside the program; a changed
or missing file is a new key). Programs live in tests/host/.build (git-ignored;
HBC_TEST_BUILD_DIR moves it), written to a temporary name and renamed into
place, so tests running at once never see half a file and need no lock.
HBC_TEST_NO_CACHE=1 builds every program afresh in a temporary folder.

asan=True builds with AddressSanitizer when the compiler has it. The probe
(once per compiler, kept in the cache) builds a program with a heap overflow,
in C or (cxx=True) C++, and checks that ASan reports it; on Windows it puts clang's runtime folder on
PATH for the programs the tests start. Where ASan cannot run, the program is
built without it and one line on stderr says so. HBC_TEST_NO_ASAN=1 builds
without it everywhere: gcc 12's ASan (libasan before gcc 13, clang before 18)
can spin in a DEADLYSIGNAL loop on a kernel with 32-bit mmap ASLR
(vm.mmap_rnd_bits=32: WSL 6.18, newer Ubuntu), now and then, not every run.
"""
import atexit
import hashlib
import json
import os
import pathlib
import shutil
import subprocess
import sys
import tempfile
import time
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
NO_CACHE = os.environ.get("HBC_TEST_NO_CACHE") == "1"
NO_ASAN = os.environ.get("HBC_TEST_NO_ASAN") == "1"
ENV_KEYS = ("CPATH", "C_INCLUDE_PATH", "CPLUS_INCLUDE_PATH", "LIBRARY_PATH", "INCLUDE", "LIB")
EXE = ".exe" if sys.platform == "win32" else ""
SUFFIX = {"exe": EXE, "shared": ".dll" if sys.platform == "win32" else ".so", "object": ".o", "syntax": ".ok"}
VERSION = 2  # bump when the key's recipe or the build command changes


def _usable(path):
    """Not devkitPro's MSYS2 gcc/cc: it fails on Windows temporary paths."""
    parts = [p.lower() for p in pathlib.Path(path).resolve().parts]
    return not ("msys2" in parts and any("devkitpro" in p for p in parts))


def _find(names):
    for name in names:
        path = shutil.which(name)
        if path and _usable(path):
            return path
    return None


def _cxx_for(cc):
    if os.environ.get("CXX"):
        return os.environ["CXX"]
    if cc:
        p = pathlib.Path(cc)
        for c, cxx in (("clang", "clang++"), ("gcc", "g++")):
            if c in p.name:
                partner = shutil.which(str(p.with_name(p.name.replace(c, cxx))))
                if partner:
                    return partner
    return _find(("clang++", "g++"))


CC = os.environ.get("CC") or _find(("clang", "gcc", "cc"))
CXX = _cxx_for(CC)
requires_cc = unittest.skipUnless(CC, "no host C compiler")
requires_cxx = unittest.skipUnless(CXX, "no host C++ compiler")

_tmp = None


def build_dir():
    """The cache folder (a fresh temporary one with HBC_TEST_NO_CACHE=1)."""
    global _tmp
    if NO_CACHE:
        if _tmp is None:
            _tmp = tempfile.TemporaryDirectory(prefix="hostcc-", ignore_cleanup_errors=True)
            atexit.register(_tmp.cleanup)
        d = pathlib.Path(_tmp.name)
    else:
        d = pathlib.Path(os.environ.get("HBC_TEST_BUILD_DIR") or ROOT / "tests/host/.build")
    d.mkdir(parents=True, exist_ok=True)
    return d


def _sha(*parts):
    h = hashlib.sha256()
    for p in parts:
        h.update(p if isinstance(p, bytes) else str(p).encode("utf-8"))
        h.update(b"\0")
    return h.hexdigest()


def _put(path, data):
    """Write a file under a temporary name and rename it into place. If the
    rename fails (Windows: someone has the file open) keep theirs: same key,
    same content."""
    tmp = path.with_name(f"{path.name}.tmp-{os.getpid()}-{os.urandom(4).hex()}")
    tmp.write_bytes(data)
    try:
        os.replace(tmp, path)
    except OSError:
        tmp.unlink(missing_ok=True)


def _compile_env():
    t = tempfile.gettempdir()
    return dict(os.environ, TMP=t, TEMP=t, TMPDIR=t)


# ---- the compiler: identity and the AddressSanitizer probe ----

# A heap overflow, in each language: reads past the 4 bytes when given an argument.
PROBE = {"c": ("probe.c", r"""#include <stdlib.h>
int main(int argc, char **argv) {
    volatile char *p = malloc(4);
    int r = argc > 1 ? p[argc + 3] : 0;
    free((void *)p);
    (void)argv;
    return r & 0;
}
"""), "c++": ("probe.cpp", r"""int main(int argc, char **) {
    volatile char *p = new char[4]();
    int r = argc > 1 ? p[argc + 3] : 0;
    delete[] p;
    return r & 0;
}
""")}

_info = {}


def _compiler(cc, lang="c"):
    """{"id", "version", "asan", "asan_reason", "runtime"} for cc compiling
    lang ("c" or "c++"), from the cache when the compiler file and name have not changed.
    Under HBC_TEST_NO_ASAN=1 nothing is probed: {"id", "version"}, not kept."""
    if (cc, lang) in _info:
        return _info[cc, lang]
    path = pathlib.Path(shutil.which(cc) or cc).resolve()
    st = path.stat()
    # The name it is run by too: clang and clang++ are one file, two drivers.
    ident = _sha(path, pathlib.Path(cc).name, st.st_size, st.st_mtime_ns, lang)
    note = build_dir() / f"cc-{ident[:24]}.json"
    try:
        info = json.loads(note.read_text())
        os.utime(note)
    except (OSError, ValueError):
        # Run it by its own name: clang++ resolves to the clang binary, which links C++ as C.
        info = {"id": ident, "version": subprocess.run([cc, "--version"], capture_output=True,
                                                         text=True).stdout}
        if not NO_ASAN:
            info.update(_probe_asan(cc, lang))
            _put(note, json.dumps(info, indent=1).encode())
    _info[cc, lang] = info
    return info


def _runtime_dir(cc):
    """clang's ASan runtime DLLs on Windows (lib/windows under its resource folder)."""
    if sys.platform != "win32":
        return None
    r = subprocess.run([cc, "-print-resource-dir"], capture_output=True, text=True)
    d = pathlib.Path(r.stdout.strip()) / "lib" / "windows"
    return str(d) if r.returncode == 0 and r.stdout.strip() and d.is_dir() else None


def _probe_asan(cc, lang):
    runtime = _runtime_dir(cc)
    with tempfile.TemporaryDirectory(prefix="hostcc-asan-", ignore_cleanup_errors=True) as tmp:
        name, text = PROBE[lang]
        src, exe = pathlib.Path(tmp, name), pathlib.Path(tmp, "probe" + EXE)
        src.write_text(text)
        env = _compile_env()
        r = subprocess.run([cc, "-fsanitize=address", "-g", "-O0", str(src), "-o", str(exe)],
                           capture_output=True, text=True, env=env)
        if r.returncode:
            # The linker's own line ("cannot find -lstdc++"), not only the driver's "linker command failed".
            lines = r.stderr.strip().splitlines() or ["?"]
            why = [x for x in lines if "cannot find" in x or "undefined reference" in x or "error" in x.lower()]
            return {"asan": False, "asan_reason": "the compiler cannot build with -fsanitize=address: "
                    + " / ".join(dict.fromkeys(why[:2] + lines[-1:])), "runtime": runtime}
        if runtime:
            env["PATH"] = runtime + os.pathsep + env.get("PATH", "")
        try:
            clean = subprocess.run([str(exe)], capture_output=True, text=True, env=env, timeout=60)
            bad = subprocess.run([str(exe), "x"], capture_output=True, text=True, env=env, timeout=60)
        except subprocess.TimeoutExpired:   # the DEADLYSIGNAL loop (module docstring): kept as no ASan
            return {"asan": False, "asan_reason": "an ASan program hangs (vm.mmap_rnd_bits above 28?)",
                    "runtime": runtime}
    if clean.returncode or "AddressSanitizer" in clean.stderr:
        return {"asan": False, "asan_reason": f"an ASan program does not run (exit {clean.returncode:#x})",
                "runtime": runtime}
    if "AddressSanitizer" not in bad.stderr:
        return {"asan": False, "asan_reason": "ASan did not report a heap overflow", "runtime": runtime}
    return {"asan": True, "asan_reason": "", "runtime": runtime}


_said = set()


def asan_available(cxx=False):
    """True when programs built with asan=True (and cxx) really run under
    ASan (and, on Windows, puts the runtime on this process's PATH for them)."""
    if NO_ASAN:
        return False
    info = _compiler(CXX if cxx else CC, "c++" if cxx else "c")
    if info["asan"] and info.get("runtime") and info["runtime"] not in os.environ.get("PATH", ""):
        os.environ["PATH"] = info["runtime"] + os.pathsep + os.environ.get("PATH", "")
    return info["asan"]


# ---- inputs: inline files, normalised arguments, what the compiler read ----

def sources(name, files):
    """Write {relative path: text or bytes} into a folder named after their
    content and return it, so inline C and stub headers keep one path (and
    one cache key) from run to run."""
    blobs = {k: v.encode("utf-8") if isinstance(v, str) else bytes(v) for k, v in files.items()}
    key = _sha(VERSION, *(f"{k}\0" for k in sorted(blobs)), *(blobs[k] for k in sorted(blobs)))
    d = build_dir() / f"{name}-src-{key[:24]}"
    if d.is_dir():
        os.utime(d)
        return d
    tmp = d.with_name(f"{d.name}.tmp-{os.getpid()}-{os.urandom(4).hex()}")
    for rel, data in blobs.items():
        (tmp / rel).parent.mkdir(parents=True, exist_ok=True)
        (tmp / rel).write_bytes(data)
    try:
        os.replace(tmp, d)
    except OSError:
        shutil.rmtree(tmp, ignore_errors=True)
    return d


def _norm(arg):
    s = str(arg)
    for base, tag in ((build_dir(), "<build>"), (ROOT, "<root>")):
        for form in (str(base), base.as_posix()):
            s = s.replace(form, tag)
    return s.replace("\\", "/")


def _include_dirs(args):
    dirs, it = [], iter(args)
    for a in it:
        a = str(a)
        for flag in ("-I", "-isystem", "-iquote"):
            if a == flag:
                dirs.append(next(it, ""))
            elif a.startswith(flag) and len(a) > len(flag):
                dirs.append(a[len(flag):])
    return [pathlib.Path(d) for d in dirs if d]


def _listing(args):
    """File names under each include folder and each source's folder: a
    header added ahead of one in use changes which one is read."""
    names = []
    srcs = [pathlib.Path(a).parent for a in args if pathlib.Path(a).suffix in (".c", ".cc", ".cpp")]
    for d in dict.fromkeys(_include_dirs(args) + srcs):
        for top, subdirs, files in os.walk(d):
            subdirs[:] = sorted(s for s in subdirs if not s.startswith(".") and s != "__pycache__")  # not .build, .git, .pyc
            names += [_norm(pathlib.Path(top, f)) for f in sorted(files)]
    return names


def _parse_deps(text):
    """Prerequisites from `cc -MM` output (make syntax, `\\ ` for a space)."""
    text = text.replace("\\\r\n", " ").replace("\\\n", " ")
    words, cur, i = [], "", 0
    while i < len(text):
        c = text[i]
        if c == "\\" and i + 1 < len(text) and text[i + 1] == " ":
            cur, i = cur + " ", i + 2
            continue
        if c.isspace():
            if cur:
                words.append(cur)
            cur = ""
        else:
            cur += c
        i += 1
    if cur:
        words.append(cur)
    return sorted({w for w in words if not w.endswith(":")})


def _content_key(base, deps):
    parts = [base]
    for d in deps:
        p = pathlib.Path(d)
        try:
            parts += [_norm(p), hashlib.sha256(p.read_bytes()).hexdigest()]
        except OSError:
            return None
    return _sha(*parts)


class BuildError(AssertionError):
    pass


def build(name, args, *, kind="exe", asan=False, cxx=False):
    """Compile and link args (flags and sources, no compiler, no -o) into a
    program (kind "exe"), a shared library ("shared"), an object file
    ("object", one source) or only check them ("syntax", which returns a
    stamp file). Returns the cached path; an object passed on to another
    build keys it by that path, which names its content."""
    cc = CXX if cxx else CC
    if not cc:
        raise BuildError(f"{name}: no host {'C++' if cxx else 'C'} compiler")
    memo = (cc, bool(cxx), name, kind, bool(asan), *map(str, args))
    if memo not in _built:
        _built[memo] = _build(cc, name, args, kind, asan, cxx)
    return _built[memo]


_built = {}  # one lookup per build per process


def _build(cc, name, args, kind, asan, cxx):
    info = _compiler(cc, "c++" if cxx else "c")
    sanitize = bool(asan) and asan_available(cxx)
    if asan and not sanitize and not NO_ASAN and (cc, name) not in _said:
        _said.add((cc, name))
        print(f"hostcc: {name} built WITHOUT AddressSanitizer: {info['asan_reason']} ({cc})", file=sys.stderr)
    args = [str(a) for a in args]
    mode = {"exe": [], "shared": ["-shared"], "object": ["-c"], "syntax": ["-fsyntax-only"]}[kind]
    extra = ["-fsanitize=address"] if sanitize else []
    base = _sha(VERSION, info["id"], info["version"], sys.platform, kind, sanitize,
                *map(_norm, args), *(f"{k}={os.environ.get(k, '')}" for k in ENV_KEYS), *_listing(args))
    out_dir = build_dir()
    manifest = out_dir / f"{name}-{base[:24]}.deps"
    if not NO_CACHE:
        try:
            key = _content_key(base, json.loads(manifest.read_text()))
        except (OSError, ValueError):
            key = None
        target = out_dir / f"{name}-{key[:24]}{SUFFIX[kind]}" if key else None
        if target and target.exists():
            for f in [manifest, *out_dir.glob(f"{target.stem}*")]:
                os.utime(f)
            return target
    env = _compile_env()
    mm = [a for a in args if a not in ("-Werror", "-shared", "-fsyntax-only")]
    r = subprocess.run([cc, "-MM", *mm], capture_output=True, text=True, env=env)
    deps = _parse_deps(r.stdout) if r.returncode == 0 else []
    key = _content_key(base, deps) if deps else _sha(base, time.time_ns(), os.getpid())
    target = out_dir / f"{name}-{key[:24]}{SUFFIX[kind]}"
    tmp = target.with_name(f"{target.stem}.tmp-{os.getpid()}-{os.urandom(4).hex()}{SUFFIX[kind]}")
    # libm is apart from libc on Linux (only an ASan build pulled it in by itself); macOS takes -lm too.
    libm = ["-lm"] if kind in ("exe", "shared") and sys.platform != "win32" else []
    cmd = [cc, *extra, *mode, *args, *libm] + ([] if kind == "syntax" else ["-o", str(tmp)])
    r = subprocess.run(cmd, capture_output=True, text=True, env=env)
    if r.returncode:
        tmp.unlink(missing_ok=True)
        raise BuildError(f"{name}: build failed (exit {r.returncode})\n{subprocess.list2cmdline(cmd)}\n"
                         f"{r.stdout}{r.stderr}")
    if r.stderr.strip():
        sys.stderr.write(r.stderr)
    if kind == "syntax":
        tmp.write_bytes(b"ok\n")
    try:
        os.replace(tmp, target)
    except OSError:
        if not target.exists():
            raise
        tmp.unlink(missing_ok=True)
    if deps:
        _put(manifest, json.dumps(deps, indent=0).encode())
    return target


# ---- running what was built ----

def run(test, cmd, *, ok=True, timeout=60, **kw):
    """subprocess.run(cmd) with output captured; the test fails on any
    AddressSanitizer report, and (ok=True) on a nonzero exit code."""
    kw.setdefault("capture_output", True)
    r = subprocess.run([str(c) for c in cmd], timeout=timeout, **kw)
    err = r.stderr if isinstance(r.stderr, str) else (r.stderr or b"").decode("utf-8", "replace")
    out = r.stdout if isinstance(r.stdout, str) else (r.stdout or b"").decode("utf-8", "replace")
    test.assertNotIn("AddressSanitizer", err, err)
    if ok:
        test.assertEqual(r.returncode, 0, out + err)
    return r


def prune(days=7):
    """Delete cache entries not used for `days` days. Best effort."""
    if NO_CACHE:
        return
    cutoff = time.time() - days * 86400
    try:
        entries = list(build_dir().iterdir())
    except OSError:
        return
    for p in entries:
        try:
            if p.stat().st_mtime < cutoff:
                shutil.rmtree(p) if p.is_dir() else p.unlink()
        except OSError:
            pass
