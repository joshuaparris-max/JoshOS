"""An idle speculative connection must not block real browser requests."""
import importlib.machinery
import importlib.util
from pathlib import Path
import socket
import threading
import unittest
from urllib.request import urlopen

PATH = Path(__file__).resolve().parents[1] / 'iso/wayland/usr/local/lib/josh-os/firefox-test'
LOADER = importlib.machinery.SourceFileLoader('firefox_probe', str(PATH))
SPEC = importlib.util.spec_from_loader(LOADER.name, LOADER)
MODULE = importlib.util.module_from_spec(SPEC)
LOADER.exec_module(MODULE)


class ProbeTests(unittest.TestCase):
    def test_idle_connection_and_result(self):
        with MODULE.ProbeServer(('127.0.0.1', 0)) as server:
            thread = threading.Thread(target=server.serve_forever, kwargs={'poll_interval': 0.05}, daemon=True)
            thread.start()
            try:
                address = server.server_address
                with socket.create_connection(address, timeout=2):
                    # The first socket sends no HTTP bytes. A separate
                    # connection must still receive the genuine canvas probe.
                    base = f'http://{address[0]}:{address[1]}'
                    with urlopen(base + '/', timeout=2) as reply:
                        self.assertIn(b'localStorage', reply.read())
                    self.assertFalse(server.ready.is_set())
                    with urlopen(base + '/result/fresh', timeout=2) as reply:
                        self.assertEqual(reply.status, 204)
                    self.assertTrue(server.ready.wait(1))
                    self.assertEqual(server.result, 'fresh')
            finally:
                server.shutdown()
                thread.join(timeout=2)


if __name__ == '__main__':
    unittest.main()
