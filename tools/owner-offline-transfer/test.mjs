// Owner-only candidate interaction gates; real Chromium, no external requests.
import fs from 'node:fs';
import path from 'node:path';
import http from 'node:http';
import assert from 'node:assert/strict';
import { chromium } from 'playwright';

const root=path.resolve(process.argv[2]);
const reportPath=path.join(root,'report.json');
const report=JSON.parse(fs.readFileSync(reportPath,'utf8'));
const CSP="default-src 'self'; script-src 'self' 'unsafe-inline' 'wasm-unsafe-eval'; style-src 'self' 'unsafe-inline'; img-src 'self' data: blob:; media-src 'self' data: blob:; font-src 'self' data:; connect-src 'self'; worker-src 'self' blob:; object-src 'none'; frame-src 'none'; frame-ancestors 'none'; base-uri 'none'; form-action 'none'";
const MIME={html:'text/html; charset=utf-8',js:'text/javascript',mjs:'text/javascript',css:'text/css',json:'application/json',webmanifest:'application/manifest+json',svg:'image/svg+xml',png:'image/png',jpg:'image/jpeg',jpeg:'image/jpeg',webp:'image/webp',gif:'image/gif',mp3:'audio/mpeg',ogg:'audio/ogg',wav:'audio/wav',wasm:'application/wasm',zip:'application/zip',woff2:'font/woff2',woff:'font/woff',gltf:'model/gltf+json',glb:'model/gltf-binary',py:'text/plain; charset=utf-8'};
function server(dir,port){
  return new Promise((resolve,reject)=>{
    const srv=http.createServer((req,res)=>{
      try {
        if(req.headers.host!=='127.0.0.1:'+port) throw Error('Host');
        const rel=decodeURIComponent(new URL(req.url,'http://localhost').pathname).replace(/^\/+/,'')||'index.html';
        const file=path.resolve(dir,rel);
        if(!file.startsWith(dir+path.sep)||!fs.statSync(file).isFile()||fs.lstatSync(file).isSymbolicLink()) throw Error('Path');
        res.writeHead(200,{'Content-Type':MIME[file.split('.').pop()]||'application/octet-stream','Content-Security-Policy':CSP,'X-Content-Type-Options':'nosniff','Referrer-Policy':'no-referrer','Cache-Control':'no-cache'});
        fs.createReadStream(file).pipe(res);
      }catch{res.writeHead(404);res.end();}
    });
    srv.once('error',reject);srv.listen(port,'127.0.0.1',()=>resolve(srv));
  });
}
const wait={timeout:45000};
async function test(app,page,base){
  await page.goto(base,{waitUntil:'domcontentloaded',timeout:60000});
  switch(app.key){
    case 'buckland':
      await page.getByRole('button',{name:/resume game/i}).click(wait);
      await page.keyboard.down('KeyW');await page.waitForTimeout(800);await page.keyboard.up('KeyW');
      await page.keyboard.press('KeyE');
      await page.getByRole('heading',{name:'Equipment'}).waitFor(wait);
      await page.getByRole('heading',{name:/Crafting/}).waitFor(wait);
      return 'Procedural game resumed; movement and inventory/crafting UI verified. Legacy GPU performance untested.';
    case 'repotown':{
      await page.waitForFunction(()=>window.__town?.state&&window.__town?.houses?.length===188,undefined,{timeout:90000});
      const result=await page.evaluate(()=>{
        const h=window.__town.houses.find(x=>x.visibility==='private');
        return h&&window.__town.enterHome(h.coordinate);
      });
      assert(result,'Fictional residence could not be entered');
      await page.waitForFunction(()=>window.__town.state().mode==='house',undefined,wait);
      return 'Privacy-gated 188-house town loaded and fictional residence entered. Offline single-player only.';
    }
    case 'wilds':
      await page.waitForFunction(()=>window.game&&window.pyscript_ready===true,undefined,{timeout:120000});
      await page.locator('#cmd').fill('look');
      await page.locator('#send').click();
      await page.waitForFunction(()=>document.querySelector('#out')?.textContent.includes('Tutorial Step 2/6'),undefined,wait);
      return 'Local Python engine and first tutorial action verified.';
    case 'wilds-reloaded':{
      const button=page.locator('#choices button').first();
      await button.waitFor(wait);
      const previous=await page.locator('#story-text').innerText();
      await button.click();
      await page.waitForFunction(before=>document.querySelector('#story-text')?.textContent!==before,previous,wait);
      return 'Story starts and a real choice advances it; full campaign/save behaviour untested.';
    }
    case 'cards':
      await page.locator('#addBtn').click(wait);
      await page.locator('#f_name').fill('Offline fixture card');
      await page.locator('#saveBtn').click();
      await page.locator('#grid').getByText('Offline fixture card',{exact:false}).first().waitFor(wait);
      await page.reload({waitUntil:'domcontentloaded'});
      await page.locator('#grid').getByText('Offline fixture card',{exact:false}).first().waitFor(wait);
      return 'Local manual card creation and IndexedDB reload verified. Remote lookup/OCR/sync excluded.';
    case 'piano':
      await page.locator('#keyboard .key').first().waitFor(wait);
      await page.locator('#fit-width').click(wait);
      assert(await page.locator('#keyboard .key').count()>10);
      return 'Virtual keyboard layout and fit control verified; MIDI, audio and online score tools not verified.';
    default: throw Error('Unknown application test');
  }
}
const browser=await chromium.launch({headless:true,args:['--use-gl=angle','--use-angle=swiftshader','--enable-unsafe-swiftshader','--no-sandbox']});
try{
  for(const app of report){
    if(app.status!=='built') continue;
    const dir=path.join(root,app.id), base='http://127.0.0.1:'+app.port+'/';
    let srv,ctx;
    try{
      srv=await server(dir,app.port);
      ctx=await browser.newContext({viewport:{width:1024,height:768},serviceWorkers:'block'});
      const outside=new Set(),errors=[];
      await ctx.route('**/*',route=>{
        const u=route.request().url();
        if(u.startsWith(base)||u.startsWith('data:')||u.startsWith('blob:'))return route.continue();
        outside.add(route.request().resourceType());
        return route.abort('blockedbyclient');
      });
      const page=await ctx.newPage();
      page.on('pageerror',err=>errors.push(err.name));
      app.test=await test(app,page,base);
      assert.equal(errors.length,0,'Page exception occurred');
      const external=await page.evaluate(()=>performance.getEntriesByType('resource').filter(x=>/^https?:/.test(x.name)&&!x.name.startsWith(location.origin)).length);
      assert.equal(external,0,'Unexpected external runtime resource');
      // Never treat a dependency blocked by the offline firewall as an offline success.
      assert.equal(outside.size,0,'External requests attempted');
      app.status='interaction-passed';
      console.log('OFFLINE INTERACTION PASS',app.key);
    }catch(e){
      app.status='excluded';
      app.reason='Offline interaction gate failed: '+String(e.message).split('\n')[0].slice(0,200);
      console.log('OFFLINE INTERACTION EXCLUDED',app.key,app.reason);
    }finally{
      if(ctx)await ctx.close().catch(()=>{});
      if(srv)await new Promise(r=>srv.close(r));
      fs.writeFileSync(reportPath,JSON.stringify(report,null,2)+'\n');
    }
  }
}finally{await browser.close();}
console.log('Additional verified interaction tests:',report.filter(x=>x.status==='interaction-passed').length);
if(!report.some(x=>x.status==='interaction-passed'))process.exitCode=1;
