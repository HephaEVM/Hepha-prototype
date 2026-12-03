import contextlib
import csv
import io
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
import atexit

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / 'scripts'))
from result_output import ResultOutput, finish_geth, finish_evmone, read
GETH = REPO / 'geth'
TOP = next(iter(read(GETH / 'workloads/top20.json')))
OTHER = '0x' + '1' * 40


def save(path, data):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(data))


def lines(path, rows):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(''.join(json.dumps(r) + '\n' for r in rows))


class Outputs(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.base = Path(self.temp.name)
        self.targets = self.base / 'targets.json'
        save(self.targets, [{'hash': 'a', 'to': TOP}, {'hash': 'b', 'to': OTHER}])
        self.output = ResultOutput(self.base / 'result')
        self.work = self.output.work
        self.work.mkdir()
        atexit.unregister(self.output._failure_notice)

    def tearDown(self):
        self.temp.cleanup()

    def finish_geth(self, kind):
        with contextlib.redirect_stdout(io.StringIO()):
            finish_geth(self.output, GETH, kind, self.targets)
        self.assertEqual({p.name for p in self.output.root.iterdir()}, {'raw.jsonl', 'summary.json'})
        return read(self.output.root / 'summary.json')

    def test_fixed_medians_unchanged_and_diagnostics_compacted(self):
        save(self.work / 'exit.json', {'exitCode': 0})
        save(self.work / 'warm-validation.json', dict(status='complete', calls=2, rounds=2, iterations=1))
        save(self.work / 'plan.json', {'rounds': 2, 'command': ['replay']})
        rows = [{'phase': 'not-timed', 'lat_ns': 999999, 'unchanged': [1, 2]}]
        for h, v, he in [('a', [100, 300], [50, 150]), ('b', [1000, 1000], [900, 900])]:
            for method, values in [('vanilla-native', v), ('hepha', he)]:
                rows += [dict(phase='paper-timed', hash=h, mode=method, lat_ns=t) for t in values]
        lines(self.work / 'observations.jsonl', rows)
        (self.work / 'run.log').write_text('diagnostic log')
        (self.work / 'compiled').mkdir()
        result = self.finish_geth('fixed')
        self.assertAlmostEqual(result['groups']['All']['reductionPct'], 100*(1-1000/1200))
        actual = [json.loads(s)['data'] for s in (self.output.root / 'raw.jsonl').read_text().splitlines()
                  if json.loads(s)['kind'] == 'observation']
        self.assertEqual(actual, rows)
        self.assertFalse(self.work.exists())
        rendered = subprocess.check_output([sys.executable, GETH/'scripts/summarize.py', self.output.root], text=True)
        self.assertEqual(json.loads(rendered), result)

    def test_stream_pools_totals_not_percentages(self):
        for repeat, values in enumerate(((100, 80), (1000, 500))):
            for name, time in zip(('vanilla', 'hepha'), values):
                d = self.work / f'repeat-{repeat}' / name
                save(d/'exit.json', {'exitCode': 0})
                with (d/'transaction-runs.csv').open('w', newline='') as f:
                    w=csv.DictWriter(f,fieldnames=['tx_hash','to','block','loop_ns','extra_counter'])
                    w.writeheader();w.writerow(dict(tx_hash='a',to=TOP,block=23400001,loop_ns=time,extra_counter='42'))
        result = self.finish_geth('cold-stream')
        self.assertAlmostEqual(result['groups']['All']['reductionPct'], 100*(1-580/1100))
        self.assertEqual(len(result['repetitions']), 2)
        raw = [json.loads(s) for s in (self.output.root/'raw.jsonl').read_text().splitlines()]
        self.assertTrue(all(r['data']['extra_counter']=='42' for r in raw if r['kind']=='transaction'))
        self.assertIn('repeat-1/hepha/transaction-runs.csv', {r['source'] for r in raw})

    def test_cold_fixed_keeps_checkpoints_separate(self):
        parent=self.work/'repeat-0/hepha';save(parent/'exit.json', {'exitCode':0})
        for checkpoint,lat in [(0,100),(50,60)]:
            lines(parent/f'checkpoint-{checkpoint}'/'same-call-readiness.jsonl', [
                dict(hash='a', condition='native', checkpointBlock=0, latNS=100),
                dict(hash='a', condition='hepha', checkpointBlock=checkpoint, latNS=lat)])
        result=self.finish_geth('cold-fixed')
        self.assertEqual(result['groupsAtProcessedBlocks'],50)
        self.assertEqual(len(result['checkpoints']),2)
        self.assertAlmostEqual(result['groups']['All']['reductionPct'],40)

    def test_details_are_opt_in(self):
        self.output.keep_details=True
        original={'gas':123,'status':'validated'};save(self.work/'proof.json',original)
        (self.work/'run.log').write_text('diagnostics')
        with contextlib.redirect_stdout(io.StringIO()):
            self.output.finish({'status':'complete'}, [('validation',self.work/'proof.json')])
        self.assertEqual({p.name for p in self.output.root.iterdir()}, {'raw.jsonl','summary.json','details'})
        self.assertEqual(read(self.output.root/'details/proof.json'), original)

    def test_failed_packaging_preserves_originals(self):
        path=self.work/'observations.jsonl';path.write_text('{incomplete')
        with self.assertRaises(json.JSONDecodeError):
            self.output.finish({'status':'complete'}, [('observation',path)])
        self.assertTrue(path.exists())
        self.assertFalse((self.output.root/'summary.json').exists())
        self.assertFalse(self.output.finished)

    def test_failed_validation_does_not_publish_summary(self):
        save(self.work/'exit.json',{'exitCode':1})
        save(self.work/'warm-validation.json',{'status':'complete'})
        lines(self.work/'observations.jsonl',[])
        with self.assertRaises(subprocess.CalledProcessError), contextlib.redirect_stdout(io.StringIO()):
            finish_geth(self.output,GETH,'fixed',self.targets)
        self.assertTrue((self.work/'exit.json').exists())
        self.assertFalse((self.output.root/'summary.json').exists())

    def test_existing_directory_not_overwritten(self):
        (self.output.root/'user-file').write_text('keep')
        with self.assertRaises(FileExistsError):ResultOutput(self.output.root)
        self.assertEqual((self.output.root/'user-file').read_text(),'keep')

    def test_dry_run_with_profile_does_not_require_execution(self):
        save(self.work/'plan.json', {'command': ['replay', '--profile']})
        with contextlib.redirect_stdout(io.StringIO()):
            finish_geth(self.output, GETH, 'fixed', self.targets, dry_run=True, diagnostic=True)
        result=read(self.output.root/'summary.json')
        self.assertEqual(result['status'], 'dry-run')
        self.assertNotIn('validation', result)
        self.assertNotIn('groups', result)

    def test_evmone_repeated_totals_and_raw_completion(self):
        save(self.work/'protocol.json',{'scope':'EVM root only','repeats':2,'fastAnalysis':'both'})
        results=[]
        for repeat,(v,h) in enumerate(((100,80),(1000,500))):
            values={g:dict(vanillaNS=v,hephaNS=h,transactions=1) for g in ('Top20','Non-Top20','All')}
            results.append(dict(repeat=repeat,groups=values))
            for method in ('vanilla','hepha'):
                save(self.work/f'repeat-{repeat}'/method/'complete.json',{'complete':True,'binding_ns':123})
                lines(self.work/f'repeat-{repeat}'/method/'observations.jsonl',[{'ns':v if method=='vanilla' else h}])
        save(self.work/'summary.json',results)
        with contextlib.redirect_stdout(io.StringIO()):finish_evmone(self.output,'cold-stream')
        result=read(self.output.root/'summary.json')
        self.assertAlmostEqual(result['groups']['All']['reductionPct'],100*(1-580/1100))
        self.assertEqual(result['rawRecords']['completion'],4)
        self.assertEqual(result['settings']['fastAnalysis'],'both')


if __name__=='__main__':unittest.main()
