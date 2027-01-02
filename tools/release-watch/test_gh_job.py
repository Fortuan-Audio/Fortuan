import glob, re, unittest
from pathlib import Path

import gh_job

ROOT = Path(__file__).resolve().parents[2]


class Jobs(unittest.TestCase):
    def test_every_job_gitlab_runs_this_way_can_be_read(self):
        asked = re.findall(r'GH_JOB: ([\w.-]+\.yml) ([\w-]+)', (ROOT / '.gitlab-ci.yml').read_text(encoding='utf-8'))
        self.assertTrue(asked)
        for workflow, job in asked:
            try:
                import yaml  # noqa: F401  (the GitLab jobs install it)
            except ImportError:
                self.assertIn(f'\n  {job}:\n', (ROOT / '.github/workflows' / workflow).read_text(encoding='utf-8'))
            else:
                self.assertTrue(gh_job.steps((ROOT / '.github/workflows' / workflow).read_text(encoding='utf-8'), job))


if __name__ == '__main__':
    unittest.main()
