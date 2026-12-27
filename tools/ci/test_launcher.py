"""Offline release checks for the shared Linux and Windows launcher profile."""
import json
import tomllib
import unittest

from public_files import ROOT
from release_policy import plan


class LauncherTest(unittest.TestCase):
    def setUp(self):
        raw = (ROOT / "recomplauncher.json").read_bytes()
        self.profile = json.loads(raw)

    def test_setup(self):
        self.assertNotIn("game", self.profile)
        self.assertNotIn("prepare", self.profile)
        self.assertEqual(self.profile["start"]["program"], ["HeadhunterRedemption", "HeadhunterRedemption.exe"])
        image, = self.profile["inputs"]
        self.assertEqual(image["role"], "game")
        self.assertEqual(image["destination"], "assets/Headhunter - Redemption.iso")
        self.assertEqual(image["check"], {"xdvdfs": "default.xbe"})
        self.assertNotIn("dumps", image)

    def test_settings(self):
        config, = self.profile["config"]
        self.assertEqual(config["file"], [{"path": "{data}/settings.toml"}])
        self.assertNotIn("always", config)
        keys = set()
        for row in self.profile["settings"]:
            defaults = row["defaults"]
            self.assertTrue(keys.isdisjoint(defaults))
            keys.update(defaults)
            if "slider" in row:
                slider = row["slider"]
                value = int(defaults[slider["key"]])
                self.assertLessEqual(slider["min"], value)
                self.assertLessEqual(value, slider["max"])
            else:
                choices = [choice["set"] for choice in row["choices"]]
                self.assertIn(defaults, choices)
                for choice in choices:
                    self.assertEqual(choice.keys(), defaults.keys())
                    for key, value in choice.items():
                        self.assertIn(key, tomllib.loads(f"{key} = {value}"))

    def test_backups_and_archives(self):
        self.assertEqual(set(self.profile["saves"]), {
            "{data}/hdd", "{data}/settings.toml"
        })
        outputs = plan("workflow_dispatch", "build-only", "", "0.8.0")
        self.assertIn("source", outputs["gnu_sources"])
        for os in ("linux", "windows"):
            self.assertNotIn("source", outputs[os + "_archive"])
