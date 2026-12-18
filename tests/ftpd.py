#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""A small FTP server for Twenty20's tests (Python's standard library only).

    ftpd.py ROOT PORT [USER PASSWORD]

Serves ROOT as "/". Passive mode only. Commands: USER PASS SYST FEAT TYPE
PWD CWD CDUP MKD PASV SIZE REST STOR RETR NLST LIST DELE RNFR RNTO NOOP QUIT.
The greeting and FEAT are multi-line replies, as many servers send them.
With FTPD_DROP=N in the environment, every Nth upload or download is cut off
part-way (to test how the client copes). With FTPD_HANGUP=N, every Nth
upload is stored whole but the control connection is then closed with no
reply, as some servers and routers do to a connection that was quiet for a
long upload.
"""
import os
import socket
import socketserver
import sys
import threading

ROOT = os.path.abspath(sys.argv[1])
PORT = int(sys.argv[2])
USER = sys.argv[3] if len(sys.argv) > 3 else "t20"
PASSWORD = sys.argv[4] if len(sys.argv) > 4 else "secret"
DROP = int(os.environ.get("FTPD_DROP", "0"))
HANGUP = int(os.environ.get("FTPD_HANGUP", "0"))
hangups = [0]
count = [0]
lock = threading.Lock()


def drop_now():
    if not DROP:
        return False
    with lock:
        count[0] += 1
        return count[0] % DROP == 0


class Session(socketserver.StreamRequestHandler):
    def reply(self, text):
        self.wfile.write((text + "\r\n").encode("latin-1"))
        self.wfile.flush()

    def real(self, path):
        """The file system path for an FTP path, kept inside ROOT."""
        p = os.path.normpath(os.path.join(self.cwd, path)) if not path.startswith("/") \
            else os.path.normpath(path)
        p = "/" + p.lstrip("/")
        full = os.path.normpath(ROOT + p)
        if not (full == ROOT or full.startswith(ROOT + os.sep)):
            return None, None
        return p, full

    def data(self):
        if not self.pasv:
            return None
        self.pasv.settimeout(20)
        try:
            d, _ = self.pasv.accept()
        except OSError:
            d = None
        self.pasv.close()
        self.pasv = None
        return d

    def handle(self):
        self.cwd = "/"
        self.user = None
        self.logged = False
        self.pasv = None
        self.rest = 0
        self.rnfr = None
        self.reply("220-Twenty20 test server\r\n220 ready")
        while True:
            line = self.rfile.readline()
            if not line:
                break
            line = line.decode("latin-1").rstrip("\r\n")
            verb, _, arg = line.partition(" ")
            verb = verb.upper()
            if not self.logged and verb not in ("USER", "PASS", "QUIT", "FEAT", "SYST"):
                self.reply("530 log in first")
                continue
            try:
                if getattr(self, "c_" + verb, None) is None:
                    self.reply("502 not here")
                elif getattr(self, "c_" + verb)(arg) == "quit":
                    break
            except OSError as e:
                self.reply("550 %s" % e.strerror)
        if self.pasv:
            self.pasv.close()

    def c_USER(self, a):
        self.user = a
        self.reply("331 password please")

    def c_PASS(self, a):
        if self.user == USER and a == PASSWORD:
            self.logged = True
            self.reply("230 in")
        else:
            self.reply("530 wrong user or password")

    def c_SYST(self, a): self.reply("215 UNIX Type: L8")
    def c_FEAT(self, a): self.reply("211-Features:\r\n SIZE\r\n REST STREAM\r\n211 End")
    def c_NOOP(self, a): self.reply("200 ok")
    def c_PWD(self, a): self.reply('257 "%s"' % self.cwd)

    def c_QUIT(self, a):
        self.reply("221 bye")
        return "quit"

    def c_TYPE(self, a):
        self.reply("200 type %s" % a) if a.upper() in ("I", "A") else self.reply("504 no")

    def c_CWD(self, a):
        p, full = self.real(a)
        if full and os.path.isdir(full):
            self.cwd = p
            self.reply("250 ok")
        else:
            self.reply("550 no such directory")

    def c_CDUP(self, a): self.c_CWD("..")

    def c_MKD(self, a):
        p, full = self.real(a)
        if not full or os.path.exists(full):
            return self.reply("550 exists")
        os.mkdir(full)
        self.reply('257 "%s" made' % p)

    def c_PASV(self, a):
        if self.pasv:
            self.pasv.close()
        self.pasv = socket.socket()
        self.pasv.bind((self.request.getsockname()[0], 0))
        self.pasv.listen(1)
        h = self.request.getsockname()[0].replace(".", ",")
        port = self.pasv.getsockname()[1]
        self.reply("227 Entering Passive Mode (%s,%d,%d)" % (h, port >> 8, port & 255))

    def c_SIZE(self, a):
        p, full = self.real(a)
        if full and os.path.isfile(full):
            self.reply("213 %d" % os.path.getsize(full))
        else:
            self.reply("550 not a file")

    def c_REST(self, a):
        self.rest = int(a)
        self.reply("350 restarting at %d" % self.rest)

    def c_STOR(self, a):
        p, full = self.real(a)
        if not full:
            return self.reply("553 bad name")
        cut = drop_now()
        self.reply("150 send it")
        d = self.data()
        if not d:
            return self.reply("425 no data connection")
        got = 0
        with open(full, "wb") as f:
            while True:
                b = d.recv(65536)
                if not b:
                    break
                f.write(b)
                got += len(b)
                if cut and got > 1000:
                    break
        d.close()
        if HANGUP and not cut:
            with lock:
                hangups[0] += 1
                hang = hangups[0] % HANGUP == 0
            if hang:
                return "quit"                   # stored, but no reply
        self.reply("426 cut off (test)" if cut else "226 stored")

    def c_RETR(self, a):
        p, full = self.real(a)
        rest, self.rest = self.rest, 0
        if not full or not os.path.isfile(full):
            return self.reply("550 no such file")
        cut = drop_now()
        self.reply("150 here it comes")
        d = self.data()
        if not d:
            return self.reply("425 no data connection")
        sent = 0
        try:
            with open(full, "rb") as f:
                f.seek(rest)
                while True:
                    b = f.read(65536)
                    if not b:
                        break
                    if cut and sent + len(b) > 1000:
                        b = b[:1000]
                    d.sendall(b)
                    sent += len(b)
                    if cut and sent >= 1000:
                        break
        except OSError:
            d.close()
            return self.reply("426 the client closed the connection")
        d.close()
        self.reply("426 cut off (test)" if cut else "226 sent")

    def listing(self, a, long_form):
        p, full = self.real(a if a and not a.startswith("-") else ".")
        if not full or not os.path.isdir(full):
            return self.reply("550 no such directory")
        self.reply("150 list")
        d = self.data()
        if not d:
            return self.reply("425 no data connection")
        out = []
        for n in sorted(os.listdir(full)):
            if long_form:
                st = os.stat(os.path.join(full, n))
                kind = "d" if os.path.isdir(os.path.join(full, n)) else "-"
                out.append("%srw-r--r-- 1 t20 t20 %d Jan 1 2026 %s" % (kind, st.st_size, n))
            else:
                out.append(n)
        d.sendall(("".join(x + "\r\n" for x in out)).encode("latin-1"))
        d.close()
        self.reply("226 done")

    def c_NLST(self, a): self.listing(a, False)
    def c_LIST(self, a): self.listing(a, True)

    def c_DELE(self, a):
        p, full = self.real(a)
        if full and os.path.isfile(full):
            os.remove(full)
            self.reply("250 deleted")
        else:
            self.reply("550 no such file")

    def c_RNFR(self, a):
        p, full = self.real(a)
        if full and os.path.exists(full):
            self.rnfr = full
            self.reply("350 and to?")
        else:
            self.reply("550 no such file")

    def c_RNTO(self, a):
        p, full = self.real(a)
        if not self.rnfr or not full:
            return self.reply("503 RNFR first")
        os.replace(self.rnfr, full)
        self.rnfr = None
        self.reply("250 renamed")


class Server(socketserver.ThreadingTCPServer):
    allow_reuse_address = True
    daemon_threads = True


if __name__ == "__main__":
    os.makedirs(ROOT, exist_ok=True)
    with Server(("127.0.0.1" if len(sys.argv) < 6 else sys.argv[5], PORT), Session) as s:
        print("ftpd: serving %s on port %d" % (ROOT, PORT), flush=True)
        s.serve_forever()
