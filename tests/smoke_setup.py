#!/usr/bin/env python3
"""CI smoke helper: a quiz with a picture question and a written-answer question, answered and picked."""
import json, os, sys, urllib.request

port = sys.argv[1]
op = urllib.request.build_opener(urllib.request.ProxyHandler({}))


def call(path, body=None, raw=None, admin=False):
    data = raw if raw is not None else (None if body is None else json.dumps(body).encode())
    r = urllib.request.Request("http://127.0.0.1:%s%s" % (port, path), data=data, method="POST" if data else "GET")
    if admin:
        r.add_header("X-Quiz-Admin", "1")
    with op.open(r, timeout=10) as f:
        t = f.read().decode()
        return json.loads(t) if t else None


here = os.path.dirname(os.path.abspath(__file__))
img = call("/api/admin/upload", raw=open(os.path.join(here, "..", "docs", "images", "lobby.png"), "rb").read(), admin=True)["name"]
call("/api/admin/quiz", {"title": "Smoke", "settings": {"stopwatch": True},
                         "questions": [{"text": "Picture?", "options": ["a", "b", "c"], "correct": 1, "image": img, "time": 10},
                                       {"type": "text", "text": "Describe it", "image": img}]}, admin=True)
toks = [call("/api/join", {"name": n})["token"] for n in ["Ana", "Rui", "Eva"]]
call("/api/admin/action", {"a": "show", "i": 0}, admin=True)
st = call("/api/admin/state", admin=True)
qid = st["quiz"]["questions"][0]["id"]
for i, t in enumerate(toks):
    call("/api/answer", {"t": t, "q": qid, "opt": i % 3})
call("/api/admin/action", {"a": "show", "i": 1}, admin=True)
qid = call("/api/admin/state", admin=True)["quiz"]["questions"][1]["id"]
for t, txt in zip(toks, ["one", "two", "three"]):
    call("/api/answer", {"t": t, "q": qid, "text": txt})
call("/api/admin/action", {"a": "pick", "q": qid, "token": toks[1], "on": True}, admin=True)
assert len(call("/api/admin/state", admin=True)["texts"]) == 3
assert op.open("http://127.0.0.1:%s/media/%s" % (port, img), timeout=10).read()[:4] == b"\x89PNG"
call("/api/admin/action", {"a": "show", "i": 0}, admin=True)
print("smoke setup ok")
