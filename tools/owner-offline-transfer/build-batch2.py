#!/usr/bin/env python3
"""Build owner-directed copies of reviewed public-source apps for encrypted local transfer. Never publish plaintext payloads."""
import hashlib, html, json, os, re, shutil, subprocess, sys, tempfile
from pathlib import Path
from urllib.parse import quote

# Pin reviewed sources; never import saves, configuration, credentials, Git histories or user records.
APPS = [
  [
    "starhaven",
    "Star Haven",
    "Games",
    "Parris-Tech-Services/StarHaven",
    "9f2e2221f18cc074af9d10ebe53d4bc6fe8fc60c",
    "Local branching story; no portal"
  ],
  [
    "textgame",
    "Text Game",
    "Games",
    "Parris-Tech-Services/TextGame",
    "0c0a424cc47076665dea52d49fb8fe923705b9ae",
    "Local text adventure and save"
  ],
  [
    "depths",
    "Mysterious Depths",
    "Games",
    "joshuaparrisdadlan-stack/MysteriousDepths",
    "29205a121595d3abdec541f81e0cd7061b997fd8",
    "Local story and choices"
  ],
  [
    "waypoint",
    "Waypoint",
    "Utilities",
    "Parris-Tech-Services/Waypoint",
    "d3609a387c238577c87a52983c2f50b220c9baaa",
    "Local decision journal; no analytics"
  ],
  [
    "drifter",
    "Dreadnought Drifters",
    "Games",
    "Parris-Tech-Services/drifter",
    "9a6d67b1b0d5aa9becf77011e6cec161edc09a57",
    "3D exploration and dialogue prototype"
  ],
  [
    "midnight",
    "Midnight Line",
    "Games",
    "Parris-Tech-Services/Midnight-Line",
    "da119c767095fbae15b4cd1f649212945f4e3986",
    "Local train narrative game"
  ]
]
CSP = ("default-src 'self'; script-src 'self' 'unsafe-inline' 'wasm-unsafe-eval'; "
       "style-src 'self' 'unsafe-inline'; img-src 'self' data: blob:; media-src 'self' data: blob:; "
       "font-src 'self' data:; connect-src 'self'; worker-src 'self' blob:; object-src 'none'; "
       "frame-src 'none'; frame-ancestors 'none'; base-uri 'none'; form-action 'none'")

def run(cmd, cwd=None, timeout=480, env=None):
    subprocess.run(cmd, cwd=cwd, check=True, timeout=timeout, env=env)

def checkout(repo, sha, target):
    target.mkdir(parents=True)
    run(["git", "init", "-q", str(target)])
    run(["git", "-C", str(target), "fetch", "--depth=1", "--no-tags", "https://github.com/"+repo+".git", sha])
    run(["git", "-C", str(target), "checkout", "--detach", "-q", "FETCH_HEAD"])
    actual = subprocess.check_output(["git", "-C", str(target), "rev-parse", "HEAD"], text=True).strip()
    if actual != sha:
        raise ValueError("Source SHA mismatch")
    return target

def copy_file(src, dst):
    if src.is_symlink() or not src.is_file():
        raise ValueError("Missing or unsafe file")
    dst.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(src, dst)

def copy_tree(src, dst):
    if not src.is_dir():
        raise ValueError("Missing build output")
    allowed = {".html",".js",".mjs",".css",".json",".webmanifest",".svg",".png",".jpg",".jpeg",".webp",".gif",
               ".ico",".mp3",".ogg",".wav",".woff",".woff2",".ttf",".gltf",".glb",".bin",".wasm",".zip",".txt",
               ".md",".webm",".mp4",".otf",".data",".py",".midi",".mid",".avif",".flac"}
    for p in src.rglob("*"):
        rel=p.relative_to(src)
        if p.is_symlink():
            raise ValueError("Symlink in build output")
        if not p.is_file():
            continue
        if any(x.startswith(".") for x in rel.parts) or p.suffix.lower() not in allowed and not p.name.lower().startswith(("license","notice","copying")):
            continue
        if p.name.lower() in {"package-lock.json","pnpm-lock.yaml","yarn.lock"} or re.search(r"(?i)(secret|credential|private[-_]key|\.env|\.map$)",p.name):
            continue
        copy_file(p,dst/rel)

def sanitize_index(path, optional_external=()):
    text=path.read_text(encoding="utf-8")
    # Remove remote analytics and approved optional network helpers. No other remote scripts silently dropped.
    def strip(m):
        url=m.group(2)
        if any(x in url for x in ("parris-analytics.", "cloud.umami.is", "google-analytics.com", "portal-adapter.js", *optional_external)):
            return ""
        raise ValueError("Unvendored remote script")
    text=re.sub(r"<script\b[^>]*\bsrc\s*=\s*(['\"])(https?://[^'\"]+)\1[^>]*>\s*</script\s*>",strip,text,flags=re.I)
    path.write_text(text,encoding="utf-8")

def fetch(url, path):
    path.parent.mkdir(parents=True, exist_ok=True)
    run(["curl","--proto","=https","--fail","--silent","--show-error","--retry","2","--max-time","90","-L",url,"-o",str(path)],timeout=110)

def build_candidate(key, src, dst):
    dst.mkdir(parents=True)
    if key in ("starhaven","waypoint"):
        copy_file(src/"index.html",dst/"index.html")
        sanitize_index(dst/"index.html",("parris-network.js",))
    elif key=="textgame":
        for name in ("index.html","styles.css","manifest.webmanifest","service-worker.js","src/app.mjs","src/engine.mjs"):
            copy_file(src/name,dst/name)
        sanitize_index(dst/"index.html")
        run(["node","--test","tests/engine.test.mjs"],cwd=src)
    elif key=="depths":
        for name in ("index.html","game_Version2.js","style.css","style_Version2.css"):
            copy_file(src/name,dst/name)
        page=dst/"index.html"
        sanitize_index(page)
        text=page.read_text().replace('<script>PortalAdapter.init("mystery-depths");</script>',"")
        page.write_text(text)
    elif key in ("drifter","midnight"):
        # Keep only reviewed source directories and build config, not tracked tool archives or node_modules.
        safe=src.parent/(key+"-build")
        safe.mkdir()
        for name in ("package.json","package-lock.json","index.html","vite.config.ts","vite.config.js","tsconfig.json","tsconfig.app.json"):
            if (src/name).is_file(): copy_file(src/name,safe/name)
        for name in ("src","public","assets"):
            if (src/name).is_dir():
                shutil.copytree(src/name,safe/name,ignore=shutil.ignore_patterns("node_modules",".git",".env*","*.zip","*.bin"))
        # Remove optional external script references from entrypoint before compiling.
        sanitize_index(safe/"index.html",("parris-network.js",))
        run(["npm","ci","--no-audit","--no-fund"],cwd=safe)
        run(["npm","run","build"],cwd=safe)
        copy_tree(safe/"dist",dst)
    else:
        raise ValueError("Unknown app")
    if not (dst/"index.html").is_file():
        raise ValueError("Missing entry point")
    # A local build is not a licence grant. This image is private owner use only.
    (dst/"JOSHOS-OWNER-NOTICE.txt").write_text("Owner-directed local use only. No public redistribution rights granted. Upstream and dependency rights remain applicable.\n")

def prepare(stage, source):
    stage.mkdir(parents=True,exist_ok=True)
    report=[]
    with tempfile.TemporaryDirectory(prefix="josh-sources-") as temp:
        for index,(key,name,category,repo,sha,detail) in enumerate(APPS):
            item={"id":"owner-"+key,"key":key,"name":name,"category":category,"repo":repo,"commit":sha,"description":detail,"port":17412+index,"status":"excluded"}
            target=stage/item["id"]
            try:
                src=checkout(repo,sha,Path(temp)/key)
                build_candidate(key,src,target)
                item["status"]="built"
                print("BUILT",key,flush=True)
            except Exception as e:
                shutil.rmtree(target,ignore_errors=True)
                item["reason"]=type(e).__name__+": build or source gate failed"
                print("EXCLUDED",key,item["reason"],flush=True)
            report.append(item)
    (stage/"report.json").write_text(json.dumps(report,indent=2)+"\n")
    print("Prepared",sum(x["status"]=="built" for x in report),"additional candidates")

if __name__=="__main__":
    prepare(Path(sys.argv[1]).resolve(),Path.cwd())
