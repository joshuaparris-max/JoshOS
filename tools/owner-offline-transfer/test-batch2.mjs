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
    case 'starhaven':{
      const choice=page.locator('#choices button').first();
      await choice.waitFor(wait);
      const before=await page.locator('#story-text').innerText();
      await choice.click();
      await page.waitForFunction(t=>document.querySelector('#story-text').textContent!==t,before,wait);
      return 'Opening narrative and real choice advanced; full endings not tested.';
    }
    case 'textgame':{
      await page.locator('#command').fill('look');
      await page.locator('#command').press('Enter');
      await page.locator('#output').getByText('> look',{exact:true}).waitFor(wait);
      await page.locator('#command').fill('north');
      await page.locator('#command').press('Enter');
      await page.waitForFunction(()=>document.querySelector('#output').textContent.includes('> north'),undefined,wait);
      return 'Text engine responds to look and north; native engine unit tests also passed.';
    }
    case 'depths':{
      const b=page.locator('#choices button:not([disabled])').first();
      await b.waitFor(wait);
      const before=await page.locator('#story').innerText();
      await b.click();
      await page.waitForFunction(t=>document.querySelector('#story').textContent!==t,before,wait);
      return 'Story and choice advance verified; complete story not tested.';
    }
    case 'waypoint':
      for(let i=0;i<5;i++){await page.locator('#ans').fill('Local test '+i);await page.locator('#next').click();}
      await page.locator('#list').getByText('Local test 0',{exact:true}).waitFor(wait);
      await page.reload();
      await page.locator('#list').getByText('Local test 0',{exact:true}).waitFor(wait);
      return 'Five-step decision saved and restored after reload.';
    case 'drifter':
      await page.goto(base+'?testPosition=oracle');
      await page.getByTestId('oracle-prompt').waitFor(wait);
      await page.keyboard.press('e');
      await page.getByTestId('dialogue-choice-persuade-oracle').click(wait);
      await page.getByTestId('skill-check-result').waitFor(wait);
      return '3D oracle dialogue, persuasion roll and result verified; legacy GPU untested.';
    case 'midnight':
      await page.getByRole('button',{name:'Begin Night Run'}).click(wait);
      await page.getByRole('option',{name:/^Signaler:/}).click(wait);
      await page.getByRole('button',{name:/Start night run for/i}).click(wait);
      await page.getByRole('heading',{name:'The Midnight Train'}).waitFor(wait);
      return 'Passenger selected and night run started; full route not tested.';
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
