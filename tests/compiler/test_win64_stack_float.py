import argparse
import os
import platform
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path


def compiler_env() -> dict[str, str]:
    env = os.environ.copy()
    asan_opts = env.get("ASAN_OPTIONS", "")
    if "detect_leaks" not in asan_opts:
        env["ASAN_OPTIONS"] = f"{asan_opts}:detect_leaks=0" if asan_opts else "detect_leaks=0"
    return env


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--compiler", required=True)
    parser.add_argument("--input", required=True)
    args = parser.parse_args()

    compiler = str(Path(args.compiler).resolve())
    input_path = Path(args.input).resolve()
    qbe_bin = os.environ.get("QBE_BIN") or shutil.which("qbe")
    if not qbe_bin:
        print("qbe binary not found on PATH (and QBE_BIN not set)", file=sys.stderr)
        sys.exit(1)

    as_bin = shutil.which("as")
    env = compiler_env()

    with tempfile.TemporaryDirectory() as tmpdir:
        ssa_path = Path(tmpdir) / "out.ssa"
        compile_res = subprocess.run(
            [
                compiler,
                "--qbe-bin",
                qbe_bin,
                "--qbe-target",
                "amd64_win",
                "--emit-ssa",
                str(ssa_path),
                "--stop-after",
                "ssa",
                str(input_path),
            ],
            env=env,
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
        )
        if compile_res.returncode != 0:
            print("Compiler failed:", file=sys.stderr)
            print(compile_res.stderr or compile_res.stdout, file=sys.stderr)
            sys.exit(1)

        ssa = ssa_path.read_text(encoding="utf-8")

        expected_patterns = [
            (
                "fifth_float",
                r"function s \$FN__M0_O0__fifth_float\(w %v1, w %v2, w %v3, w %v4, w %v5_bits\)\s*\{\s*@block_0\s+%v5 =s cast %v5_bits",
            ),
            (
                "fifth_double",
                r"function d \$FN__M0_O0__fifth_double\(w %v1, w %v2, w %v3, w %v4, l %v5_bits\)\s*\{\s*@block_0\s+%v5 =d cast %v5_bits",
            ),
            (
                "void_before_fifth_float",
                r"function s \$FN__M0_O0__void_before_fifth_float\(w %v2, w %v3, w %v4, w %v5, w %v6_bits\)\s*\{\s*@block_0\s+%v6 =s cast %v6_bits",
            ),
            (
                "sret_and_fourth_float",
                r"function :t\d+ \$FN__M0_O0__sret_and_fourth_float\(w %v1, w %v2, w %v3, w %v4_bits\)\s*\{\s*@block_0\s+%v4 =s cast %v4_bits",
            ),
            (
                "small_and_large_struct_before_float",
                r"function s \$FN__M0_O0__small_and_large_struct_before_float\(:t\d+ %v1, :t\d+ %v2, :t\d+ %v3, w %v4, w %v5_bits\)\s*\{\s*@block_0\s+%v5 =s cast %v5_bits",
            ),
        ]
        for name, pattern in expected_patterns:
            if not re.search(pattern, ssa):
                print(f"Missing expected Win64 cast pattern for {name} in SSA:\n{ssa}", file=sys.stderr)
                sys.exit(1)

        qbe_res = subprocess.run(
            [qbe_bin, "-t", "amd64_win", str(ssa_path)],
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
        )
        if qbe_res.returncode != 0:
            print("qbe -t amd64_win failed:", file=sys.stderr)
            print(qbe_res.stderr or qbe_res.stdout, file=sys.stderr)
            sys.exit(1)

        is_x86_64 = platform.machine().lower() in ("x86_64", "amd64")
        if as_bin and is_x86_64 and sys.platform != "darwin":
            obj_path = Path(tmpdir) / "out.o"
            as_res = subprocess.run(
                [as_bin, "-o", str(obj_path), "-"],
                input=qbe_res.stdout,
                capture_output=True,
                text=True,
                encoding="utf-8",
                errors="replace",
            )
            if as_res.returncode != 0:
                print("as failed on qbe -t amd64_win output:", file=sys.stderr)
                print(as_res.stderr or as_res.stdout, file=sys.stderr)
                sys.exit(1)

        if sys.platform == "win32":
            exe_path = Path(tmpdir) / "out.exe"
            link_res = subprocess.run(
                [
                    compiler,
                    "--qbe-bin",
                    qbe_bin,
                    "--qbe-target",
                    "amd64_win",
                    "-o",
                    str(exe_path),
                    str(input_path),
                ],
                env=env,
                capture_output=True,
                text=True,
                encoding="utf-8",
                errors="replace",
            )
            if link_res.returncode != 0:
                print("Native Windows compile failed:", file=sys.stderr)
                print(link_res.stderr or link_res.stdout, file=sys.stderr)
                sys.exit(1)

            run_res = subprocess.run(
                [str(exe_path)],
                capture_output=True,
                text=True,
                encoding="utf-8",
                errors="replace",
            )
            if run_res.returncode != 93:
                print(f"Native Windows run exited with {run_res.returncode}, expected 93", file=sys.stderr)
                sys.exit(1)

    print(f"PASSED: {input_path}")


if __name__ == "__main__":
    main()
