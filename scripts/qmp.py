#!/usr/bin/env python3
"""Host side of the guest control channel, and a tiny QMP client.

  scripts/qmp.py serve CTL_SOCK QMP_SOCK
      Bridge started by scripts/run-vm.sh. The guest writes one request per line to /dev/ttyS1
      (tests/guest/hostctl); each is executed over QMP and answered with one line, "OK <json>" or
      "ERR <message>". Requests:
          qom-set PROP JSON      qom-set on the accelerator (/machine/peripheral/mx)
          qom-get PROP           qom-get on the accelerator
          ping                   -> OK "pong"
  scripts/qmp.py cmd QMP_SOCK 'JSON'
      Send one QMP command and print the reply.
"""
import json
import socket
import sys
import time

DEV = "/machine/peripheral/mx"


def connect(path, timeout=60.0):
    deadline = time.time() + timeout
    while True:
        s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        try:
            s.connect(path)
            return s
        except OSError:
            s.close()
            if time.time() > deadline:
                raise
            time.sleep(0.1)


class Qmp:
    def __init__(self, path):
        self.sock = connect(path)
        self.f = self.sock.makefile("rw", encoding="utf-8", newline="\n")
        self._read()  # greeting
        self.execute("qmp_capabilities")

    def _read(self):
        while True:
            line = self.f.readline()
            if not line:
                raise EOFError("QMP closed")
            msg = json.loads(line)
            if "event" not in msg:
                return msg

    def execute(self, cmd, args=None):
        req = {"execute": cmd}
        if args is not None:
            req["arguments"] = args
        self.f.write(json.dumps(req) + "\n")
        self.f.flush()
        return self._read()


def handle(qmp, line):
    parts = line.split(None, 2)
    if not parts:
        return "ERR empty"
    op = parts[0]
    if op == "ping":
        return 'OK "pong"'
    if op == "qom-set" and len(parts) == 3:
        try:
            value = json.loads(parts[2])
        except ValueError:
            return "ERR bad json value"
        r = qmp.execute("qom-set", {"path": DEV, "property": parts[1], "value": value})
    elif op == "qom-get" and len(parts) == 2:
        r = qmp.execute("qom-get", {"path": DEV, "property": parts[1]})
    else:
        return "ERR unknown request"
    if "error" in r:
        return "ERR " + r["error"].get("desc", "?").replace("\n", " ")
    return "OK " + json.dumps(r.get("return"))


def serve(ctl_path, qmp_path):
    qmp = Qmp(qmp_path)
    ctl = connect(ctl_path)
    buf = b""
    while True:
        data = ctl.recv(4096)
        if not data:
            return
        buf += data
        while b"\n" in buf:
            raw, buf = buf.split(b"\n", 1)
            line = raw.decode("utf-8", "replace").strip("\r ")
            if not line:
                continue
            try:
                reply = handle(qmp, line)
            except (OSError, EOFError) as e:
                reply = "ERR " + str(e)
            print("hostctl: %s -> %s" % (line, reply), flush=True)
            ctl.sendall((reply + "\n").encode())


def main():
    if len(sys.argv) == 4 and sys.argv[1] == "serve":
        try:
            serve(sys.argv[2], sys.argv[3])
        except (OSError, EOFError):
            pass  # VM went away
    elif len(sys.argv) == 4 and sys.argv[1] == "cmd":
        req = json.loads(sys.argv[3])
        print(json.dumps(Qmp(sys.argv[2]).execute(req["execute"], req.get("arguments"))))
    else:
        sys.exit(__doc__)


if __name__ == "__main__":
    main()
