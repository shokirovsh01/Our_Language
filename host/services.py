"""Explicit operations for the optional CPython-backed ZYRON CLI."""
import collections
import csv
import datetime
import hashlib
import hmac
import io
import json
import logging
import math
import os
from pathlib import Path
import random
import re
import secrets
import socket
import sqlite3
import sys
import time
import urllib.request
import uuid
from contextlib import closing
from http.server import BaseHTTPRequestHandler, HTTPServer

LIMIT = 4 * 1024 * 1024


def request(url, data=None):
    if not url.startswith(("https://", "http://")):
        raise ValueError("expected HTTP(S) URL")
    req = urllib.request.Request(url)
    if data is not None:
        req.data = json.dumps(data).encode()
        req.add_header("Content-Type", "application/json")
    with urllib.request.urlopen(req, timeout=10) as response:
        body = response.read(LIMIT + 1)
        if len(body) > LIMIT:
            raise ValueError("response too large")
        return body.decode("utf-8")


def tcp(host, port, message):
    with socket.create_connection((host, port), timeout=5) as conn:
        conn.sendall(message.encode())
        conn.shutdown(socket.SHUT_WR)
        with conn.makefile("rb") as stream:
            data = stream.read(LIMIT + 1)
            if len(data) > LIMIT:
                raise ValueError("message too large")
            return data.decode()


def sql(path, query, params):
    with closing(sqlite3.connect(path)) as db, db:
        cur = db.execute(query, params)
        return cur.fetchall() if cur.description else cur.rowcount


def table_name(name):
    if not re.fullmatch("[A-Za-z_][A-Za-z_0-9]*", name):
        raise ValueError("invalid table")
    return '"' + name + '"'


def save(path, table, record):
    name = table_name(table)
    with closing(sqlite3.connect(path)) as db, db:
        db.execute(f"CREATE TABLE IF NOT EXISTS {name}(id INTEGER PRIMARY KEY, data TEXT NOT NULL)")
        return db.execute(f"INSERT INTO {name}(data) VALUES(?)", (json.dumps(record),)).lastrowid


def find(path, table, key):
    rows = sql(path, f"SELECT data FROM {table_name(table)} WHERE id=?", [key])
    return json.loads(rows[0][0]) if rows else None


def write_csv(rows):
    stream = io.StringIO(newline="")
    csv.writer(stream, lineterminator="\n").writerows(rows)
    return stream.getvalue()


def equal(a, b):
    if a != b:
        raise AssertionError("different values")
    return True


def serve(routes, port, count):
    if count <= 0:
        raise ValueError("expected positive request count")

    class Handler(BaseHTTPRequestHandler):
        def do_GET(self):
            data = json.dumps(routes.get(self.path)).encode()
            self.send_response(200 if self.path in routes else 404)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)

        def do_POST(self):
            size = int(self.headers.get("Content-Length", 0))
            if not 0 <= size <= LIMIT:
                self.send_error(413)
                return
            try:
                payload = json.loads(self.rfile.read(size))
            except ValueError:
                self.send_error(400)
                return
            if self.path not in routes:
                self.send_error(404)
                return
            self.send_response(200)
            self.send_header("Content-Type", "application/json")
            self.end_headers()
            self.wfile.write(json.dumps({"data": payload, "result": routes[self.path]}).encode())

    with HTTPServer(("127.0.0.1", port), Handler) as server:
        server.timeout = 10
        for _ in range(count):
            server.handle_request()


def telegram(token, method, data):
    if not re.fullmatch(r"[0-9]+:[\w-]+", token):
        raise ValueError("invalid bot token")
    try:
        return json.loads(request("https://api.telegram.org/bot" + token + "/" + method, data))
    except Exception:
        raise RuntimeError("Telegram request failed") from None


def window(title, message, ms):
    import tkinter as tk
    root = tk.Tk()
    root.title(title)
    tk.Label(root, text=message, padx=32, pady=32).pack()
    if ms > 0:
        root.after(ms, root.destroy)
    root.mainloop()


def play(width, height, ms):
    import tkinter as tk
    root = tk.Tk()
    root.title("ZYRON Pong")
    canvas = tk.Canvas(root, width=width, height=height, bg="#121427")
    canvas.pack()
    ball = canvas.create_oval(20, 20, 34, 34, fill="coral")
    paddle = canvas.create_rectangle(0, height-24, 90, height-14, fill="skyblue")
    velocity = [3, 3]
    score = 0

    def move(event):
        x = max(0, min(width - 90, event.x - 45))
        canvas.coords(paddle, x, height-24, x+90, height-14)

    def frame():
        nonlocal score
        canvas.move(ball, *velocity)
        x, y, right, bottom = canvas.coords(ball)
        if x <= 0 or right >= width:
            velocity[0] *= -1
        if y <= 0:
            velocity[1] = 3
        if bottom >= height:
            root.destroy()
            return
        if velocity[1] > 0 and paddle in canvas.find_overlapping(x, y, right, bottom):
            velocity[1] = -3
            score += 1
            root.title(f"ZYRON Pong | {score}")
        root.after(16, frame)

    canvas.bind("<Motion>", move)
    if ms > 0:
        root.after(ms, root.destroy)
    frame()
    root.mainloop()
    return score


def install(source, directory):
    path = Path(source)
    if not re.fullmatch(r"[A-Za-z_][A-Za-z_0-9]*\.zy", path.name):
        raise ValueError("expected module.zy")
    contents = path.read_text(encoding="utf8")
    dest = Path(directory)
    dest.mkdir(parents=True, exist_ok=True)
    with (dest / path.name).open("x", encoding="utf8") as out:
        out.write(contents)
    return path.stem


API = {
    "math.sqrt": math.sqrt, "math.sin": math.sin, "math.cos": math.cos,
    "math.pow": math.pow, "math.floor": math.floor, "math.ceil": math.ceil,
    "math.pi": lambda: math.pi,
    "random.integer": random.randint, "random.choice": random.choice,
    "random.unit": random.random,
    "time.now": time.time, "time.monotonic": time.monotonic,
    "time.sleep": lambda ms: time.sleep(ms / 1000),
    "datetime.now": lambda: datetime.datetime.now(datetime.timezone.utc).isoformat(),
    "datetime.format": lambda stamp, fmt: datetime.datetime.fromtimestamp(
        stamp, datetime.timezone.utc).strftime(fmt),
    "os.cwd": os.getcwd, "os.platform": lambda: sys.platform, "os.listdir": os.listdir,
    "fs.read": lambda p: Path(p).read_text(encoding="utf8"),
    "fs.write": lambda p, s: Path(p).write_text(s, encoding="utf8"),
    "fs.exists": os.path.exists,
    "json.loads": json.loads, "json.dumps": lambda value: json.dumps(value, allow_nan=False),
    "string.upper": str.upper, "string.lower": str.lower, "string.strip": str.strip,
    "string.split": str.split, "string.join": str.join, "string.replace": str.replace,
    "collections.count": lambda items: dict(collections.Counter(items)),
    "collections.unique": lambda items: list(dict.fromkeys(items)),
    "path.join": os.path.join, "path.basename": os.path.basename,
    "path.dirname": os.path.dirname, "path.absolute": os.path.abspath,
    "http.get": lambda url: request(url), "http.post": request,
    "socket.exchange": tcp, "socket.resolve": socket.gethostbyname,
    "sqlite.execute": sql, "regex.matches": lambda pattern, s: bool(re.fullmatch(pattern, s)),
    "regex.findall": re.findall, "regex.replace": re.sub,
    "logging.info": lambda s: print("INFO", s, file=sys.stderr),
    "logging.warning": lambda s: logging.warning("%s", s),
    "testing.equal": equal, "env.get": os.getenv,
    "crypto.sha256": lambda s: hashlib.sha256(s.encode()).hexdigest(),
    "crypto.hmac": lambda key, s: hmac.new(key.encode(), s.encode(), "sha256").hexdigest(),
    "crypto.token": secrets.token_hex,
    "csv.loads": lambda s: list(csv.reader(io.StringIO(s, newline=""))), "csv.dumps": write_csv,
    "uuid.v4": lambda: str(uuid.uuid4()), "zyweb.serve": serve,
    "zygui.window": window, "zygame.play": play,
    "zygame.collides": lambda a, b: (a[0] < b[2] and b[0] < a[2] and
                                      a[1] < b[3] and b[1] < a[3]),
    "zybot.me": lambda token: telegram(token, "getMe", {}),
    "zybot.send": lambda token, chat, msg: telegram(token, "sendMessage",
                                                    {"chat_id": chat, "text": msg}),
    "zybot.message": lambda update: update.get("message", {}).get("text"),
    "zyorm.save": save, "zyorm.find": find,
    "zypm.install": install,
    "zypm.modules": lambda folder: sorted(p.stem for p in Path(folder).glob("*.zy")),
}
