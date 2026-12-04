#!/usr/bin/env python3
"""Drives a running Quiz Arena web server to produce the documentation images.

  populate.py setup  <port>                  sample quiz + 26 players (+ "Tiago" for the phone shots)
  populate.py vote   <port> <a,b,c>          the players answer the current question (counts per option)
  populate.py action <port> <name> [i]       control action (advance, reveal, show, leaderboard...)
  populate.py phone  <port> <out.png> [opt]  phone screenshot as "Tiago" (opt = tap an answer first)
  populate.py join   <port> <out.png>        phone screenshot of the join page
  populate.py admin  <port> <out.png> [tab]  control panel screenshot
"""
import json, os, random, sys, time, urllib.request

HERE = os.path.dirname(os.path.abspath(sys.argv[0]))
STATE = os.path.join(os.environ.get("QZ_DATA_DIR", "/tmp"), "docs-tokens.json")
NAMES = ["Ana", "Rui Costa", "Marta", "João P.", "Inês", "Carlos", "Sofia M.", "Pedro", "Beatriz", "Miguel", "Rita",
         "Tomás", "Catarina", "Diogo", "Leonor", "André", "Mariana", "Bruno", "Joana", "Filipe", "Helena", "Nuno",
         "Carla", "Vasco", "Teresa", "Hugo"]
QUIZ = {
    "title": "Quiz da Festa de Fim de Ano",
    "questions": [
        {"text": "Qual é o maior oceano do planeta?", "options": ["Atlântico", "Pacífico", "Índico"], "correct": 1, "time": 20},
        {"text": "Em que ano chegou o Homem à Lua?", "options": ["1965", "1969", "1972"], "correct": 1, "time": 20},
        {"text": "Qual destes instrumentos tem 88 teclas?", "options": ["Órgão", "Acordeão", "Piano"], "correct": 2, "time": 15},
        {"text": "Qual é o elemento químico com o símbolo O?", "options": ["Ouro", "Oxigénio", "Ósmio"], "correct": 1, "time": 20},
        {"text": "Qual foi o melhor momento da noite?", "options": ["O jantar", "O concerto", "O fogo de artifício"], "correct": -1, "time": 0},
    ],
}
opener = urllib.request.build_opener(urllib.request.ProxyHandler({}))


def call(port, path, body=None, admin=False):
    data = None if body is None else json.dumps(body).encode()
    req = urllib.request.Request("http://127.0.0.1:%s%s" % (port, path), data=data, method="POST" if data else "GET")
    req.add_header("Content-Type", "application/json")
    if admin:
        req.add_header("X-Quiz-Admin", "1")
    with opener.open(req, timeout=10) as r:
        txt = r.read().decode()
        return json.loads(txt) if txt else None


def tokens():
    with open(STATE) as f:
        return json.load(f)


def setup(port):
    call(port, "/api/admin/quiz", QUIZ, admin=True)
    call(port, "/api/admin/action", {"a": "resetAll"}, admin=True)
    t = {"players": [], "me": ""}
    for n in NAMES:
        t["players"].append(call(port, "/api/join", {"name": n})["token"])
        time.sleep(0.01)
    t["me"] = call(port, "/api/join", {"name": "Tiago"})["token"]
    with open(STATE, "w") as f:
        json.dump(t, f)


def vote(port, dist):
    counts = [int(x) for x in dist.split(",")]
    st = call(port, "/api/admin/state", admin=True)
    q = st["quiz"]["questions"][st["current"]]
    players = tokens()["players"][:]
    random.Random(len(players) + st["current"]).shuffle(players)
    i = 0
    for opt, c in enumerate(counts):
        for _ in range(c):
            if i < len(players):
                call(port, "/api/answer", {"t": players[i], "q": q["id"], "opt": opt})
                i += 1
                time.sleep(0.02)


def browser():
    from playwright.sync_api import sync_playwright
    p = sync_playwright().start()
    exe = "/usr/bin/google-chrome" if os.path.exists("/usr/bin/google-chrome") else None
    return p, p.chromium.launch(executable_path=exe, args=["--no-proxy-server"])


def phone(port, out, opt=None, join=False):
    p, b = browser()
    ctx = b.new_context(viewport={"width": 390, "height": 760}, device_scale_factor=2, locale="pt-PT", is_mobile=True, has_touch=True)
    if not join:
        ctx.add_init_script("localStorage.setItem('qz_token', %s); localStorage.setItem('qz_name','Tiago');" % json.dumps(tokens()["me"]))
    page = ctx.new_page()
    page.goto("http://127.0.0.1:%s/" % port)
    page.wait_for_timeout(1500)
    if join:
        page.fill("#name", "Tiago")
    if opt is not None:
        page.locator(".opt").nth(int(opt)).click()
        page.wait_for_timeout(1500)
    page.screenshot(path=out)
    b.close()
    p.stop()


def admin(port, out, tab=None):
    p, b = browser()
    ctx = b.new_context(viewport={"width": 1440, "height": 1000}, device_scale_factor=1, locale="pt-PT")
    page = ctx.new_page()
    page.goto("http://127.0.0.1:%s/admin" % port)
    page.wait_for_timeout(1800)
    if tab:
        page.click('[data-tab="%s"]' % tab)
        page.wait_for_timeout(600)
    page.screenshot(path=out)
    b.close()
    p.stop()


if __name__ == "__main__":
    cmd, port = sys.argv[1], sys.argv[2]
    if cmd == "setup":
        setup(port)
    elif cmd == "vote":
        vote(port, sys.argv[3])
    elif cmd == "action":
        body = {"a": sys.argv[3]}
        if len(sys.argv) > 4:
            body["i"] = int(sys.argv[4])
        call(port, "/api/admin/action", body, admin=True)
    elif cmd == "phone":
        phone(port, sys.argv[3], sys.argv[4] if len(sys.argv) > 4 else None)
    elif cmd == "join":
        phone(port, sys.argv[3], join=True)
    elif cmd == "admin":
        admin(port, sys.argv[3], sys.argv[4] if len(sys.argv) > 4 else None)
