#!/usr/bin/env python3
"""catalog.json holds every sentence of dial_tips.json (a generator or a merge conflict can drop them)."""
import os, subprocess, sys
ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))
sys.exit(subprocess.run([sys.executable, os.path.join(ROOT, 'tools/native-lab/dial_tips.py'), '--check']).returncode)
