#!/usr/bin/env python3
"""linux_gate.py against made-up runs."""
import os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from linux_gate import decide


def job(conclusion, steps=True):
    return [{'name': 'linux', 'conclusion': conclusion, 'steps': [{}] if steps else []}]


class World:
    def __init__(self, **by):
        self.by = {int(k[1:]): v for k, v in by.items()}

    def jobs(self, run): return self.by.get(run, [])
    def number(self, run): return run
    def runs(self): return [{'id': n, 'run_number': n, 'event': 'workflow_dispatch'} for n in self.by]


fails = 0
def check(ok, what):
    global fails
    fails += not ok
    print('ok  ' if ok else 'FAIL', what)


check(decide(World(r9=job('success'), r10=job(None)), 10) == (True, 9), 'still running: the last finished one was green')
check(decide(World(r9=job('failure'), r10=job(None)), 10) == (False, 9), 'a red suite holds the next publishing')
check(decide(World(r9=job('failure'), r10=job('success')), 10) == (True, 10), 'this run\'s own green suite decides')
check(decide(World(r9=job('success'), r10=job('failure')), 10) == (False, 10), 'and so does its own red one')
check(decide(World(r8=job('success'), r9=job('cancelled'), r10=job(None)), 10) == (True, 8), 'a cancelled job says nothing')
check(decide(World(r8=job('success'), r9=job('failure', steps=False), r10=job(None)), 10) == (True, 8), 'nor does one that got no machine')
check(decide(World(r10=job(None), r11=job('failure')), 10) == (True, None), 'a later run does not decide')
print(f'{fails} failed')
sys.exit(fails > 0)
