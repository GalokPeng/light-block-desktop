import {test} from 'node:test';
import assert from 'node:assert/strict';
import {existsSync, readFileSync} from 'node:fs';

const root=new URL('../site/public/',import.meta.url);
const html=slug=>readFileSync(new URL(slug+'index.html',root),'utf8');
const chapters=s=>Array.from(s.matchAll(/<(?:article|section) id="([^"]+)"/g),m=>m[1]);
test('homepages and guides have stable language URLs in search',()=>{
  const origin='https://lightblock.galok.cn/';
  const urls=[];
  for(const section of ['','guide/']){
    const languages={'zh-Hans':section,en:'en/'+section};
    for(const slug of Object.values(languages)){
      const page=html(slug);
      urls.push(origin+slug);
      assert.doesNotMatch(page,/src="\/language\.js"/);
      assert.ok(page.includes(`<link rel="canonical" href="${origin+slug}">`));
      for(const [lang,path] of Object.entries(languages)){
        assert.ok(page.includes(`<link rel="alternate" hreflang="${lang}" href="${origin+path}">`));
      }
    }
  }
  const sitemap=readFileSync(new URL('sitemap.xml',root),'utf8');
  const listed=Array.from(sitemap.matchAll(/<loc>([^<]+)<\/loc>/g),m=>m[1]);
  assert.deepEqual(listed.sort(),urls.sort());
  assert.ok(readFileSync(new URL('robots.txt',root),'utf8').includes('Sitemap: '+origin+'sitemap.xml'));
});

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
