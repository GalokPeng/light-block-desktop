(() => {
  const $ = s => document.querySelector(s);
  const en = document.documentElement.lang === 'en';
  const t = (zh, english) => en ? english : zh;
  const articles = [...document.querySelectorAll('article')];
  const links = [...document.querySelectorAll('#chapters a')];
  const input = $('#find'), results = $('#results'), menu = $('#menu');
  const title = document.title, language = $('.lang');
  const other = language.getAttribute('href');
  const normalize = s => s.normalize('NFKC').toLowerCase().replace(/[\s+]+/g, '');
  const index = [...document.querySelectorAll('article section')].map(section => {
    const chapter = links[articles.indexOf(section.closest('article'))].textContent;
    const heading = section.querySelector('h2').textContent;
    const lines = [...section.querySelectorAll('li,dl div,p')].map(el => el.innerText || el.textContent);
    return {section, chapter, heading, lines, text:normalize([chapter,heading,...lines].join(' '))};
  });
  function toggle(open) {
    menu.setAttribute('aria-expanded', String(open));
    $('aside').classList.toggle('open',open);
  }
  menu.hidden = false;
  menu.onclick = () => toggle(menu.getAttribute('aria-expanded') === 'false');
  function display(hash,scroll) {
    toggle(false);
    results.hidden = true;
    $('#pager').hidden = false;
    const target = document.getElementById(hash.slice(1));
    const current = target?.closest('article') || articles[0];
    const pos = articles.indexOf(current);
    articles.forEach((a,i) => {
      a.hidden = a !== current;
      if (a === current) links[i].setAttribute('aria-current','page');
      else links[i].removeAttribute('aria-current');
    });
    const pager = $('#pager');
    pager.replaceChildren();
    for (const i of [pos-1,pos+1]) {
      if(!links[i]) continue;
      const a = document.createElement('a');
      a.href = links[i].hash;
      a.rel = i < pos ? 'prev' : 'next';
      a.textContent = i < pos ? '← '+links[i].textContent : links[i].textContent+' →';
      pager.append(a);
    }
    document.title = pos ? links[pos].textContent+' · '+title : title;
    language.href = other+(target?.closest('article') ? hash : '');
    if(scroll) {
      if (target?.matches('article section')) target.scrollIntoView();
      else window.scrollTo(0,0);
      if(matchMedia('(min-width:861px)').matches) {
        const active = links[pos], sidebar = $('aside');
        if(active.offsetTop < sidebar.scrollTop+90 || active.offsetTop+45 > sidebar.scrollTop+sidebar.clientHeight)
          sidebar.scrollTop = active.offsetTop-sidebar.clientHeight/2;
      } else $('aside').scrollTop = 0;
    }
  }
  function visit() {
    input.value='';
    display(location.hash,true);
    $('#manual').focus({preventScroll:true});
  }
  window.addEventListener('hashchange',visit);
  document.addEventListener('click',e => {
    const a=e.target.closest('a[href^="#"]');
    if(a && a.hash===location.hash && !e.ctrlKey && !e.metaKey){e.preventDefault();visit();}
  });
  input.addEventListener('input', () => {
    const q=normalize(input.value);
    if(!q) {display(location.hash,true);return;}
    toggle(false);
    articles.forEach(a=>a.hidden=true);
    results.hidden=false;
    $('#pager').hidden=true;
    const body=results.querySelector('div');
    body.replaceChildren();
    const matches=index.filter(x=>x.text.includes(q));
    results.querySelector('h1').textContent=matches.length?
      t('找到 '+matches.length+' 个相关步骤',matches.length+' matching topics'):
      t('没有找到相关教程','No matching topics');
    if(!matches.length) {
      const p=document.createElement('p');
      p.textContent=t('试试「轮播」「声音」或「贴图」，也可清空搜索返回原章节。','Try “rotation”, “audio” or “pin”, or clear the search to return.');
      body.append(p);
    }
    for(const item of matches) {
      const a=document.createElement('a');
      a.href='#'+item.section.id;
      const snippet=item.lines.find(x=>normalize(x).includes(q))||item.lines[0];
      for(const [tag,text] of [['span',item.chapter],['strong',item.heading],['p',snippet]]) {
        const el=document.createElement(tag);el.textContent=text;a.append(el);
      }
      body.append(a);
    }
    window.scrollTo(0,0);
  });
  document.addEventListener('keydown',e=>{
    if(e.isComposing)return;
    if(e.key==='Escape'){
      if(!results.hidden){e.preventDefault();visit();}
      else toggle(false);
    }
    if(e.target===input && e.key==='Enter' && !results.hidden) results.querySelector('a')?.click();
    if(e.key==='/' && !e.ctrlKey && !e.altKey && !e.metaKey && !e.target.matches('input,textarea')){
      e.preventDefault();input.focus();
    }
  });
  const demo=$('#practice'), zoom=$('#zoom'), alpha=$('#opacity'), image=$('#canvas img');
  function paint(){
    image.style.transform='scale('+zoom.value/100+')';
    image.style.opacity=alpha.value/100;
    for(const el of [zoom,alpha])el.nextElementSibling.value=el.value+'%';
  }
  demo.hidden=false;
  demo.addEventListener('input',paint);
  demo.querySelector('button').onclick=()=>{zoom.value=alpha.value=100;paint();};
  image.addEventListener('wheel',e=>{
    if(!e.deltaY)return;
    e.preventDefault();
    const el=e.ctrlKey?alpha:zoom;
    el.value=Number(el.value)-Math.sign(e.deltaY)*(e.ctrlKey?5:10);
    paint();
  },{passive:false});
  document.documentElement.classList.add('ready');
  display(location.hash,!!location.hash);
})();
