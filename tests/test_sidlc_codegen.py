#!/usr/bin/env python3
"""Smoke-test sidlc against checked-in rpc/*.sidl (no C++/flatc required for these checks)."""

import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SIDLC = ROOT / "sidl" / "sidlc.py"


def _run_sidlc(sidl_rel: str, out_dir: Path) -> None:
    sidl = ROOT / sidl_rel
    subprocess.run(
        [sys.executable, str(SIDLC), str(sidl), "--cpp-out", str(out_dir)],
        check=True,
        cwd=str(ROOT),
    )


class TestSidlcCodegen(unittest.TestCase):
    def test_echo_legacy_generates(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            out = Path(td)
            _run_sidlc("rpc/echo.sidl", out)
            text = (out / "IEchoService.gen.hpp").read_text(encoding="utf-8")
            self.assertIn("IEchoService.Echo", text)
            self.assertIn("register_method", text)
            self.assertIn("EchoReq", text)
            self.assertIn("IEchoServiceClientStub", text)

    def test_multi_demo_aggregate_generates(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            out = Path(td)
            _run_sidlc("rpc/multi_demo.sidl", out)
            text = (out / "IMultiDemoService.gen.hpp").read_text(encoding="utf-8")
            self.assertIn("IMultiDemoService_Combine_Request", text)
            self.assertIn("IMultiDemoService_Combine_Response", text)
            self.assertIn("CombineBuffer", text)
            self.assertIn("register_method", text)

    def test_my_service_generates(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            out = Path(td)
            _run_sidlc("rpc/my_service.sidl", out)
            text = (out / "IMyService.gen.hpp").read_text(encoding="utf-8")
            self.assertIn("IMyService", text)
            self.assertIn("Ping", text)

    def test_callback_and_work_generates(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            out = Path(td)
            _run_sidlc("rpc/ICallback.sidl", out)
            _run_sidlc("rpc/IWorkService.sidl", out)
            cb = (out / "ICallback.gen.hpp").read_text(encoding="utf-8")
            self.assertIn("ICallback.OnProgress", cb)
            self.assertIn("register_oneway_method", cb)
            self.assertIn("ICallbackClientStub", cb)
            self.assertIn("listen_ICallback", cb)
            self.assertIn("notify_ICallback_OnProgress", cb)
            work = (out / "IWorkService.gen.hpp").read_text(encoding="utf-8")
            self.assertIn("IWorkService.DoWork", work)
            self.assertIn("DoWorkBuffer", work)


if __name__ == "__main__":
    unittest.main(verbosity=2)
