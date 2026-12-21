#!/usr/bin/env python3
"""Rules for the GitHub workflows (.github/workflows/, .github/actions/): cost, safety and the required check.

The workflows are read as text (no YAML library needed). They cannot be run here: that only happens on GitHub.
What these tests pin:

  * cost: the per-PR CI (ci.yml), the fuzz job and extended.yml run only on the cheapest runner (Linux ARM64);
    nothing runs on Windows or macOS runners (they cost two and ten times as much), and release.yml stays on
    Linux x86-64 (the signed release is built where its toolchain pins were made);
  * safety: no self-hosted runner, no `pull_request_target`, every job has a
    timeout, and the default token is read-only;
  * the required check: ci.yml ends in one `CI passed` job that waits for every other job and still runs when
    one fails, and docs/releasing.md names it.
"""

import re
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
GITHUB = REPO_ROOT / ".github"
WORKFLOWS = GITHUB / "workflows"

CHEAP_RUNNER = "ubuntu-24.04-arm"
REQUIRED_CHECK = "CI passed"
# Where each workflow may run: Linux only.
ALLOWED_RUNNERS = {
    "ci.yml": {CHEAP_RUNNER},
    "fuzz.yml": {CHEAP_RUNNER},
    "extended.yml": {CHEAP_RUNNER},
    "release.yml": {"ubuntu-latest", CHEAP_RUNNER},
}
# The only per-PR job that cannot run on the cheap runner: the emscripten image has no arm64 build.
X86_EXCEPTIONS = {("ci.yml", "site"): "ubuntu-24.04"}


def jobs(text):
    """{job id: its text} for the top-level `jobs:` block of a workflow."""
    block = text.split("\njobs:\n", 1)[1]
    parts = re.split(r"^  ([A-Za-z0-9_-]+):\n", block, flags=re.MULTILINE)
    return {parts[i]: parts[i + 1] for i in range(1, len(parts), 2)}


def own_lines(body):
    """The lines with comments removed."""
    return [line for line in body.splitlines() if not line.lstrip().startswith("#")]


def job_field(body, field):
    """The value of a job-level `    field: value` line (4-space indent), or None."""
    for line in own_lines(body):
        match = re.match(rf"    {field}:\s*(.*)$", line)
        if match:
            return match.group(1).strip()
    return None


def read(path):
    return path.read_text(encoding="utf-8")


class Workflows(unittest.TestCase):
    def all_jobs(self):
        found = {}
        for path in sorted(WORKFLOWS.glob("*.yml")):
            for job_id, body in jobs(read(path)).items():
                found[(path.name, job_id)] = body
        return found

    def test_the_parser_finds_the_workflows(self):
        """If this ever fails, the parser (not the workflows) is what broke."""
        names = {workflow for workflow, _ in self.all_jobs()}
        self.assertEqual(set(ALLOWED_RUNNERS), names)

    def test_no_self_hosted_runner_and_no_pull_request_target(self):
        for path in sorted(WORKFLOWS.glob("*.yml")):
            text = "\n".join(own_lines(read(path)))
            self.assertNotIn("self-hosted", text, path.name)
            self.assertNotIn("pull_request_target", text, path.name)

    def test_every_job_runs_on_an_allowed_runner(self):
        for (workflow, job_id), body in self.all_jobs().items():
            runner = job_field(body, "runs-on")
            self.assertIsNotNone(
                runner, f"{workflow}:{job_id} has no literal runs-on (a matrix expression is not allowed)"
            )
            allowed = (
                {X86_EXCEPTIONS[(workflow, job_id)]}
                if (workflow, job_id) in X86_EXCEPTIONS
                else ALLOWED_RUNNERS[workflow]
            )
            self.assertIn(runner, allowed, f"{workflow}:{job_id} runs on {runner}")

    def test_only_the_changes_job_keeps_the_checkout_credentials(self):
        """`changes` fetches the previous tip of master with them (read-only token); no other job needs them.
        actions/checkout persists them unless told not to, so every other checkout must say `false` itself."""
        for (workflow, job_id), body in self.all_jobs().items():
            text = "\n".join(own_lines(body))
            checkouts = text.count("uses: actions/checkout@")
            wanted = "true" if (workflow, job_id) == ("ci.yml", "changes") else "false"
            other = "false" if wanted == "true" else "true"
            self.assertEqual(checkouts, text.count(f"persist-credentials: {wanted}"), f"{workflow}:{job_id}")
            self.assertNotIn(f"persist-credentials: {other}", text, f"{workflow}:{job_id}")

    def test_every_job_has_a_timeout(self):
        for (workflow, job_id), body in self.all_jobs().items():
            self.assertIsNotNone(job_field(body, "timeout-minutes"), f"{workflow}:{job_id}")

    def test_every_workflow_token_is_read_only_by_default(self):
        for path in sorted(WORKFLOWS.glob("*.yml")):
            text = read(path)
            self.assertRegex(text, r"(?m)^permissions:\n  contents: read\n", path.name)

    def test_local_actions_exist(self):
        for path in sorted(WORKFLOWS.glob("*.yml")):
            for name in re.findall(r"uses:\s*\./(\.github/actions/[A-Za-z0-9_-]+)", read(path)):
                self.assertTrue((REPO_ROOT / name / "action.yml").is_file(), f"{path.name}: {name}")

    def test_pull_requests_do_not_save_caches_under_a_branch_key(self):
        """A pull request's cache is unreadable by other branches and crowds the 10 GB limit: every explicit
        cache save is limited to master (actions/cache/save, `if: ... refs/heads/master`)."""
        for path in sorted(WORKFLOWS.glob("ci.yml")):
            lines = own_lines(read(path))
            for i, line in enumerate(lines):
                if "actions/cache/save@" in line:
                    window = "\n".join(lines[max(0, i - 4) : i + 1])
                    self.assertIn("refs/heads/master", window, f"{path.name}: {line.strip()}")


class RequiredCheck(unittest.TestCase):
    def setUp(self):
        self.ci = jobs(read(WORKFLOWS / "ci.yml"))

    def test_the_aggregate_job_is_named_as_the_required_check(self):
        self.assertEqual(REQUIRED_CHECK, job_field(self.ci["ci"], "name"))

    def test_the_aggregate_job_runs_even_when_a_job_fails_and_waits_for_all_of_them(self):
        body = self.ci["ci"]
        self.assertEqual("always()", job_field(body, "if"))
        needs = job_field(body, "needs") or ""
        listed = set(re.findall(r"[A-Za-z0-9_-]+", needs.strip("[]")))
        self.assertEqual(set(self.ci) - {"ci"}, listed, "`CI passed` must need every other job in ci.yml")
        self.assertIn("failure", body)
        self.assertIn("cancelled", body)

    def test_no_other_job_in_ci_yml_carries_a_required_name(self):
        names = [job_field(body, "name") for job_id, body in self.ci.items() if job_id != "ci"]
        self.assertNotIn(REQUIRED_CHECK, names)

    def test_the_docs_name_the_required_check(self):
        releasing = read(REPO_ROOT / "docs" / "releasing.md")
        self.assertIn(f"`{REQUIRED_CHECK}`", releasing)


if __name__ == "__main__":
    unittest.main()
