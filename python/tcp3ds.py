"""Small client for the TCP3DS length-prefixed command protocol."""
import socket
import struct


class TCP3DS:
    def __init__(self, host: str, port: int = 4950, timeout: float = 5.0):
        self.sock = socket.create_connection((host, port), timeout=timeout)
        self.sock.settimeout(timeout)

    def close(self):
        self.sock.close()

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.close()

    def _read_exact(self, size: int) -> bytes:
        data = bytearray()
        while len(data) < size:
            chunk = self.sock.recv(size - len(data))
            if not chunk:
                raise ConnectionError("3DS closed the connection")
            data.extend(chunk)
        return bytes(data)

    def command(self, name: str, args: bytes = b"") -> bytes:
        request = name.encode("ascii") + b"\n" + args
        if len(request) > 4096:
            raise ValueError("request exceeds 4096 bytes")
        self.sock.sendall(struct.pack(">I", len(request)) + request)
        length = struct.unpack(">I", self._read_exact(4))[0]
        if length < 3 or length > 4099:
            raise ValueError(f"invalid response length: {length}")
        response = self._read_exact(length)
        status, body = response[:2], response[3:]
        if status != b"OK":
            raise RuntimeError(body.decode("utf-8", errors="replace"))
        return body

    def current_title_id(self) -> str:
        """Return the title ID of the newest running game process."""
        title_id = self.command("title.current").decode("ascii")
        if len(title_id) != 16 or any(c not in "0123456789abcdefABCDEF" for c in title_id):
            raise RuntimeError(f"could not identify a running game title: {title_id}")
        return title_id

    def running_titles(self) -> str:
        """Return process IDs and title IDs visible to the sysmodule."""
        return self.command("title.list").decode("ascii")

    def ar_execute(self, title_id: str, code_text: str) -> str:
        """Apply supported CTRPF Action Replay commands once to a running title."""
        self._validate_title_id(title_id)
        payload = title_id.encode("ascii") + b"\n" + code_text.encode("ascii")
        response = self.command("ar.exec", payload).decode("ascii")
        if not response.startswith("executed="):
            raise RuntimeError(response)
        return response

    @staticmethod
    def _validate_title_id(title_id: str):
        if len(title_id) != 16 or any(c not in "0123456789abcdefABCDEF" for c in title_id):
            raise ValueError("title_id must be exactly 16 hexadecimal characters")


if __name__ == "__main__":
    import argparse

    parser = argparse.ArgumentParser(description="TCP3DS sample client")
    parser.add_argument("host", help="3DS IP address")
    parser.add_argument("--port", type=int, default=4950)
    opts = parser.parse_args()
    with TCP3DS(opts.host, opts.port) as client:
        print("help:", client.command("help").decode())
        print("ping:", client.command("ping").decode())
        print("current title:", client.current_title_id())
