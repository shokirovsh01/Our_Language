"""Run all hosted modules through both CLI paths, using only loopback."""
import os
from pathlib import Path
import socket
import subprocess
import tempfile
import threading
import time

vm = Path("build/hosted/zyron").resolve()
stdlib = Path("stdlib").resolve()
os.environ["ZY_TEST"] = "yes"
os.environ["NO_PROXY"] = "127.0.0.1"


def run(*args):
    subprocess.run([vm, *args], check=True, timeout=30)


def exchange(server):
    with server.accept()[0] as client:
        client.sendall(client.recv(32).upper())


with tempfile.TemporaryDirectory() as tmp:
    tmp = Path(tmp)
    modules = sorted(stdlib.glob("*.zy"))
    for module in modules:
        run("compile", module, "-o", tmp / (module.stem + ".zybc"))
    os.chdir(tmp)
    Path("demo.zy").write_text("x = 10\n")
    for mode in ("run", "exec"):
        with socket.socket() as sock:
            sock.bind(("127.0.0.1", 0))
            port = sock.getsockname()[1]
        Path("server.zy").write_text('use zyweb\nzyweb.serve({"/": 42}, %d, 1)\n' % port)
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
testing.equal(http.get("http://127.0.0.1:WEBPORT/"), "42")
show("passed")
"""
                Path("main.zy").write_text(program.replace("MODE", mode)
                    .replace("TCPPORT", str(sock.getsockname()[1])).replace("WEBPORT", str(port)))
                run("compile", "main.zy")
                time.sleep(0.3)
                result = subprocess.check_output([vm, mode, "main" + ext, *dirs],
                                                 text=True, timeout=25)
                assert result == "caught\npassed\n", result
                assert proc.wait(timeout=3) == 0
        finally:
            if proc.poll() is None:
                proc.kill()
                proc.wait()
        print(mode, "PASS", len(modules) - 1, "hosted modules")
