# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-27
#
# Mesa freedreno/msm ymake project: header/source generation and target definition.
# Invoked by the generic launcher components/thirdparty/ymake_build.py.
from __future__ import annotations

import glob
import hashlib
import os
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
MESA_COMPONENT = Path(__file__).resolve().parent
CACHE = ROOT / ".cache" / "thirdparty" / "mesa"
OUT_DIR = CACHE / "osa-build"
INC_DIR = OUT_DIR / "include"
YMAKE_OUT = OUT_DIR / "ymake"
OBJ_DIR = YMAKE_OUT / "obj"
YMAKE_CACHE = YMAKE_OUT / "cache"
STAMP_FILE = YMAKE_OUT / "stamp"
GEN_STAMP_FILE = YMAKE_OUT / "gen.stamp"
ARCHIVE = CACHE / "osa-libs" / "liboa_mesa.a"
DEFAULT_TARGET = "oa_mesa"

sys.path.insert(0, str(ROOT / "harness"))
sys.path.insert(0, str(ROOT / "components" / "thirdparty"))
from osa import spec, thirdparty  # noqa: E402
import function as ymake_function  # noqa: E402
import thirdparty_toolchain  # noqa: E402

LIBCXX_INC = Path("/Users/evil/dev/c/YiYiYa/eggs/libcxx/include")
LIBCXXABI_INC = Path("/Users/evil/dev/c/YiYiYa/eggs/libcxxabi/include")

MESA_SRC: Path | None = None
MUSL_SRC: Path | None = None
ZLIB_SRC: Path | None = None

CFLAGS = [
    "--target=aarch64-none-elf",
    "-march=armv8-a",
    "-ffreestanding",
    "-fno-stack-protector",
    "-fno-builtin",
    "-fno-pic",
    "-fno-asynchronous-unwind-tables",
    "-O2",
    "-fno-strict-aliasing",
    "-DNDEBUG",
    "-ffunction-sections",
    "-fdata-sections",
    "-D_GNU_SOURCE",
    "-D_POSIX_C_SOURCE=200809L",
    "-D_XOPEN_SOURCE=700",
    "-D__linux__",
    "-DDETECT_ARCH_AARCH64=1",
    "-DHAVE_ENDIAN_H=1",
    "-DHAVE_SYS_MMAN_H=1",
    "-DHAVE_LIBDRM",
    "-DMAJOR_IN_SYSMACROS=1",
    "-DHAVE_PTHREAD=1",
    "-DHAVE_THRD_CREATE=1",
    "-DHAVE_STRUCT_TIMESPEC=1",
    "-DHAVE_FUNC_ATTRIBUTE_PACKED=1",
    "-DHAVE_CLOCK_GETTIME=1",
    "-DHAVE_TIMESPEC_GET=1",
    "-DHAVE_MEMFD_CREATE=1",
    "-DHAVE_GETRANDOM=1",
    "-DHAVE_GETENTROPY=1",
    "-DHAVE_SYSCONF=1",
    "-DHAVE_STRTOD_L=1",
    "-DTHREAD_SANITIZER=0",
    "-DUTIL_ARCH_LITTLE_ENDIAN=1",
    "-DUTIL_ARCH_BIG_ENDIAN=0",
    "-DNO_FORMAT_ASM",
    "-DHAVE_GNU_QSORT_R",
    "-DHAVE___BUILTIN_FFS=1",
    "-DHAVE___BUILTIN_FFSLL=1",
    '-DPACKAGE_VERSION="26.2.6"',
    "-DMESA_LLVM_VERSION_STRING=0",
    "-DGALLIUM_FREEDRENO=1",
    "-DFD_BO_NO_HARDPIN=1",
    "-DHAVE_DL_ITERATE_PHDR=1",
    "-DHAVE_DLFCN_H=1",
    "-DHAVE_OPENGL=0",
    "-DHAVE_OPENGL_ES_1=0",
    "-DHAVE_OPENGL_ES_2=1",
    "-DHAVE_LINUX_FUTEX_H=1",
    "-DHAVE_DRM_PLATFORM",
    "-DUSE_LIBGLVND=0",
    "-D_EGL_NATIVE_PLATFORM=_EGL_PLATFORM_SURFACELESS",
    "-DHAVE_MALLOC_USABLE_SIZE=1",
    "-D__unix__",
    '-DDEFAULT_BACKENDS_PATH="/lib"',
    '-DPACKAGE_BUGREPORT="https://gitlab.freedesktop.org/mesa/mesa/-/issues"',
]

CXXFLAGS = [
    "-std=c++17",
    "-fno-exceptions",
    "-fno-rtti",
    "-fno-use-cxa-atexit",
    "-fno-threadsafe-statics",
    "-D_LIBCPP_HAS_MUSL_LIBC",
    "-D_LIBCPP_HAS_NO_LIBRARY_ALIGNED_ALLOCATION",
    "-D_LIBCPP_HAS_NO_THREADS",
    "-D_LIBCXXABI_HAS_NO_THREADS",
    "-D_LIBCPP_HAS_NO_VENDOR_AVAILABILITY_ANNOTATIONS",
    "-D_LIBCPP_DISABLE_VISIBILITY_ANNOTATIONS",
    "-D_LIBCPP_BUILDING_LIBRARY",
    "-Wno-c++11-narrowing",
    "-Wno-c99-designator",
    "-Wno-address-of-packed-member",
    "-Wno-address-of-temporary",
    "-Wno-array-bounds",
    "-Wno-missing-field-initializers",
    "-Wno-narrowing",
    "-Wno-overflow",
    "-Wno-reorder",
    "-Wno-reorder-init-list",
    "-Wno-sign-compare",
]

UTIL_SOURCES = [
    "src/util/anon_file.c",
    "src/util/bitscan.c",
    "src/util/blob.c",
    "src/util/build_id.c",
    "src/util/mesa_cache_db.c",
    "src/util/mesa_cache_db_multipart.c",
    "src/util/cnd_monotonic.c",
    "src/util/compress.c",
    "src/util/thread_sched.c",
    "src/util/crc32.c",
    "src/util/dag.c",
    "src/util/disk_cache.c",
    "src/util/disk_cache_os.c",
    "src/util/double.c",
    "src/util/fast_idiv_by_const.c",
    "src/util/float8.c",
    "src/util/fossilize_db.c",
    "src/util/futex.c",
    "src/util/half_float.c",
    "src/util/hash_table.c",
    "src/util/helpers.c",
    "src/util/log.c",
    "src/util/lut.c",
    "src/util/memstream.c",
    "src/util/os_file.c",
    "src/util/os_file_notify.c",
    "src/util/os_memory_fd.c",
    "src/util/os_misc.c",
    "src/util/os_socket.c",
    "src/util/os_time.c",
    "src/util/pb_slab.c",
    "src/util/parson.c",
    "src/util/ralloc.c",
    "src/util/rand_xor.c",
    "src/util/range_minimum_query.c",
    "src/util/rb_tree.c",
    "src/util/register_allocate.c",
    "src/util/rgtc.c",
    "src/util/rwlock.c",
    "src/util/set.c",
    "src/util/simple_mtx.c",
    "src/util/slab.c",
    "src/util/softfloat.c",
    "src/util/sparse_array.c",
    "src/util/streaming-load-memcpy.c",
    "src/util/string_buffer.c",
    "src/util/strndup.c",
    "src/util/strtod.c",
    "src/util/u_atomic.c",
    "src/util/u_call_once.c",
    "src/util/u_cpu_detect.c",
    "src/util/u_debug.c",
    "src/util/u_debug_memory.c",
    "src/util/u_debug_stack.c",
    "src/util/u_debug_symbol.c",
    "src/util/u_dl.c",
    "src/util/u_dynarray.c",
    "src/util/u_hash_table.c",
    "src/util/u_idalloc.c",
    "src/util/u_math.c",
    "src/util/u_mm.c",
    "src/util/u_printf.c",
    "src/util/u_process.c",
    "src/util/u_queue.c",
    "src/util/u_range_remap.c",
    "src/util/u_shader_variant_cache.c",
    "src/util/u_string.c",
    "src/util/u_thread.c",
    "src/util/u_vector.c",
    "src/util/u_worklist.c",
    "src/util/vl_zscan_data.c",
    "src/util/vma.c",
    "src/util/cache_ops_aarch64.c",
    "src/util/format_srgb.c",
    "src/util/foot_qsort_r.c",
    "src/util/xmlconfig.c",
    "src/util/perf/u_trace.c",
    "src/c11/impl/time.c",
    "src/util/format/u_format.c",
    "src/util/format/u_format_bptc.c",
    "src/util/format/u_format_etc.c",
    "src/util/format/u_format_fxt1.c",
    "src/util/format/u_format_latc.c",
    "src/util/format/u_format_other.c",
    "src/util/format/u_format_rgtc.c",
    "src/util/format/u_format_s3tc.c",
    "src/util/format/u_format_yuv.c",
    "src/util/format/u_format_zs.c",
    "src/util/blake3/blake3.c",
    "src/util/blake3/blake3_dispatch.c",
    "src/util/blake3/blake3_portable.c",
    "src/util/blake3/blake3_neon.c",
    "src/util/mesa-blake3.c",
    "src/compiler/glsl_types.c",
    "src/compiler/shader_enums.c",
]

FREEDRENO_SOURCES = [
    "src/freedreno/common/freedreno_dev_info.c",
    "src/freedreno/common/freedreno_rd_output.c",
    "src/freedreno/common/freedreno_uuid.c",
    "src/freedreno/drm/freedreno_bo.c",
    "src/freedreno/drm/freedreno_bo_cache.c",
    "src/freedreno/drm/freedreno_bo_heap.c",
    "src/freedreno/drm/freedreno_device.c",
    "src/freedreno/drm/freedreno_pipe.c",
    "src/freedreno/drm/freedreno_ringbuffer.c",
    "src/freedreno/drm/freedreno_ringbuffer_sp.c",
    "src/freedreno/drm/msm/msm_bo.c",
    "src/freedreno/drm/msm/msm_device.c",
    "src/freedreno/drm/msm/msm_pipe.c",
    "src/freedreno/drm/msm/msm_ringbuffer.c",
    "src/freedreno/drm/msm/msm_ringbuffer_sp.c",
    "src/freedreno/fdl/fd5_layout.c",
    "src/freedreno/fdl/fd6_format_table.c",
    "src/freedreno/fdl/fd6_layout.c",
    "src/freedreno/fdl/freedreno_layout.c",
    "src/freedreno/fdl/freedreno_lrz_layout.c",
    "src/freedreno/perfcntrs/fd2_perfcntr.c",
    "src/freedreno/perfcntrs/fd5_perfcntr.c",
    "src/freedreno/perfcntrs/fd6_perfcntr.c",
    "src/freedreno/perfcntrs/fd7_perfcntr.c",
    "src/freedreno/perfcntrs/fd8_perfcntr.c",
    "src/freedreno/perfcntrs/freedreno_dt.c",
    "src/freedreno/perfcntrs/freedreno_perfcntr.c",
    "src/freedreno/isa/encode.c",
    "src/compiler/isaspec/isaspec.c",
    "src/gallium/winsys/freedreno/drm/freedreno_drm_winsys.c",
]

GALLIUM_AUX_SOURCES = [
    "src/gallium/auxiliary/util/u_debug_describe.c",
    "src/gallium/auxiliary/util/u_upload_mgr.c",
    "src/gallium/auxiliary/util/u_blitter.c",
    "src/gallium/auxiliary/util/u_draw.c",
    "src/gallium/auxiliary/util/u_framebuffer.c",
    "src/gallium/auxiliary/util/u_helpers.c",
    "src/gallium/auxiliary/util/u_prim.c",
    "src/gallium/auxiliary/util/u_prim_restart.c",
    "src/gallium/auxiliary/util/u_surface.c",
    "src/gallium/auxiliary/util/u_screen.c",
    "src/gallium/auxiliary/util/u_transfer.c",
    "src/gallium/auxiliary/util/u_transfer_helper.c",
    "src/gallium/auxiliary/util/u_vbuf.c",
    "src/gallium/auxiliary/util/u_tile.c",
    "src/gallium/auxiliary/util/u_gen_mipmap.c",
    "src/gallium/auxiliary/util/u_driconf.c",
    "src/gallium/auxiliary/util/u_sampler.c",
    "src/gallium/auxiliary/util/u_draw_quad.c",
    "src/gallium/auxiliary/util/u_simple_shaders.c",
    "src/gallium/auxiliary/util/u_resource.c",
    "src/gallium/auxiliary/util/u_bitmask.c",
    "src/gallium/auxiliary/util/u_texture.c",
    "src/gallium/auxiliary/util/u_trace_gallium.c",
    "src/gallium/auxiliary/tgsi/tgsi_transform.c",
    "src/gallium/auxiliary/tgsi/tgsi_from_mesa.c",
    "src/gallium/auxiliary/tgsi/tgsi_exec.c",
    "src/gallium/auxiliary/nir/nir_draw_helpers.c",
    "src/gallium/auxiliary/nir/nir_to_tgsi.c",
    "src/gallium/auxiliary/indices/u_primconvert.c",
    "src/gallium/auxiliary/translate/translate.c",
    "src/gallium/auxiliary/translate/translate_generic.c",
    "src/gallium/auxiliary/translate/translate_cache.c",
    "src/gallium/auxiliary/tgsi/tgsi_dump.c",
    "src/gallium/auxiliary/tgsi/tgsi_build.c",
    "src/gallium/auxiliary/tgsi/tgsi_info.c",
    "src/gallium/auxiliary/tgsi/tgsi_iterate.c",
    "src/gallium/auxiliary/tgsi/tgsi_parse.c",
    "src/gallium/auxiliary/tgsi/tgsi_sanity.c",
    "src/gallium/auxiliary/cso_cache/cso_hash.c",
    "src/gallium/auxiliary/cso_cache/cso_cache.c",
    "src/gallium/auxiliary/cso_cache/cso_context.c",
    "src/gallium/auxiliary/tgsi/tgsi_scan.c",
    "src/gallium/auxiliary/tgsi/tgsi_strings.c",
    "src/gallium/auxiliary/tgsi/tgsi_text.c",
    "src/gallium/auxiliary/tgsi/tgsi_ureg.c",
    "src/gallium/auxiliary/tgsi/tgsi_util.c",
    "src/gallium/auxiliary/nir/tgsi_to_nir.c",
    "src/gallium/auxiliary/util/u_dump_defines.c",
    "src/gallium/auxiliary/util/u_dump_state.c",
    "src/gallium/auxiliary/util/u_threaded_context.c",
    "src/gallium/auxiliary/util/u_sample_positions.c",
    "src/gallium/auxiliary/renderonly/renderonly.c",
]

FREEDRENO_GALLIUM_C_SOURCES = [
    "src/gallium/drivers/freedreno/freedreno_autotune.c",
    "src/gallium/drivers/freedreno/freedreno_batch.c",
    "src/gallium/drivers/freedreno/freedreno_batch_cache.c",
    "src/gallium/drivers/freedreno/freedreno_blitter.c",
    "src/gallium/drivers/freedreno/freedreno_context.c",
    "src/gallium/drivers/freedreno/freedreno_draw.c",
    "src/gallium/drivers/freedreno/freedreno_fence.c",
    "src/gallium/drivers/freedreno/freedreno_gmem.c",
    "src/gallium/drivers/freedreno/freedreno_program.c",
    "src/gallium/drivers/freedreno/freedreno_query.c",
    "src/gallium/drivers/freedreno/freedreno_query_acc.c",
    "src/gallium/drivers/freedreno/freedreno_query_hw.c",
    "src/gallium/drivers/freedreno/freedreno_query_sw.c",
    "src/gallium/drivers/freedreno/freedreno_resource.c",
    "src/gallium/drivers/freedreno/freedreno_screen.c",
    "src/gallium/drivers/freedreno/freedreno_state.c",
    "src/gallium/drivers/freedreno/freedreno_texture.c",
    "src/gallium/drivers/freedreno/freedreno_util.c",
    "src/gallium/drivers/freedreno/ir3/ir3_cache.c",
    "src/gallium/drivers/freedreno/ir3/ir3_descriptor.c",
    "src/gallium/drivers/freedreno/ir3/ir3_gallium.c",
]

IR3_SOURCES = [
    "src/freedreno/ir3/disasm-a3xx.c",
    "src/freedreno/ir3/ir3.c",
    "src/freedreno/ir3/ir3_a4xx.c",
    "src/freedreno/ir3/ir3_a6xx.c",
    "src/freedreno/ir3/ir3_alias.c",
    "src/freedreno/ir3/ir3_array_to_ssa.c",
    "src/freedreno/ir3/ir3_assembler.c",
    "src/freedreno/ir3/ir3_compiler_nir.c",
    "src/freedreno/ir3/ir3_compiler.c",
    "src/freedreno/ir3/ir3_context.c",
    "src/freedreno/ir3/ir3_cf.c",
    "src/freedreno/ir3/ir3_cp.c",
    "src/freedreno/ir3/ir3_cse.c",
    "src/freedreno/ir3/ir3_dce.c",
    "src/freedreno/ir3/ir3_delay.c",
    "src/freedreno/ir3/ir3_dominance.c",
    "src/freedreno/ir3/ir3_disk_cache.c",
    "src/freedreno/ir3/ir3_image.c",
    "src/freedreno/ir3/ir3_legalize.c",
    "src/freedreno/ir3/ir3_legalize_relative.c",
    "src/freedreno/ir3/ir3_liveness.c",
    "src/freedreno/ir3/ir3_lower_parallelcopy.c",
    "src/freedreno/ir3/ir3_lower_shared_phi.c",
    "src/freedreno/ir3/ir3_lower_spill.c",
    "src/freedreno/ir3/ir3_lower_subgroups.c",
    "src/freedreno/ir3/ir3_merge_regs.c",
    "src/freedreno/ir3/ir3_nir.c",
    "src/freedreno/ir3/ir3_nir_analyze_ubo_ranges.c",
    "src/freedreno/ir3/ir3_nir_lower_64b.c",
    "src/freedreno/ir3/ir3_nir_lower_driver_params_to_ubo.c",
    "src/freedreno/ir3/ir3_nir_lower_load_barycentric_at_offset.c",
    "src/freedreno/ir3/ir3_nir_lower_load_sample_pos.c",
    "src/freedreno/ir3/ir3_nir_lower_push_consts_to_preamble.c",
    "src/freedreno/ir3/ir3_nir_lower_shading_rate.c",
    "src/freedreno/ir3/ir3_nir_lower_io_offsets.c",
    "src/freedreno/ir3/ir3_nir_lower_tess.c",
    "src/freedreno/ir3/ir3_nir_lower_tex_prefetch.c",
    "src/freedreno/ir3/ir3_nir_move_varying_inputs.c",
    "src/freedreno/ir3/ir3_nir_lower_layer_id.c",
    "src/freedreno/ir3/ir3_nir_opt_preamble.c",
    "src/freedreno/ir3/ir3_opt_predicates.c",
    "src/freedreno/ir3/ir3_postsched.c",
    "src/freedreno/ir3/ir3_preamble.c",
    "src/freedreno/ir3/ir3_print.c",
    "src/freedreno/ir3/ir3_ra.c",
    "src/freedreno/ir3/ir3_ra_predicates.c",
    "src/freedreno/ir3/ir3_ra_validate.c",
    "src/freedreno/ir3/ir3_reconvergence.c",
    "src/freedreno/ir3/ir3_remove_unreachable.c",
    "src/freedreno/ir3/ir3_rpt.c",
    "src/freedreno/ir3/ir3_sched.c",
    "src/freedreno/ir3/ir3_shader.c",
    "src/freedreno/ir3/ir3_shader_bisect.c",
    "src/freedreno/ir3/ir3_shared_folding.c",
    "src/freedreno/ir3/ir3_shared_ra.c",
    "src/freedreno/ir3/ir3_spill.c",
    "src/freedreno/ir3/ir3_validate.c",
]

GENERATED_SOURCES = [
    "builtin_types.c",
    "nir_opcodes.c",
    "nir_intrinsics.c",
    "nir_constant_expressions.c",
    "nir_opt_algebraic.c",
    "u_tracepoints.c",
    "freedreno_tracepoints.c",
    "draw_nir_lower_opcodes.c",
    "u_indices_gen.c",
    "u_unfilled_gen.c",
    "util/format/u_format_table.c",
    "ir3/ir3_nir_trig.c",
    "ir3/ir3_nir_imul.c",
    "ir3/ir3_nir_branch_and_or_not.c",
    "ir3/ir3_nir_triop_bitwise.c",
    "ir3/ir3_parser.c",
    "ir3/ir3_lexer.c",
    "freedreno/isa/ir3-isa.c",
]


def _run_capture(cmd: list[str], cwd: Path) -> str:
    proc = subprocess.run(cmd, cwd=cwd, capture_output=True, text=True)
    if proc.returncode != 0:
        raise RuntimeError(
            f"command failed ({proc.returncode}): {' '.join(cmd)}\n{proc.stderr[-2000:]}"
        )
    return proc.stdout


def _run_checked(cmd: list[str], cwd: Path) -> None:
    proc = subprocess.run(cmd, cwd=cwd, capture_output=True, text=True)
    if proc.returncode != 0:
        raise RuntimeError(
            f"command failed ({proc.returncode}): {' '.join(cmd)}\n{proc.stderr[-2000:]}"
        )


def _run_to_file(cmd: list[str], cwd: Path, out: Path) -> None:
    out.parent.mkdir(parents=True, exist_ok=True)
    proc = subprocess.run(cmd, cwd=cwd, capture_output=True, text=True)
    if proc.returncode != 0:
        raise RuntimeError(
            f"command failed ({proc.returncode}): {' '.join(cmd)}\n{proc.stderr[-2000:]}"
        )
    _write_if_changed(out, proc.stdout)


def _ensure_source(component_id: str) -> Path:
    component = spec.load_component(ROOT, component_id)
    component_dir = spec.component_dir(ROOT, component_id)
    return thirdparty.ensure_component_source(ROOT, component, component_dir)


def _write_if_changed(path: Path, content: str) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    if path.is_file() and path.read_text(encoding="utf-8") == content:
        return
    path.write_text(content, encoding="utf-8")


def _generate_headers(mesa_src: Path) -> None:
    INC_DIR.mkdir(parents=True, exist_ok=True)
    reg_dir = mesa_src / "src" / "freedreno" / "registers"
    common_dir = mesa_src / "src" / "freedreno" / "common"

    a6xx_py = _run_capture(
        [
            sys.executable,
            "gen_header.py",
            "--rnn",
            ".",
            "--xml",
            "adreno/a6xx.xml",
            "py-defines",
        ],
        reg_dir,
    )
    _write_if_changed(INC_DIR / "a6xx.py", a6xx_py)

    devices = _run_capture(
        [
            sys.executable,
            "freedreno_devices.py",
            "-p",
            str(INC_DIR),
        ],
        common_dir,
    )
    _write_if_changed(INC_DIR / "freedreno_devices.h", devices)

    xml_names = [
        "a2xx.xml",
        "a3xx.xml",
        "a4xx.xml",
        "a5xx.xml",
        "a6xx.xml",
        "a6xx_enums.xml",
        "a6xx_descriptors.xml",
        "a7xx_enums.xml",
        "a8xx_enums.xml",
        "a8xx_descriptors.xml",
        "a6xx_gmu.xml",
        "ocmem.xml",
        "adreno_control_regs.xml",
        "adreno_pipe_regs.xml",
        "adreno_common.xml",
        "adreno_pm4.xml",
        "a6xx_perfcntrs.xml",
        "a7xx_perfcntrs.xml",
        "a8xx_perfcntrs.xml",
    ]
    for xml_name in xml_names:
        header = _run_capture(
            [
                sys.executable,
                "gen_header.py",
                "--no-validate",
                "--rnn",
                ".",
                "--xml",
                f"adreno/{xml_name}",
                "c-defines",
            ],
            reg_dir,
        )
        _write_if_changed(INC_DIR / f"{xml_name}.h", header)
    for xml_name, out_name in [
        ("a6xx.xml", "a6xx-pack.xml.h"),
        ("adreno_pm4.xml", "adreno-pm4-pack.xml.h"),
    ]:
        header = _run_capture(
            [
                sys.executable,
                "gen_header.py",
                "--no-validate",
                "--rnn",
                ".",
                "--xml",
                f"adreno/{xml_name}",
                "c-pack-structs",
            ],
            reg_dir,
        )
        _write_if_changed(INC_DIR / out_name, header)
    for xml_name, json_name in [
        ("a2xx.xml", "a2xx_perfcntrs.json"),
        ("a5xx.xml", "a5xx_perfcntrs.json"),
        ("a6xx.xml", "a6xx_perfcntrs.json"),
        ("a6xx.xml", "a7xx_perfcntrs.json"),
        ("a6xx.xml", "a8xx_perfcntrs.json"),
    ]:
        header = _run_capture(
            [
                sys.executable,
                "gen_header.py",
                "--no-validate",
                "--rnn",
                ".",
                "--xml",
                f"adreno/{xml_name}",
                "perfcntrs",
                "--json",
                f"adreno/{json_name}",
            ],
            reg_dir,
        )
        _write_if_changed(INC_DIR / f"{json_name}.h", header)

    _write_if_changed(INC_DIR / "git_sha1.h", '#define MESA_GIT_SHA1 ""\n')

    # NIR generators.
    nir_dir = mesa_src / "src" / "compiler" / "nir"
    nir_out = [
        ("nir_builder_opcodes_h.py", [], "nir_builder_opcodes.h"),
        ("nir_opcodes_h.py", [], "nir_opcodes.h"),
        ("nir_opcodes_c.py", [], "nir_opcodes.c"),
        ("nir_constant_expressions.py", [], "nir_constant_expressions.c"),
    ]
    for script, extra, out_name in nir_out:
        text = _run_capture([sys.executable, script, *extra], nir_dir)
        _write_if_changed(INC_DIR / out_name, text)
    for script, out_name in [
        ("nir_intrinsics_h.py", "nir_intrinsics.h"),
        ("nir_intrinsics_indices_h.py", "nir_intrinsics_indices.h"),
        ("nir_intrinsics_c.py", "nir_intrinsics.c"),
    ]:
        out = INC_DIR / out_name
        _run_capture([sys.executable, script, "--out", str(out)], nir_dir)
    _run_capture(
        [
            sys.executable,
            "nir_opt_algebraic.py",
            "--out",
            str(INC_DIR / "nir_opt_algebraic.c"),
        ],
        nir_dir,
    )

    comp_dir = mesa_src / "src" / "compiler"
    _run_capture(
        [
            sys.executable,
            "builtin_types_h.py",
            str(INC_DIR / "builtin_types.h"),
        ],
        comp_dir,
    )
    _run_capture(
        [
            sys.executable,
            "builtin_types_c.py",
            str(INC_DIR / "builtin_types.c"),
        ],
        comp_dir,
    )

    # util/format tables.
    fmt_dir = mesa_src / "src" / "util" / "format"
    fmt_inc = INC_DIR / "util" / "format"
    for extra, out_name in [
        (["--enums"], "u_format_gen.h"),
        (["--header"], "u_format_pack.h"),
        ([], "u_format_table.c"),
    ]:
        text = _run_capture(
            [sys.executable, "u_format_table.py", "u_format.yaml", *extra],
            fmt_dir,
        )
        _write_if_changed(fmt_inc / out_name, text)

    # aux generators.
    aux_dir = mesa_src / "src" / "gallium" / "auxiliary"
    trace = _run_capture(
        [
            sys.executable,
            "draw/draw_nir_lower_opcodes.py",
            "-p",
            str(nir_dir),
        ],
        aux_dir,
    )
    _write_if_changed(INC_DIR / "draw_nir_lower_opcodes.c", trace)
    _run_checked(
        [sys.executable, "indices/u_indices_gen.py", str(INC_DIR / "u_indices_gen.c")],
        aux_dir,
    )
    _run_checked(
        [sys.executable, "indices/u_unfilled_gen.py", str(INC_DIR / "u_unfilled_gen.c")],
        aux_dir,
    )
    _run_checked(
        [
            sys.executable,
            "util/u_tracepoints.py",
            "-p",
            str(mesa_src / "src" / "util" / "perf"),
            "-C",
            str(INC_DIR / "u_tracepoints.c"),
        ],
        aux_dir,
    )
    _run_checked(
        [
            sys.executable,
            "util/u_tracepoints.py",
            "-p",
            str(mesa_src / "src" / "util" / "perf"),
            "-H",
            str(INC_DIR / "u_tracepoints.h"),
        ],
        aux_dir,
    )

    # Freedreno driver tracepoints.
    fd_driver_dir = mesa_src / "src" / "gallium" / "drivers" / "freedreno"
    _run_checked(
        [
            sys.executable,
            "freedreno_tracepoints.py",
            "-p",
            str(mesa_src / "src" / "util" / "perf"),
            "-C",
            str(INC_DIR / "freedreno_tracepoints.c"),
            "-H",
            str(INC_DIR / "freedreno_tracepoints.h"),
        ],
        fd_driver_dir,
    )

    # IR3 generator programs.
    ir3_src = mesa_src / "src" / "freedreno" / "ir3"
    ir3_inc = INC_DIR / "ir3"
    ir3_inc.mkdir(parents=True, exist_ok=True)
    for script in [
        "ir3_nir_trig.py",
        "ir3_nir_imul.py",
        "ir3_nir_branch_and_or_not.py",
        "ir3_nir_triop_bitwise.py",
    ]:
        out = ir3_inc / (script[:-3] + ".c")
        _run_to_file(
            [sys.executable, script, "-p", "../../compiler/nir"],
            ir3_src,
            out,
        )
    bison = shutil.which("bison")
    flex = shutil.which("flex")
    if not bison or not flex:
        raise RuntimeError("bison and flex are required to build Mesa ir3")
    _run_checked(
        [
            bison,
            str(ir3_src / "ir3_parser.y"),
            "--name-prefix=ir3_yy",
            f"--defines={ir3_inc / 'ir3_parser.h'}",
            f"--output={ir3_inc / 'ir3_parser.c'}",
        ],
        ir3_src,
    )
    _run_checked(
        [
            flex,
            "-o",
            str(ir3_inc / "ir3_lexer.c"),
            str(ir3_src / "ir3_lexer.l"),
        ],
        ir3_src,
    )

    # ISA encode/decode generated headers for ir3.
    isa_py_dir = mesa_src / "src" / "compiler" / "isaspec"
    isa_src = mesa_src / "src" / "freedreno" / "isa"
    isa_inc = INC_DIR / "freedreno" / "isa"
    isa_inc.mkdir(parents=True, exist_ok=True)
    _run_checked(
        [
            sys.executable,
            str(isa_py_dir / "encode.py"),
            "--xml",
            "ir3.xml",
            "--out-h",
            str(isa_inc / "encode.h"),
        ],
        isa_src,
    )
    _run_checked(
        [
            sys.executable,
            str(isa_py_dir / "decode.py"),
            "--xml",
            "ir3.xml",
            "--out-c",
            str(isa_inc / "ir3-isa.c"),
            "--out-h",
            str(isa_inc / "ir3-isa.h"),
        ],
        isa_src,
    )

    # Mesa GLES2/EGL/GBM frontend generated files.
    mesa_dir = mesa_src / "src" / "mesa"
    mesa_main = mesa_dir / "main"
    gen_main = INC_DIR / "mesa" / "main"
    gen_glapi = INC_DIR / "mesa" / "glapi" / "glapi" / "gen"
    gen_program = INC_DIR / "mesa" / "program"
    gen_glsl = INC_DIR / "compiler" / "glsl"
    gen_glsl_glcpp = gen_glsl / "glcpp"
    gen_spirv = INC_DIR / "compiler" / "spirv"
    for directory in (gen_main, gen_glapi, gen_program, gen_glsl,
                      gen_glsl_glcpp, gen_spirv):
        directory.mkdir(parents=True, exist_ok=True)

    _write_if_changed(
        gen_main / "get_hash.h",
        _run_capture(
            [sys.executable, "get_hash_generator.py", "-f",
             "../glapi/glapi/gen/gl_and_es_API.xml"],
            mesa_main,
        ),
    )
    _write_if_changed(
        gen_main / "format_info.h",
        _run_capture([sys.executable, "format_info.py", "formats.csv"],
                     mesa_main),
    )
    _run_checked(
        [sys.executable, "format_fallback.py", "formats.csv",
         str(gen_main / "format_fallback.c")],
        mesa_main,
    )

    ggen_src = mesa_dir / "glapi" / "glapi" / "gen"
    glapi_outputs = [
        ("gl_enums.py", ["-f", "../registry/gl.xml"], "enums.c"),
        ("api_exec_init.py", ["-f", "gl_and_es_API.xml"],
         "api_exec_init.c"),
        ("api_exec_decl_h.py", ["-f", "gl_and_es_API.xml"],
         "api_exec_decl.h"),
        ("api_save_init_h.py", ["-f", "gl_and_es_API.xml"],
         "api_save_init.h"),
        ("api_save_h.py", ["-f", "gl_and_es_API.xml"], "api_save.h"),
        ("api_beginend_init_h.py", ["-f", "gl_and_es_API.xml"],
         "api_beginend_init.h"),
        ("api_hw_select_init_h.py", ["-f", "gl_API.xml"],
         "api_hw_select_init.h"),
        ("gl_table.py", ["-f", "gl_and_es_API.xml", "-m", "dispatch"],
         "dispatch.h"),
        ("marshal_generated_h.py", ["gl_and_es_API.xml", "8"],
         "marshal_generated.h"),
        ("unmarshal_table_c.py", ["gl_and_es_API.xml", "8"],
         "unmarshal_table.c"),
        ("api_trace_c.py", ["-f", "gl_and_es_API.xml"], "api_trace.c"),
    ]
    for script, extra, out_name in glapi_outputs:
        _write_if_changed(
            gen_glapi / out_name,
            _run_capture([sys.executable, script, *extra], ggen_src),
        )
    for index in range(8):
        _write_if_changed(
            gen_glapi / f"marshal_generated{index}.c",
            _run_capture(
                [sys.executable, "marshal_generated_c.py",
                 "gl_and_es_API.xml", str(index), "8", "8"],
                ggen_src,
            ),
        )
    _write_if_changed(
        gen_glapi / "shared_glapi_mapi_tmp.h",
        _run_capture(
            [sys.executable, "../../mapi_abi.py", "--printer",
             "shared-glapi", "--gl_symbols",
             "../../../../glx/libgl-symbols.txt", "gl_and_es_API.xml"],
            ggen_src,
        ),
    )
    _write_if_changed(
        gen_glapi / "es2_glapi_mapi_tmp.h",
        _run_capture(
            [sys.executable, "../../new/gen_gldispatch_mapi.py", "glesv2",
             "../registry/gl.xml"],
            ggen_src,
        ),
    )

    glsl_src = mesa_src / "src" / "compiler" / "glsl"
    _run_checked(
        [
            bison,
            "-Wno-deprecated",
            "-o",
            str(gen_glsl / "glsl_parser.cpp"),
            "-p",
            "_mesa_glsl_",
            f"--defines={gen_glsl / 'glsl_parser.h'}",
            "glsl_parser.yy",
        ],
        glsl_src,
    )
    _run_checked(
        [
            flex,
            "-DYY_USE_CONST=",
            "-o",
            str(gen_glsl / "glsl_lexer.cpp"),
            "glsl_lexer.ll",
        ],
        glsl_src,
    )
    for mode, out_name in [
        ("enum", "ir_expression_operation.h"),
        ("strings", "ir_expression_operation_strings.h"),
        ("constant", "ir_expression_operation_constant.h"),
    ]:
        _write_if_changed(
            gen_glsl / out_name,
            _run_capture([sys.executable, "ir_expression_operation.py", mode],
                         glsl_src),
        )
    for src_name, symbol, out_name in [
        ("float64.glsl", "float64_source", "float64_glsl.h"),
        ("CrossPlatformSettings_piece_all.glsl",
         "cross_platform_settings_piece_all_header",
         "cross_platform_settings_piece_all.h"),
        ("bc1.glsl", "bc1_source", "bc1_glsl.h"),
        ("bc4.glsl", "bc4_source", "bc4_glsl.h"),
        ("etc2_rgba_stitch.glsl", "etc2_rgba_stitch_source",
         "etc2_rgba_stitch_glsl.h"),
        ("astc_decoder.glsl", "astc_source", "astc_glsl.h"),
    ]:
        _run_checked(
            [
                sys.executable,
                str(mesa_src / "src" / "util" / "xxd.py"),
                src_name,
                str(gen_glsl / out_name),
                "-n",
                symbol,
            ],
            glsl_src,
        )
    glcpp_src = glsl_src / "glcpp"
    _run_checked(
        [
            bison,
            "-Wno-deprecated",
            "-o",
            str(gen_glsl_glcpp / "glcpp-parse.c"),
            "-p",
            "glcpp_parser_",
            f"--defines={gen_glsl_glcpp / 'glcpp-parse.h'}",
            "glcpp-parse.y",
        ],
        glcpp_src,
    )
    _run_checked(
        [
            flex,
            "-DYY_USE_CONST=",
            "-o",
            str(gen_glsl_glcpp / "glcpp-lex.c"),
            "glcpp-lex.l",
        ],
        glcpp_src,
    )
    program_src = mesa_src / "src" / "mesa" / "program"
    _run_checked(
        [
            flex,
            "-DYY_USE_CONST=",
            "-o",
            str(gen_program / "lex.yy.c"),
            "program_lexer.l",
        ],
        program_src,
    )
    _run_checked(
        [
            bison,
            "-Wno-deprecated",
            "-o",
            str(gen_program / "program_parse.tab.c"),
            f"--defines={gen_program / 'program_parse.tab.h'}",
            "program_parse.y",
        ],
        program_src,
    )

    spirv_src = mesa_src / "src" / "compiler" / "spirv"
    _run_checked(
        [
            sys.executable,
            "spirv_info_gen.py",
            "--json",
            "spirv.core.grammar.json",
            "--out-h",
            str(gen_spirv / "spirv_info.h"),
            "--out-c",
            str(gen_spirv / "spirv_info.c"),
        ],
        spirv_src,
    )
    _run_checked(
        [
            sys.executable,
            "vtn_gather_types_c.py",
            "spirv.core.grammar.json",
            str(gen_spirv / "vtn_gather_types.c"),
        ],
        spirv_src,
    )
    _run_checked(
        [
            sys.executable,
            "vtn_generator_ids_h.py",
            "spir-v.xml",
            str(gen_spirv / "vtn_generator_ids.h"),
        ],
        spirv_src,
    )


_GENERATED_OUTPUTS = [
    "a6xx.py",
    "freedreno_devices.h",
    "a2xx.xml.h",
    "a3xx.xml.h",
    "a4xx.xml.h",
    "a5xx.xml.h",
    "a6xx.xml.h",
    "a6xx_enums.xml.h",
    "a6xx_descriptors.xml.h",
    "a7xx_enums.xml.h",
    "a8xx_enums.xml.h",
    "a8xx_descriptors.xml.h",
    "a6xx_gmu.xml.h",
    "ocmem.xml.h",
    "adreno_control_regs.xml.h",
    "adreno_pipe_regs.xml.h",
    "adreno_common.xml.h",
    "adreno_pm4.xml.h",
    "a6xx_perfcntrs.xml.h",
    "a7xx_perfcntrs.xml.h",
    "a8xx_perfcntrs.xml.h",
    "a6xx-pack.xml.h",
    "adreno-pm4-pack.xml.h",
    "a2xx_perfcntrs.json.h",
    "a5xx_perfcntrs.json.h",
    "a6xx_perfcntrs.json.h",
    "a7xx_perfcntrs.json.h",
    "a8xx_perfcntrs.json.h",
    "git_sha1.h",
    "nir_builder_opcodes.h",
    "nir_opcodes.h",
    "nir_opcodes.c",
    "nir_constant_expressions.c",
    "nir_intrinsics.h",
    "nir_intrinsics_indices.h",
    "nir_intrinsics.c",
    "nir_opt_algebraic.c",
    "builtin_types.h",
    "builtin_types.c",
    "util/format/u_format_gen.h",
    "util/format/u_format_pack.h",
    "util/format/u_format_table.c",
    "draw_nir_lower_opcodes.c",
    "u_indices_gen.c",
    "u_unfilled_gen.c",
    "u_tracepoints.c",
    "u_tracepoints.h",
    "freedreno_tracepoints.c",
    "freedreno_tracepoints.h",
    "ir3/ir3_nir_trig.c",
    "ir3/ir3_nir_imul.c",
    "ir3/ir3_nir_branch_and_or_not.c",
    "ir3/ir3_nir_triop_bitwise.c",
    "ir3/ir3_parser.h",
    "ir3/ir3_parser.c",
    "ir3/ir3_lexer.c",
    "freedreno/isa/encode.h",
    "freedreno/isa/ir3-isa.c",
    "freedreno/isa/ir3-isa.h",
    "mesa/main/get_hash.h",
    "mesa/main/format_info.h",
    "mesa/main/format_fallback.c",
    "mesa/glapi/glapi/gen/enums.c",
    "mesa/glapi/glapi/gen/api_exec_init.c",
    "mesa/glapi/glapi/gen/api_exec_decl.h",
    "mesa/glapi/glapi/gen/api_save_init.h",
    "mesa/glapi/glapi/gen/api_save.h",
    "mesa/glapi/glapi/gen/api_beginend_init.h",
    "mesa/glapi/glapi/gen/api_hw_select_init.h",
    "mesa/glapi/glapi/gen/dispatch.h",
    "mesa/glapi/glapi/gen/marshal_generated.h",
    "mesa/glapi/glapi/gen/unmarshal_table.c",
    "mesa/glapi/glapi/gen/api_trace.c",
    "mesa/glapi/glapi/gen/marshal_generated0.c",
    "mesa/glapi/glapi/gen/marshal_generated1.c",
    "mesa/glapi/glapi/gen/marshal_generated2.c",
    "mesa/glapi/glapi/gen/marshal_generated3.c",
    "mesa/glapi/glapi/gen/marshal_generated4.c",
    "mesa/glapi/glapi/gen/marshal_generated5.c",
    "mesa/glapi/glapi/gen/marshal_generated6.c",
    "mesa/glapi/glapi/gen/marshal_generated7.c",
    "mesa/glapi/glapi/gen/shared_glapi_mapi_tmp.h",
    "mesa/glapi/glapi/gen/es2_glapi_mapi_tmp.h",
    "compiler/glsl/glsl_parser.cpp",
    "compiler/glsl/glsl_parser.h",
    "compiler/glsl/glsl_lexer.cpp",
    "compiler/glsl/ir_expression_operation.h",
    "compiler/glsl/ir_expression_operation_strings.h",
    "compiler/glsl/ir_expression_operation_constant.h",
    "compiler/glsl/float64_glsl.h",
    "compiler/glsl/cross_platform_settings_piece_all.h",
    "compiler/glsl/bc1_glsl.h",
    "compiler/glsl/bc4_glsl.h",
    "compiler/glsl/etc2_rgba_stitch_glsl.h",
    "compiler/glsl/astc_glsl.h",
    "compiler/glsl/glcpp/glcpp-parse.c",
    "compiler/glsl/glcpp/glcpp-parse.h",
    "compiler/glsl/glcpp/glcpp-lex.c",
    "mesa/program/lex.yy.c",
    "mesa/program/program_parse.tab.c",
    "mesa/program/program_parse.tab.h",
    "compiler/spirv/spirv_info.h",
    "compiler/spirv/spirv_info.c",
    "compiler/spirv/vtn_gather_types.c",
    "compiler/spirv/vtn_generator_ids.h",
]

_GENERATION_INPUT_DIRS = [
    "src/freedreno/registers",
    "src/freedreno/common",
    "src/freedreno/ir3",
    "src/freedreno/isa",
    "src/compiler",
    "src/compiler/nir",
    "src/compiler/isaspec",
    "src/compiler/glsl",
    "src/compiler/spirv",
    "src/mesa/main",
    "src/mesa/program",
    "src/mesa/glapi",
    "src/util/format",
    "src/gallium/auxiliary",
    "src/gallium/drivers/freedreno",
    "src/gbm",
    "src/egl",
]
_GENERATION_SUFFIXES = (".py", ".xml", ".y", ".l", ".yaml", ".json")


def _generation_inputs_stamp(mesa_src: Path) -> str:
    digest = hashlib.sha256()
    seen = set()
    for rel in _GENERATION_INPUT_DIRS:
        root_dir = mesa_src / rel
        if not root_dir.is_dir():
            continue
        for path in sorted(root_dir.rglob("*")):
            if not path.is_file():
                continue
            if path.suffix not in _GENERATION_SUFFIXES:
                continue
            resolved = path.resolve()
            if resolved in seen:
                continue
            seen.add(resolved)
            stat = path.stat()
            digest.update(
                f"{path.relative_to(mesa_src)}:{stat.st_mtime_ns}:{stat.st_size}\n".encode()
            )
    return digest.hexdigest()


def _ensure_generated(mesa_src: Path) -> None:
    inputs = _generation_inputs_stamp(mesa_src)
    previous = (
        GEN_STAMP_FILE.read_text(encoding="utf-8").strip()
        if GEN_STAMP_FILE.is_file()
        else ""
    )
    outputs_ok = all((INC_DIR / rel).is_file() for rel in _GENERATED_OUTPUTS)
    if outputs_ok and inputs == previous:
        return
    _generate_headers(mesa_src)
    GEN_STAMP_FILE.parent.mkdir(parents=True, exist_ok=True)
    GEN_STAMP_FILE.write_text(inputs + "\n", encoding="utf-8")


def _compute_stamp() -> str:
    digest = hashlib.sha256()
    roots = [
        MESA_COMPONENT / "port" / "include",
        INC_DIR,
    ]
    files = [
        MESA_COMPONENT / "ya.py",
        ROOT / "components" / "thirdparty" / "thirdparty_toolchain.py",
    ]
    for root_dir in roots:
        if root_dir.is_dir():
            files.extend(
                p
                for p in root_dir.rglob("*")
                if p.is_file()
                and "__pycache__" not in p.parts
                and p.suffix != ".pyc"
            )
    for path in sorted(files):
        digest.update(str(path.relative_to(ROOT)).encode())
        digest.update(b"\0")
        digest.update(path.read_bytes())
        digest.update(b"\0")
    return digest.hexdigest()


def _clean_if_stamp_changed() -> None:
    stamp = _compute_stamp()
    previous = (
        STAMP_FILE.read_text(encoding="utf-8").strip()
        if STAMP_FILE.is_file()
        else ""
    )
    if stamp == previous:
        return
    if OBJ_DIR.exists():
        shutil.rmtree(OBJ_DIR)
    if ARCHIVE.exists():
        ARCHIVE.unlink()
    STAMP_FILE.parent.mkdir(parents=True, exist_ok=True)
    STAMP_FILE.write_text(stamp + "\n", encoding="utf-8")


def prepare() -> None:
    global MESA_SRC, MUSL_SRC, ZLIB_SRC
    MESA_SRC = _ensure_source("mesa")
    MUSL_SRC = _ensure_source("musl")
    ZLIB_SRC = _ensure_source("zlib")
    for directory in (INC_DIR, YMAKE_OUT, OBJ_DIR, ARCHIVE.parent):
        directory.mkdir(parents=True, exist_ok=True)
    _ensure_generated(MESA_SRC)
    _clean_if_stamp_changed()


def source_lists():
    mesal = MESA_SRC
    musl = MUSL_SRC
    zlib = ZLIB_SRC
    include_dirs = [
        INC_DIR,
        INC_DIR / "util" / "format",
        INC_DIR / "mesa",
        INC_DIR / "mesa" / "main",
        INC_DIR / "mesa" / "glapi" / "glapi" / "gen",
        INC_DIR / "mesa" / "program",
        INC_DIR / "compiler" / "glsl",
        INC_DIR / "compiler" / "glsl" / "glcpp",
        INC_DIR / "compiler" / "spirv",
        MESA_COMPONENT / "port" / "include",
        mesal / "src",
        mesal / "include",
        mesal / "include" / "drm-uapi",
        mesal / "src" / "mesa",
        mesal / "src" / "mesa" / "main",
        mesal / "src" / "mesa" / "state_tracker",
        mesal / "src" / "mesa" / "program",
        mesal / "src" / "mesa" / "vbo",
        mesal / "src" / "mesa" / "math",
        mesal / "src" / "mesa" / "glapi",
        mesal / "src" / "mesa" / "glapi" / "glapi",
        mesal / "src" / "mesa" / "glapi" / "glapi" / "gen",
        mesal / "src" / "mesa" / "glapi" / "shared-glapi",
        mesal / "src" / "mesa" / "glapi" / "es2api",
        mesal / "src" / "gallium" / "include",
        mesal / "src" / "gallium" / "auxiliary",
        mesal / "src" / "gallium" / "auxiliary" / "pipe-loader",
        mesal / "src" / "gallium" / "drivers",
        mesal / "src" / "gallium" / "winsys",
        mesal / "src" / "gallium" / "drivers" / "freedreno",
        mesal / "src" / "gallium" / "drivers" / "freedreno" / "ir3",
        mesal / "src" / "gallium" / "frontends" / "dri",
        mesal / "src" / "loader",
        mesal / "src" / "gbm" / "main",
        mesal / "src" / "gbm" / "backends" / "dri",
        mesal / "src" / "egl",
        mesal / "src" / "egl" / "main",
        mesal / "src" / "compiler",
        mesal / "src" / "compiler" / "nir",
        mesal / "src" / "compiler" / "isaspec",
        mesal / "src" / "compiler" / "glsl",
        mesal / "src" / "compiler" / "glsl" / "glcpp",
        mesal / "src" / "compiler" / "spirv",
        mesal / "src" / "freedreno",
        mesal / "src" / "freedreno" / "drm",
        mesal / "src" / "freedreno" / "common",
        mesal / "src" / "freedreno" / "registers",
        mesal / "src" / "freedreno" / "ir3",
        mesal / "src" / "freedreno" / "fdl",
        mesal / "src" / "freedreno" / "isa",
        INC_DIR / "ir3",
        INC_DIR / "freedreno" / "isa",
        mesal / "src" / "util",
        mesal / "src" / "util" / "format",
        ROOT / "components" / "thirdparty" / "musl" / "port" / "arch",
        ROOT / "components" / "thirdparty" / "musl" / "port" / "override",
        ROOT / "components" / "thirdparty" / "musl" / "port" / "include" / "aarch64",
        musl / "include",
        musl / "arch" / "aarch64",
        musl / "arch" / "generic",
        zlib,
        ROOT / "components" / "runtime" / "liboa-drm" / "include",
    ]
    nir_files = [
        path
        for path in sorted(
            glob.glob(str(mesal / "src" / "compiler" / "nir" / "*.c"))
        )
        if os.path.basename(path) not in ("nir_stub.c", "nir_opt_algebraic.c")
    ]
    a6xx_files = sorted(
        glob.glob(
            str(mesal / "src" / "gallium" / "drivers" / "freedreno" / "a6xx" / "*.cc")
        )
    )
    fdl_cc_files = sorted(glob.glob(str(mesal / "src" / "freedreno" / "fdl" / "*.cc")))
    port_files = [
        str(MESA_COMPONENT / "port" / name)
        for name in (
            "mesa_winsys.c",
            "mesa_offscreen.c",
            "mesa_teapot.c",
            "posix_shims.c",
            "mesa_stubs.c",
        )
    ]
    sources = [
        str(mesal / rel)
        for rel in (
            UTIL_SOURCES
            + FREEDRENO_SOURCES
            + GALLIUM_AUX_SOURCES
            + FREEDRENO_GALLIUM_C_SOURCES
            + IR3_SOURCES
        )
    ]
    sources += [str(INC_DIR / rel) for rel in GENERATED_SOURCES]
    sources += nir_files + a6xx_files + fdl_cc_files + port_files

    # Full Mesa GLES2/EGL/GBM frontend (Mesa core + state tracker + GLSL +
    # GLAPI + DRI frontend + EGL DRI2 + GBM DRI backend).
    frontend_sources: list[str] = []

    def _add_frontend(pattern: str, exclude: tuple[str, ...] = ()) -> None:
        for path in sorted(glob.glob(str(mesal / pattern))):
            if os.path.basename(path) in exclude:
                continue
            frontend_sources.append(path)

    _add_frontend("src/gallium/auxiliary/draw/*.c")
    frontend_sources[:] = [
        path
        for path in frontend_sources
        if "llvm" not in os.path.basename(path)
    ]
    _add_frontend("src/mesa/main/*.c", ("sse_minmax.c",))
    _add_frontend("src/mesa/main/*.cpp")
    _add_frontend("src/mesa/state_tracker/*.c")
    _add_frontend("src/mesa/state_tracker/*.cpp")
    _add_frontend("src/mesa/program/*.c")
    _add_frontend("src/mesa/vbo/*.c")
    _add_frontend("src/mesa/math/*.c")
    _add_frontend("src/gallium/frontends/dri/*.c",
                  ("kopper.c", "loader_dri3_helper.c", "drisw.c"))
    _add_frontend("src/loader/*.c", ("loader_wayland_helper.c",))
    _add_frontend("src/compiler/spirv/vtn_*.c", ("vtn_bindgen2.c",))
    _add_frontend("src/compiler/glsl/*.cpp",
                  ("main.cpp", "standalone.cpp",
                   "standalone_scaffolding.cpp"))
    _add_frontend("src/compiler/glsl/*.c")
    _add_frontend("src/compiler/glsl/glcpp/*.c")
    _add_frontend("src/egl/main/*.c",
                  ("eglglvnd.c", "egldispatchstubs.c"))

    generated_frontend = [
        "mesa/main/format_fallback.c",
        "compiler/spirv/spirv_info.c",
        "compiler/spirv/vtn_gather_types.c",
        "mesa/glapi/glapi/gen/enums.c",
        "mesa/glapi/glapi/gen/api_exec_init.c",
        "mesa/glapi/glapi/gen/api_trace.c",
        "mesa/glapi/glapi/gen/unmarshal_table.c",
        "mesa/glapi/glapi/gen/marshal_generated0.c",
        "mesa/glapi/glapi/gen/marshal_generated1.c",
        "mesa/glapi/glapi/gen/marshal_generated2.c",
        "mesa/glapi/glapi/gen/marshal_generated3.c",
        "mesa/glapi/glapi/gen/marshal_generated4.c",
        "mesa/glapi/glapi/gen/marshal_generated5.c",
        "mesa/glapi/glapi/gen/marshal_generated6.c",
        "mesa/glapi/glapi/gen/marshal_generated7.c",
        "compiler/glsl/glsl_parser.cpp",
        "compiler/glsl/glsl_lexer.cpp",
        "compiler/glsl/glcpp/glcpp-lex.c",
        "compiler/glsl/glcpp/glcpp-parse.c",
        "mesa/program/lex.yy.c",
        "mesa/program/program_parse.tab.c",
    ]
    frontend_sources += [str(INC_DIR / rel) for rel in generated_frontend]
    frontend_sources += [
        str(mesal / rel)
        for rel in (
            "src/mesa/glapi/shared-glapi/core.c",
            "src/mesa/glapi/es2api/libgles2_public.c",
            "src/compiler/spirv/gl_spirv.c",
            "src/compiler/spirv/spirv_to_nir.c",
            "src/gallium/targets/dri/dri_target.c",
            "src/gallium/auxiliary/pipe-loader/pipe_loader.c",
            "src/gallium/auxiliary/pipe-loader/pipe_loader_drm.c",
            "src/egl/drivers/dri2/egl_dri2.c",
            "src/egl/drivers/dri2/platform_device.c",
            "src/egl/drivers/dri2/platform_surfaceless.c",
            "src/egl/drivers/dri2/platform_drm.c",
            "src/gbm/main/backend.c",
            "src/gbm/main/gbm.c",
            "src/gbm/backends/dri/gbm_dri.c",
        )
    ]
    sources += frontend_sources

    # Minimal libc++/libc++abi subset needed by Mesa's C++ GLSL/NIR frontend.
    libcxx_root = Path("/Users/evil/dev/c/YiYiYa/eggs/libcxx")
    libcxxabi_root = Path("/Users/evil/dev/c/YiYiYa/eggs/libcxxabi")
    skip_libcxx = {
        "chrono.cpp", "ios.cpp", "ios.instantiations.cpp", "iostream.cpp",
        "locale.cpp", "regex.cpp", "strstream.cpp",
    }
    skip_libcxxabi = {
        "cxa_guard.cpp", "cxa_personality.cpp", "cxa_thread_atexit.cpp",
        "private_typeinfo.cpp",
    }
    if libcxx_root.is_dir():
        sources += [
            str(path)
            for path in sorted((libcxx_root / "src").glob("*.cpp"))
            if path.name not in skip_libcxx
        ]
    if libcxxabi_root.is_dir():
        sources += [
            str(path)
            for path in sorted((libcxxabi_root / "src").glob("*.cpp"))
            if path.name not in skip_libcxxabi
        ]
    missing = [path for path in sources if not os.path.isfile(path)]
    if missing:
        raise RuntimeError("missing Mesa source: " + ", ".join(missing[:3]))
    missing_incs = [str(path) for path in include_dirs if not os.path.isdir(path)]
    if missing_incs:
        raise RuntimeError("missing Mesa include dir: " + ", ".join(missing_incs[:3]))
    return include_dirs, sources


def layout():
    builder_rel = os.path.relpath(ARCHIVE.parent, MESA_COMPONENT)
    obj_rel = os.path.relpath(OBJ_DIR, MESA_COMPONENT)
    cache_rel = os.path.relpath(YMAKE_CACHE, MESA_COMPONENT)
    depth = len(Path(os.path.relpath(ROOT, MESA_COMPONENT)).parts)
    obj_pad = os.path.join(*[f"_pad{i}" for i in range(depth)])
    return {
        "build-dir": builder_rel,
        "build-obj-dir": os.path.join(obj_rel, obj_pad),
        "cache-dir": cache_rel,
    }


prepare()
include_dirs, sources = source_lists()

thirdparty_toolchain.init(
    "osa-clang",
    cxx_includedirs=[LIBCXX_INC, LIBCXXABI_INC],
)

project(
    "osa-mesa",
    version="26.2.6",
    targets=[DEFAULT_TARGET],
    **layout(),
)
set_toolchains("osa-clang")

target(DEFAULT_TARGET)
set_kind("static")
add_cflags(*CFLAGS)
add_cxxflags(*CFLAGS, *CXXFLAGS)
add_includedirs(*[str(path) for path in include_dirs])
add_files(*sources)
ymake_function.target_end()
