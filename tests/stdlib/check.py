"""Run all hosted modules through both CLI paths, using only loopback."""
import os
from pathlib import Path
import socket
import subprocess
import tempfile
import threading
import time

vm = Path(os.getenv("ZYRON_BIN", "build/hosted/zyron")).resolve()
stdlib = Path("stdlib").resolve()
os.environ["ZY_TEST"] = "yes"
os.environ["NO_PROXY"] = "127.0.0.1"


def run(*args):
    subprocess.run([vm, *args], check=True, timeout=30)


def exchange(server):
    with server.accept()[0] as client:
        client.sendall(client.recv(32).upper())


demo = subprocess.check_output([vm, "run", "examples/stdlib/demo.zy", "-I", stdlib],
                               text=True, timeout=10)
assert demo.strip() == '{"results": [9, 4]}', demo

with tempfile.TemporaryDirectory() as tmp:
    tmp = Path(tmp)
    binaries = tmp / "bytecode"
    binaries.mkdir()
    modules = sorted(stdlib.glob("*.zy"))
    for module in modules:
        run("compile", module, "-o", binaries / (module.stem + ".zybc"))
    os.chdir(tmp)
    for mode in ("run", "exec"):
        os.chdir(tmp if mode == "run" else binaries)
        Path("demo.zy").write_text("x = 10\n")
        with socket.socket() as sock:
            sock.bind(("127.0.0.1", 0))
            port = sock.getsockname()[1]
        Path("server.zy").write_text('use zyweb\nzyweb.serve({"/": 42}, %d, 2)\n' % port)
        run("compile", "server.zy")
        ext = ".zy" if mode == "run" else ".zybc"
        dirs = ["-I", str(stdlib)] if mode == "run" else []
        proc = subprocess.Popen([vm, mode, "server" + ext, *dirs])
        try:
            with socket.socket() as sock:
                sock.bind(("127.0.0.1", 0))
                sock.listen()
                threading.Thread(target=exchange, args=(sock,), daemon=True).start()
                imports = "".join("use " + m.stem + "\n" for m in modules if m.stem != "asyncio")
                program = imports + """
testing.equal(math.floor(math.pow(2, 3)), 8)
testing.equal(math.ceil(1.3), 2)
testing.equal(math.sin(0), 0.0)
testing.equal(math.cos(0), 1.0)
testing.equal(math.pi() > 3, true)
testing.equal(random.choice([4]), 4)
testing.equal(random.unit() < 1.0, true)
testing.equal(time.now() > 0, true)
testing.equal(len(datetime.now()) > 10, true)
testing.equal(len(os.platform()) > 0, true)
testing.equal(len(os.listdir(".")) > 0, true)
testing.equal(fs.exists("demo.zy"), true)
testing.equal(path.dirname("one/two"), "one")
testing.equal(string.join("-", string.split("a,b", ",")), "a-b")
testing.equal(string.replace(string.strip(" test "), "t", "a"), "aesa")
testing.equal(string.lower("AB"), "ab")
testing.equal(collections.unique(["a","a","b"])[1], "b")
testing.equal(regex.findall("[0-9]", "a1")[0], "1")
testing.equal(regex.replace("foo", "bar", "foo"), "bar")
testing.equal(len(crypto.token(8)), 16)
testing.equal(len(crypto.hmac("test", "msg")), 64)
testing.equal(socket.resolve("127.0.0.1"), "127.0.0.1")
logging.warning("test")
testing.equal(math.sqrt(81), 9.0)
testing.equal(random.integer(7, 7), 7)
a = time.monotonic()
time.sleep(2)
testing.equal(time.monotonic() > a, true)
testing.equal(datetime.format(0, "%Y"), "1970")
testing.equal(os.cwd(), path.absolute("."))
testing.equal(path.basename(path.join("one", "two")), "two")
fs.write("test.txt", "ZYRON")
testing.equal(fs.read("test.txt"), "ZYRON")
testing.equal(json.loads(json.dumps({"k": [nil, true, 17]}))["k"][2], 17)
testing.equal(string.upper("ab"), "AB")
testing.equal(collections.count([2, 2, 1])[2], 2)
testing.equal(regex.matches("[a-z]+", "abc"), true)
testing.equal(env.get("ZY_TEST"), "yes")
testing.equal(len(uuid.v4()), 36)
testing.equal(crypto.sha256("abc"), "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad")
testing.equal(csv.loads(csv.dumps([["a,b", "c"]]))[0][0], "a,b")
logging.info("stdlib")
testing.equal(sqlite.execute("test.db", "SELECT ?", [7])[0][0], 7)
key = zyorm.save("test.db", "users", {"name": "Ada"})
testing.equal(zyorm.find("test.db", "users", key)["name"], "Ada")
testing.equal(zybot.message({"message": {"text": "hello"}}), "hello")
testing.equal(zypm.install("demo.zy", "vendorMODE"), "demo")
testing.equal(zypm.modules("vendorMODE")[0], "demo")
testing.equal(zygame.collides([0,0,4,4], [1,1,5,5]), true)
zygui.window("Test", "ZYRON", 50)
zygame.play(240, 200, 50)
attempt:
    json.loads("bad")
rescue:
    show("caught")
testing.equal(socket.exchange("127.0.0.1", TCPPORT, "hi"), "HI")
reply = http.post("http://127.0.0.1:WEBPORT/", {"id": 8})
testing.equal(json.loads(reply)["data"]["id"], 8)
testing.equal(http.get("http://127.0.0.1:WEBPORT/"), "42")
attempt:
    zybot.me("")
rescue:
    show("invalid token")
attempt:
    zybot.send("", 0, "offline")
rescue:
    show("invalid token")
attempt:
    zypm.install("demo.zy", "vendorMODE")
rescue:
    show("protected")
attempt:
    testing.equal(1, 2)
rescue:
    show("unequal")
show("passed")
"""
                Path("main.zy").write_text(program.replace("MODE", mode)
                    .replace("TCPPORT", str(sock.getsockname()[1])).replace("WEBPORT", str(port)))
                run("compile", "main.zy")
                time.sleep(0.3)
                result = subprocess.check_output([vm, mode, "main" + ext, *dirs],
                                                 text=True, timeout=25)
                assert result == "caught\ninvalid token\ninvalid token\nprotected\nunequal\npassed\n", result
                assert proc.wait(timeout=3) == 0
        finally:
            if proc.poll() is None:
                proc.kill()
                proc.wait()
        print(mode, "PASS", len(modules) - 1, "hosted modules")
