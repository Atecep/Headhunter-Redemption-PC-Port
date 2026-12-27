"""Portable builds may stage only the approved, reachable configuration graph."""
from pathlib import Path
import tempfile
import unittest

from public_files import inputs


class PublicConfigTest(unittest.TestCase):
    def test_title(self):
        self.assertEqual(set(inputs()), {"public.toml", "bindings.toml", "patches.toml"})

    def test_nested_relative_includes(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp).resolve()
            (root / "nested").mkdir()
            (root / "public.toml").write_text('includes = ["nested/a.toml"]')
            (root / "nested/a.toml").write_text('includes = ["b.toml"]')
            (root / "nested/b.toml").write_text("value = 1")
            names = {"public.toml", "nested/a.toml", "nested/b.toml"}
            self.assertEqual(set(inputs(root, names)), names)
            for child in ("private.toml", "../public.toml", "a.toml"):
                with self.subTest(child=child), self.assertRaises(ValueError):
                    (root / "nested/b.toml").write_text(f'includes = ["{child}"]')
                    inputs(root, names)
