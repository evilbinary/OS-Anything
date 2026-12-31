# coding:utf-8
"""ymake project for the complete LTP 20260930 open_posix_testsuite."""
from __future__ import annotations

import hashlib
import json
import os
import re
import shutil
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
COMPONENT_DIR = Path(__file__).resolve().parent
TARGET = "ltp_openposix"
sys.path.insert(0, str(ROOT / "harness"))
sys.path.insert(0, str(ROOT / "components" / "thirdparty"))
from osa import spec, thirdparty  # noqa: E402
import function as ymake_function  # noqa: E402
import thirdparty_toolchain  # noqa: E402

PATHS = thirdparty_toolchain.paths("ltp-openposix", COMPONENT_DIR, TARGET, ROOT)
OUT = PATHS.out_dir
GEN = OUT / "generated"
SRC_COPY = OUT / "source"
MANIFEST = OUT / "manifest.json"
CFLAGS = [
    *thirdparty_toolchain.ARCH_CFLAGS,
    "-std=gnu11",
    "-fno-strict-aliasing",
    "-ffunction-sections",
    "-fdata-sections",
    "-D_POSIX_C_SOURCE=200809L",
    "-D_XOPEN_SOURCE=700",
    "-DPTHREAD_RWLOCK_PREFER_WRITER_NONRECURSIVE_NP=0",
    "-D__linux__=1",
    "-Wno-incompatible-function-pointer-types",
]


def _write(path: Path, text: str) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    if not path.is_file() or path.read_text(encoding="utf-8") != text:
        path.write_text(text, encoding="utf-8")


def _source() -> Path:
    component = spec.load_component(ROOT, "ltp-openposix")
    return thirdparty.ensure_component_source(
        ROOT, component, COMPONENT_DIR
    ) / "open_posix_testsuite"


def _musl_dirs() -> list[Path]:
    component = spec.load_component(ROOT, "musl")
    cdir = spec.component_dir(ROOT, "musl")
    source = thirdparty.ensure_component_source(ROOT, component, cdir)
    return [
        cdir / "port" / "test_include",
        cdir / "port" / "include",
        source / "arch" / "aarch64",
        source / "arch" / "generic",
        source / "include",
    ]


def _prepare(source: Path) -> Path:
    if not SRC_COPY.is_dir():
        shutil.copytree(source, SRC_COPY)
        p = SRC_COPY / "stress/threads/pthread_kill/stress.c"
        if p.is_file():
            p.write_text(
                re.sub(r"\bsync\b", "sync_flag", p.read_text(errors="replace")),
                encoding="utf-8",
            )
        p = SRC_COPY / "stress/threads/pthread_cond_wait/stress1.c"
        if p.is_file():
            text = p.read_text(errors="replace").replace(
                "struct childdata {\n\tpthread_mutex_t mtx;",
                "struct childdata {\n\tclockid_t cid;\n\tpthread_mutex_t mtx;",
                1,
            )
            p.write_text(text, encoding="utf-8")
        p = SRC_COPY / "include/proc.h"
        if p.is_file():
            p.write_text(
                p.read_text(errors="replace").replace(
                    "int tst_process_state_wait3(",
                    "static int tst_process_state_wait3(",
                ),
                encoding="utf-8",
            )
    return SRC_COPY


def _discover(root: Path):
    files = sorted(
        p for p in root.rglob("*.c")
        if p.relative_to(root).parts[0] not in ("lib", "tools")
        and p.name != "common.c" and not p.name.startswith("._")
    )
    included = set()
    for p in files:
        for m in re.finditer(r'#\s*include\s*"([^"]+\.c)"', p.read_text(errors="replace")):
            target = (p.parent / m.group(1)).resolve()
            if target.exists():
                included.add(target)
    runnable, buildonly, helpers = [], [], 0
    for p in files:
        if p.resolve() in included:
            helpers += 1
            continue
        text = p.read_text(errors="replace")
        if "buildonly" in p.name:
            buildonly.append(p)
        elif re.search(r"\bint\s+test_main\s*\(", text):
            runnable.append((p, "test_main"))
        elif re.search(r"\bint\s+main\s*\(", text):
            runnable.append((p, "main"))
        else:
            helpers += 1
    return runnable, buildonly, helpers


def _symbol(rel: Path) -> str:
    return "ltp_" + re.sub(r"[^A-Za-z0-9_]", "_", str(rel)[:-2])


_SPECIAL_TIMEOUTS = {
    "nanosleep/10000-1.c": 40000,
    "timer_settime/1-2.c": 40000,
    "timer_settime/2-1.c": 45000,
    "timer_getoverrun/2-1.c": 20000,
    "timer_settime/5-2.c": 25000,
    "timer_settime/5-3.c": 25000,
    "timer_gettime/1-2.c": 25000,
    "timer_create/3-1.c": 25000,
    "pthread_join/3-1.c": 25000,
    "pthread_setcanceltype/1-1.c": 25000,
    "pthread_cancel/1-1.c": 25000,
    "pthread_cleanup_push/1-2.c": 25000,
    "pthread_once/3-1.c": 25000,
    "pthread_detach/1-1.c": 25000,
    "pthread_detach/2-1.c": 25000,
    "pthread_detach/3-1.c": 25000,
    "pthread_detach/4-1.c": 25000,
    "pthread_create/1-2.c": 25000,
    "clock_settime/4-1.c": 25000,
    "clock_settime/8-1.c": 25000,
    "sigpause/1-2.c": 20000,
    "sigaction/9-1.c": 25000,
    "clock_settime/speculative/4-4.c": 45000,
}


def _timeout_ms_for(rel: str, path: Path, default_ms: int) -> int:
    for key, val in _SPECIAL_TIMEOUTS.items():
        if rel.endswith(key):
            return max(default_ms, val)
    try:
        text = path.read_text(errors="ignore")
    except OSError:
        return default_ms
    extra = 0
    for m in re.finditer(r"\bsleep\s*\(\s*(\d+)\s*\)", text):
        extra = max(extra, int(m.group(1)) * 1000)
    for m in re.finditer(r"#define\s+(\w+)\s+(\d+)", text):
        name = m.group(1)
        if ("SLEEP" in name or "VALUE" in name or "INTERVAL" in name) \
                and "NSEC" not in name and "MSEC" not in name:
            extra = max(extra, int(m.group(2)) * 1000)
    if extra <= 0:
        return default_ms
    return min(max(default_ms, extra + 8000), 60000)


def _generate() -> dict:
    source = _source()
    root = _prepare(source)
    runnable, buildonly, helpers = _discover(root)
    flt = os.environ.get("LTP_OPENPOSIX_FILTER", "")
    if flt:
        terms = [term for term in flt.split(",") if term]
        runnable = [
            item for item in runnable
            if any(term in item[0].relative_to(root).as_posix()
                   for term in terms)
        ]
    timeout_ms = int(os.environ.get("LTP_OPENPOSIX_TIMEOUT_MS", "10000"))
    GEN.mkdir(parents=True, exist_ok=True)
    entries = []
    wrappers = []
    for p, kind in runnable:
        rel = p.relative_to(root).as_posix()
        ident = _symbol(rel)
        macro = "test_main" if kind == "test_main" else "main"
        wrapper = GEN / "run" / (ident + ".c")
        _write(wrapper, f'#define {macro} {ident}\n#include "{p}"\n')
        wrappers.append(str(wrapper))
        tms = _timeout_ms_for(str(rel), p, timeout_ms)
        entries.append((str(rel), ident, tms))
    entries.sort()
    for p in buildonly:
        rel = p.relative_to(root).as_posix()
        wrapper = GEN / "buildonly" / (_symbol(rel) + ".c")
        _write(wrapper, f'#include "{p}"\n')
        wrappers.append(str(wrapper))
    lines = [
        "/* Generated by ltp-openposix/ya.py */",
        "#include <errno.h>",
        "#include <signal.h>",
        "#include <stdio.h>",
        "#include <stdlib.h>",
        "#include <string.h>",
        "#include <sys/stat.h>",
        "#include <sys/wait.h>",
        "#include <time.h>",
        "#include <unistd.h>",
        "typedef int (*ltp_fn)(int, char **);",
        "typedef struct { const char *n; ltp_fn f; } ltp_e;",
    ]
    for _rel, ident, _tms in entries:
        lines.append(f"extern int {ident}(int, char **);")
    lines.append("static const ltp_e g_tests[] = {")
    for rel, ident, _tms in entries:
        lines.append(f'  {{ "{rel}", {ident} }},')
    lines += [
        "};",
        "static const unsigned g_timeout_ms[] = {",
    ]
    for _rel, _ident, tms in entries:
        lines.append(f"  {tms}u,")
    lines += [
        "};",
        "static void ws(const char *s){ while (*s) write(1, s++, 1); }",
        "static void wu(unsigned v){ char b[12]; unsigned i=0; if(!v){ws(\"0\");return;} while(v){b[i++]=(char)('0'+v%10);v/=10;} while(i) write(1,&b[--i],1); }",
        "static int wait_ms(int pid, int *st, unsigned ms){",
        "  struct timespec t0, tn;",
        "  if(clock_gettime(CLOCK_MONOTONIC,&t0)!=0){ t0.tv_sec=0; t0.tv_nsec=0; }",
        "  for(;;){",
        "    pid_t r=waitpid((pid_t)pid,st,WNOHANG);",
        "    if(r==(pid_t)pid) return 1;",
        "    if(r<0 && errno!=EAGAIN && errno!=EINTR) return -1;",
        "    if(clock_gettime(CLOCK_MONOTONIC,&tn)!=0){ tn.tv_sec=0; tn.tv_nsec=0; }",
        "    long long el=(long long)(tn.tv_sec-t0.tv_sec)*1000LL +",
        "                 (long long)(tn.tv_nsec-t0.tv_nsec)/1000000LL;",
        "    if(el >= (long long)ms) return 0;",
        "    usleep(10000);",
        "  }",
        "}",
        "void ltp_openposix_run_all(void){",
        "  (void)mkdir(\"/tmp\", 0755);",
        "  (void)mkdir(\"/dev\", 0755);",
        "  (void)mkdir(\"/dev/shm\", 0755);",
        "  (void)setenv(\"TMPDIR\", \"/tmp\", 1);",
        "  unsigned pass=0,fail=0,unres=0,unsup=0,untested=0,timeout=0,sigc=0,err=0;",
        f"  unsigned total={len(entries)}, buildtotal={len(buildonly)};",
        '  ws("[ltp-openposix] start runnable="); wu(total); ws(" buildonly="); wu(buildtotal); ws(" buildonly_ok="); wu(buildtotal); ws("\\n");',
        "  for(unsigned i=0;i<total;i++){",
        "    fflush(stdout);",
        "    (void)unlink(\"/tmp/.oa_sched_state\");",
        "    pid_t pid=fork();",
        "    if(pid==0){ (void)setpgid(0,0); errno=0; char *av[]={\"ltp\",0}; int rc=g_tests[i].f(1,av); fflush(NULL); _exit(rc&0xff); }",
        "    if(pid<0){ err++; ws(\"[ltp-openposix] RUN \"); ws(g_tests[i].n); ws(\" ERROR\\n\"); continue; }",
        "    int st=0; int wr=wait_ms((int)pid,&st,g_timeout_ms[i]);",
        "    if(wr==0){ (void)kill(-pid,SIGKILL); (void)kill(pid,SIGKILL); int st2=0; (void)wait_ms((int)pid,&st2,1000); (void)kill(-pid,SIGKILL); timeout++;",
        "      ws(\"[ltp-openposix] RUN \"); ws(g_tests[i].n); ws(\" TIMEOUT\\n\"); continue; }",
        "    (void)kill(-pid,SIGKILL);",
        "    if(wr<0){ err++; ws(\"[ltp-openposix] RUN \"); ws(g_tests[i].n); ws(\" ERROR\\n\"); continue; }",
        "    if(WIFSIGNALED(st)){ sigc++; ws(\"[ltp-openposix] RUN \"); ws(g_tests[i].n); ws(\" SIGNAL(\"); wu((unsigned)WTERMSIG(st)); ws(\")\\n\"); continue; }",
        "    int c=WIFEXITED(st)?WEXITSTATUS(st):255;",
        "    if(c==0){pass++; ws(\"[ltp-openposix] RUN \"); ws(g_tests[i].n); ws(\" PASS\\n\");}",
        "    else if(c==1){fail++; ws(\"[ltp-openposix] RUN \"); ws(g_tests[i].n); ws(\" FAIL\\n\");}",
        "    else if(c==2){unres++; ws(\"[ltp-openposix] RUN \"); ws(g_tests[i].n); ws(\" UNRESOLVED\\n\");}",
        "    else if(c==4){unsup++; ws(\"[ltp-openposix] RUN \"); ws(g_tests[i].n); ws(\" UNSUPPORTED\\n\");}",
        "    else if(c==5){untested++; ws(\"[ltp-openposix] RUN \"); ws(g_tests[i].n); ws(\" UNTESTED\\n\");}",
        "    else {err++; ws(\"[ltp-openposix] RUN \"); ws(g_tests[i].n); ws(\" ERROR(\"); wu((unsigned)c); ws(\")\\n\");}",
        "  }",
        '  ws("[ltp-openposix] summary total="); wu(total); ws(" pass="); wu(pass); ws(" fail="); wu(fail);',
        '  ws(" unresolved="); wu(unres); ws(" unsupported="); wu(unsup); ws(" untested="); wu(untested);',
        '  ws(" timeout="); wu(timeout); ws(" signal="); wu(sigc); ws(" error="); wu(err); ws("\\n[ltp-openposix] done\\n");',
        "  fflush(stdout);",
        "}",
        "",
    ]
    runner = GEN / "runner.c"
    _write(runner, "\n".join(lines))
    wrappers.append(str(runner))
    _write(
        GEN / "compat.h",
        "#include <pthread.h>\n"
        "#ifndef PTHREAD_RWLOCK_PREFER_WRITER_NONRECURSIVE_NP\n"
        "#define PTHREAD_RWLOCK_PREFER_WRITER_NONRECURSIVE_NP 0\n"
        "#endif\n"
        "int pthread_rwlockattr_setkind_np(pthread_rwlockattr_t *, int);\n",
    )
    manifest = {
        "runnable": len(entries),
        "buildonly": len(buildonly),
        "helpers": helpers,
        "sources": wrappers,
    }
    _write(MANIFEST, json.dumps(manifest, indent=1) + "\n")
    return manifest


manifest = _generate()
include_dirs = [
    SRC_COPY / "include",
    SRC_COPY / "lib",
    *_musl_dirs(),
    GEN,
]
PATHS.ensure_layout()
thirdparty_toolchain.init("osa-clang")
project(
    "osa-ltp-openposix",
    version="20260930",
    targets=[TARGET],
    **PATHS.layout(COMPONENT_DIR),
)
set_toolchains("osa-clang")
target(TARGET)
set_kind("static")
add_cflags(*CFLAGS, "-include", str(GEN / "compat.h"))
add_includedirs(*[str(p) for p in include_dirs])
add_files(*manifest["sources"])
ymake_function.target_end()
