import unittest

import check_ci_needs as c

PUBLISH = '.publish:\n  stage: deploy\npublish-linux:\n  extends: .publish\n  needs: [linux]\nlinux:\n  tags: [x]\n'


class CiNeeds(unittest.TestCase):
    def test_needing_a_later_stage_is_named(self):
        got = c.check([PUBLISH + 'installed:\n  needs: [{ job: publish-linux, optional: true }]\n'])
        self.assertEqual(len(got), 1)
        self.assertIn('"installed" needs "publish-linux"', got[0])

    def test_the_same_stage_is_fine(self):
        self.assertEqual(c.check([PUBLISH + 'installed:\n  stage: deploy\n  needs: [{ job: publish-linux, optional: true }]\n']), [])


if __name__ == '__main__':
    unittest.main()
