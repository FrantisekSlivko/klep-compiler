import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent.parent
EXE_SUFFIX = ".exe" if sys.platform == "win32" else ""


def find_cli_executable() -> Path:
    env_cli = os.environ.get("KLEP_CLI")
    if env_cli:
        path = Path(env_cli)
        if path.is_file():
            return path
        raise FileNotFoundError(f"KLEP_CLI points to missing executable: {path}")

    candidates = [
        REPO_ROOT / "bin" / f"klep{EXE_SUFFIX}",
        REPO_ROOT / "cmake-build-debug" / f"klep{EXE_SUFFIX}",
        REPO_ROOT / "cmake-build-release" / f"klep{EXE_SUFFIX}",
    ]
    for candidate in candidates:
        if candidate.is_file():
            return candidate

    which_cli = shutil.which("klep")
    if which_cli:
        return Path(which_cli)

    raise FileNotFoundError("Could not locate 'klep' CLI executable. Set KLEP_CLI or build cli_app.")


def find_compiler_executable() -> Path | None:
    env_compiler = os.environ.get("KLEP_COMPILER")
    if env_compiler:
        path = Path(env_compiler)
        if path.is_file():
            return path

    candidates = [
        REPO_ROOT / "bin" / f"klepc{EXE_SUFFIX}",
        REPO_ROOT / "cmake-build-debug" / f"klepc{EXE_SUFFIX}",
        REPO_ROOT / "cmake-build-release" / f"klepc{EXE_SUFFIX}",
    ]
    for candidate in candidates:
        if candidate.is_file():
            return candidate

    which_compiler = shutil.which("klepc")
    return Path(which_compiler) if which_compiler else None


def normalize_newlines(text: str) -> str:
    return text.replace("\r\n", "\n")


class TestKlepCli(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.cli_exe = find_cli_executable()
        cls.compiler_exe = find_compiler_executable()

    def run_cli(self, *args: str, cwd: Path | None = None) -> subprocess.CompletedProcess[str]:
        res = subprocess.run(
            [str(self.cli_exe), *args],
            cwd=cwd,
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
        )
        return subprocess.CompletedProcess(
            args=res.args,
            returncode=res.returncode,
            stdout=normalize_newlines(res.stdout),
            stderr=normalize_newlines(res.stderr),
        )

    def assert_help_output(self, stdout: str) -> None:
        self.assertIn("Usage:", stdout)
        self.assertIn("Commands:", stdout)
        self.assertIn("new <name>", stdout)
        self.assertIn("init", stdout)
        self.assertIn("build", stdout)
        self.assertIn("run", stdout)
        self.assertIn("Options:", stdout)
        self.assertIn("-h, --help", stdout)
        self.assertIn("-v, --version", stdout)

    def test_no_args_prints_help(self) -> None:
        res = self.run_cli()
        self.assertEqual(res.returncode, 0, res.stderr)
        self.assertEqual(res.stderr, "")
        self.assert_help_output(res.stdout)

    def test_help_flags(self) -> None:
        for flag in ("-h", "--help"):
            with self.subTest(flag=flag):
                res = self.run_cli(flag)
                self.assertEqual(res.returncode, 0, res.stderr)
                self.assertEqual(res.stderr, "")
                self.assert_help_output(res.stdout)

    def test_subcommand_help_flags(self) -> None:
        for cmd in ("new", "init", "build", "run"):
            for flag in ("-h", "--help"):
                with self.subTest(cmd=cmd, flag=flag):
                    res = self.run_cli(cmd, flag)
                    self.assertEqual(res.returncode, 0, res.stderr)
                    self.assertEqual(res.stderr, "")
                    self.assert_help_output(res.stdout)

    def test_version_flags(self) -> None:
        for flag in ("-v", "--version"):
            with self.subTest(flag=flag):
                res = self.run_cli(flag)
                self.assertEqual(res.returncode, 0, res.stderr)
                self.assertEqual(res.stderr, "")
                self.assertEqual(res.stdout, "Klep CLI 0.1.0\n")

    def test_new_creates_project_and_compiles(self) -> None:
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp = Path(tmpdir)
            res = self.run_cli("new", "my_app", cwd=tmp)
            self.assertEqual(res.returncode, 0, res.stderr)
            self.assertEqual(res.stderr, "")
            self.assertEqual(res.stdout, "Created Klep project 'my_app' at 'my_app'\n")

            project_dir = tmp / "my_app"
            manifest = project_dir / "klep.toml"
            main_klep = project_dir / "src" / "main.klep"

            self.assertTrue(manifest.is_file())
            self.assertTrue(main_klep.is_file())

            expected_toml = (
                '[package]\n'
                'name = "my_app"\n'
                'version = "0.1.0"\n'
                '# authors = ["Your Name <you@example.com>"]\n\n'
                '[dependencies]\n'
            )
            self.assertEqual(normalize_newlines(manifest.read_text(encoding="utf-8")), expected_toml)

            expected_main = (
                'import std::io::{*};\n\n'
                'Int32 main() {\n'
                '    print!("Hello, world!\\n");\n'
                '    return 0;\n'
                '}\n'
            )
            self.assertEqual(normalize_newlines(main_klep.read_text(encoding="utf-8")), expected_main)

            if self.compiler_exe is not None:
                out_bin = tmp / f"my_app_bin{EXE_SUFFIX}"
                env = os.environ.copy()
                env.setdefault("ASAN_OPTIONS", "detect_leaks=0")
                compile_res = subprocess.run(
                    [str(self.compiler_exe), str(main_klep), "-o", str(out_bin)],
                    cwd=project_dir,
                    env=env,
                    capture_output=True,
                    text=True,
                    encoding="utf-8",
                    errors="replace",
                )
                self.assertEqual(compile_res.returncode, 0, compile_res.stderr or compile_res.stdout)
                self.assertTrue(out_bin.is_file())

                run_res = subprocess.run(
                    [str(out_bin)],
                    cwd=project_dir,
                    capture_output=True,
                    text=True,
                    encoding="utf-8",
                    errors="replace",
                )
                self.assertEqual(run_res.returncode, 0, run_res.stderr)
                self.assertEqual(normalize_newlines(run_res.stdout), "Hello, world!\n")

    def test_new_nested_path_uses_leaf_directory_name(self) -> None:
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp = Path(tmpdir)
            target = "nested/dir/sub_app"
            res = self.run_cli("new", target, cwd=tmp)
            self.assertEqual(res.returncode, 0, res.stderr)
            self.assertEqual(res.stdout, f"Created Klep project 'sub_app' at '{target}'\n")

            manifest = tmp / "nested" / "dir" / "sub_app" / "klep.toml"
            main_klep = tmp / "nested" / "dir" / "sub_app" / "src" / "main.klep"
            self.assertTrue(manifest.is_file())
            self.assertTrue(main_klep.is_file())
            self.assertIn('name = "sub_app"\n', normalize_newlines(manifest.read_text(encoding="utf-8")))

    def test_init_creates_project_in_current_directory(self) -> None:
        with tempfile.TemporaryDirectory() as tmpdir:
            project_dir = Path(tmpdir) / "demo_proj"
            project_dir.mkdir()

            res = self.run_cli("init", cwd=project_dir)
            self.assertEqual(res.returncode, 0, res.stderr)
            self.assertEqual(res.stderr, "")
            self.assertEqual(res.stdout, "Initialized Klep project 'demo_proj'\n")

            manifest = project_dir / "klep.toml"
            main_klep = project_dir / "src" / "main.klep"
            self.assertTrue(manifest.is_file())
            self.assertTrue(main_klep.is_file())
            self.assertIn('name = "demo_proj"\n', normalize_newlines(manifest.read_text(encoding="utf-8")))

    def test_init_preserves_existing_main_klep(self) -> None:
        with tempfile.TemporaryDirectory() as tmpdir:
            project_dir = Path(tmpdir) / "existing_src_proj"
            src_dir = project_dir / "src"
            src_dir.mkdir(parents=True)
            custom_main = 'Int32 main() {\n    return 42;\n}\n'
            main_klep = src_dir / "main.klep"
            main_klep.write_text(custom_main, encoding="utf-8")

            res = self.run_cli("init", cwd=project_dir)
            self.assertEqual(res.returncode, 0, res.stderr)
            self.assertTrue((project_dir / "klep.toml").is_file())
            self.assertEqual(normalize_newlines(main_klep.read_text(encoding="utf-8")), custom_main)

    def test_build_and_run_stubs(self) -> None:
        res_build = self.run_cli("build")
        self.assertEqual(res_build.returncode, 0, res_build.stderr)
        self.assertEqual(res_build.stderr, "")
        self.assertEqual(res_build.stdout, "'klep build' is not implemented yet.\n")

        res_run = self.run_cli("run")
        self.assertEqual(res_run.returncode, 0, res_run.stderr)
        self.assertEqual(res_run.stderr, "")
        self.assertEqual(res_run.stdout, "'klep run' is not implemented yet.\n")

    def test_unknown_option_and_command_errors(self) -> None:
        for opt in ("-x", "--unknown"):
            with self.subTest(opt=opt):
                res = self.run_cli(opt)
                self.assertEqual(res.returncode, 1)
                self.assertEqual(res.stdout, "")
                self.assertIn(f"unknown option '{opt}'", res.stderr)
                self.assertIn("--help' for more information.", res.stderr)

        res_cmd = self.run_cli("foobar")
        self.assertEqual(res_cmd.returncode, 1)
        self.assertEqual(res_cmd.stdout, "")
        self.assertIn("unknown command 'foobar'", res_cmd.stderr)
        self.assertIn("--help' for more information.", res_cmd.stderr)

    def test_subcommand_argument_errors(self) -> None:
        res_missing = self.run_cli("new")
        self.assertEqual(res_missing.returncode, 1)
        self.assertIn("missing project name for 'new'", res_missing.stderr)

        res_new_opt = self.run_cli("new", "--unknown")
        self.assertEqual(res_new_opt.returncode, 1)
        self.assertIn("unexpected option '--unknown' for 'new'", res_new_opt.stderr)

        res_new_extra = self.run_cli("new", "app", "extra")
        self.assertEqual(res_new_extra.returncode, 1)
        self.assertIn("unexpected argument 'extra' for 'new'", res_new_extra.stderr)

        for cmd in ("init", "build", "run"):
            with self.subTest(cmd=cmd):
                res = self.run_cli(cmd, "extra")
                self.assertEqual(res.returncode, 1)
                self.assertIn(f"unexpected argument 'extra' for '{cmd}'", res.stderr)

    def test_new_invalid_names_and_existing_destination(self) -> None:
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp = Path(tmpdir)

            res_empty = self.run_cli("new", "", cwd=tmp)
            self.assertEqual(res_empty.returncode, 1)
            self.assertIn("error: project name cannot be empty", res_empty.stderr)

            for bad_name in (".", "..", 'bad"name'):
                with self.subTest(bad_name=bad_name):
                    res = self.run_cli("new", bad_name, cwd=tmp)
                    self.assertEqual(res.returncode, 1)
                    self.assertIn(f"error: invalid project name '{bad_name}'", res.stderr)

            existing = tmp / "already_there"
            existing.mkdir()
            res_exists = self.run_cli("new", "already_there", cwd=tmp)
            self.assertEqual(res_exists.returncode, 1)
            self.assertIn("error: destination 'already_there' already exists", res_exists.stderr)

    def test_init_fails_when_klep_toml_exists(self) -> None:
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp = Path(tmpdir)
            (tmp / "klep.toml").write_text('[package]\nname = "x"\n', encoding="utf-8")

            res = self.run_cli("init", cwd=tmp)
            self.assertEqual(res.returncode, 1)
            self.assertIn("error: `klep.toml` already exists in the current directory", res.stderr)


if __name__ == "__main__":
    unittest.main()
