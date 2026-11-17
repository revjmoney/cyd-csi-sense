// CYD-CSI-SENSE by JMSCNC. Copyright (C) 2026 Rev. J. Money / JMSCNC.
// SPDX-License-Identifier: GPL-3.0-or-later; keep attribution, see NOTICE.md.
const fs=require('fs'), vm=require('vm'), assert=require('assert');
const html=fs.readFileSync('web/index.html','utf8');
const scripts=[...html.matchAll(/<script[^>]*>([\s\S]*?)<\/script>/g)].map(m=>m[1]).join('\n');
new vm.Script(scripts); // The complete dashboard must parse too.
const elements={};
function $(id){return elements[id]??=( {value:'',hidden:true,checked:false,disabled:false,textContent:'',selectedOptions:[{text:'selected'}]} );}
const steps=Array.from({length:4},(_,n)=>({dataset:{step:String(n)},hidden:true}));
let saved, failure=false;
const context=vm.createContext({$,URLSearchParams,document:{querySelectorAll:()=>steps},
 j:async()=>({setupDone:false,wifiSsid:'our router',hotspotSsid:'our phone',mode:3,retro:false}),
 post:async()=>({ok:true}),fetch:async(url,options)=>{saved={url,body:options.body};return {json:async()=>failure?{ok:false,err:'Password too short'}:{ok:true}};}});
const start=scripts.indexOf('let setupStep=0');assert(start>=0);
vm.runInContext(scripts.slice(start),context);
(async()=>{
 await new Promise(setImmediate);
 assert.strictEqual($('setupForm').hidden,false);
 assert.strictEqual($('wifiSsid').value,'our router');
 $('wizardStart').onclick();
 for(let i=0;i<3;i++)$('setupNext').onclick();
 assert.strictEqual(steps[3].hidden,false);
 assert.strictEqual($('setupSave').hidden,false);
 $('setupStyle').value='1';$('apPass').value='new-private-pass';$('group').value='new-group-pass';
 await $('setupSave').onclick();
 assert.strictEqual(saved.url,'/api/setup');
 assert.strictEqual(saved.body.get('retro'),'1');
 assert.strictEqual(saved.body.get('apPass'),'new-private-pass');
 assert.strictEqual($('apPass').value,''); // clear sensitive inputs after success
 assert.match($('setupResult').textContent,/Saved/);
 await $('defaultsStart').onclick();
 assert.strictEqual(saved.body.get('defaults'),'1');assert.strictEqual(saved.body.get('mode'),'3');
 assert.strictEqual(saved.body.has('apPass'),false);
 failure=true;await $('setupSave').onclick();
 assert.strictEqual($('setupResult').textContent,'Password too short');
 console.log('setup web: first-boot steps, save, defaults, secret clearing and errors passed');
})().catch(e=>{console.error(e);process.exitCode=1;});
