"""tools/lint_ratchet.py: per-rule ruff counts may fall, never rise. Skips when ruff is not installed."""
import json
import os
import subprocess
import sys

import pytest

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SCRIPT = os.path.join(ROOT, "tools", "lint_ratchet.py")
CONFIG = os.path.join(ROOT, "ruff.toml")

sys.path.insert(0, os.path.join(ROOT, "tools"))
import lint_ratchet  # noqa: E402

pytestmark = pytest.mark.skipif(lint_ratchet.ruff_cmd() is None, reason="ruff not installed")


def run(tmp_path, baseline, *extra):
    bl = tmp_path / "baseline.json"
    if baseline is not None:
        bl.write_text(json.dumps(baseline))
    p = subprocess.run([sys.executable, SCRIPT, "--baseline", str(bl), "--config", CONFIG, *extra,
                        str(tmp_path / "src")], capture_output=True, text=True)
    return p.returncode, p.stdout + p.stderr, bl


def src(tmp_path, text):
    d = tmp_path / "src"
    d.mkdir(exist_ok=True)
    (d / "mod.py").write_text(text)


def test_repo_is_within_its_ceiling():
    p = subprocess.run([sys.executable, SCRIPT], capture_output=True, text=True, cwd=ROOT)
    assert p.returncode == 0, p.stdout + p.stderr


def test_clean_code_passes_empty_baseline(tmp_path):
    src(tmp_path, "x = 1\nprint(x)\n")
    rc, out, _ = run(tmp_path, {})
    assert rc == 0, out


def test_new_violation_fails(tmp_path):
    # positive control: same baseline as the passing case above, one unused import added
    src(tmp_path, "import os\nx = 1\nprint(x)\n")
    rc, out, _ = run(tmp_path, {})
    assert rc == 1, out
    assert "F401" in out


def test_count_at_ceiling_passes_and_one_more_fails(tmp_path):
    src(tmp_path, "import os\nx = 1\nprint(x)\n")
    assert run(tmp_path, {"F401": 1})[0] == 0
    src(tmp_path, "import os\nimport re\nx = 1\nprint(x)\n")
    rc, out, _ = run(tmp_path, {"F401": 1})
    assert rc == 1 and "F401: 2 now, ceiling 1" in out


def test_new_rule_fails_even_when_other_rules_fell(tmp_path):
    src(tmp_path, "def f():\n    y = 1\n")  # F841
    rc, out, _ = run(tmp_path, {"F401": 5})
    assert rc == 1 and "F841" in out


def test_update_lowers_but_never_raises(tmp_path):
    src(tmp_path, "x = 1\nprint(x)\n")
    rc, _, bl = run(tmp_path, {"F401": 3}, "--update")
    assert rc == 0 and json.loads(bl.read_text()) == {}
    src(tmp_path, "import os\nx = 1\nprint(x)\n")
    rc, _, bl = run(tmp_path, {}, "--update")
    assert rc == 1 and json.loads(bl.read_text()) == {}


def test_missing_baseline_is_an_error_not_a_pass(tmp_path):
    src(tmp_path, "x = 1\nprint(x)\n")
    rc, out, _ = run(tmp_path, None)
    assert rc == 2


HOOK = os.path.join(ROOT, "scripts", "hooks", "pre-commit")


def hook_repo(tmp_path, body):
    """A throwaway git repo carrying the real hook, ratchet script, ruff.toml and an empty baseline."""
    import shutil
    (tmp_path / "tools").mkdir()
    (tmp_path / "web").mkdir()
    (tmp_path / "scripts" / "hooks").mkdir(parents=True)
    shutil.copy(SCRIPT, tmp_path / "tools" / "lint_ratchet.py")
    shutil.copy(CONFIG, tmp_path / "ruff.toml")
    shutil.copy(HOOK, tmp_path / "scripts" / "hooks" / "pre-commit")
    (tmp_path / "tools" / "lint_baseline.json").write_text("{}")
    (tmp_path / "tools" / "mod.py").write_text(body)
    subprocess.run(["git", "init", "-q"], cwd=tmp_path, check=True)
    return subprocess.run(["sh", str(tmp_path / "scripts" / "hooks" / "pre-commit")], cwd=tmp_path,
                          capture_output=True, text=True)


def test_pre_commit_hook_passes_clean_tree(tmp_path):
    p = hook_repo(tmp_path, "x = 1\nprint(x)\n")
    assert p.returncode == 0, p.stdout + p.stderr


def test_pre_commit_hook_blocks_a_new_lint_error(tmp_path):
    # positive control: identical tree to the passing case plus one unused import
    p = hook_repo(tmp_path, "import os\nx = 1\nprint(x)\n")
    assert p.returncode == 1, p.stdout + p.stderr
    assert "F401" in p.stdout
