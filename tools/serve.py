#!/usr/bin/env python3
"""site/ on this computer only: http://127.0.0.1:8791

    python3 tools/serve.py           Chrome's Web MIDI works here as on https
    python3 tools/serve.py --sim     with the simulator (./build.sh --host) in place of an FM-1: http://127.0.0.1:8791/?sim
"""
import json
import sys
from functools import partial
from http.server import HTTPServer, SimpleHTTPRequestHandler
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
SIM = None
# a MIDI port pair whose other end is the simulator, before the page's own script
FAKE = """<script>
const input = Object.assign(new EventTarget(), {id: "sim-in", name: "MUSER FM-1", state: "connected", type: "input", open: async () => {}, close: async () => {}});
const output = {id: "sim-out", name: "MUSER FM-1", state: "connected", type: "output", open: async () => {}, close: async () => {}, send: async (bytes) => {
  const r = await fetch("/sim", {method: "POST", body: JSON.stringify([...bytes])});
  for (const f of await r.json()) input.dispatchEvent(Object.assign(new Event("midimessage"), {data: Uint8Array.from(f)}));
}};
navigator.requestMIDIAccess = async () => ({inputs: new Map([["sim-in", input]]), outputs: new Map([["sim-out", output]])});
</script>"""


class Handler(SimpleHTTPRequestHandler):
    def do_GET(self):
        if SIM and self.path == "/?sim":
            page = (HERE / "site/index.html").read_text().replace("default-src 'self'", "default-src 'self'; script-src 'self' 'unsafe-inline'").replace("<title>", FAKE + "<title>")
            return self.answer(page.encode(), "text/html; charset=utf-8")
        super().do_GET()

    def do_POST(self):
        if not SIM or self.path != "/sim" or self.headers.get("Origin") not in (None, "http://127.0.0.1:8791"):
            return self.send_error(404)
        SIM.send(bytes(json.loads(self.rfile.read(int(self.headers["Content-Length"])))))
        SIM.run(5)
        frames, SIM.q = [list(f) for f in SIM.q], []
        self.answer(json.dumps(frames).encode(), "application/json")

    def answer(self, body, kind):
        self.send_response(200)
        self.send_header("Content-Type", kind)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def end_headers(self):
        self.send_header("Cache-Control", "no-store")
        super().end_headers()

    def log_message(self, *_):
        pass


if "--sim" in sys.argv:
    sys.path.insert(0, str(HERE / "third_party/fm1-base/tools"))
    from fm1_companion import ServeLink
    SIM = ServeLink([str(HERE / "firmware/build/host/muser_host"), "--serve", str(HERE / "firmware/build/host")])
    SIM.run(300)
print("http://127.0.0.1:8791/" + ("?sim" if SIM else ""), flush=True)
HTTPServer(("127.0.0.1", 8791), partial(Handler, directory=str(HERE / "site"))).serve_forever()
