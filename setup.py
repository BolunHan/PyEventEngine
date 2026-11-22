import os
import platform
import re
import shutil
import sys
from contextlib import suppress
from pathlib import Path

import cbase
from Cython.Build import cythonize
from cbase.cython_injection import ensure_wheel_site_hook as _ensure_wheel_site_hook
from cbase.cython_injection import inject_cython_includes as _inject_cython_includes
from setuptools import Extension, setup
from setuptools.command.build_ext import build_ext

try:
    from setuptools.command.bdist_wheel import bdist_wheel as _bdist_wheel
except ImportError:  # older setuptools without the vendored command
    from wheel.bdist_wheel import bdist_wheel as _bdist_wheel

try:
    from setuptools.command.editable_wheel import editable_wheel as _editable_wheel
except ImportError:  # setuptools < 64 has no PEP 660 editable command
    _editable_wheel = None

# ==============================
# Setup Configuration
# ==============================

PACKAGE_NAME = "event_engine"
DISPLAY_NAME = "PyEventEngine"

WITH_ANNOTATION = False
NO_MARCH_NATIVE = os.environ.get('GITHUB_ACTIONS') == 'true' or os.environ.get('GITLAB_CI') == 'true'
COMPILE_FLAGS = ["/Ox", "/std:c17", "/experimental:c11atomics"] if platform.system() == "Windows" else ['-O3'] + ([] if NO_MARCH_NATIVE else ['-march=native'])
REPO_ROOT = os.path.abspath(os.path.dirname(__file__))
N_CORES = os.cpu_count() or 1
# MSVC + cythonize process pool conflict on Windows (spawn re-imports setup.py) — build sequentially there.
N_THREADS = 0 if (platform.system() == "Windows" or NO_MARCH_NATIVE) else max(1, N_CORES - 2)
_EDITABLE_COMMANDS = frozenset({"editable_wheel", "develop"})
SITE_HOOK_MODULE = "_event_engine_cython_link"
__VERSION__ = match.group(1) if (match := re.search(r'^__version__\s*=\s*["\']([^"\']+)["\']', (Path(REPO_ROOT) / PACKAGE_NAME / '__init__.py').read_text(), re.MULTILINE)) else "unknown"

ext_modules = []
c_extensions = []
cython_extension = []


# ==============================
# Custom Build Extension Class
# ==============================

class BuildExtWithConfig(build_ext):
    __cy_modules__ = [
        "event_engine",
        "event_engine.base",
        "event_engine.capi",
    ]

    def initialize_options(self):
        super().initialize_options()
        self.parallel = N_THREADS

    def prune_stale_test_extensions(self) -> None:
        stale = Path(self.build_lib, "tests")
        if stale.exists():
            shutil.rmtree(stale)
            print(f"[build_py] Removed stale test extensions -> {stale}")

    def run(self):
        self.prune_stale_test_extensions()
        self.pre_compile()

        super().run()

        self.post_compile()
        print(f"[build_py] <{DISPLAY_NAME}> v{__VERSION__} setup complete. Built {len(self.extensions)} Cython extensions.")

    def build_extensions(self):
        macros = []
        for macro in ["DEBUG", "TICKER_SIZE", "BOOK_SIZE", "ID_SIZE", "MAX_WORKERS", "EE_LOOP_CPU"]:
            val = os.environ.get(macro)
            if val:
                print(f'[build_py] Compile-time variable {macro} overridden with value {val}')
                macros.append((macro, val))
        for ext in self.extensions:
            ext.define_macros = macros
        super().build_extensions()

    def pre_compile(self):
        self.collect_sources()

    def post_compile(self):
        # Monkey hack the "__init__.pxd" issue:
        self.inject_pxd()

        # Inject the generated includes/ mirror into build_lib so it gets packaged
        self.inject_sources()

        # Expose the package to Cython's include path in this environment
        self.inject_cython_includes()

    def inject_cython_includes(self) -> None:
        editable = bool(getattr(self, "inplace", False))
        if editable and not _EDITABLE_COMMANDS.intersection(sys.argv[1:]):
            print(f"[build_py] <{DISPLAY_NAME}> in-place build: Cython include injection skipped")
            return
        status = _inject_cython_includes(
            PACKAGE_NAME,
            source=Path(REPO_ROOT) / PACKAGE_NAME,
            editable=editable,
        )
        print(f"[build_py] <{DISPLAY_NAME}> Cython include injection: {status}")

    @classmethod
    def collect_sources(cls) -> None:
        project_root = Path(__file__).resolve().parent
        source_root = project_root / PACKAGE_NAME
        include_root = project_root / PACKAGE_NAME / "includes"
        mirror_root = include_root / PACKAGE_NAME

        if mirror_root.exists():
            shutil.rmtree(mirror_root)

        copied = 0
        source_patterns = ["*.h", "*.c", "*.cpp"]
        for pattern in source_patterns:
            for source_file in sorted(source_root.rglob(pattern)):
                # Skip files inside the generated include_root
                if include_root in source_file.parents:
                    continue
                dest = include_root.joinpath(*source_file.relative_to(project_root).parts)
                dest.parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(source_file, dest)
                copied += 1

        print(f"[build_py] <{DISPLAY_NAME}> mirrored {copied} C source file(s) -> {include_root.relative_to(project_root)}")

    def inject_sources(self) -> None:
        project_root = Path(__file__).resolve().parent
        include_root = project_root / PACKAGE_NAME / "includes"
        mirror_root = include_root / PACKAGE_NAME

        if not mirror_root.exists():
            return

        dest_root = Path(self.build_lib, PACKAGE_NAME, "includes", PACKAGE_NAME)
        if dest_root.exists():
            shutil.rmtree(dest_root)

        shutil.copytree(mirror_root, dest_root)
        print(f"[build_py] <{DISPLAY_NAME}> injected includes mirror -> {dest_root.relative_to(Path(self.build_lib))}")

    @classmethod
    def remove_pxd(cls) -> None:
        project_root = Path(__file__).resolve().parent

        for module in cls.__cy_modules__:
            src_dir = project_root.joinpath(*module.split("."))
            init_pxd = src_dir / "__init__.pxd"

            if init_pxd.exists():
                print(f"[build_py] [pre_compile] Removing {init_pxd}")
                with suppress(FileNotFoundError):
                    init_pxd.unlink()

        # Temporarily move the event_engine symlink/dir from Cython/Includes
        # to prevent cythonize from picking up stale pxd files from an
        # installed version.
        cls._pxd_backup = []
        try:
            import Cython.Includes as _cy_includes
            includes_dir = Path(next(iter(_cy_includes.__path__)))
            pkg_link = includes_dir / PACKAGE_NAME
            backup = pkg_link.with_name(f"{PACKAGE_NAME}.cy_bak")

            # Recover a backup left behind by an interrupted previous build,
            # otherwise the link stays missing forever.
            if not (pkg_link.exists() or pkg_link.is_symlink()) and backup.is_symlink():
                print(f"[build_py] [pre_compile] Recovering stale backup {backup.name} -> {pkg_link.name}")
                backup.rename(pkg_link)

            if pkg_link.exists() or pkg_link.is_symlink():
                if backup.is_symlink():
                    backup.unlink()
                elif backup.exists():
                    print(f"[build_py] [pre_compile] Warning: {backup} is not a symlink; leaving it in place")
                print(f"[build_py] [pre_compile] Moving Cython/Includes symlink {pkg_link.name} -> {backup.name}")
                pkg_link.rename(backup)
                cls._pxd_backup.append((backup, pkg_link))
        except Exception as e:
            print(f"[build_py] [pre_compile] Warning: Could not handle Cython/Includes symlink: {e}")

    @classmethod
    def restore_pxd(cls) -> None:
        """Restore symlink in Cython/Includes after cythonize."""
        for backup, original in getattr(cls, '_pxd_backup', []):
            if backup.is_symlink() or backup.exists():
                print(f"[build_py] [pre_compile] Restoring Cython/Includes symlink {backup.name} -> {original.name}")
                backup.rename(original)
        cls._pxd_backup = []

    def inject_pxd(self) -> None:
        project_root = Path(__file__).resolve().parent

        for module in self.__cy_modules__:
            src_dir = project_root.joinpath(*module.split("."))
            pkg_dir = Path(self.build_lib, *module.split("."))

            infra_pxd = src_dir / "__infra__.pxd"
            if not infra_pxd.exists():
                continue

            # Inject into build_lib (for wheel / deploy)
            pkg_dir.mkdir(parents=True, exist_ok=True)
            init_pxd = pkg_dir / "__init__.pxd"
            print(f"[build_py] [post_compile] Injecting {infra_pxd} -> {init_pxd}")
            shutil.copyfile(infra_pxd, init_pxd)

            # Also restore into src_dir (so source tree keeps __init__.pxd)
            src_init_pxd = src_dir / "__init__.pxd"
            if not src_init_pxd.exists():
                print(f"[build_py] [post_compile] Restoring {infra_pxd} -> {src_init_pxd}")
                shutil.copyfile(infra_pxd, src_init_pxd)


def _add_wheel_site_hook(wheel_path: Path) -> bool:
    """Ship the startup hook that injects ``Cython/Includes`` on import."""
    try:
        return _ensure_wheel_site_hook(
            wheel_path,
            Path(REPO_ROOT) / f"{SITE_HOOK_MODULE}.py",
            module_name=SITE_HOOK_MODULE,
        )
    except Exception as exc:
        print(f"[build_py] <{DISPLAY_NAME}> Warning: could not add the Cython include startup hook: {exc}")
        return False


class BdistWheelWithCythonLink(_bdist_wheel):
    """Ship the startup hook that injects ``Cython/Includes`` on import."""

    def run(self):
        super().run()
        impl_tag, abi_tag, plat_tag = self.get_tag()
        wheel_name = f"{self.wheel_dist_name}-{impl_tag}-{abi_tag}-{plat_tag}.whl"
        if not _add_wheel_site_hook(Path(self.dist_dir) / wheel_name):
            print(f"[build_py] <{DISPLAY_NAME}> Warning: Cython include startup hook not added to {wheel_name}")


if _editable_wheel is not None:
    class EditableWheelWithCythonLink(_editable_wheel):
        """Ship the startup hook in the PEP 660 editable wheel."""

        def _create_wheel_file(self, bdist_wheel):
            wheel_path = super()._create_wheel_file(bdist_wheel)
            if not _add_wheel_site_hook(Path(wheel_path)):
                print(f"[build_py] <{DISPLAY_NAME}> Warning: Cython include startup hook not added to {Path(wheel_path).name}")
            return wheel_path

# =============================
# Define Cython Extensions
# =============================

cython_extension.extend([
    Extension(
        name="event_engine.config_view",
        sources=["event_engine/config_view.pyx"],
        include_dirs=[REPO_ROOT, *cbase.get_include()],
        extra_compile_args=[*COMPILE_FLAGS]
    ),
    Extension(
        name="event_engine.base.c_allocator_protocol",
        sources=["event_engine/base/c_allocator_protocol.pyx"],
        include_dirs=[REPO_ROOT, *cbase.get_include()],
        extra_compile_args=[*COMPILE_FLAGS]
    ),
    Extension(
        name="event_engine.capi.c_topic",
        sources=["event_engine/capi/c_topic.pyx"],
        include_dirs=[REPO_ROOT, *cbase.get_include()],
        extra_compile_args=[*COMPILE_FLAGS]
    ),
    Extension(
        name="event_engine.capi.c_event",
        sources=["event_engine/capi/c_event.pyx"],
        include_dirs=[REPO_ROOT, *cbase.get_include()],
        extra_compile_args=[*COMPILE_FLAGS]
    ),
    Extension(
        name="event_engine.capi.c_engine",
        sources=["event_engine/capi/c_engine.pyx"],
        include_dirs=[REPO_ROOT, *cbase.get_include()],
        extra_compile_args=[*COMPILE_FLAGS]
    ),
    Extension(
        name="event_engine.capi.c_engine_ex",
        sources=["event_engine/capi/c_engine_ex.pyx"],
        include_dirs=[REPO_ROOT, *cbase.get_include()],
        extra_compile_args=[*COMPILE_FLAGS]
    ),
])

if __name__ == "__main__":
    BuildExtWithConfig.remove_pxd()

    try:
        ext_modules.extend(
            cythonize(
                cython_extension,
                annotate=WITH_ANNOTATION,
                compiler_directives={
                    "language_level": "3",
                    'embedsignature': True
                },
                force="--force" in sys.argv,
                nthreads=N_THREADS,
            )
        )
    finally:
        BuildExtWithConfig.restore_pxd()

    # =============================
    # Define C Extensions
    # =============================

    ext_modules.extend(c_extensions)

    # =============================
    # Setup Function
    # =============================

    cmdclass = {
        "build_ext": BuildExtWithConfig,
        "bdist_wheel": BdistWheelWithCythonLink,
    }
    if _editable_wheel is not None:
        cmdclass["editable_wheel"] = EditableWheelWithCythonLink

    setup(
        name=PACKAGE_NAME,
        ext_modules=ext_modules,
        cmdclass=cmdclass
    )
