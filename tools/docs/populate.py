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
        {"text": "Que planeta é este?", "options": ["Júpiter", "Saturno", "Neptuno"], "correct": 1, "time": 20, "image": "@planet"},
        {"type": "text", "text": "Descreve esta foto numa frase", "image": "@sunset", "time": 0},
        {"text": "Qual foi o melhor momento da noite?", "options": ["O jantar", "O concerto", "O fogo de artifício"], "correct": -1, "time": 0},
    ],
    "settings": {"stopwatch": True, "soundPhones": True},
}
TEXTS = ["Fim de tarde perfeito no mar", "Um veleiro a caminho do pôr do sol", "Férias!", "O sol a mergulhar no oceano",
         "Calma total", "Quero estar neste barco", "Paz, mar e céu cor de laranja", "Gaivotas ao fim do dia",
         "Postal de verão", "Hora dourada", "O último sol do ano", "Vela ao vento"]


def make_images(folder):
    """Example pictures drawn here (no photos)."""
    import math
    from PIL import Image, ImageDraw, ImageFilter
    rnd = random.Random(7)
    # planet
    w, h = 1200, 900
    im = Image.new("RGB", (w, h), (6, 8, 20))
    d = ImageDraw.Draw(im)
    for _ in range(420):
        x, y, r = rnd.randint(0, w), rnd.randint(0, h), rnd.choice([1, 1, 1, 2])
        c = rnd.randint(120, 255)
        d.ellipse([x - r, y - r, x + r, y + r], fill=(c, c, min(255, c + 20)))
    cx, cy, R0 = 600, 450, 230
    ring = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    rd = ImageDraw.Draw(ring)
    for i, col in enumerate([(200, 170, 120), (230, 205, 150), (170, 140, 100), (215, 190, 140)]):
        rr = 470 - i * 38
        rd.ellipse([cx - rr, cy - rr * 0.28, cx + rr, cy + rr * 0.28], outline=col + (230,), width=22)
    ring = ring.rotate(-14, center=(cx, cy))
    back = ring.crop((0, 0, w, cy)).copy()
    im.paste(back, (0, 0), back)
    planet = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    pd = ImageDraw.Draw(planet)
    for i in range(-R0, R0, 6):
        t = (i + R0) / (2 * R0)
        col = (int(210 + 30 * math.sin(t * 19)), int(170 + 25 * math.sin(t * 13)), int(110 + 20 * math.sin(t * 7)))
        hw = int(math.sqrt(max(0, R0 * R0 - i * i)))
        pd.rectangle([cx - hw, cy + i, cx + hw, cy + i + 6], fill=col + (255,))
    shade = Image.new("L", (w, h), 0)
    ImageDraw.Draw(shade).ellipse([cx - R0 + 70, cy - R0 - 40, cx + R0 + 160, cy + R0 + 40], fill=150)
    planet = planet.rotate(-14, center=(cx, cy))
    dark = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    dark.putalpha(Image.composite(shade.filter(ImageFilter.GaussianBlur(60)), Image.new("L", (w, h), 0), planet.split()[3]))
    im.paste(planet, (0, 0), planet)
    im.paste(dark, (0, 0), dark)
    front = ring.crop((0, cy, w, h)).copy()
    im.paste(front, (0, cy), front)
    im.save(os.path.join(folder, "planet.png"))
    # sunset
    w, h = 1600, 1000
    im = Image.new("RGB", (w, h))
    d = ImageDraw.Draw(im)
    for y in range(h):
        t = y / 600
        if y < 600:
            c = (int(70 + 185 * t), int(40 + 90 * t), int(110 - 40 * t))
        else:
            u = (y - 600) / 400
            c = (int(120 - 90 * u), int(60 - 30 * u), int(90 - 20 * u))
        d.line([(0, y), (w, y)], fill=c)
    glow = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    ImageDraw.Draw(glow).ellipse([560, 300, 1040, 780], fill=(255, 190, 90, 150))
    im.paste(glow.filter(ImageFilter.GaussianBlur(90)), (0, 0), glow.filter(ImageFilter.GaussianBlur(90)))
    d.ellipse([700, 440, 900, 640], fill=(255, 214, 120))
    d.rectangle([0, 600, w, h], fill=None)
    for y in range(600, h):
        u = (y - 600) / 400
        d.line([(0, y), (w, y)], fill=(int(110 - 80 * u), int(55 - 30 * u), int(95 - 25 * u)))
    for k in range(60):
        y = 610 + k * 6 + rnd.randint(0, 4)
        half = int(150 * (1 - k / 70)) + rnd.randint(-20, 20)
        d.line([(800 - half, y), (800 + half, y)], fill=(255, 200, 110), width=2)
    # sailboat
    d.polygon([(1110, 640), (1290, 640), (1265, 668), (1135, 668)], fill=(25, 15, 30))
    d.polygon([(1200, 400), (1200, 632), (1110, 632)], fill=(30, 18, 35))
    d.polygon([(1208, 430), (1208, 632), (1280, 632)], fill=(30, 18, 35))
    d.line([(1204, 392), (1204, 640)], fill=(25, 15, 30), width=6)
    for bx, by in [(420, 300), (470, 330), (520, 285), (1350, 250)]:
        d.arc([bx - 22, by - 10, bx, by + 10], 200, 340, fill=(40, 20, 40), width=4)
        d.arc([bx, by - 10, bx + 22, by + 10], 200, 340, fill=(40, 20, 40), width=4)
    im.save(os.path.join(folder, "sunset.jpg"), quality=90)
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


def upload(port, path):
    data = open(path, "rb").read()
    req = urllib.request.Request("http://127.0.0.1:%s/api/admin/upload" % port, data=data, method="POST")
    req.add_header("X-Quiz-Admin", "1")
    with opener.open(req, timeout=10) as r:
        return json.loads(r.read().decode())["name"]


def setup(port):
    folder = os.environ.get("QZ_DATA_DIR", "/tmp")
    make_images(folder)
    names = {"@planet": upload(port, os.path.join(folder, "planet.png")), "@sunset": upload(port, os.path.join(folder, "sunset.jpg"))}
    quiz = json.loads(json.dumps(QUIZ))
    for q in quiz["questions"]:
        if q.get("image", "").startswith("@"):
            q["image"] = names[q["image"]]
    call(port, "/api/admin/quiz", quiz, admin=True)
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


def texts(port, n):
    st = call(port, "/api/admin/state", admin=True)
    q = st["quiz"]["questions"][st["current"]]
    for i, t in enumerate(tokens()["players"][: int(n)]):
        call(port, "/api/answer", {"t": t, "q": q["id"], "text": TEXTS[i % len(TEXTS)]})
        time.sleep(0.03)


def pick(port, idxs):
    st = call(port, "/api/admin/state", admin=True)
    q = st["quiz"]["questions"][st["current"]]
    toks = tokens()
    for i in idxs.split(","):
        t = toks["me"] if i == "me" else toks["players"][int(i)]
        call(port, "/api/admin/action", {"a": "pick", "q": q["id"], "token": t, "on": True}, admin=True)


def browser():
    from playwright.sync_api import sync_playwright
    p = sync_playwright().start()
    exe = "/usr/bin/google-chrome" if os.path.exists("/usr/bin/google-chrome") else None
    return p, p.chromium.launch(executable_path=exe, args=["--no-proxy-server"])


def phone(port, out, opt=None, join=False, text=None):
    p, b = browser()
    ctx = b.new_context(viewport={"width": 390, "height": 760}, device_scale_factor=2, locale="pt-PT", is_mobile=True, has_touch=True)
    if not join:
        ctx.add_init_script("localStorage.setItem('qz_token', %s); localStorage.setItem('qz_name','Tiago');" % json.dumps(tokens()["me"]))
    page = ctx.new_page()
    page.goto("http://127.0.0.1:%s/" % port)
    page.wait_for_timeout(1500)
    if join:
        page.fill("#name", "Tiago")
    if text is not None:
        page.fill("#txt", text)
        page.click("#txtSend")
        page.wait_for_timeout(1500)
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
    elif cmd == "texts":
        texts(port, sys.argv[3])
    elif cmd == "pick":
        pick(port, sys.argv[3])
    elif cmd == "phonetext":
        phone(port, sys.argv[3], text=sys.argv[4])
    elif cmd == "join":
        phone(port, sys.argv[3], join=True)
    elif cmd == "admin":
        admin(port, sys.argv[3], sys.argv[4] if len(sys.argv) > 4 else None)
