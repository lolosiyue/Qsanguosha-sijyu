'use strict';

// A verdict captures a specific before/after pair. It never runs a patch.
const verdicts = {pending:'未決定',adopt:'採納候選',keep:'保留原版',revise:'請再修改'};
const parts = {skill:'技能 C++',ai:'isolated AI'};
const proposalFor = (x,t)=>data.proposals?.[x.name+'/'+t.name];
const offer = ()=>proposalFor(g,s);
const proposalState = new Map();
function proposalStatus(v){
 if(v.skill==='keep'&&v.ai==='keep')return 'keep';
 if(v.skill==='adopt'&&v.ai==='adopt')return 'adopt';
 if(v.skill==='revise'||v.ai==='revise')return 'fix';
 return 'hold';
}
function checkProposal(raw){
 const v=raw.proposal;
 if(raw.platform||typeof v?.key!=='string'||!/^[a-f0-9]{64}$/.test(v.key)||
    ![v.skill,v.ai].every(a=>typeof a==='string'&&Object.hasOwn(verdicts,a))||
    proposalStatus(v)!==raw.status)throw Error('候選版本、技能決定或 AI 決定無效。');
 return {key:v.key,skill:v.skill,ai:v.ai};
}
function verdictText(v){
 return Object.keys(parts).map(k=>parts[k]+' · '+verdicts[v[k]]).join('　／　');
}
function decisionNote(r){
 return r.proposal?[verdictText(r.proposal),'候選 '+r.proposal.key,r.note].filter(Boolean).join('\n'):r.note;
}
function proposalLink(){
 const p=offer();
 if(!p)return;
 const btn=el('button',''),r=record(),v=drafts.get(id(g,s))?.proposal||(live(r)&&r.proposal);
 btn.className='proposalLink';
 btn.id='proposalLink';
 btn.append(el('strong',p.error?'候選需複核':'查看修改前後的完整代碼 →'),
   el('span',p.error||(v?verdictText(v):'技能 C++ 與 isolated AI 可分開評審')));
 btn.onclick=()=>{view='proposal';render()};
 $('content').prepend(btn);
}

// Preserve all source lines, including blank lines, tabs and removed declarations.
function sectionRows(files){
 return files.flatMap((file,index)=>{
  const left=file.before.split('\n'),right=file.after.split('\n');
  return file.sections.map(block=>({
   ...block,file,index,
   left:left.slice(block.start-1,block.start-1+block.count),
   right:right.slice(block.next-1,block.next-1+block.size)
  }));
 });
}
function renderCode(section,mode){
 const {left,right,start,next,ops}=section;
 const changed=ops.some(([op])=>op!=='equal');
 if(!changed&&mode==='changes')return '';
 const side=mode==='before'||mode==='after';
 const title=`<div class="partTitle"><strong>${esc(section.label)}</strong>${badge(!changed?'保留':!right.length?'移除':'修改',!changed?'':!right.length?'bad':'good')}<span>${esc(section.file.path)}</span></div>`;
 const cell=(lines,offset,i,cls='')=>i===null?'<div class="gapLine"></div>':
  `<div class="sourceLine ${cls}" data-line="${offset+i}"><code>${esc(lines[i])}</code></div>`;
 if(side){
  const lines=mode==='before'?left:right, offset=mode==='before'?start:next;
  return title+(lines.length?lines.map((_,i)=>cell(lines,offset,i)).join(''):'<div class="gone">此區段已移除</div>');
 }
 const rows=[];
 for(const [op,a,b,c,d] of ops){
  if(op==='equal'&&mode==='changes'){
   rows.push(`<div class="unchanged">省略 ${b-a} 行相同代碼</div>`);continue;
  }
  const isEdit=op!=='equal';
  for(let k=0;k<Math.max(b-a,d-c);k++){
   const i=a+k<b?a+k:null, j=c+k<d?c+k:null;
   rows.push(`<div class="sourcePair">${cell(left,start,i,isEdit?'cut':'')}${cell(right,next,j,isEdit?'put':'')}</div>`);
  }
 }
 return title+rows.join('');
}
function showFullFile(file,initial){
 const name=file.path.split('/').pop();
 modal('完整檔案 · '+name,`<div class="stack">
 <div class="title"><div class="row"><button data-version="before">修改前</button><button data-version="after">修改後</button>
 ${file.ref?`<button data-version="git">Git · ${esc(file.ref.name)} ${file.ref.sha.slice(0,8)}</button>`:''}</div>
 <div class="row"><button id="gotoCode">定位首段</button><button id="downloadFile">下載此版本</button></div></div>
 <small id="fileMeta"></small><pre id="whole" tabindex="0"></pre></div>`);
 const box=$('modal'),pre=$('whole');
 box.classList.add('fullSource');
 box.addEventListener('close',()=>box.classList.remove('fullSource'),{once:true});
 function referenceLine(block){
  const source=file.ref.text.replaceAll('\r\n','\n');
  for(const [key,offset,n] of [['before',block.start,block.count],['after',block.next,block.size]]){
   if(!n)continue;
   const part=file[key].split('\n').slice(offset-1,offset-1+n).join('\n');
   const i=source.indexOf(part);
   if(i>=0&&i===source.lastIndexOf(part))return source.slice(0,i).split('\n').length;
  }
  return 0;
 }
 function fill(k){
  const before=k==='before',git=k==='git';
  const body=git?file.ref.text:file[k], head=git?file.ref.sha.slice(0,8):k;
  const hash=git?file.ref.hash:before?file.original:file.candidate;
  const block=file.sections[0];
  const first=git?referenceLine(block):before?block.start:block.next;
  pre.textContent=body;
  $('gotoCode').textContent=first?'定位 L'+first:'查無區段';
  $('gotoCode').disabled=!first;
  $('gotoCode').onclick=()=>{
   pre.scrollLeft=0;
   pre.scrollTop=Math.max(0,first-2)*parseFloat(getComputedStyle(pre).lineHeight);
  };
  if(first)$('gotoCode').click();else pre.scrollTop=0;
  $('fileMeta').textContent=(git?file.ref.path:file.path)+' · '+(body.split('\n').length-Number(body.endsWith('\n')))+' 行 · SHA-256 '+hash;
  for(const b of box.querySelectorAll('[data-version]'))b.classList.toggle('selected',b.dataset.version===k);
  $('downloadFile').onclick=()=>download(head+'-'+name,git?body:file.bom+body.replaceAll('\n',file.eol),'text/plain;charset=utf-8');
 }
 for(const b of box.querySelectorAll('[data-version]'))b.onclick=()=>fill(b.dataset.version);
 fill(initial);
}

function proposal(){
 const p=offer(),r=record(),key=id(g,s),draft=drafts.get(key);
 if(p.error){
  $('content').innerHTML=`<div class="focus"><h3>無法產生完整對照</h3>${esc(p.error)}</div>`;
  return;
 }
 const v={key:p.key,skill:'pending',ai:'pending',...(draft?.proposal||(live(r)&&r.proposal))};
 const state=proposalState.get(key)||{part:'skill',mode:'both',focus:'all'};
 proposalState.set(key,state);
 const pick=k=>`<label>${parts[k]}<select id="vote-${k}">${Object.entries(verdicts).map(([id,title])=>
  `<option value="${id}" ${v[k]===id?'selected':''}>${title}</option>`).join('')}</select></label>`;
 $('content').innerHTML=`<div class="proposalBody">
 <section class="proposalIntro">
 <div class="title"><div class="row"><h2>${esc(s.translation)} · 候選對照</h2>${badge('尚未套用','warn')}
 <small>工作樹 → 候選 ${p.key.slice(0,10)}</small></div>
 <div class="row"><button class="link" id="showNotes">策略與取捨</button><button id="toggleList">武將清單</button></div></div>
 <p>${esc(p.contract)}</p>
 <div class="prVersions">${badge(p.matchesRef?'技能本體與 '+data.refName+' '+data.ref.slice(0,8)+' 一致':'技能本體與參照有差異',p.matchesRef?'good':'warn')}
 ${badge(data.aiRevision?'isolated · origin/main '+data.aiRevision.ref.slice(0,8)+(data.aiRevision.matches?' 與本機相同':' 與本機有差異'):'isolated · 本機來源')}
 ${data.aiRevision?.oldHook&&!data.aiRevision.newHook?badge('AI 參照仍使用 @@tuxi','warn'):''}
 </div>
 <div id="prNotes" hidden><div class="rule">${esc(textOnly(s.description))}</div><div class="prNoteGrid">${Object.keys(parts).map(k=>
  `<div><h3>${parts[k]}</h3><ul>${p.notes[k].map(n=>'<li>'+esc(n)+'</li>').join('')}</ul></div>`).join('')}</div></div>
 </section>
 <div class="prControls">
  <div class="prSwitch" role="group" aria-label="候選內容"><button data-part="skill">技能 C++</button><button data-part="ai">isolated AI</button></div>
  <select id="section" aria-label="對照區段"></select>
  <select id="mode" aria-label="閱讀模式"><option value="both">完整並排</option><option value="changes">只看差異</option><option value="before">只看修改前</option><option value="after">只看修改後</option></select>
  <button id="expand">放大閱讀</button>
 </div>
 <div class="prCaption"><span id="changeNote"></span><small id="changeCount"></small></div>
 <section class="sourceFrame">
  <div class="prHead"></div>
  <div id="sourceBody" tabindex="0" aria-label="修改前後完整程式碼"></div>
 </section>
 <div class="title fileLinks"><div class="row" id="fullFiles"></div><button id="patch">下載該項差異檔</button></div>
 <section class="box" id="votes"><div class="title"><h3>你的決定</h3><small>只儲存審核紀錄，不改動遊戲檔案。</small></div>
 <div class="voteBar">${pick('skill')}${pick('ai')}
 <label>補充意見<textarea rows="1" id="candidateNote" placeholder="例如保留北伐配合"></textarea></label><button class="primary" id="voteSave">儲存決定</button></div>
 <div class="prMessage" id="voteMsg" role="status"></div></section>
 </div>`;
 const frame=$('sourceBody'),section=$('section'),mode=$('mode');
 const narrow=matchMedia('(max-width:760px)').matches;
 if(narrow&&!state.mobile){state.mobile=true;state.mode='after'}
 mode.value=state.mode;
 const openNotes=()=>{
  $('prNotes').hidden=!state.notes;
  $('showNotes').textContent=state.notes?'收起說明':'策略與取捨';
  $('showNotes').setAttribute('aria-expanded',String(!!state.notes));
 };
 $('showNotes').onclick=()=>{state.notes=!state.notes;openNotes()};openNotes();
 $('toggleList').onclick=()=>document.body.classList.toggle('withList');
 let sections;
 function draw(){
  const single=state.mode==='before'||state.mode==='after';
  const rows=state.focus==='all'?sections:[sections[Number(state.focus)]];
  const counts=rows.reduce((v,x)=>[v[0]+x.count,v[1]+x.size],[0,0]);
  const label=(side,n)=>`<div class="${side}">${side==='old'?'−　修改前 · 工作樹':'＋　修改後 · 候選'}<small>${n} 行</small></div>`;
  const head=document.querySelector('.prHead');
  head.classList.toggle('single',single);
  head.innerHTML=(state.mode==='after'?'':label('old',counts[0]))+(state.mode==='before'?'':label('new',counts[1]));
  frame.innerHTML=rows.map(row=>renderCode(row,state.mode)).join('')||'<div class="gone">此區段兩版相同，可用「完整並排」查看。</div>';
  frame.scrollTop=0;
  $('changeCount').textContent=rows.length+' 個區段 · '+(state.mode==='changes'?'略過相同行':'含完整區段');
 }
 function selectPart(k){
  if(k!==state.part){state.focus='all';state.part=k}
  const files=p.files[k];
  for(const b of document.querySelectorAll('[data-part]')){
   b.classList.toggle('selected',b.dataset.part===k);
   b.setAttribute('aria-pressed',String(b.dataset.part===k));
  }
  sections=sectionRows(files);
  section.replaceChildren(new Option('全部相關代碼','all'),...sections.map((a,i)=>new Option((i+1)+' · '+a.label,String(i))));
  section.value=state.focus;
  $('changeNote').textContent=p.notes[k][0];
  $('fullFiles').replaceChildren(el('small','完整檔案'),...files.map(file=>{
   const b=el('button',file.path.split('/').pop()+' ↗');
   b.onclick=()=>showFullFile(file,state.mode==='before'?'before':'after');return b;
  }));
  $('patch').textContent='下載 '+parts[k]+' 差異檔';
  $('patch').onclick=()=>download(g.name+'-'+s.name+'-'+k+'-'+p.key.slice(0,10)+'.patch',files.map(f=>f.patch).join(''),'text/plain;charset=utf-8');
  draw();
 }
 for(const b of document.querySelectorAll('[data-part]'))b.onclick=()=>selectPart(b.dataset.part);
 section.onchange=()=>{state.focus=section.value;draw()};
 mode.onchange=()=>{state.mode=mode.value;draw()};
 selectPart(state.part);
 $('expand').onclick=()=>{
  const on=document.body.classList.toggle('reading');
  $('expand').textContent=on?'退出放大':'放大閱讀';
  if(on)frame.focus({preventScroll:true});
 };
 const note=$('candidateNote');
 note.value=draft?.note??(live(r)?r.note:'');
 function message(){
  const msg=$('voteMsg');
  const mismatch=v.skill!==v.ai&&[v.skill,v.ai].includes('adopt');
  const text=drafts.has(key)?'有未儲存的變更。':!live(r)&&r?'舊版紀錄已保留，需重新評審。':
   r?.proposal?'已記錄 · '+verdictText(v)+'。':r?'儲存後將更新本技能的審核決定。':'尚未儲存決定。';
  msg.textContent=text+(mismatch?' 選人入口必須配套，單邊採納仍需調整。':'');
  msg.classList.toggle('warning',mismatch);
 }
 function remember(){
  drafts.set(key,{status:proposalStatus(v),proposal:{...v},note:note.value});message();
 }
 for(const k of Object.keys(parts)){
  const input=$('vote-'+k);
  input.onchange=()=>{v[k]=input.value;remember()};
 }
 note.oninput=remember;message();
 $('voteSave').onclick=async()=>{
  if(v.skill==='pending'&&v.ai==='pending')return flash('請先決定技能或 AI 其中一項。');
  const saved={...base(),status:proposalStatus(v),proposal:{...v},note:note.value.trim()};
  const draftAtSave=drafts.get(key);
  try{
   await write([[key,saved]]);
   if(drafts.get(key)===draftAtSave)drafts.delete(key);
   updateList(true);
   if(id(g,s)===key&&view==='proposal'){
    const top=frame.scrollTop;render();$('sourceBody').scrollTop=top;
   }else render();
   flash('已儲存決定，遊戲檔案維持原樣。');
  }catch(e){error(e)}
 };
}
