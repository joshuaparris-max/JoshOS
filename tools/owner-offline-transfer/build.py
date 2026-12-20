#!/usr/bin/env python3
"""Build owner-directed copies of reviewed public-source apps for encrypted local transfer. Never publish plaintext payloads."""
import hashlib, html, json, os, re, shutil, subprocess, sys, tempfile
from pathlib import Path
from urllib.parse import quote

# Pin reviewed sources; never import saves, configuration, credentials, Git histories or user records.
APPS = [
    ("buckland", "Buckland Blocks / Voxelvale", "Games", "Parris-Tech-Services/BucklandBlocks", "e8d6fbfbe91dbbdec2dfecc8cae68f2f0d63e8b3", "Procedural single-player world; online map features disabled"),
    ("repotown", "Repository Town", "Games", "joshualparris/RepoTown-Desktop", "1f483def76e043299c47c1a28dce65205cf5a0a6", "Privacy-audited desktop game; optional multiplayer excluded"),
    ("wilds", "Whispering Wilds", "Games", "Parris-Tech-Services/whispering-wilds", "04ba178fd54f14d10e5d15fd3c5e02c1ef577a3d", "Local Python runtime and approved game files"),
    ("wilds-reloaded", "Whispering Wilds Reloaded", "Games", "joshuaparrisdadlan-stack/WhisperingWildsReloaded", "fc571812c72f8608e04d137cdaecc6bdc0659a4f", "Single-page local game"),
    ("cards", "JoshCards", "Creative", "Parris-Tech-Services/JoshCards", "e767a0a0d050b555503b4c9e3cce780188967891", "Manual cards and local collection; lookup, OCR and sync not included"),
    ("piano", "ParrisPiano", "Creative", "Parris-Tech-Services/ParrisPiano", "2cde462253482b1d84a9e6099808b4ad330f951a", "Local keyboard/control UI; MIDI hardware untested; online tools remain online"),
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
    if key=="buckland":
        env={k:v for k,v in os.environ.items() if not k.startswith("VITE_")}
        run(["npm","ci","--no-audit","--no-fund"],cwd=src,env=env)
        run(["npm","run","build:client"],cwd=src,env=env)
        copy_tree(src/"dist/public",dst)
        copy_file(src/"LICENSE",dst/"LICENSE")
        sanitize_index(dst/"index.html")
    elif key=="repotown":
        run(["node","tools/privacy-gate.mjs","game"],cwd=src)
        run(["node","--test","tests/offline-interactions.mjs"],cwd=src)
        copy_tree(src/"game",dst)
        sanitize_index(dst/"index.html")
    elif key=="wilds":
        for name in ("index.html","voices.css","voices.js","manifest.webmanifest"):
            copy_file(src/name,dst/name)
        for p in src.glob("VO[0-9][0-9][0-9].mp3"):
            copy_file(p,dst/p.name)
        page=dst/"index.html"
        text=page.read_text(encoding="utf-8")
        # Preserve original Python game; replace its remote PyScript loader with a local pinned Pyodide runtime.
        m=re.search(r'(?m)^\s*<script type="py">([\s\S]*?)</script>',text)
        if not m: raise ValueError("Missing Python game")
        (dst/"game.py").write_text(m.group(1),encoding="utf-8")
        text=text[:m.start()]+('<script src="vendor/pyodide/pyodide.js"></script>\n<script src="local-python.js"></script>')+text[m.end():]
        text=re.sub(r'<link\b[^>]*href="https://pyscript\.net/[^"]+"[^>]*>',"",text,flags=re.I)
        text=re.sub(r'<script\b[^>]*src="https://pyscript\.net/[^"]+"[^>]*>\s*</script>',"",text,flags=re.I)
        page.write_text(text,encoding="utf-8")
        sanitize_index(page)
        runtime=dst/"vendor/pyodide"
        for name in ("pyodide.js","pyodide.asm.js","pyodide.asm.wasm","python_stdlib.zip","pyodide-lock.json"):
            fetch("https://cdn.jsdelivr.net/pyodide/v0.26.1/full/"+name,runtime/name)
        (dst/"local-python.js").write_text(
            'window.addEventListener("DOMContentLoaded", async()=>{try {const py=await loadPyodide({indexURL:new URL("./vendor/pyodide/",location.href).href}); await py.runPythonAsync(await (await fetch("./game.py")).text());}catch(e){console.error("Local Python startup failed",e);}});')
    elif key=="wilds-reloaded":
        copy_file(src/"index.html",dst/"index.html")
        sanitize_index(dst/"index.html")
    elif key=="cards":
        for name in ("index.html","styles.css","app.js","catalog-data.js","manifest.webmanifest","icons/icon.svg"):
            copy_file(src/name,dst/name)
        # Empty local collection; never copy sync target, spreadsheet, SQL, or credentials.
        (dst/"config.js").write_text("window.JOSHCARDS_SYNC=null;\n")
        sanitize_index(dst/"index.html",("tesseract.js",))
        # No service worker from the hosted app: runtime is local and immutable.
        js=dst/"app.js"
        text=js.read_text()
        # Provide a safe explicit opt-out of remote sync even if a UI attempts setup.
        text=text.replace("function syncCfg() {","function syncCfg() { return null; /* owner offline edition */ }\nfunction unusedOnlineSyncCfg() {",1)
        js.write_text(text)
    elif key=="piano":
        for name in ("index.html","midi-keyboard.js"):
            copy_file(src/name,dst/name)
        sanitize_index(dst/"index.html",("cdn.jsdelivr.net/npm/@tonejs/midi", "unpkg.com/vexflow", "parris-network.js"))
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
            item={"id":"owner-"+key,"key":key,"name":name,"category":category,"repo":repo,"commit":sha,"description":detail,"port":17406+index,"status":"excluded"}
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
