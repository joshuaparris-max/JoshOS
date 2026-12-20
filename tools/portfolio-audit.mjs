#!/usr/bin/env node
// Public-safe portfolio reuse planning; no network, writes or app execution.
// A prior source/runtime review is reusable only at the same observed Git SHA.
// This is not a second project registry or proof of live runtime compatibility.
import { readFileSync } from "node:fs";
function planPortfolio(registry, observations = []) {
  if (!registry || registry.scope !== "public-safe" || !Array.isArray(registry.projects)) throw new Error("Expected the canonical public-safe project registry");
  if (!Array.isArray(observations)) throw new Error("Expected observations array");
  const ids = new Set(), rows = [], sources = new Map();
  const validSlug = /^[A-Za-z0-9_.-]+\/[A-Za-z0-9_.-]+$/;
  const validSha = /^[0-9a-f]{40}$/i;
  for (const x of observations) {
    if (!x || typeof x.repo !== "string" || !validSlug.test(x.repo) || !validSha.test(x.head || "") || sources.has(x.repo.toLowerCase())) throw new Error("Invalid or duplicate observation");
    if (x.reviewedHead != null && !validSha.test(x.reviewedHead)) throw new Error("Invalid reviewed SHA");
    if (x.evidence != null && !["tree","source","runtime"].includes(x.evidence)) throw new Error("Invalid evidence level");
    if ((x.reviewedHead == null) !== (x.evidence == null)) throw new Error("Evidence and reviewed SHA must occur together");
    sources.set(x.repo.toLowerCase(),x);
  }
  for (const p of registry.projects) {
    if (!p || p.partition !== "public" || p.isPrivate !== false || p.sensitive !== false || p.visibility !== "PUBLIC") throw new Error("Non-public record; refuse entire input");
    if (typeof p.id !== "string" || !/^[a-z0-9][a-z0-9-]*$/.test(p.id) || ids.has(p.id) || typeof p.repo !== "string" || !validSlug.test(p.repo)) throw new Error("Invalid registry identity");
    if (typeof p.isArchived !== "boolean" || typeof p.isFork !== "boolean") throw new Error("Missing archive/fork classification");
    ids.add(p.id);
    const observed = sources.get(p.repo.toLowerCase());
    const current = !!observed && observed.head === observed.reviewedHead && !!observed.evidence;
    let action = "inspect-source";
    if (p.isArchived || p.isFork) action = "resolve-canonical";
    else if (!observed) action = "resolve-head";
    else if (current && observed.evidence !== "tree") action = "reuse-review";
    rows.push({id:p.id,repo:p.repo,action,head:observed?.head??null,evidence:current?observed.evidence:"none"});
  }
  rows.sort((a,b)=>a.id<b.id?-1:a.id>b.id?1:0);
  const counts={};
  for(const row of rows) counts[row.action]=(counts[row.action]||0)+1;
  return {schemaVersion:1,scope:"public-safe",total:rows.length,counts,rows};
}
function selfTest() {
  const assert=(x,m)=>{if(!x)throw new Error(m);};
  const base={id:"sample",repo:"owner/sample",partition:"public",isPrivate:false,sensitive:false,visibility:"PUBLIC",isArchived:false,isFork:false};
  const wrap=projects=>({scope:"public-safe",projects});
  const a="a".repeat(40),b="b".repeat(40);
  const row=(p,o=[])=>planPortfolio(wrap([p]),o).rows[0];
  assert(row(base).action==="resolve-head","unknown head");
  assert(row(base,[{repo:base.repo,head:a,reviewedHead:a,evidence:"source"}]).action==="reuse-review","cache hit");
  assert(row(base,[{repo:base.repo,head:b,reviewedHead:a,evidence:"runtime"}]).action==="inspect-source","stale proof");
  assert(row(base,[{repo:base.repo,head:a,reviewedHead:a,evidence:"tree"}]).action==="inspect-source","tree is not code review");
  assert(row({...base,isFork:true}).action==="resolve-canonical","fork");
  assert(row({...base,isArchived:true}).action==="resolve-canonical","archive");
  assert(!("url" in row({...base,url:"https://example.com",note:"do not export"})),"minimal output");
  for(const x of [{...base,partition:"private"},{...base,isPrivate:true},{...base,sensitive:true},{...base,visibility:"PRIVATE"},base]){
    let failed=false;try{planPortfolio(wrap([base,x]));}catch{failed=true;}assert(failed,"must reject private or duplicate");
  }
  assert(planPortfolio(wrap([{...base,id:"z"},{...base,id:"a",repo:"owner/other"}])).rows[0].id==="a","deterministic ordering");
  return "portfolio audit self-test: passed";
}
if (process.argv[2] === "--self-test") {
  console.log(selfTest());
} else {
  const [registryPath, observationsPath] = process.argv.slice(2);
  if (!registryPath || process.argv.length > 4) {
    console.error("Usage: node tools/portfolio-audit.mjs PUBLIC_REGISTRY.json [PUBLIC_OBSERVATIONS.json]");
    process.exitCode = 2;
  } else {
    try {
      const registry = JSON.parse(readFileSync(registryPath, "utf8"));
      const observations = observationsPath ? JSON.parse(readFileSync(observationsPath, "utf8")) : [];
      console.log(JSON.stringify(planPortfolio(registry, observations), null, 2));
    } catch (err) {
      console.error("Portfolio audit refused input:", err.message);
      process.exitCode = 1;
    }
  }
}
