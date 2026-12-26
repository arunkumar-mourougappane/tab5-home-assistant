import json
import os
import tempfile
import unittest

import longrun

CFG = {"serial_port": "/dev/null", "baud": 115200, "ssh_host": "my-nas", "docker_bin": "/opt/docker/bin/docker", "container": "homeassistant",
       "log_dir": "~/x", "max_stop_s": 300, "max_hours": 4}


class Marker(unittest.TestCase):
    def test_a_restart_marker(self):
        line = "[ 675.1][I][ledger] LONGRUN cycle=3 kind=stop180 stop_s=180 action=RESTART"
        self.assertEqual(longrun.parse_marker(line), (3, "stop180", 180))

    def test_other_lines_are_not_markers(self):
        for line in ("LONGRUN cycle=3 start", "LONGRUN cycle=3 after live=1", "[I][live] heap long go internal 219 KB", ""):
            self.assertIsNone(longrun.parse_marker(line))

    def test_complete_line(self):
        self.assertTrue(longrun.DONE.search("LONGRUN complete cycles=12"))


class Command(unittest.TestCase):
    def test_restart_is_one_docker_call(self):
        self.assertEqual(longrun.remote_command(CFG, 0), "/opt/docker/bin/docker restart homeassistant")

    def test_stop_is_scheduled_on_the_nas_and_detached(self):
        c = longrun.remote_command(CFG, 60)
        self.assertTrue(c.startswith("nohup sh -c "))
        self.assertTrue(c.endswith(">/dev/null 2>&1 &"))
        self.assertIn("stop homeassistant; sleep 60; /opt/docker/bin/docker start homeassistant", c)   # start comes after the stop, in the same command

    def test_a_stop_over_the_cap_is_refused(self):
        with self.assertRaises(ValueError):
            longrun.remote_command(CFG, 301)

    def test_odd_names_are_quoted_not_run(self):
        cfg = dict(CFG, docker_bin="docker; rm -rf /")
        self.assertIn("'docker; rm -rf /'", longrun.remote_command(cfg, 0))


class Config(unittest.TestCase):
    def write(self, d):
        f = tempfile.NamedTemporaryFile("w", suffix=".json", delete=False)
        json.dump(d, f)
        f.close()
        self.addCleanup(os.unlink, f.name)
        return f.name

    def test_loads_and_expands_home(self):
        cfg = longrun.load_config(self.write(CFG))
        self.assertFalse(cfg["log_dir"].startswith("~"))

    def test_missing_key_stops(self):
        d = dict(CFG)
        del d["container"]
        with self.assertRaises(SystemExit):
            longrun.load_config(self.write(d))

    def test_a_container_name_with_a_space_stops(self):
        with self.assertRaises(SystemExit):
            longrun.load_config(self.write(dict(CFG, container="home assistant; x")))

    def test_the_example_config_is_complete(self):
        here = os.path.dirname(os.path.abspath(__file__))
        with open(os.path.join(here, "longrun.example.json")) as f:
            ex = json.load(f)
        for k in longrun.KEYS:
            self.assertIn(k, ex)


class Summary(unittest.TestCase):
    def test_reads_heap_lines(self):
        with tempfile.NamedTemporaryFile("w", suffix=".log", delete=False) as f:
            f.write("[1][I][live] heap long pre          internal    221 KB (min 189, largest block 89), PSRAM 1 of 2 KB free\n")
            f.write("[2][I][live] heap soak              internal    219 KB (min 189, largest block 89), PSRAM 1 of 2 KB free\n")
        self.addCleanup(os.unlink, f.name)
        longrun.summary(f.name)   # prints; must not raise


if __name__ == "__main__":
    unittest.main()
