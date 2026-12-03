"""Check preparation reuse and option forwarding without benchmark timing."""
import importlib.util
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

REPO = Path(__file__).resolve().parents[1]
SCRIPTS = REPO / "evmone/scripts"
sys.path.insert(0, str(SCRIPTS))
spec = importlib.util.spec_from_file_location("evmone_run", SCRIPTS / "run.py")
runner = importlib.util.module_from_spec(spec)
spec.loader.exec_module(runner)


class EntryPoint(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.base = Path(self.temp.name)
        self.count = self.base / "count"
        self.script = self.base / "fixture_writer.py"
        self.script.write_text('''import argparse
from pathlib import Path
p=argparse.ArgumentParser()
p.add_argument('--out',type=Path)
p.add_argument('--count',type=Path)
p.add_argument('--fail',action='store_true')
p.add_argument('--value',default='original')
a=p.parse_args()
a.out.mkdir()
a.count.write_text(str(int(a.count.read_text())+1) if a.count.exists() else '1')
(a.out/'product').write_text(a.value)
if a.fail: raise SystemExit(2)
''')
        self.cache = self.base / "cache"
        self.cache.mkdir()
        self.prep = runner.Preparation(self.cache)

    def tearDown(self):
        self.temp.cleanup()

    def stage(self, *options):
        return self.prep.stage("stage", self.script, ["--count", self.count, *options], ["product"])

    def test_completed_stage_reused_but_damaged_products_rebuilt(self):
        first = self.stage()
        self.assertEqual(self.stage(), first)
        self.assertEqual(self.count.read_text(), "1")
        (first / "product").write_text("damaged")
        self.stage()
        self.assertEqual(self.count.read_text(), "2")
        self.assertEqual((first / "product").read_text(), "original")
        old = list(self.cache.glob("stage.previous-*"))
        self.assertEqual(len(old), 1)
        self.assertEqual((old[0]/"product").read_text(), "damaged")

    def test_failure_retains_log_and_can_retry(self):
        with self.assertRaisesRegex(RuntimeError, "Preparation failed"):
            self.stage("--fail")
        self.assertTrue((self.cache / "stage.log").is_file())
        self.assertFalse((self.cache / "stage/ready.json").exists())
        self.stage()
        self.assertEqual(self.count.read_text(), "2")

    def test_changed_stage_arguments_do_not_reuse_old_product(self):
        self.stage("--value", "one")
        target = self.stage("--value", "two")
        self.assertEqual((target / "product").read_text(), "two")
        self.assertEqual(self.count.read_text(), "2")

    def test_defaults_preserve_existing_runtime_configuration(self):
        a = runner.parser().parse_args(["--data", "data", "--out", "result"])
        build, measure = runner.commands(a)
        self.assertNotIn("--historical-leaves", build)
        self.assertNotIn("--runtime-accelerators", build)
        self.assertEqual(measure[-4:], ["--rounds", "8", "--iterations", "32"])

    def test_stream_options_reach_both_build_and_measurement(self):
        a = runner.parser().parse_args(["--data", "data", "--out", "result", "--kind", "stream",
            "--preferred-jumps", "--word-hash-cache", "both", "--fast-analysis", "both",
            "--cold-dispatch", "compact", "--indexed-catalog", "--keep-details"])
        build, measure = runner.commands(a)
        for flag in ("--historical-leaves", "--leaf-jumps", "--runtime-accelerators"):
            self.assertIn(flag, build)
        self.assertEqual(measure[measure.index("--word-hash-cache")+1], "both")
        self.assertEqual(measure[measure.index("--fast-analysis")+1], "both")
        for flag in ("--preferred-jumps", "--indexed-catalog", "--keep-details"):
            self.assertIn(flag, measure)

    def test_existing_results_rejected_before_preparation(self):
        result = self.base / "result"
        result.mkdir()
        protected = result / "raw.jsonl"
        protected.write_text('do not replace')
        child = subprocess.run([sys.executable, SCRIPTS / "run.py", "--data", self.base / "missing",
                                "--out", result, "--work", self.base / "work"],
                               capture_output=True, text=True)
        self.assertNotEqual(child.returncode, 0)
        self.assertIn("--out must be a new directory", child.stderr)
        self.assertEqual(protected.read_text(), 'do not replace')
        self.assertFalse((self.base / "work").exists())


if __name__ == "__main__":
    unittest.main()
