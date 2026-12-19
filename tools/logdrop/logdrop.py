#!/usr/bin/env python3
"""PKP2NX log drop: a small HTTPS receiver for log reports, and the client
side that packs and sends them. Python standard library only.

Phase 1 is private: the receiver listens on the home network only, behind
its own certificate authority and an upload token, and nothing is sent unless
a console or PC was given logs.ini and logs-ca.der by `prepare`.

usage:
  logdrop.py prepare --address LAN_IP --state DIR
        make DIR/tls (CA + server certificate for that address), DIR/token,
        and DIR/client/{logs.ini,logs-ca.der} for consoles and PCs
  logdrop.py serve --state DIR --bind ADDR [--port 8444] [--allow NET ...]
        receive reports into DIR/inbox/<id>/ (default: private 10/8 network)
  logdrop.py send FOLDER --config DIR
        pack FOLDER (as made by sdftp.py pull-logs) and send it; prints the id
  logdrop.py check-bundle FILE
        parse a bundle and list its files (used by the native test)

Bundle (PKPLOGS1): header lines "key=value" ending with an empty line, then
for each file "=== <name> <size>\\n" and exactly <size> bytes. Names are one
or two plain parts ("last.log", "pokopia/last.log").
"""
import argparse
import datetime
import hashlib
import hmac
import http.server
import ipaddress
import os
from pathlib import Path
import re
import secrets
import ssl
import subprocess
import sys
import threading
import urllib.request

MAGIC = b"PKPLOGS1"
MAX_BODY = 8 * 1024 * 1024
MAX_FILE = 2 * 1024 * 1024
HEADER_KEYS = ("source", "version", "fw", "game", "note")
PART = r"[A-Za-z0-9_][A-Za-z0-9._-]{0,95}"
NAME = re.compile(PART + "(/" + PART + ")?")
VALUE = re.compile(r"[ -~]{0,64}")
PORT = 8444


class BundleError(ValueError):
    pass


def need(ok, why):
    if not ok:
        raise BundleError(why)


def safe_name(name):
    need(NAME.fullmatch(name) is not None and ".." not in name
         and name.split("/")[0].lower() != "meta.txt" and name.endswith((".log", ".txt")), "bad file name")
    return name


def parse(body):
    """Returns (header dict, [(name, bytes)]). Raises BundleError."""
    need(len(body) <= MAX_BODY, "too large")
    end = body.find(b"\n\n")
    need(body.startswith(MAGIC + b"\n") and end > 0, "not a PKPLOGS1 bundle")
    header = {}
    for line in body[len(MAGIC) + 1:end].split(b"\n"):
        key, sep, value = line.decode("ascii", "replace").partition("=")
        need(sep and key in HEADER_KEYS and key not in header and VALUE.fullmatch(value),
             "bad header line")
        header[key] = value
    need(header.get("source") in ("switch", "desktop"), "bad source")
    files, pos, seen = [], end + 2, set()
    while pos < len(body):
        nl = body.find(b"\n", pos, pos + 224)
        need(nl > 0, "bad file line")
        parts = body[pos:nl].decode("ascii", "replace").split(" ")
        need(len(parts) == 3 and parts[0] == "===" and parts[2].isdigit()
             and len(parts[2]) <= 8, "bad file line")
        name, size = safe_name(parts[1]), int(parts[2])
        need(name not in seen and size <= MAX_FILE and nl + 1 + size <= len(body), "bad file size")
        seen.add(name)
        files.append((name, body[nl + 1:nl + 1 + size]))
        pos = nl + 1 + size
    need(files and not seen.intersection(n.split("/")[0] for n in seen if "/" in n),
         "empty or conflicting report")
    return header, files


def build(header, files, cap=MAX_BODY - 65536):
    """files: [(name, bytes)], newest first. Large files keep their tail; files
    that no longer fit are left out."""
    out = bytearray(MAGIC + b"\n")
    for key in HEADER_KEYS:
        if key in header:
            value = re.sub(r"[^ -~]", "?", str(header[key]))[:64]
            out += ("%s=%s\n" % (key, value)).encode()
    out += b"\n"
    for name, data in files:
        data = data[-MAX_FILE:]
        line = ("=== %s %d\n" % (safe_name(name), len(data))).encode()
        if len(out) + len(line) + len(data) > cap:
            continue
        out += line + data
    return bytes(out)


def pack_folder(folder):
    """A pull-logs folder as bundle files: one folder level kept, deeper parts
    joined with '_', newest first."""
    folder = Path(folder)
    found = []
    for path in folder.rglob("*"):
        if (not path.is_file() or path.is_symlink() or path.suffix not in (".log", ".txt")
                or path.name in ("drawdump.txt", "meta.txt") or not path.stat().st_size):
            continue
        rel = path.relative_to(folder).parts
        clean = [re.sub(r"[^A-Za-z0-9._-]", "_", p).lstrip(".-") or "_" for p in rel]
        name = clean[0] if len(clean) == 1 else clean[0] + "/" + "_".join(clean[1:])
        found.append((path.stat().st_mtime, name[:190], path))
    found.sort(key=lambda t: -t[0])
    names, files = set(), []
    remaining = MAX_BODY
    for _, name, path in found:
        name = "/".join(part[:96] for part in name.split("/", 1))
        if name in names or not NAME.fullmatch(name) or ".." in name:
            continue
        names.add(name)
        with path.open("rb") as f:
            size = path.stat().st_size
            count = min(MAX_FILE, size)
            if count + len(name) + 16 > remaining:
                continue
            remaining -= count + len(name) + 16
            f.seek(size - count)
            files.append((name, f.read(count)))
    return files


def read_config(folder):
    folder = Path(folder)
    conf = {}
    for line in (folder / "logs.ini").read_text().splitlines():
        key, sep, value = line.strip().partition("=")
        if sep:
            conf[key.strip()] = value.strip()
    need(conf.get("log_url", "").startswith("https://") and conf.get("log_token"),
         "logs.ini needs log_url and log_token")
    return conf["log_url"], conf["log_token"], folder / "logs-ca.der"


def send(body, url, token, ca_der, timeout=60):
    match = re.fullmatch(r"https://([0-9.]+):8444/", url)
    need(match and (match[1] == "127.0.0.1" or match[1].startswith("10.")), "invalid log server")
    ipaddress.IPv4Address(match[1])
    need(re.fullmatch("[a-f0-9]{48}", token), "invalid log token")
    ctx = ssl.create_default_context(cadata=Path(ca_der).read_bytes())
    req = urllib.request.Request(url.rstrip("/") + "/v1/logs", data=body, method="POST",
                                 headers={"Content-Type": "application/octet-stream",
                                          "X-PKP-Token": token})
    class NoRedirect(urllib.request.HTTPRedirectHandler):
        def redirect_request(self, *args):
            return None

    client = urllib.request.build_opener(urllib.request.ProxyHandler({}), NoRedirect(),
                                         urllib.request.HTTPSHandler(context=ctx))
    with client.open(req, timeout=timeout) as r:
        text = r.read(256).decode("ascii", "replace").strip()
    need(text.startswith("ok "), "unexpected answer: " + text[:80])
    return text[3:]


# ---------------------------------------------------------------- receiver

def report_id(header):
    stamp = datetime.datetime.now().strftime("%Y%m%d-%H%M%S")
    version = re.sub(r"[^A-Za-z0-9.]", "", header.get("version", ""))[:24] or "unknown"
    return "%s-%s-%s-%s" % (stamp, header["source"], version, secrets.token_hex(2))


def store(inbox, header, files, peer):
    rid = report_id(header)
    tmp = Path(inbox) / ("." + rid)
    tmp.mkdir(mode=0o700, parents=True)
    lines = ["%s=%s" % kv for kv in header.items()]
    lines += ["peer=" + peer, "received=" + datetime.datetime.now().isoformat(timespec="seconds"),
              "files=%d" % len(files)]
    for name, data in files:
        target = tmp.joinpath(*name.split("/"))
        target.parent.mkdir(exist_ok=True)
        target.write_bytes(data)
        lines.append("file=%s %d %s" % (name, len(data), hashlib.sha256(data).hexdigest()[:16]))
    (tmp / "meta.txt").write_text("\n".join(lines) + "\n")
    tmp.rename(Path(inbox) / rid)
    return rid


def handler(state, token, nets):
    inbox = Path(state) / "inbox"

    class Handler(http.server.BaseHTTPRequestHandler):
        timeout = 30
        server_version = "pkp-logdrop"
        sys_version = ""

        def answer(self, code, text):
            body = (text + "\n").encode()
            self.send_response(code)
            self.send_header("Content-Type", "text/plain")
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Connection", "close")
            self.end_headers()
            self.wfile.write(body)

        def do_GET(self):
            self.answer(200 if self.path == "/health" else 404,
                        "ok" if self.path == "/health" else "not found")

        def do_POST(self):
            peer = self.client_address[0]
            if not any(ipaddress.ip_address(peer) in n for n in nets):
                return self.answer(403, "not from the home network")
            if self.path != "/v1/logs":
                return self.answer(404, "not found")
            supplied = self.headers.get("X-PKP-Token", "")
            if not supplied.isascii() or not hmac.compare_digest(supplied, token):
                return self.answer(403, "wrong token")
            if self.headers.get("Transfer-Encoding"):
                return self.answer(411, "length required")
            try:
                size = int(self.headers.get("Content-Length", "-1"))
            except ValueError:
                size = -1
            if size < 0:
                return self.answer(411, "length required")
            if size > MAX_BODY:
                return self.answer(413, "too large")
            try:
                body = self.rfile.read(size)
                need(len(body) == size, "incomplete body")
                header, files = parse(body)
                rid = store(inbox, header, files, peer)
            except BundleError as e:
                return self.answer(400, "bad report: %s" % e)
            self.log_message("report %s (%d files)", rid, len(files))
            self.answer(200, "ok " + rid)

        def log_message(self, fmt, *args):
            sys.stderr.write("%s %s %s\n" % (datetime.datetime.now().isoformat(timespec="seconds"),
                                             self.client_address[0], fmt % args))

    return Handler


def make_server(state, bind, port, nets):
    state = Path(state)
    token = (state / "token").read_text().strip()
    need(len(token) >= 32, "token too short")
    srv = http.server.ThreadingHTTPServer((bind, port), handler(state, token, nets))
    srv.timeout = 30
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    ctx.minimum_version = ssl.TLSVersion.TLSv1_2
    ctx.load_cert_chain(state / "tls/server.pem", state / "tls/server.key")
    srv.socket = ctx.wrap_socket(srv.socket, server_side=True, do_handshake_on_connect=False)
    return srv


def openssl(cwd, *args):
    subprocess.run(["openssl", *args], cwd=cwd, check=True, stdout=subprocess.DEVNULL,
                   stderr=subprocess.PIPE)


def prepare(address, state):
    ip = ipaddress.IPv4Address(address)
    need(str(ip).startswith("10.") or str(ip) == "127.0.0.1", "use a home-network address")
    state = Path(state).resolve()
    tls = state / "tls"
    need(not tls.exists(), "keep the existing identity: move %s away before reissuing" % tls)
    os.umask(0o077)
    tls.mkdir(parents=True)
    openssl(tls, "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-sha256", "-days", "3650",
            "-subj", "/CN=PKP logs CA", "-addext", "basicConstraints=critical,CA:TRUE",
            "-addext", "subjectKeyIdentifier=hash",
            "-addext", "keyUsage=critical,keyCertSign,cRLSign", "-keyout", "ca.key", "-out", "ca.pem")
    openssl(tls, "req", "-newkey", "rsa:2048", "-nodes", "-subj", "/CN=" + address,
            "-keyout", "server.key", "-out", "server.csr")
    (tls / "extensions").write_text(
        "subjectAltName=IP:" + address + "\nbasicConstraints=critical,CA:FALSE\n"
        "extendedKeyUsage=serverAuth\nauthorityKeyIdentifier=keyid:always\n"
        "subjectKeyIdentifier=hash\nkeyUsage=critical,digitalSignature,keyEncipherment\n")
    openssl(tls, "x509", "-req", "-in", "server.csr", "-CA", "ca.pem", "-CAkey", "ca.key",
            "-CAcreateserial", "-days", "825", "-sha256", "-extfile", "extensions",
            "-out", "server.pem")
    token = secrets.token_hex(24)
    (state / "token").write_text(token + "\n")
    client = state / "client"
    client.mkdir()
    openssl(tls, "x509", "-in", "ca.pem", "-outform", "DER", "-out", str(client / "logs-ca.der"))
    (client / "logs.ini").write_text("log_url=https://%s:%d/\nlog_token=%s\n" % (address, PORT, token))
    (state / "inbox").mkdir()
    print("Ready. Copy %s to the console (updates/ in /switch/pkp2nx, or /switch/ounce2nx on setups not yet renamed) and the PC "
          "(private/logs-send/)." % client)


def main(argv=None):
    p = argparse.ArgumentParser(description="PKP2NX log drop")
    sub = p.add_subparsers(dest="cmd", required=True)
    a = sub.add_parser("prepare")
    a.add_argument("--address", required=True)
    a.add_argument("--state", required=True)
    s = sub.add_parser("serve")
    s.add_argument("--state", required=True)
    s.add_argument("--bind", required=True)
    s.add_argument("--port", type=int, default=PORT)
    s.add_argument("--allow", action="append")
    c = sub.add_parser("send")
    c.add_argument("folder")
    c.add_argument("--config", required=True)
    c.add_argument("--note", default="")
    b = sub.add_parser("check-bundle")
    b.add_argument("file")
    args = p.parse_args(argv)
    try:
        if args.cmd == "prepare":
            prepare(args.address, args.state)
        elif args.cmd == "serve":
            nets = [ipaddress.ip_network(n) for n in (args.allow or [(10 << 24, 8)])]
            srv = make_server(args.state, args.bind, args.port, nets)
            print("listening on %s:%d, allowed %s" % (args.bind, args.port,
                                                     ", ".join(map(str, nets))), flush=True)
            srv.serve_forever()
        elif args.cmd == "send":
            url, token, ca = read_config(args.config)
            files = pack_folder(args.folder)
            need(files, "no log files in " + args.folder)
            body = build({"source": "desktop", "note": args.note}, files)
            print(send(body, url, token, ca))
        elif args.cmd == "check-bundle":
            header, files = parse(Path(args.file).read_bytes())
            print(" ".join("%s=%s" % kv for kv in header.items()))
            for name, data in files:
                print("%s %d" % (name, len(data)))
    except (BundleError, OSError, ssl.SSLError) as e:
        sys.exit("logdrop: %s" % e)


if __name__ == "__main__":
    main()
