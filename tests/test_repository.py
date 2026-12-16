from pathlib import Path
import re
import subprocess
import unittest


ROOT = Path(__file__).resolve().parents[1]


class RepositoryTests(unittest.TestCase):
    def test_agent_rules_and_baseline(self):
        rules = (ROOT / "AGENTS.md").read_text(encoding="utf-8")
        self.assertIn("每次改动完成后，都必须创建一个对应的Git commit", rules)
        self.assertIn("必须编写或更新相关测试", rules)
        baseline = (ROOT / "docs/产品需求与实施指南.md").read_text(encoding="utf-8")
        self.assertIn("### 11.1", baseline)
        self.assertIn("## 12.", baseline)

    def test_local_markdown_links(self):
        for md in [*ROOT.glob("*.md"), *ROOT.glob("docs/*.md")]:
            for target in re.findall(r"\]\(([^)]+)\)", md.read_text(encoding="utf-8")):
                if "://" not in target and not target.startswith("#"):
                    self.assertTrue((md.parent / target.split("#")[0]).exists(), (md, target))

    def test_private_and_generated_files_ignored(self):
        if not (ROOT / ".git").exists():
            self.skipTest("Source archive without Git metadata")
        paths = ["models/weights.gguf", "runtime/tool.exe", "build/cache",
                 "sample.gguf.part", "config.local.json", ".env", "reading.db-wal",
                 "private/notes.md", "output/result.json", "query.log", "crash.dmp"]
        result = subprocess.run(["git", "check-ignore", "--no-index", "--", *paths],
                                capture_output=True,
                                cwd=ROOT, check=True, text=True)
        self.assertEqual(result.stdout.splitlines(), paths)
