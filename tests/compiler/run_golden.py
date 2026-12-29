import argparse
import os
import re
import shlex
import subprocess
import sys
import tempfile
from pathlib import Path

ANSI_ESCAPE_RE = re.compile(r"\x1b\[[0-9;]*m")
DIRECTIVE_TEST_RE = re.compile(r"^//\s*TEST:\s*(\S+)\s*$")
DIRECTIVE_EXIT_RE = re.compile(r"^//\s*EXPECT_EXIT:\s*(-?\d+)\s*$")
DIRECTIVE_NO_WARNINGS_RE = re.compile(r"^//\s*EXPECT_NO_WARNINGS\s*$")
DIRECTIVE_ARGS_RE = re.compile(r"^//\s*ARGS:\s*(.+?)\s*$")
DIRECTIVE_ENTRY_RE = re.compile(r"^//\s*ENTRY:\s*(.+?)\s*$")
SSA_STR_DATA_RE = re.compile(r"^(data \$str\d+ = \{ b )([^,}]+)(, b 0 \})$", re.MULTILINE)

VALID_MODES = {"run", "hir", "mir", "ssa", "error"}
DIR_TO_MODE = {
    "hir": "hir",
    "mir": "mir",
    "ssa": "ssa",
    "errors": "error",
    "error": "error",
    "run": "run",
}


def parse_directives(input_path: Path, golden_dir: Path | None = None) -> tuple[str, int, bool, list[str], str | None]:
    mode = None
    expect_exit = 0
    expect_no_warnings = False
    extra_args: list[str] = []
    entry_rel: str | None = None

    for line in input_path.read_text(encoding="utf-8").splitlines():
        stripped = line.strip()
        if not stripped:
            continue
        if not stripped.startswith("//"):
            break

        m_test = DIRECTIVE_TEST_RE.match(stripped)
        if m_test:
            mode = m_test.group(1).lower()
            continue

        m_exit = DIRECTIVE_EXIT_RE.match(stripped)
        if m_exit:
            expect_exit = int(m_exit.group(1))
            continue

        if DIRECTIVE_NO_WARNINGS_RE.match(stripped):
            expect_no_warnings = True
            continue

        m_args = DIRECTIVE_ARGS_RE.match(stripped)
        if m_args:
            extra_args.extend(shlex.split(m_args.group(1)))
            continue

        m_entry = DIRECTIVE_ENTRY_RE.match(stripped)
        if m_entry:
            entry_rel = m_entry.group(1).strip()
            continue

    if mode is None:
        resolved_input = input_path.resolve()
        suite_dir = None
        if golden_dir is not None:
            try:
                rel_parts = resolved_input.relative_to(golden_dir.resolve()).parts
                if len(rel_parts) > 1:
                    suite_dir = rel_parts[0].lower()
            except ValueError:
                pass
        if suite_dir is None:
            suite_dir = resolved_input.parent.name.lower()
        mode = DIR_TO_MODE.get(suite_dir, "run")

    if mode not in VALID_MODES:
        print(f"Invalid TEST mode '{mode}' in {input_path}", file=sys.stderr)
        sys.exit(1)

    return mode, expect_exit, expect_no_warnings, extra_args, entry_rel


def normalize_output(
    text: str,
    golden_dir: Path,
    std_dir: Path | None = None,
    compiler: str | None = None,
) -> str:
    text = text.replace("\r\n", "\n")
    text = ANSI_ESCAPE_RE.sub("", text)

    if std_dir is None:
        std_dir = golden_dir.resolve().parent.parent.parent / "std"

    replacements: dict[str, str] = {}
    pairs: list[tuple[Path, str]] = [(golden_dir, "<GOLDEN_DIR>"), (std_dir, "<STD_DIR>")]
    if compiler is not None:
        pairs.append((Path(compiler), "<COMPILER>"))

    for base_dir, placeholder in pairs:
        resolved = base_dir.resolve()
        variants = {
            str(resolved),
            str(resolved).replace("\\", "/"),
            os.path.realpath(str(resolved)),
            os.path.realpath(str(resolved)).replace("\\", "/"),
        }
        for variant in variants:
            replacements[variant.replace("\\", "/")] = placeholder

    # Normalize path separators before replacing the prefix.
    text = text.replace("\\", "/")

    for prefix in sorted(replacements, key=len, reverse=True):
        text = text.replace(prefix, replacements[prefix])

    return text


def normalize_ssa_output(text: str) -> str:
    return SSA_STR_DATA_RE.sub(
        lambda m: f"{m.group(1)}{re.sub(r'\b92\b', '47', m.group(2))}{m.group(3)}",
        text,
    )



def extract_ir_block(stdout: str, mode: str) -> str | None:
    tag = mode.upper()
    start_marker = f"{tag} EMISSION START"
    end_marker = f"{tag} EMISSION END"

    lines = stdout.replace("\r\n", "\n").splitlines(keepends=True)
    capturing = False
    captured: list[str] = []

    for line in lines:
        stripped = line.strip()
        if not capturing:
            if stripped == start_marker:
                capturing = True
            continue
        if stripped == end_marker:
            return "".join(captured)
        captured.append(line)

    return None


def compiler_env() -> dict[str, str]:
    env = os.environ.copy()
    asan_opts = env.get("ASAN_OPTIONS", "")
    if "detect_leaks" not in asan_opts:
        env["ASAN_OPTIONS"] = f"{asan_opts}:detect_leaks=0" if asan_opts else "detect_leaks=0"
    return env


def compiler_command(compiler: str, *args: str) -> list[str]:
    command = [compiler]
    qbe_bin = os.environ.get("QBE_BIN")
    if qbe_bin:
        command.extend(["--qbe-bin", qbe_bin])
    command.extend(args)
    return command


def run_test(
    compiler: str,
    input_path: Path,
    mode: str,
    expect_exit: int,
    golden_dir: Path,
    expect_no_warnings: bool = False,
    std_dir: Path | None = None,
    extra_args: list[str] | None = None,
    entry_rel: str | None = None,
) -> str:
    abs_compiler = str(Path(compiler).resolve())
    resolved_input = input_path.resolve()
    resolved_golden = golden_dir.resolve()
    is_multifile = False
    try:
        rel_parts = resolved_input.relative_to(resolved_golden).parts
        if len(rel_parts) >= 2 and rel_parts[0].lower() == "multifile":
            is_multifile = True
    except ValueError:
        pass

    if is_multifile:
        compile_cwd = str(resolved_input.parent)
        compile_input = entry_rel if entry_rel is not None else resolved_input.name
    else:
        try:
            compile_input = resolved_input.relative_to(resolved_golden).as_posix()
            compile_cwd = str(resolved_golden)
        except ValueError:
            compile_input = str(resolved_input)
            compile_cwd = None
    env = compiler_env()
    cli_extra = extra_args or []

    with tempfile.TemporaryDirectory() as tmpdir:
        tmp = Path(tmpdir)
        bin_name = "test_bin.exe" if (sys.platform == "win32" or os.name == "nt") else "test_bin"
        bin_path = tmp / bin_name
        if compile_cwd is None:
            compile_cwd = tmpdir

        if mode == "run":
            compile_res = subprocess.run(
                compiler_command(abs_compiler, *cli_extra, "-o", str(bin_path), compile_input),
                cwd=compile_cwd,
                env=env,
                capture_output=True,
                text=True,
                encoding="utf-8",
                errors="replace",
            )
            if compile_res.returncode != 0:
                print("Compiler exited with error:")
                print(compile_res.stderr or compile_res.stdout)
                sys.exit(1)

            if expect_no_warnings:
                normalized_stderr = normalize_output(compile_res.stderr, golden_dir, std_dir)
                if "warn:" in normalized_stderr:
                    print("Expected no compiler warnings, but got:")
                    print(compile_res.stderr)
                    sys.exit(1)

            exec_res = subprocess.run(
                [str(bin_path)],
                cwd=tmpdir,
                capture_output=True,
                text=True,
                encoding="utf-8",
                errors="replace",
            )
            if exec_res.returncode != expect_exit:
                print(f"Program exited with code {exec_res.returncode}, expected {expect_exit}:")
                if exec_res.stdout:
                    print("----- stdout -----")
                    print(exec_res.stdout)
                if exec_res.stderr:
                    print("----- stderr -----")
                    print(exec_res.stderr)
                sys.exit(1)

            return normalize_output(exec_res.stdout + exec_res.stderr, golden_dir, std_dir)

        if mode in ("hir", "mir"):
            compile_res = subprocess.run(
                compiler_command(abs_compiler, *cli_extra, f"--emit-{mode}", "-o", str(bin_path), compile_input),
                cwd=compile_cwd,
                env=env,
                capture_output=True,
                text=True,
                encoding="utf-8",
                errors="replace",
            )
            if compile_res.returncode != 0:
                print("Compiler exited with error:")
                print(compile_res.stderr or compile_res.stdout)
                sys.exit(1)

            extracted = extract_ir_block(compile_res.stdout, mode)
            if extracted is None:
                print(f"Could not find {mode.upper()} EMISSION START/END block in compiler output.")
                sys.exit(1)
            return normalize_output(extracted, golden_dir, std_dir)

        if mode == "ssa":
            ssa_path = tmp / "out.ssa"
            compile_res = subprocess.run(
                compiler_command(abs_compiler, *cli_extra, "--emit-ssa", str(ssa_path), "-o", str(bin_path), compile_input),
                cwd=compile_cwd,
                env=env,
                capture_output=True,
                text=True,
                encoding="utf-8",
                errors="replace",
            )
            if compile_res.returncode != 0:
                print("Compiler exited with error:")
                print(compile_res.stderr or compile_res.stdout)
                sys.exit(1)
            if not ssa_path.exists():
                print("Compiler did not emit SSA file.")
                sys.exit(1)
            return normalize_ssa_output(normalize_output(ssa_path.read_text(encoding="utf-8"), golden_dir, std_dir))

        if mode == "error":
            compile_res = subprocess.run(
                compiler_command(abs_compiler, *cli_extra, "-o", str(bin_path), compile_input),
                cwd=compile_cwd,
                env=env,
                capture_output=True,
                text=True,
                encoding="utf-8",
                errors="replace",
            )
            if compile_res.returncode == 0:
                print("Expected compilation to fail, but it succeeded.")
                sys.exit(1)
            return normalize_output(compile_res.stderr, golden_dir, std_dir, abs_compiler)

    raise AssertionError(f"Unhandled mode: {mode}")


def main() -> None:
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    if hasattr(sys.stderr, "reconfigure"):
        sys.stderr.reconfigure(encoding="utf-8", errors="replace")

    parser = argparse.ArgumentParser()
    parser.add_argument("--compiler", required=True)
    parser.add_argument("--input", required=True)
    parser.add_argument("--expected", required=True)
    parser.add_argument("--update", action="store_true")
    args = parser.parse_args()

    input_path = Path(args.input)
    expected_path = Path(args.expected)
    golden_dir = Path(__file__).resolve().parent / "golden"
    std_dir = Path(__file__).resolve().parent.parent.parent / "std"

    mode, expect_exit, expect_no_warnings, extra_args, entry_rel = parse_directives(input_path, golden_dir)
    actual = run_test(
        args.compiler,
        input_path,
        mode,
        expect_exit,
        golden_dir,
        expect_no_warnings,
        std_dir,
        extra_args,
        entry_rel,
    )

    if args.update:
        expected_path.parent.mkdir(parents=True, exist_ok=True)
        expected_path.write_text(actual, encoding="utf-8")
        print(f"UPDATED: {args.input}")
        sys.exit(0)

    if not expected_path.exists():
        print(f"FAILED: {args.input} (missing expected file: {expected_path})")
        sys.exit(1)

    expected = expected_path.read_text(encoding="utf-8")
    if mode == "ssa":
        expected = normalize_ssa_output(expected)
    if actual != expected:
        print(f"FAILED: {args.input}")
        print("----- Expected -----")
        print(expected, end="" if expected.endswith("\n") else "\n")
        print("----- Actual -----")
        print(actual, end="" if actual.endswith("\n") else "\n")
        sys.exit(1)

    print(f"PASSED: {args.input}")


if __name__ == "__main__":
    main()
