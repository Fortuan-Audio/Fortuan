import io
import json
from pathlib import Path
import runpy
import sys
import tempfile
import unittest
from unittest.mock import patch
from urllib.error import URLError


class CollectTest(unittest.TestCase):
    def setUp(self):
        work = tempfile.TemporaryDirectory(dir=Path(__file__).resolve().parent)
        self.addCleanup(work.cleanup)
        self.out = Path(work.name)
        self.now = 1000
        self.pipeline = "running"
        self.github_available = True
        self.gitlab_jobs_available = True

    def reply(self, request, timeout):
        url = request.full_url
        if "/pipelines?" in url:
            data = [{"id": 1, "status": self.pipeline}]
        elif "/pipelines/1/jobs" in url:
            if not self.gitlab_jobs_available:
                raise URLError("unavailable")
            data = [{"name": "Linux build", "status": self.pipeline}]
        elif "/actions/runs?" in url:
            if not self.github_available:
                raise URLError("unavailable")
            data = {"workflow_runs": []}
        elif "/releases?" in url:
            data = []
        else:
            data = {"channel-map": []}
        return io.BytesIO(json.dumps(data).encode())

    def collect(self):
        script = Path(__file__).with_name("collect.py")
        with patch.object(sys, "argv", [str(script), str(self.out)]), \
             patch("time.time", return_value=self.now), \
             patch("urllib.request.urlopen", side_effect=self.reply):
            runpy.run_path(str(script), run_name="__main__")
        return json.loads((self.out / "status.json").read_text())

    def test_completed_pipeline_refreshes_its_jobs(self):
        self.assertEqual(self.collect()["jobs"][0]["state"], "running")
        self.now += 60
        self.pipeline = "success"
        status = self.collect()
        self.assertEqual(status["jobs"][0]["state"], "success")
        self.assertEqual(status["nodes"]["gitlab-free"]["note"], "Last run passed.")

    def test_cached_outage_is_reported_until_recovery(self):
        self.assertEqual(self.collect()["unreachable"], [])
        self.now += 180
        self.github_available = False
        self.assertEqual(self.collect()["unreachable"], ["api.github.com"])
        self.now += 60
        self.assertEqual(self.collect()["unreachable"], ["api.github.com"])
        self.now += 120
        self.github_available = True
        self.assertEqual(self.collect()["unreachable"], [])

    def test_completed_jobs_retry_promptly_after_failed_refresh(self):
        self.pipeline = "success"
        jobs = self.collect()["jobs"]
        self.assertEqual(jobs[0]["state"], "success")

        self.now += 86400
        self.gitlab_jobs_available = False
        status = self.collect()
        self.assertEqual(status["jobs"], jobs)
        self.assertEqual(status["unreachable"], ["gitlab.com"])

        self.gitlab_jobs_available = True
        self.now += 30
        self.assertEqual(self.collect()["unreachable"], ["gitlab.com"])
        self.now += 30
        self.assertEqual(self.collect()["unreachable"], [])


if __name__ == "__main__":
    unittest.main()
