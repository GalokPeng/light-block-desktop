import {test} from 'node:test';
import assert from 'node:assert/strict';
import {existsSync, readFileSync} from 'node:fs';

const root=new URL('../site/public/',import.meta.url);
const html=slug=>readFileSync(new URL(slug+'index.html',root),'utf8');
const chapters=s=>Array.from(s.matchAll(/<(?:article|section) id="([^"]+)"/g),m=>m[1]);
test('both guides share addressable steps, valid navigation and themed screenshots',()=>{
  const zh=chapters(html('guide/'));
  assert.ok(zh.length>=54);
  for(const prefix of ['','en/']){
    const guide=html(prefix+'guide/');
    assert.deepEqual(chapters(guide),zh);
    assert.ok(html(prefix).includes('href="/'+prefix+'guide/"'));
    const ids=Array.from(guide.matchAll(/ id="([^"]+)"/g),m=>m[1]);
    assert.equal(ids.length,new Set(ids).size);
    for(const [,fragment] of guide.matchAll(/href="#([^"]+)"/g))assert.ok(ids.includes(fragment),fragment);
    for(const [,image] of guide.matchAll(/data-theme-image="\/([^"]+)"/g)){
      for(const theme of ['dark','light'])assert.ok(existsSync(new URL(image+'-'+theme+'.webp',root)),image);
    }
    assert.ok(guide.includes('href="/'+(prefix?'':'en/')+'guide/"'));
    assert.ok(guide.includes('id="practice"'));
  }
});
