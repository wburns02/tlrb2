"""keepboth.py: keep both sides of a conflict, but only where that is safe.

Safe: pure append hunks (new test functions, new notes lines). Unsafe: dict,
tuple or if-chain code, where keeping both sides yields duplicate keys (the
older value silently wins) or a dead branch. The helper must refuse those,
exit non-zero and leave the file untouched.
"""
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
SCRIPT = os.path.join(HERE, "keepboth.py")


def conflict(ours, theirs):
    return ("head\n<<<<<<< HEAD\n" + ours + "=======\n" + theirs
            + ">>>>>>> branch\ntail\n")


def run(tmp_path, text):
    f = tmp_path / "f.txt"
    f.write_text(text)
    p = subprocess.run([sys.executable, SCRIPT, str(f)],
                       capture_output=True, text=True)
    return p, f


def test_positive_control_pure_append_keeps_both(tmp_path):
    ours = "def test_a():\n    assert 1\n"
    theirs = "def test_b():\n    assert 2\n"
    p, f = run(tmp_path, conflict(ours, theirs))
    assert p.returncode == 0, p.stderr
    out = f.read_text()
    assert "test_a" in out and "test_b" in out and "<<<<<<<" not in out
    assert out.index("test_a") < out.index("test_b")


def test_refuses_dict_duplicate_key(tmp_path):
    text = conflict('    "alpha": 1,\n', '    "alpha": 2,\n')
    p, f = run(tmp_path, text)
    assert p.returncode != 0
    assert "dict" in p.stderr.lower()
    assert f.read_text() == text


def test_refuses_dict_distinct_keys(tmp_path):
    # Distinct keys would merge cleanly, but the class is still refused:
    # the helper cannot tell a dict body from prose, so a human reads it.
    text = conflict("    'alpha': 1,\n", "    'beta': 2,\n")
    p, f = run(tmp_path, text)
    assert p.returncode != 0 and f.read_text() == text


def test_refuses_tuple_entries(tmp_path):
    text = conflict("    (1, 'a'),\n", "    (2, 'b'),\n")
    p, f = run(tmp_path, text)
    assert p.returncode != 0
    assert "tuple" in p.stderr.lower()
    assert f.read_text() == text


def test_refuses_if_chain(tmp_path):
    text = conflict("    if x == 1:\n        return 'a'\n",
                    "    elif x == 2:\n        return 'b'\n")
    p, f = run(tmp_path, text)
    assert p.returncode != 0
    assert "if" in p.stderr.lower()
    assert f.read_text() == text


def test_refuses_else_branch(tmp_path):
    text = conflict("    else:\n        return 1\n",
                    "    else:\n        return 2\n")
    p, f = run(tmp_path, text)
    assert p.returncode != 0 and f.read_text() == text


def test_one_bad_hunk_refuses_whole_file(tmp_path):
    good = conflict("def test_a():\n    pass\n", "def test_b():\n    pass\n")
    bad = conflict('    "k": 1,\n', '    "k": 2,\n')
    text = good + bad
    p, f = run(tmp_path, text)
    assert p.returncode != 0
    assert f.read_text() == text


def test_malformed_markers_refuse(tmp_path):
    text = "x\n<<<<<<< HEAD\nonly ours\n"
    p, f = run(tmp_path, text)
    assert p.returncode != 0 and f.read_text() == text


def test_diff3_markers_refuse(tmp_path):
    text = ("<<<<<<< HEAD\nours\n||||||| base\nold\n=======\ntheirs\n"
            ">>>>>>> b\n")
    p, f = run(tmp_path, text)
    assert p.returncode != 0 and f.read_text() == text


def test_no_conflicts_is_noop_exit_zero(tmp_path):
    text = "nothing here\n"
    p, f = run(tmp_path, text)
    assert p.returncode == 0 and f.read_text() == text


def test_missing_file_exits_nonzero(tmp_path):
    p = subprocess.run([sys.executable, SCRIPT, str(tmp_path / "nope")],
                       capture_output=True, text=True)
    assert p.returncode != 0


def test_no_args_usage_exit_nonzero():
    p = subprocess.run([sys.executable, SCRIPT], capture_output=True,
                       text=True)
    assert p.returncode != 0


def test_diff3_unlabeled_base_marker_refuses(tmp_path):
    text = "<<<<<<< HEAD\nours\n|||||||\nold\n=======\ntheirs\n>>>>>>> b\n"
    p, f = run(tmp_path, text)
    assert p.returncode != 0 and f.read_text() == text


def test_long_marker_variants_refuse(tmp_path):
    for text in ("<<<<<<<< HEAD\nours\n=======\ntheirs\n>>>>>>> b\n",
                 "<<<<<<< HEAD\nours\n=======\ntheirs\n>>>>>>>> b\n",
                 "<<<<<<< HEAD\nours\n||||||||\nold\n=======\ntheirs\n>>>>>>> b\n"):
        p, f = run(tmp_path, text)
        assert p.returncode != 0 and f.read_text() == text, text


def test_unlabeled_open_marker_refuses(tmp_path):
    text = "<<<<<<<\nours\n=======\ntheirs\n>>>>>>> b\n"
    p, f = run(tmp_path, text)
    assert p.returncode != 0 and f.read_text() == text
