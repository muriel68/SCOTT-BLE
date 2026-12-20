"""Compile the real preview lifecycle against bounded IDF/RTOS fakes; no hardware."""
import os
from pathlib import Path
import re
import subprocess
import tempfile
import unittest

PROJECT = Path(__file__).resolve().parents[1]

class SlotServiceLifecycle(unittest.TestCase):
    def test_real_slot_service_lifecycle(self):
        source = (PROJECT / "main/scott_slot_ble.c").read_text()
        # Replace platform headers only. Production lifecycle and worker functions are unchanged.
        source = re.sub(r'^#include "[^"\n]+"\n', '', source, flags=re.M)
        for forbidden in ("scott_manual_command(", "scott_manual_next(", "cdc_acm_", "scott_parameter_request"):
            self.assertNotIn(forbidden, source)
        public = ""
        with tempfile.TemporaryDirectory(prefix="scott-slot-service-") as tmp:
            root = Path(tmp)
            unit = root / "test.c"
            unit.write_text(((PROJECT / "tests/slot_service_fakes.h").read_text() + "\n" + public + '\n#include "scott_eq_catalog.h"\n#include "scott_link.h"\n' + source + "\n" + (PROJECT / "tests/slot_service_cases.h").read_text()).replace("#pragma once", ""))
            exe = root / "slot-service.exe"
            compiler = os.environ.get("CC", "cc")
            if Path(compiler).name.lower() in ("cl", "cl.exe"):
                args = [compiler, "/nologo", "/std:c11", "/experimental:c11atomics", "/I" + str(PROJECT / "core"), "/I" + str(PROJECT / "main"), str(unit), str(PROJECT / "core/scott_link.c"), str(PROJECT / "core/scott_manual.c"), str(PROJECT / "core/scott_slot.c"), str(PROJECT / "core/scott_live.c"), str(PROJECT / "core/scott_capture.c"), str(PROJECT / "core/scott_pcm.c"), "/Fe:" + str(exe), "/Fo:" + str(root) + os.sep]
            else:
                args = [compiler, "-std=c11", "-Wall", "-Wextra", "-Werror", "-Wno-unused-variable", "-I", str(PROJECT / "core"), "-I", str(PROJECT / "main"), str(unit), str(PROJECT / "core/scott_link.c"), str(PROJECT / "core/scott_manual.c"), str(PROJECT / "core/scott_slot.c"), str(PROJECT / "core/scott_live.c"), str(PROJECT / "core/scott_capture.c"), str(PROJECT / "core/scott_pcm.c"), "-lm", "-o", str(exe)]
            subprocess.run(args, check=True)
            subprocess.run([str(exe)], check=True)
            # The default/readonly image must reject selectors; the explicit bench image admits them.
            flag = "/DCONFIG_SCOTT_TEN_BAND_BENCH_WRITES=1" if Path(compiler).name.lower() in ("cl", "cl.exe") else "-DCONFIG_SCOTT_TEN_BAND_BENCH_WRITES=1"
            subprocess.run([args[0], flag, *args[1:]], check=True)
            subprocess.run([str(exe)], check=True)

if __name__ == "__main__":
    unittest.main()
