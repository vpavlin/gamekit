#!/usr/bin/env python3
"""The Arcade's Basecamp repository: approved games' packages, mirrored by us.

  mirror.py add GAME --source REPO@COMMIT FILE_OR_URL...   check packages, pin them in approved.json
  mirror.py remove NAME [VERSION]                          take a package (or one version) out
  mirror.py publish                                        upload what's missing, write index.json + the apps' icons
  mirror.py verify                                         download everything the index serves, check it

approved.json is the list a person approved: every package by sha256, with the source commit that
was reviewed. Packages are copied to our own GitHub release, so they can't change after approval.
Commit and push approved.json + index.json + the icons (<sha256>.png) after `publish`: Basecamp reads index.json from main.

Refused, because Basecamp takes the highest version of a name from any repository a person has:
a package that isn't its game's own app or core (as ../index/games.json names them), a name the
official catalogue already has, a dependency that neither this repository holds nor (Delivery, RLN) the official
catalogue has in the version asked for, an approved version
whose bytes changed, a -dev variant, a package without linux-amd64 and linux-arm64."""
import argparse, datetime, hashlib, json, os, re, subprocess, sys, tarfile, tempfile, urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
REPO, TAG = "vpavlin/gamekit", "arcade-repo"
ASSETS = f"https://github.com/{REPO}/releases/download/{TAG}/"
OFFICIAL = "https://github.com/logos-co/logos-modules-release/releases/download/index/index.json"
OPTIONAL = {"delivery_module", "rln_module"}          # what gamekit games may need or ask Basecamp to load
NEEDED = {"linux-amd64", "linux-arm64"}
LGX = os.environ.get("LGX", os.path.expanduser("~/lgxtool/bin/lgx"))
APPROVED, INDEX = os.path.join(HERE, "approved.json"), os.path.join(HERE, "index.json")


def die(why): sys.exit("REFUSED: " + why)
def load(p, default): return json.load(open(p)) if os.path.exists(p) else default
def save(p, v): open(p, "w").write(json.dumps(v, indent=1, ensure_ascii=False) + "\n")
def sha(b): return hashlib.sha256(b).hexdigest()
def asset(e): return f"{e['name']}-{e['version']}.lgx"


def read(where):
    if re.match(r"https://", where):
        with urllib.request.urlopen(where, timeout=120) as r: return r.read()
    if "://" in where: die(f"{where}: https only")
    return open(where, "rb").read()


def names_of(game):
    """The package names a game may use: its app and core in the signed directory's source."""
    if game == "arcade": return {"arcade", "arcade_core"}
    if game == "whisperbox": return {"whisperbox_core", "whisperbox_respond"}   # opens the "propose a game" form; the same files as its own release
    if game in ("ohmageddon", "tarmacaroni"): return {game, game + "_core"}   # real-time: no replayable scores, so no verifier and not in the signed directory yet
    if game == "chimney": return {game, game + "_core"}   # until its entry in the signed directory (Proof of Present; follows the packages)
    for g in json.load(open(os.path.join(HERE, "..", "index", "games.json")))["games"]:
        if g["id"] == game: return {g["app"], g["core"]}
    die(f"{game} isn't in ../index/games.json: list it there first")


def inspect(data):
    """The manifest of a package that `lgx verify` accepts."""
    with tempfile.TemporaryDirectory() as d:
        p = os.path.join(d, "p.lgx"); open(p, "wb").write(data)
        r = subprocess.run([LGX, "verify", p], capture_output=True, text=True)
        if r.returncode: die("lgx verify: " + (r.stdout + r.stderr).strip()[-300:])
        with tarfile.open(p) as t:
            m = json.load(t.extractfile("manifest.json"))
            variants = {n.split("/")[1] for n in t.getnames() if n.startswith("variants/") and n.count("/") >= 2}
    return m, variants


def signature(data):
    """The package's own signature, for its index entry, or {} if it's unsigned. Basecamp refuses a signed package whose entry lacks it."""
    with tempfile.TemporaryDirectory() as d:
        p = os.path.join(d, "p.lgx"); open(p, "wb").write(data)
        r = subprocess.run([LGX, "signature", p], capture_output=True, text=True)
        if r.returncode: die("lgx signature: " + (r.stdout + r.stderr).strip()[-300:])
        return {"signature": json.loads(r.stdout)} if r.stdout.strip() else {}


def check(game, m, variants, official):
    n = m.get("name", "")
    if not re.fullmatch(r"[a-z0-9_]{1,64}", n) or not re.fullmatch(r"\d+\.\d+\.\d+", m.get("version", "")): die(f"bad name or version: {n} {m.get('version')}")
    if n not in names_of(game): die(f"{n} isn't {game}'s app or core {sorted(names_of(game))}")
    if n in official: die(f"{n} is a name in the official catalogue")
    if any(v.endswith("-dev") for v in variants): die(f"{n}: a -dev variant (build .#lgx-portable)")
    if not NEEDED <= variants: die(f"{n}: needs {sorted(NEEDED)}, has {sorted(variants)}")
    odd = set(m.get("optional_dependencies") or []) - OPTIONAL - ({"loam_core"} if game == "whisperbox" else set())   # not held here: it runs without Loam
    if odd: die(f"{n}: optional dependencies outside {sorted(OPTIONAL)}: {sorted(odd)}")


def check_dependencies(approved, official):
    """Every dependency is held here, or is one Logos module a game may need, in a version the official catalogue has."""
    have = {e["name"] for e in approved}
    num = lambda v: [int(x) for x in v.split("-")[0].split(".")]
    for e in approved:
        for dep in e["dependencies"]:
            want = "" if isinstance(dep, str) else dep.get("version", "")
            dep = dep if isinstance(dep, str) else dep.get("name", "?")
            if dep in OPTIONAL and dep in official:
                if want and not re.fullmatch(r">=\d+\.\d+\.\d+", want): die(f"{e['name']}: {dep} {want}: only >=X.Y.Z")
                if want and not any(num(v) >= num(want[2:]) for v in official[dep]): die(f"{e['name']} needs {dep} {want}: the official catalogue has {official[dep]}")
                continue
            if dep not in have: die(f"{e['name']} depends on {dep}, which this repository doesn't hold")


def official_names():
    return {p["name"]: [v["manifest"]["version"] for v in p["versions"]] for p in json.loads(read(OFFICIAL))["packages"]}


def add(a):
    if not re.fullmatch(r"[\w.\-/:]+@[0-9a-f]{40}", a.source): die("--source: REPO@<40-hex commit>, the commit that was reviewed")
    approved, official = load(APPROVED, []), official_names()
    for where in a.packages:
        data = read(where)
        m, variants = inspect(data)
        check(a.game, m, variants, official)
        e = {"game": a.game, "name": m["name"], "version": m["version"], "sha256": sha(data), "source": a.source, "from": where if "://" in where else os.path.basename(where),
             "approved": datetime.date.today().isoformat(), "dependencies": m.get("dependencies") or []}
        old = [x for x in approved if (x["name"], x["version"]) == (e["name"], e["version"])]
        if old and old[0]["sha256"] != e["sha256"]: die(f"{e['name']} {e['version']} is already approved with other bytes: bump its version")
        if not old: approved.append(e)
        os.makedirs(os.path.join(HERE, "cache"), exist_ok=True)
        open(os.path.join(HERE, "cache", asset(e)), "wb").write(data)
        print(f"{'already approved' if old else 'approved'}: {e['name']} {e['version']} {sorted(variants)} {e['sha256'][:16]}")
    check_dependencies(approved, official)
    save(APPROVED, sorted(approved, key=lambda e: (e["name"], [int(x) for x in e["version"].split(".")])))


def remove(a):
    old = load(APPROVED, [])
    new = [e for e in old if not (e["name"] == a.name and a.version in (None, e["version"]))]
    if len(new) == len(old): die("no such package")
    check_dependencies(new, official_names())
    save(APPROVED, new)
    print(f"removed {len(old) - len(new)}; now publish, commit and push (the release keeps the file: delete the asset too if it's harmful)")


def gh(*args): return subprocess.run(["gh", *args, "-R", REPO], capture_output=True, text=True)


def icon(data, m):
    """The app's icon for its index entry ({path, sha256, size}, the file next to index.json), or {}.
    Basecamp 0.4 draws an app's icon only from the index entry; the one inside the package isn't read."""
    want = str(m.get("icon") or "").lstrip("./")
    if not want: return {}
    with tarfile.open(fileobj=__import__("io").BytesIO(data)) as t:
        names = [n for n in t.getnames() if n.lstrip("./") == want] or sorted(n for n in t.getnames() if n.startswith("variants/") and n.split("/", 2)[-1] == want)
        if not names: return {}
        png = t.extractfile(names[0]).read()
    if not png.startswith(b"\x89PNG") or len(png) > 1 << 20: return {}
    h = sha(png); path = os.path.join(HERE, h + ".png")
    if not os.path.exists(path): open(path, "wb").write(png)
    return {"icon": {"path": h + ".png", "sha256": h, "size": len(png)}}


def publish(_):
    approved, official = load(APPROVED, []), official_names()
    check_dependencies(approved, official)
    v = gh("release", "view", TAG, "--json", "assets")
    if v.returncode:
        if "not found" not in v.stderr: die("gh: " + v.stderr.strip())
        r = gh("release", "create", TAG, "--latest=false", "--title", "Arcade repository: package files",
               "--notes", "The files behind the Logos Arcade's Basecamp repository (arcade/repo). Add the repository in Basecamp; don't download these by hand.")
        if r.returncode: die("gh: " + r.stderr.strip())
        there = set()
    else: there = {x["name"] for x in json.loads(v.stdout)["assets"]}
    before = {(p["name"], x["manifest"]["version"]): x for p in load(INDEX, {"packages": []})["packages"] for x in p["versions"]}
    now = datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")
    packages = {}
    for e in approved:
        cached = os.path.join(HERE, "cache", asset(e))
        data = open(cached, "rb").read() if os.path.exists(cached) else read(ASSETS + asset(e))
        if sha(data) != e["sha256"]: die(f"{asset(e)}: the bytes aren't the approved ones")
        m, variants = inspect(data)
        check(e["game"], m, variants, official)
        if asset(e) not in there:
            r = gh("release", "upload", TAG, cached)
            if r.returncode: die("gh: " + r.stderr.strip())
            print("uploaded", asset(e))
        was = before.get((e["name"], e["version"]), {})
        packages.setdefault(e["name"], []).append({"releasedAt": was.get("releasedAt", now), "publisherRef": f"{e['name']}-v{e['version']}", "url": ASSETS + asset(e),
                                                   "size": len(data), "sha256": e["sha256"], "rootHash": m["hashes"]["root"], "manifest": m, **signature(data), **icon(data, m)})
    save(INDEX, {"schemaVersion": 2, "repositoryName": "logos-arcade", "generatedAt": now,
                 "packages": [{"name": n, "versions": sorted(vs, key=lambda x: [int(i) for i in x["manifest"]["version"].split(".")], reverse=True)} for n, vs in sorted(packages.items())]})
    print(f"index.json: {len(packages)} packages. Commit and push approved.json + index.json + *.png, then: mirror.py verify")


def verify(_):
    repo = json.loads(read(f"https://raw.githubusercontent.com/{REPO}/main/arcade/repo/logos-repo.json"))
    idx, approved = json.loads(read(repo["indexUrl"])), {(e["name"], e["version"]): e["sha256"] for e in load(APPROVED, [])}
    served = {}
    for p in idx["packages"]:
        for v in p["versions"]:
            data = read(v["url"]); got = sha(data)
            served[(p["name"], v["manifest"]["version"])] = got
            if signature(data).get("signature") != v.get("signature"): die(f"{p['name']} {v['manifest']['version']}: the index's signature isn't the package's")
            if v.get("icon"):
                ic = read(repo["indexUrl"].rsplit("/", 1)[0] + "/" + v["icon"]["path"])
                if sha(ic) != v["icon"]["sha256"]: die(f"{p['name']} {v['manifest']['version']}: the icon served isn't the one the index names")
            print("ok " if got == v["sha256"] else "BAD", p["name"], v["manifest"]["version"])
    if served != approved: die("what's served isn't what's approved (pushed? raw.githubusercontent.com caches for 5 minutes)")
    print(f"{len(served)} packages served, all as approved")


ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
sp = ap.add_subparsers(required=True)
p = sp.add_parser("add"); p.add_argument("game"); p.add_argument("--source", required=True); p.add_argument("packages", nargs="+"); p.set_defaults(f=add)
p = sp.add_parser("remove"); p.add_argument("name"); p.add_argument("version", nargs="?"); p.set_defaults(f=remove)
sp.add_parser("publish").set_defaults(f=publish)
sp.add_parser("verify").set_defaults(f=verify)
a = ap.parse_args(); a.f(a)
