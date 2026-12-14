import os
import signal
import socket
import subprocess
import time
import unittest
from pathlib import Path

ROOT_DIR = Path(__file__).resolve().parent.parent
SERVER_BIN = ROOT_DIR / "server"
CLIENT_BIN = ROOT_DIR / "client"


def find_free_port():
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


class ChatClient:
    def __init__(self, port):
        self.sock = socket.create_connection(("127.0.0.1", port), timeout=3.0)
        self.sock.settimeout(0.5)
        self.buf = ""

    def send(self, text):
        self.sock.sendall(text.encode("utf-8"))

    def send_line(self, line):
        self.send(line + "\n")

    def read_until(self, needle, timeout=3.0):
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            if needle in self.buf:
                return self.buf
            try:
                chunk = self.sock.recv(4096)
                if not chunk:
                    break
                self.buf += chunk.decode("utf-8", errors="replace")
            except socket.timeout:
                continue
        raise AssertionError(f"Timed out waiting for {needle!r}. Buffer:\n{self.buf}")

    def drain(self, duration=0.2):
        deadline = time.monotonic() + duration
        while time.monotonic() < deadline:
            try:
                chunk = self.sock.recv(4096)
                if not chunk:
                    break
                self.buf += chunk.decode("utf-8", errors="replace")
            except socket.timeout:
                break
        return self.buf

    def clear(self):
        self.buf = ""

    def close(self):
        try:
            self.sock.close()
        except OSError:
            pass


class TestMultiRoomChatServer(unittest.TestCase):
    def setUp(self):
        if not SERVER_BIN.exists():
            self.fail(f"Server binary not found at {SERVER_BIN}. Run `make` first.")
        self.port = find_free_port()
        self.proc = subprocess.Popen(
            [str(SERVER_BIN), str(self.port)],
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
        )
        # Wait until server is listening.
        deadline = time.monotonic() + 3.0
        while time.monotonic() < deadline:
            try:
                with socket.create_connection(("127.0.0.1", self.port), timeout=0.2):
                    break
            except OSError:
                time.sleep(0.05)
        else:
            self.proc.kill()
            self.fail("Server did not start listening in time")
        self.clients = []

    def tearDown(self):
        for c in self.clients:
            c.close()
        if self.proc.poll() is None:
            self.proc.send_signal(signal.SIGINT)
            try:
                self.proc.wait(timeout=3.0)
            except subprocess.TimeoutExpired:
                self.proc.kill()
                self.proc.wait()
        if self.proc.stdout:
            self.proc.stdout.close()
        if self.proc.stderr:
            self.proc.stderr.close()

    def connect(self):
        client = ChatClient(self.port)
        self.clients.append(client)
        client.read_until("Welcome to Multi-Room Chat Server!")
        client.read_until("/quit")
        return client

    def test_nick_uniqueness_and_usage_errors(self):
        a = self.connect()
        b = self.connect()

        a.clear()
        a.send_line("/nick")
        a.read_until("[ERROR] Usage: /nick")

        a.clear()
        a.send_line("/nick alice")
        a.read_until("[SERVER] Nickname changed to alice.")

        b.clear()
        b.send_line("/nick alice")
        b.read_until("[ERROR] Nickname already exists.")

    def test_rooms_isolation_utf8_and_private_messages(self):
        a = self.connect()
        b = self.connect()
        c = self.connect()

        a.send_line("/nick alice")
        b.send_line("/nick bob")
        c.send_line("/nick charlie")
        a.read_until("changed to alice.")
        b.read_until("changed to bob.")
        c.read_until("changed to charlie.")

        # Alice and Bob join room dev; Charlie stays in lobby.
        a.send_line("/join dev")
        a.read_until("You joined room [dev].")
        b.send_line("/join dev")
        b.read_until("You joined room [dev].")
        a.read_until("bob has joined room [dev].")

        # Check /list includes user counts and /who shows room members.
        a.clear()
        a.send_line("/list")
        out = a.read_until("- dev (2 users)")
        self.assertIn("- lobby (1 user)", out)

        a.clear()
        a.send_line("/who")
        who_out = a.read_until("- bob")
        self.assertIn("- alice", who_out)
        self.assertNotIn("charlie", who_out)

        # UTF-8 room message reaches Bob but NOT Charlie.
        b.clear()
        c.clear()
        a.send_line("Xin chào dev room!")
        b.read_until("[dev][alice]: Xin chào dev room!")
        self.assertNotIn("Xin chào", c.drain(0.25))

        # Private message reaches Charlie across rooms.
        c.clear()
        a.clear()
        a.send_line("/msg charlie secret hello")
        c.read_until("[Private from alice]: secret hello")
        a.read_until("[SERVER] Private message sent to charlie.")

        # Leaving notifies remaining room members.
        a.clear()
        b.send_line("/leave")
        b.read_until("You returned to lobby.")
        a.read_until("bob has left room [dev].")

    def test_tcp_stream_framing_multiple_commands_in_one_packet(self):
        a = self.connect()
        a.clear()
        a.send("/nick dave\n/join ops\n/who\n")
        out = a.read_until("- dave")
        self.assertIn("Nickname changed to dave.", out)
        self.assertIn("You joined room [ops].", out)
        self.assertIn("Users in room [ops]:", out)

    def test_server_survives_abrupt_disconnect_without_sigpipe_crash(self):
        a = self.connect()
        b = self.connect()
        a.send_line("/nick eve")
        b.send_line("/nick frank")
        a.read_until("changed to eve.")
        b.read_until("changed to frank.")

        # Abruptly close Bob's socket, then Alice broadcasts repeatedly.
        b.close()
        a.read_until("frank has disconnected.")
        a.send_line("still alive after disconnect")
        a.clear()
        a.send_line("/help")
        a.read_until("/quit")
        self.assertIsNone(self.proc.poll(), "Server crashed unexpectedly")

    def test_graceful_sigint_shutdown_exit_code_zero(self):
        a = self.connect()
        self.proc.send_signal(signal.SIGINT)
        exit_code = self.proc.wait(timeout=3.0)
        self.assertEqual(exit_code, 0)
        a.close()

    def test_client_binary_local_validation_and_quit(self):
        if not CLIENT_BIN.exists():
            self.fail(f"Client binary not found at {CLIENT_BIN}. Run `make` first.")
        result = subprocess.run(
            [str(CLIENT_BIN), "127.0.0.1", str(self.port)],
            input="/nick\n/nick cliuser\n/quit\n",
            text=True,
            capture_output=True,
            timeout=5.0,
            check=False,
        )
        self.assertEqual(result.returncode, 0, msg=result.stderr)
        self.assertIn("[CLIENT] Invalid command. Usage: /nick", result.stdout)
        self.assertIn("[SERVER] Nickname changed to cliuser.", result.stdout)
        self.assertIn("[SERVER] Goodbye!", result.stdout)


if __name__ == "__main__":
    unittest.main()
