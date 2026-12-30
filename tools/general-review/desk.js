'use strict';
const $ = id => document.getElementById(id);
const data = JSON.parse($('snapshot').textContent);
const generals = new Map(data.generals.map(g=>[g.name,g]));
const apple = !!data.cloud;
const prior = data.archive||[];
const platforms = {
 gui:['GUI','Windows 桌面版。移到武將、標記與牌上，核對浮窗層級和收起後的操作。'],
 tui:['TUI','記錄終端行列數。用鍵盤焦點或詳情查看同等資訊，核對窄欄、全形字與更新順序。'],
 sheet:['Sheets','在實際試算表核對儲存格、附註與選取詳情。切換座位，確認未授權的牌面沒有送到表格。'],
 linux:['Linux','原生桌面版。記錄桌面環境、縮放與字型，核對滑鼠提示、資源載入和特效。'],
 phone:['手機','Android 觸控。透過點按、長按或詳情查看資訊，檢查手指遮擋、橫豎比例與返回。'],
 xp:['XP','Windows XP 舊版客戶端。記錄解析度、字型與圖形後端，核對提示、圖層及降級效果。'],
 old:['舊手機','記下實際系統、型號、記憶體與解析度。重點看低解析度重疊、切回前景及連續特效後的輸入。'],
 web:['網頁','註明瀏覽器、縮放及單機或連線模式。檢查游標和觸控入口、重連後的區域更新。'],
 tv:['TV','Android TV。只用方向鍵、OK、返回與操作群組的詳情，核對遠距可讀性和焦點復原。'],
 mac:['macOS','Grok 雲端。記錄 macOS 版本、顯示比例與實際客戶端，核對游標提示、視窗縮放和字型。'],
 ios:['iOS','Grok 雲端。記錄系統與裝置或模擬器，核對點按詳情、安全區、橫向觸控及切回前景。']
};
const areas = {
 role:['角色 UI','看本人與其他座位的武將、體力、狀態與技能按鈕。角色刷新後不得遮住裝備及確認、取消按鈕。'],
 hover:['武將詳情','滑鼠懸停或使用等效詳情入口。核對技能原文、增減技能、次數、持續時間和收起後焦點。'],
 mark:['標記','核對圖示、名稱、數值、來源、有效期及歸零移除。觀察失去技能或回合切換後的狀態。'],
 pile:['牌堆','武將私人牌堆的名稱、數量、來源及取回時機。本人和旁觀座位分開記錄，暗牌不可洩漏。'],
 hand:['手牌區','核對移入移出、張數、重排、選牌狀態及可見範圍。其他玩家只能看到規則允許的資訊。'],
 equip:['裝備區','核對替換、失去、多欄、廢除及重繪層級。裝備圖與提示不能壓住手牌或落到武將圖後。'],
 fx:['特殊效果','對照發動者、目標、指示線、移牌、音畫與戰報先後。無動畫介面核對等效文字及操作恢復。']
};
const states = {ok:'通過',fail:'問題',block:'受阻',na:'不適用'};
const decisions = {keep:'保留實作',fix:'需修改',hold:'待確認'};
const decisionLabels = {...decisions,adopt:'已採納 · 待套用'};
const views = ['review','source','proposal','ui','history'];
const hints = {
 tuxi:['hand fx role','確認摸牌前的可選人數。取一張、放棄、第二名目標先失去手牌時，分別核對少摸數、手牌來源和戰報。','將選人接到實際詢問入口。核對候選、最低與最高人數、敵我評估及空選。用真實決策確認 AI 走到對應策略。'],
 yiji:['pile hover hand','扣置後看收牌者牌堆。多名郭嘉分別放牌、贈予者陣亡或失技、牌離堆及摸牌階段取回時，核對來源數量與隱私。','分開記錄發動、分配對象、扣置張數和取回。檢查公開資訊只含獲准的來源統計。'],
 luoyi:['mark hover fx','發動後看標記與增傷。回合結束後再看一次，到許褚下次回合開始時確認清除。核對技能正文和浮窗用詞。','核對跳過摸牌、翻牌去向、【殺】或【決鬥】增傷及效果期限。AI 應依有效狀態估算傷害。'],
 guanxing:['fx hand hover','記錄本人和下家判定、摸牌順序，以及跳過摸牌時的排列。未獲授權座位看不到牌序。','按實際判定和摸牌順序評估持牌收益。比較可用性、上限及下家關係。'],
 jianxiong:['hand hover fx','核對獲得傷害牌、改摸一張、放棄。傷害牌已移走時，檢查可選項及提示。','自身效果直接結算。核對選項和傷害牌的實際去向，避免重複取得。'],
 hujia:['role hand fx','檢查實際求助者、魏勢力回應順序、打出【閃】的角色及拒絕後的提示。','從本次請求取得求助者，檢查支援判斷及回應對象。'],
 tieji:['mark hover fx','多目標分別確認、判定、同花色棄牌與禁閃，回合結束檢查非鎖定技復原。','在 cost 先確認受影響目標。每次結算前核對存活、技能來源及目標。'],
 luoshen:['hand fx','黑色判定牌逐次入手，紅色或主動停止後沒有卡住的桌面牌。核對改判後的最終牌。','檢查 FinishJudge 時機與連續發動的下一次決策。'],
 tiandu:['hand fx','天妒獲得判定牌後再查原位置。若其他技能先取走，不應重複取得。','確認 AI 收到的是本次判定牌，核對發動與放棄。'],
 fankui:['equip hand fx','逐點傷害分開記錄。首張取走裝備後，後續選牌應更新可取區域。','取牌與棄牌的估值要分開。核對被取者、裝備價值及取得權限。'],
 ganglie:['fx hand equip','紅色傷害、黑色棄牌分開核對。目標失去可棄牌後不應殘留詢問。','判定結果出現後才有黑色分支的選牌，檢查 AI 是否使用正確區域和棄置語意。'],
 paoxiao:['mark fx','檢查連續使用【殺】時的提示、音效及失效狀態。','依實際出殺限制判斷能力，避免單靠技能名。'],
 xiaoji:['equip hand fx','裝備替換與多張移出時，核對裝備層、觸發次數和實際摸牌。','區分主動替換與被移走，確認 AI 能評估失去裝備的收益。']
};
hints.nostieji = ['fx hand','核對逐目標詢問、判定結果與【閃】是否仍可使用。','分開觀察每一名目標的決策及判定。'];
const defaultHint = ['', '依技能正文對照本人與其他座位，記下發動前、選擇中、結算後和清除時的變化。','從實際詢問追到策略、原生接受及結算。被動技能另看 AI 是否把能力納入評估。'];
const esc = v=>String(v??'').replace(/[&<>"']/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c]));
const textOnly = v=>String(v??'').replace(/<br\s*\/?>/gi,' ').replace(/<[^>]+>/g,'');
const el = (name,txt)=>{let e=document.createElement(name);e.textContent=txt;return e};
const badge = (s,t='')=>'<span class="badge '+t+'">'+esc(s)+'</span>';
const standard=g=>['standard','strengthen'].includes(g.package);
const detail=(g,s)=>standard(g) ? data.details[s.name] : null;
const delta=d=>!!d && !!(d.changes||d.words.some(x=>x[1]!==x[2]));
const units=g=>g.skills.length?g.skills:[{name:'',translation:'角色共通',description:'目錄沒有可見直接技能。只記錄角色畫面。',stamp:data.codeId}];
const art=g=>'<div class="art">'+esc(Array.from(g.translation||g.name)[0])+(g.image?'<img loading="lazy" alt="" src="../../image/generals/card/'+encodeURIComponent(g.image)+'">':'')+'</div>';
document.addEventListener('error',e=>{if(e.target.matches?.('.art img'))e.target.remove()},true);
const allowed = apple?['mac','ios']:Object.keys(platforms);
const groupName = {standard:'標準版',strengthen:'界限突破'};
const kingdom={wei:'魏',shu:'蜀',wu:'吳',qun:'群',god:'神'};
const label=g=>g.translation||g.name;
const id=(g,s,p='',a='')=>JSON.stringify([g.name,s.name,p,a]);
const records=new Map(), photos=new Map(),drafts=new Map();
let db,g,s,view=apple?'ui':'review', filtered=[],shown=0, timer, pending=false;
const record=(p='',a='')=>records.get(id(g,s,p,a));
const live=(r,skill=s)=>!!r&&r.stamp===skill.stamp&&
 (!r.proposal||r.proposal.key===data.proposals?.[r.general+'/'+r.skill]?.key)&&
 (!r.platform||!data.uiVersions?.[r.platform]||r.uiVersion===data.uiVersions[r.platform]);
const decided=(r,t)=>live(r,t)&&(!r.proposal||![r.proposal.skill,r.proposal.ai].includes('pending'));
function hint(){
 const curated=standard(g)&&Object.hasOwn(hints,s.name)?hints[s.name]:null;
 if(curated)return curated;
 const cue=s.description||'',d=current();
 const keys=[];
 if(d?.marks.length||/标记|標記/.test(cue))keys.push('mark','hover');
 if(d?.piles.length||/武将牌旁|武将牌上|扣置|武將牌上/.test(cue))keys.push('pile');
 if(/手牌|摸.{1,3}[张張]|弃置|棄置|获得|獲得/.test(cue))keys.push('hand');
 if(/装备|裝備|武器|防具|坐骑|坐騎/.test(cue))keys.push('equip');
 if(/伤害|傷害|判定|回复|回復|死亡/.test(cue))keys.push('fx');
 return [keys.join(' '),...defaultHint.slice(1)];
}
const current=()=>standard(g)?detail(g,s):null;
function flash(txt){clearTimeout(timer);$('flash').textContent=txt;$('flash').hidden=false;timer=setTimeout(()=>$('flash').hidden=true,3600)}
function error(e){console.error(e); const msg='操作未完成 · '+e.message;if($('modal').open)alert(msg);else flash(msg)}
function modal(title,html){
 $('dlgTitle').textContent=title;$('panel').innerHTML=html;
 if(!$('modal').open)$('modal').showModal();$('modal').scrollTop=0;
}
function database(){
 return new Promise((resolve,reject)=>{
  const req=indexedDB.open('qs-general-review-v1',1);
  req.onupgradeneeded=()=>{for(const k of ['records','photos'])req.result.createObjectStore(k)};
  req.onerror=()=>reject(req.error);req.onsuccess=()=>resolve(req.result);
 });
}
function loadStore(store,map){
 return new Promise((resolve,reject)=>{
  const req=db.transaction(store).objectStore(store).openCursor();
  req.onsuccess=()=>{let c=req.result;if(!c)return resolve();map.set(c.key,c.value);c.continue()};req.onerror=()=>reject(req.error);
 });
}
async function write(rows,images=new Map()){
 if(!db)throw Error('瀏覽器未允許本機儲存，請改用支援 IndexedDB 的瀏覽器。');
 if(pending)throw Error('前一筆仍在儲存中。');
 pending=true;
 try{
  await new Promise((resolve,reject)=>{
   const tx=db.transaction(['records','photos'],'readwrite');
   tx.oncomplete=resolve;tx.onabort=()=>reject(tx.error||Error('本機儲存失敗'));
   for(const [k,r] of rows)tx.objectStore('records').put(r,k);
   for(const [k,img] of images)tx.objectStore('photos').put(img,k);
  });
  for(const [k,r] of rows)records.set(k,r);
  for(const [k,img] of images)photos.set(k,img);
 }finally{pending=false}
}
const base=()=>({general:g.name,skill:s.name,stamp:s.stamp,ref:data.ref,head:data.head,
 catalog:data.catalog.sha,when:new Date().toISOString()});
function finding(x=g,t=s){
 const d=detail(x,t),sId=t.name;
 if(!d)return ['依武將正文審核','此包提供原生目錄與跨端畫面紀錄，未索引專屬實作。',false];
 if(sId==='tuxi'&&d.other.some(x=>x[1].includes('askForPlayersChosen'))&&
 d.hooks.some(x=>x[1].includes('@@tuxi'))&&!d.hooks.some(x=>/playerschosen[.[]/.test(x[1]))){
 return ['突襲 · 兩個版本的選人入口不同','參照版改用 askForPlayersChosen。本機 isolated 策略仍登記在 @@tuxi，標準模組未找到同名多人選擇策略。核對合併版本及實戰決策，避免 AI 空選。',true]}
 if(sId==='luoyi'&&d.words.some(w=>w[0]===':&luoyi'&&w[2].includes('本回合'))&&t.description.includes('直到你的回合开始')){
 return ['裸衣 · 期限說明不一致','參照版標記寫「本回合」，技能正文寫到下次自己的回合開始。確認回合外的傷害和標記，再統一提示。',true]}
 if(sId==='yiji'&&d.changes.includes('giveYijiCards'))return ['遺計 · 追蹤牌堆來源','參照版新增贈予者記錄。請從收牌者與其他座位分別看來源、張數與隱藏牌面，確認牌離堆後更新。',true];
 if(sId==='luoshen'&&d.changes.includes('deferred'))return ['洛神 · 取得判定牌的時點已變','參照版移除延遲取得。核對每張黑色牌入手的時機、連續判定與中斷。',true];
 if(d.changes.includes('historyKey('))return ['用牌次數 · 歷史鍵','對照轉化後的牌類與框架自動計數。核對使用限制、回應和多次發動時是否有重複累計。',true];
 if(sId==='qicai'&&d.changes.includes('visitLivingHolders'))return ['奇才 · 裝備保護範圍','核對持有者索引與逐席查詢涵蓋的玩家是否相同，確認坐騎排除及失技後保護解除。',true];
 if(!d.local.length)return ['需定位實作','此技能由資料或共用工廠建立，尚未對應獨立類別。',true];
 if(d.manual)return ['檢查手動結算的必要性','本機有 manual_effect。先釐清多人順序、中途選擇與攔截權，再決定能否交還框架處理。',true];
 if(delta(d))return ['版本有差異','先看本機與參照版的差異，再決定應保留的行為。',true];
 return ['審核重點',hints[sId]?.[2]||defaultHint[2],false];
}
function priority(){
 const list=[];
 for(const x of data.generals.filter(standard))for(const t of x.skills){
  const f=finding(x,t);
  if(f[2]&&!decided(records.get(id(x,t)),t))list.push([x,t,f]);
 }
 const i=x=>rank.includes(x.name)?rank.indexOf(x.name):999;
 return list.sort(([a],[b])=>i(a)-i(b));
}
function queue(){
 const list=priority();
 modal('待查重點 · '+list.length+' 項','<div class="stack"><p class="muted">標準與界限包的版本差異、詢問及手動結算線索。只列未決定的項目，實機結果分開記錄。</p><div class="stack" id="priorities"></div></div>');
 for(const [x,t,f] of list){
  const b=el('button','');b.className='queueItem';
  b.append(el('strong',label(x)+' · '+t.translation),el('span',f[0]),el('small',f[1]));
  b.onclick=()=>{$('modal').close();$('state').value='';$('group').value='focus';$('search').value='';choose(x,t.name,'review')};
  $('priorities').append(b);
 }
 if(!list.length)$('priorities').textContent='已處理目前的初審線索。其他技能仍可從左邊清單逐項查看。';
}
const rank=['zhangliao','xuchu','guojia','zhenji','caocao','simayi','xiahoudun','zhugeliang','machao'];
function groupMenu(){
 const groups=[...new Set(data.generals.map(g=>g.package))].sort();
 $('group').add(new Option(apple?'雲端任務':'標準＋界限','focus'));
 $('group').add(new Option('所有武將包','all'));
 groups.forEach(k=>$('group').add(new Option(groupName[k]||k,'p:'+k)));
 if(apple){$('state').hidden=true;$('apple').hidden=true;$('queue').hidden=true}
}
function summary(x){
 const rr=units(x).map(t=>[records.get(id(x,t)),t]);
 const decisionsMade=rr.filter(([r,t])=>decided(r,t));
 const ui=Array.from(records.values()).filter(r=>r.general===x.name&&r.platform&&allowed.includes(r.platform));
 return {decided:decisionsMade.length,delta:x.skills.some(t=>delta(detail(x,t))),
  issue:rr.some(([r,t])=>live(r,t)&&r.status==='fix')||ui.some(r=>r.status==='fail'&&units(x).some(t=>t.name===r.skill&&live(r,t))),
  accepted:rr.some(([r,t])=>live(r,t)&&r.status==='adopt'),
  unresolved:rr.some(([r,t])=>live(r,t)&&r.status==='hold'&&r.proposal),
  ui:ui.length,stale:rr.some(([r,t])=>r&&!live(r,t))};
}
function updateList(near=false){
 const q=$('search').value.trim().toLowerCase(), pack=$('group').value, state=$('state').value;
 filtered=data.generals.filter(x=>{
  if(pack==='focus'&&!apple&&!standard(x))return false;
  if(pack.startsWith('p:')&&x.package!==pack.slice(2))return false;
  if(q&&![x.name,label(x),x.alias,...x.skills.flatMap(t=>[t.name,t.translation])].join(' ').toLowerCase().includes(q))return false;
  if(!state)return true;
  const r=summary(x);
  return ({delta:r.delta,todo:r.decided<x.skills.length,issue:r.issue,accepted:r.accepted,done:r.decided>0,ui:r.ui>0,archive:prior.some(item=>item.general===x.name)})[state];
 });
 const order=x=>{const i=rank.indexOf(x.name);return i<0?999:i};
 filtered.sort((a,b)=>order(a)-order(b));
 $('count').textContent=filtered.length+' 名武將';
 const list=$('roster'),scroll=list.scrollTop,left=list.scrollLeft;
 list.replaceChildren();shown=0;addRows(near?Math.max(60,filtered.indexOf(g)+1):60);
 if(!filtered.length)list.textContent='沒有符合的武將。可切換「所有武將包」。';
 if(near){list.scrollTop=scroll;list.scrollLeft=left}
}
function addRows(n){
 const list=$('roster');$('more')?.remove();
 for(const x of filtered.slice(shown,shown+n)){
  const b=el('button',''),r=summary(x);b.dataset.general=x.name;
  b.className=x===g?'active':'';
  const flag=r.issue?badge('問題','bad'):r.stale?badge('舊版','warn'):r.accepted?badge('待套用','good'):
   r.unresolved?badge('待確認','warn'):r.decided?badge(r.decided+'/'+units(x).length,'good'):r.ui?badge('UI '+r.ui):r.delta?badge('差異','warn'):'';
  b.innerHTML=art(x)+'<span><strong>'+esc(label(x))+'</strong><small>'+esc(x.skills.map(t=>t.translation).join(' · ')||x.name)+'</small></span>'+flag;
  b.onclick=()=>$('state').value==='archive'?choose(x,prior.find(r=>r.general===x.name)?.skill,'history'):choose(x);list.append(b);shown++;
 }
 if(shown<filtered.length){
  const b=el('button','更多武將');b.id='more';b.style.display='block';b.onclick=()=>addRows(100);list.append(b)
 }
}
function choose(x,skill,tab=view){
 if(!x)return;
 const us=units(x);
 g=x;s=us.find(t=>t.name===skill)||us.find(t=>['yiji','luoshen','tieji'].includes(t.name))||us[0];
 view=apple||!s.name?'ui':tab;
 updateList(true);render();
 const active=$('roster').querySelector('.active');if(active)active.scrollIntoView({block:'nearest',inline:'nearest'});
}
function next(){
 const inScope=new Set(filtered);
 const urgent=priority().filter(([x,t])=>inScope.has(x)&&!(x===g&&t.name===s.name));
 if(urgent.length){choose(urgent[0][0],urgent[0][1].name,'review');return}
 const items=filtered.flatMap(x=>units(x).map(t=>[x,t]));
 const pos=items.findIndex(([x,t])=>x===g&&t.name===s.name);
 const list=items.slice(pos+1).concat(items.slice(0,Math.max(0,pos)));
 const found=list.find(([x,t])=>t.name&&!decided(records.get(id(x,t)),t));
 if(found)choose(found[0],found[1].name,'review');else flash('篩選範圍內已沒有其他待審技能。');
}
function render(){
 if(view==='proposal'&&(!offer()||apple))view=apple?'ui':'review';
 document.body.classList.toggle('proposing',view==='proposal');
 document.body.classList.remove('reading');
 const info=summary(g);
 if(!apple)$('queue').textContent='待查重點 '+priority().length;
 $('origin').textContent=apple?'Grok 雲端 · Apple 平台':data.branch+' '+data.head.slice(0,8)+' 工作樹　/　'+data.refName+' '+data.ref.slice(0,8)+
  (data.behind?'　落後 '+data.behind+' 個提交':'')+(data.ahead?'　領先 '+data.ahead+' 個提交':'')+'　/　'+data.generals.length.toLocaleString()+' 名武將';
 $('hero').innerHTML=art(g)+'<div><div class="row"><h1>'+esc(label(g))+'</h1>'+badge(kingdom[g.kingdom]||g.kingdom)+badge(groupName[g.package]||g.package)+'</div><div class="meta">'+esc(g.name)+'　·　'+(apple?'僅收集畫面證據':'已決定 '+info.decided+' / '+g.skills.length+' 個技能')+'</div></div>'+
 '<div class="tools">'+(apple?'':'<button id="jobs">修改清單</button><button id="next">下一個待審 →</button>')+'</div>';
 if(!apple){$('next').onclick=next;$('jobs').onclick=jobs}
 $('skills').replaceChildren(...units(g).map(t=>{
  const b=el('button',(t.lord?'主公 · ':'')+t.translation);b.className=t.name===s.name?'selected':'';
  b.onclick=()=>choose(g,t.name);return b;
 }));
 const done=Array.from(records.values()).filter(r=>r.general===g.name&&r.skill===s.name&&allowed.includes(r.platform)&&live(r)).length;
 const labels=apple||!s.name?{}:{review:'技能審核',source:'原始碼與差異'};
 if(!apple&&offer())labels.proposal='候選對照';
 labels.ui='跨端畫面　'+done+' / '+(allowed.length*7);
 const saved=prior.filter(r=>r.general===g.name&&r.skill===s.name);
 labels.history=saved.length?'紀錄 · '+saved.length+' 組舊圖':'紀錄';
 $('tabs').replaceChildren(...Object.entries(labels).map(([v,name])=>{const b=el('button',name);b.dataset.tab=v;b.className=view===v?'active':'';b.onclick=()=>{view=v;render()};return b}));
 ({review,source,proposal,ui,history:historyView})[view]();
 if(!apple&&['source','review'].includes(view))proposalLink();
 try{localStorage.setItem('qsdesk-selection-'+(apple?'cloud':'local'),JSON.stringify([g.name,s.name,view,$('group').value]))}catch{}
}
function rule(){
 const d=current();
 return '<section class="box"><div class="title"><h2>'+esc(s.translation)+' <small>'+esc(s.name)+'</small></h2><div class="row">'+(s.name?badge(s.v2?'目錄 V2':'目錄非 V2'):'')+(delta(d)?badge('有版本差異','warn'):'')+'</div></div><p class="rule">'+esc(textOnly(s.description))+'</p></section>';
}
function review(){
 const d=current(), r=record(), f=finding();
 const facts=[['原生目錄',s.v2?'已註冊 V2 類型，行為待實證':'未標為 V2，請查實際類別'],['觸發事件',d?.events.join('、')||'未索引到事件，參閱原始碼'],['本機詢問',d?.calls.join('、')||'未索引到直接詢問'],['isolated AI',d?.module?'另有獨立策略模組':d?.hooks.length?d.hooks.length+' 處同名線索，需核對真實路由':'未在標準模組定位到同名線索'],['結算及戰報','分別核對發動者、目標、牌張和最終效果。未附實戰紀錄。']];
 $('content').innerHTML='<div class="split"><div class="stack">'+rule()+
 '<div class="focus '+(f[2]?'':'ordinary')+'"><h3>'+esc(f[0])+'</h3>'+esc(f[1])+'</div>'+
 '<section class="box"><div class="title"><h2>實作對照</h2><button class="link" id="see">查看來源 ↗</button></div><dl>'+facts.map(([k,v])=>'<div><dt>'+k+'</dt><dd>'+esc(v)+'</dd></div>').join('')+'</dl></section></div>'+
 '<div class="stack"><section class="box stack decide"><div class="title"><h2>審核決定</h2>'+(r?badge(live(r)?decisionLabels[r.status]:'舊版決定 · 需複核',live(r)&&r.status==='keep'?'good':'warn'):badge('待審'))+'</div>'+
 '<div class="row">'+Object.entries(decisions).map(([k,v])=>'<button data-decide="'+k+'" class="'+(r?.status===k&&live(r)?'selected':'')+'">'+v+'</button>').join('')+'</div>'+
 '<label>修改意見或保留理由<textarea id="notes" rows="4" placeholder="補充你的判斷，或帶入建議後再調整">'+esc(r?.note||'')+'</textarea></label>'+
 '<div class="title"><button class="link" id="suggest">帶入建議</button><small>只記錄決定，不改原始碼</small></div>'+
 '<div class="row"><button id="save">儲存</button><button id="advance" class="primary">儲存並下一項</button></div></section>'+
 '<section class="box stack"><h3>實機觀察</h3><p>'+esc(hint()[1])+'</p><button id="toUi">查看 11 個客戶端 →</button></section></div></div>';
 const key=id(g,s), draft=drafts.get(key);
 let status=draft?.status||(live(r)?r.status:'');
 const candidate=draft?.proposal||(live(r)&&r.proposal);
 const info=el('span','');info.id='draft';$('advance').parentElement.after(info);
 function display(){
  info.textContent=drafts.has(key)?'本頁暫存，儲存後才列入決定。':'快捷鍵 1 / 2 / 3 選擇，Ctrl + Enter 儲存並前進。';
  document.querySelectorAll('[data-decide]').forEach(t=>t.classList.toggle('selected',status===t.dataset.decide));
 }
 function remember(){drafts.set(key,{status,note:$('notes').value,proposal:candidate});display()}
 if(draft)$('notes').value=draft.note;
 $('notes').oninput=remember;display();
 document.querySelectorAll('[data-decide]').forEach(b=>b.onclick=()=>{status=b.dataset.decide;remember()});
 $('see').onclick=()=>{view='source';render()};
 $('toUi').onclick=()=>{view='ui';render()};
 $('suggest').onclick=()=>{const a=$('notes');const txt=[...new Set([f[2]?f[1]:'',hint()[2]].filter(Boolean))].join(' ');if(!a.value.includes(txt))a.value=(a.value+' '+txt).trim();remember()};
 async function commit(go){
  if(!status)return flash('請選擇審核決定。');
  const note=$('notes').value.trim();
  const same=candidate&&status===proposalStatus(candidate);
  if(same&&candidate.skill==='pending'&&candidate.ai==='pending')return flash('請到候選對照選擇技能或 AI 決定。');
  if(status==='fix'&&!note&&!same)return flash('請填寫修改意見，或使用「帶入建議」。');
  if(candidate&&!same&&!confirm('這會以一般審核決定取代技能與 AI 的分項意見。確定要取代嗎？'))return;
  const before=filtered.slice();
  await write([[key,{...base(),status,note,...(same?{proposal:candidate}:{})}]]);
  drafts.delete(key);
  if(go){filtered=before;next()}
  updateList(true);render();flash('決定已存到本機');
 }
 $('save').onclick=()=>commit(false).catch(error);$('advance').onclick=()=>commit(true).catch(error);
}
function fold(title,body,open=false){return '<details '+(open?'open':'')+'><summary>'+esc(title)+'</summary>'+body+'</details>'}
function lines(blocks){return '<pre>'+esc(blocks.map(([n,code])=>code.split('\n').map((line,i)=>String(n+i).padStart(5)+'  '+line).join('\n')).join('\n\n')||'未定位到獨立定義。')+'</pre>'}
function source(){
 const d=current();
 let html=rule();
 if(!d)html+='<p class="box">目前只索引 standard 與 strengthen 的原始碼。其他包可使用目錄文字和畫面審核。</p>';
 else{
  const deltaText=d.changes.split('\n').map(line=>'<span class="'+({'+':'ins','-':'del','@':'hunk'}[line[0]]||'')+'">'+esc(line)+'</span>').join('');
  html+='<p class="muted">本機工作樹 → 參照提交 '+esc(data.ref.slice(0,8))+'　·　'+esc(d.file)+'<br>只列同名類別、常見關聯類別及具名函式。索引可漏掉跨檔共用實作。差異行號對應摘錄，展開完整片段可查原始行號。</p>';
  if(d.changes)html+=fold('C++ 版本差異　− 本機　＋ 參照','<pre>'+deltaText+'</pre>',true);
  const words=d.words.map(([k,l,r])=>k+'\n  本機　'+(l||'未收錄')+(l!==r?'\n  參照　'+(r||'未收錄'):'')).join('\n\n');
  html+=fold('技能文字與狀態提示 · StandardGeneralPackage.lua','<pre>'+esc(words||'未定位')+'</pre>',d.words.some(x=>x[1]!==x[2]));
  html+=fold('本機實作 · '+d.file,lines(d.local),!delta(d));
  html+=fold('參照實作 · '+data.ref.slice(0,8),lines(d.other));
  html+=fold('isolated · standard-ai.lua 同名線索',d.hooks.length?
   '<div class="pillbox">'+d.hooks.map(([n,line])=>'<button data-code="'+n+'">L'+n+'　'+esc(line.slice(0,58))+'</button>').join('')+'</div>':
   '<p class="box">未在此模組定位同名入口，檢查共用策略或其他模組。</p>',true);
  if(d.module)html+=fold('isolated · guanxing.lua',lines([[1,d.module]]));
 }
 $('content').innerHTML='<div class="stack">'+html+'</div>';
 document.querySelectorAll('[data-code]').forEach(b=>b.onclick=()=>{
  const n=Number(b.dataset.code), start=Math.max(1,n-160);
  const rows=data.standardAI.slice(start-1,n+150).map((l,i)=>'<span '+(i+start===n?'class="hunk" id="hit"':'')+'>'+String(i+start).padStart(5)+'  '+esc(l||' ')+'</span>');
  modal('isolated / standard-ai.lua · '+n,'<pre>'+rows.join('')+'</pre>');
  $('hit').scrollIntoView({block:'center'});
 });
}
// Platform observations are kept separate from code decisions.
function routeFor(p){
 if(apple||['mac','ios'].includes(p))return null;
 return data.routes[['sheet','tui','web'].includes(p)?p:'qt'];
}
function caution(p,a){
 const route=routeFor(p),d=current();
 if(!route||!d)return '';
 if(p==='tui'&&a==='mark'&&d.marks.length&&route.mark?.[2].includes("!it.key().startsWith(QLatin1Char('@'))"))
  return '角色列表只收 @ 開頭的標記，'+d.marks.join('、')+' 會被這段篩選略過。核對能否由其他入口看見。';
 if(s.name==='yiji'&&['hover','pile'].includes(a)&&data.routes.qt.refPile){
  if(p==='web')return 'Web 角色摘要列出牌堆名稱與張數。核對一般玩家能否直接查到贈予者，以及讀屏文字和可見提示是否一致。';
  if(p==='tui')return 'TUI 列表組合牌堆名稱與張數。核對多位贈予者能否區分。';
  if(p==='sheet')return '檢查收牌座位的詳情是否列出各贈予者，留意公開牌桌中央的牌與私人牌堆不同。';
  if(p==='gui')return '參照版新增 yijiTooltip。查實機版本及武將浮窗，尤其是贈予者陣亡後。';
 }
 if(p==='sheet'&&a==='mark'&&d.marks.length&&route.mark?.[2].includes('parts.length >= 3'))
  return '表格摘要限制為三個標記。多標記時請查完整詳情。';
 return '';
}
function traces(p,keys){
 const route=routeFor(p);
 if(!route)return '';
 const snippets=[...new Set(keys)];
 if(route.clientMark&&keys.includes('mark'))snippets.push('clientMark');
 if(route.refPile&&s.name==='yiji'&&keys.some(a=>['hover','pile'].includes(a)))snippets.push('refPile');
 const named=snippets.filter(a=>route[a]);
 if(!named.length)return '';
 const note=route===data.routes.qt?'Qt 共用來源，實際平台分支與編譯選項另核。':'目前工作樹的顯示路徑，需對照實機。';
 return fold('查實作線索 · '+named.length+' 段','<div class="muted" style="padding:0 14px 10px">'+note+'</div>'+
  named.map(key=>{
   const [path,n,block]=route[key];
   return fold((areas[key]?.[0]||({clientMark:'客戶端標記',refPile:'遺計參照版'})[key])+' · '+path+' #'+n,lines([[n,block]]),named.length===1);
  }).join(''));
}
function ui(){
 const hot=hint()[0].split(' ');
 const rows=allowed.map(p=>{
  const cols=Object.keys(areas).map(a=>{
   const r=record(p,a),old=r&&!live(r),focus=hot.includes(a);
   const title=old?'舊版':r?states[r.status]:caution(p,a)?'待查':focus?'優先':'未驗';
   return '<td><button data-p="'+p+'" data-a="'+a+'" class="'+(old?'old':r?.status|| (focus?'hot':''))+'" aria-label="'+platforms[p][0]+' '+areas[a][0]+' '+title+'">'+title+'</button></td>';
  });
  return '<tr><td><button data-p="'+p+'">'+platforms[p][0]+(['mac','ios'].includes(p)?'<small>Grok</small>':'')+'</button></td>'+cols.join('')+'</tr>';
 });
 const total=allowed.length*7;
 const entries=Array.from(records.values()).filter(r=>r.general===g.name&&r.skill===s.name&&allowed.includes(r.platform)&&live(r));
 const stat=Object.entries(states).map(([k,v])=>'<span>'+v+' '+entries.filter(r=>r.status===k).length+'</span>').join('');
 $('content').innerHTML='<div class="stack">'+(apple?rule():'')+
 '<section class="box stack"><div class="title"><h2>'+esc(s.translation)+' · 畫面驗收</h2><span class="legend">'+stat+'未驗 '+(total-entries.length)+'</span></div>'+
 '<div class="focus ordinary">'+esc(hint()[1])+'</div>'+
 '<div class="gridwrap"><table><thead><tr><th>客戶端</th>'+Object.values(areas).map(([a])=>'<th>'+a+'</th>').join('')+'</tr></thead><tbody>'+rows.join('')+'</tbody></table></div>'+
 '<div class="legend">按客戶端可一次選多區，按格子可查看實作線索或記錄結果。武將詳情包含 hover、長按和鍵盤或遙控器入口。優先和待查均屬未驗。</div></section></div>';
 document.querySelectorAll('[data-a]').forEach(b=>{
  const message=caution(b.dataset.p,b.dataset.a);
  if(message&&b.textContent==='待查'){b.classList.add('suspect');b.title=message}
 });
 const flagged=document.querySelectorAll('.suspect');
 if(flagged.length){
  const shortcuts=el('div','優先定位');shortcuts.className='tracked';
  flagged.forEach(b=>{const p=b.dataset.p,a=b.dataset.a;const link=el('button',platforms[p][0]+' · '+areas[a][0]);
   link.onclick=()=>entry(p,a);shortcuts.append(link)});
  document.querySelector('.gridwrap').before(shortcuts);
 }
 document.querySelectorAll('[data-p]').forEach(b=>b.onclick=()=>entry(b.dataset.p,b.dataset.a));
}
function showShots(node,images,editable=false){
 node.replaceChildren();
 for(const [key,img] of images){
  const box=el('div',''),pic=el('img','');pic.src=img.src;pic.alt=img.name;
  pic.onclick=()=>box.classList.toggle('expanded');
  box.append(pic,el('small',img.name+' · '+key.slice(0,10)));
  if(editable){const b=el('button','移除');b.className='link';b.onclick=()=>{images.delete(key);showShots(node,images,true)};box.append(b)}
  node.append(box);
 }
}
async function sha(bytes){
 return Array.from(new Uint8Array(await crypto.subtle.digest('SHA-256',bytes)),n=>n.toString(16).padStart(2,'0')).join('');
}
async function imageFile(file){
 if(!/^image\/(png|jpeg|webp)$/.test(file.type)||file.size>12*1024*1024)throw Error('每張限 12 MB 內的 PNG、JPEG 或 WebP。');
 const key=await sha(await file.arrayBuffer());
 const src=await new Promise((resolve,reject)=>{const reader=new FileReader();reader.onload=()=>resolve(reader.result);reader.onerror=()=>reject(reader.error);reader.readAsDataURL(file)});
 const probe=new Image();probe.src=src;await probe.decode();
 return [key,{src,name:file.name}];
}
function entry(p,a){
 const prev=a?record(p,a):null;
 const hot=hint()[0].split(' ');
 const last=Array.from(records.values()).filter(r=>r.platform===p).sort((x,y)=>y.when.localeCompare(x.when))[0];
 const images=new Map((prev?.images||[]).map(k=>[k,photos.get(k)]));
 const name=platforms[p][0];
 modal(label(g)+' · '+s.translation+' / '+name,
 '<div class="stack entry"><div class="focus ordinary">'+esc(platforms[p][1])+'</div>'+
 '<div class="areas">'+Object.entries(areas).map(([k,[title]])=>'<label><input type="checkbox" value="'+k+'" '+(a===k||(!a&&hot.includes(k)&&!record(p,k))?'checked':'')+'>'+title+'</label>').join('')+'</div>'+
 '<ul class="muted" id="criteria"></ul><div id="traces" class="stack"></div><div class="fields">'+
 '<label>結果<select id="result"><option value="">選擇結果</option>'+Object.entries(states).map(([v,t])=>'<option value="'+v+'">'+t+'</option>').join('')+'</select></label>'+
 '<label>實際版本、裝置及解析度<input id="build" placeholder="版本 / 裝置 / 解析度"></label></div>'+
 '<label>觀察結果<textarea id="note" rows="2" placeholder="記下視角、操作、預期及實際差異。受阻或不適用請說明原因。"></textarea></label>'+
 '<label>戰報、錄像或證據位置<input id="where" placeholder="檔案、回合、日誌行號或雲端產物編號"></label>'+
 '<div class="drop" id="drop"><small>可貼上或拖入發動前後截圖。每組最多 4 張，請先移除私人資訊。</small><input id="image" aria-label="加入截圖" multiple type="file" accept="image/png,image/jpeg,image/webp"><div class="shots" id="pictures"></div></div>'+
 '<div class="title"><small id="msg">紀錄儲存在這部裝置。匯出時包含已附截圖。</small><button class="primary" id="saveUi">儲存畫面紀錄</button></div></div>');
 const picks=()=>Array.from(document.querySelectorAll('.areas input:checked'),e=>e.value);
 const criteria=()=>{
  $('criteria').innerHTML=picks().map(k=>'<li>'+esc(areas[k][1])+'</li>').join('');
  const notes=new Set(picks().map(k=>caution(p,k)).filter(Boolean));
  $('traces').innerHTML=Array.from(notes,n=>'<div class="focus">'+esc(n)+'</div>').join('')+traces(p,picks());
  $('saveUi').textContent='儲存 '+picks().length+' 項紀錄';
 };
 document.querySelectorAll('.areas input').forEach(e=>e.onchange=criteria);criteria();
 $('result').value=prev?.status||'';$('note').value=prev?.note||'';$('where').value=prev?.where||'';
 $('build').value=prev?.build||'';
 if(last?.build)$('build').placeholder='上次用 '+last.build;
 if(prev&&!live(prev)){
  $('result').value='';$('where').value='';$('build').value='';images.clear();
  $('msg').textContent='舊版紀錄僅供參考，請重新核對並附新證據。';
 }
 showShots($('pictures'),images,true);
 const submit=$('saveUi'),msg=$('msg'),pictures=$('pictures');
 const attach=async files=>{
  if(submit.disabled)return;
  submit.disabled=true;
  try{
   for(const f of files){
    if(images.size>=4)throw Error('最多 4 張截圖。');
    const [k,img]=await imageFile(f);images.set(k,img);showShots(pictures,images,true);
   }
   msg.textContent='已加入 '+images.size+' 張截圖，尚未儲存。';
  }catch(e){msg.textContent=e.message}finally{submit.disabled=false}
 };
 $('image').onchange=e=>attach(Array.from(e.target.files));
 $('drop').ondragover=e=>e.preventDefault();
 $('drop').ondrop=e=>{e.preventDefault();attach(Array.from(e.dataTransfer.files))};
 $('modal').onpaste=e=>{if(e.clipboardData.files.length){e.preventDefault();attach(Array.from(e.clipboardData.files))}};
 submit.onclick=async()=>{
  const keys=picks(), status=$('result').value,note=$('note').value.trim(),where=$('where').value.trim(),build=$('build').value.trim();
  if(!keys.length||!status)return msg.textContent='請選畫面區域與結果。';
  if(!note)return msg.textContent='請記下觀察結果或原因。';
  if(['ok','fail'].includes(status)&&(!build||!(where||images.size)))return msg.textContent='通過或問題需要實際版本及證據位置或截圖。';
  if(keys.some(k=>record(p,k)&&k!==a)&&!confirm('多選包含已有紀錄的項目，要一併更新嗎？'))return;
  const stamp=base();
 const rows=keys.map(k=>[id(g,s,p,k),{...stamp,platform:p,area:k,status,build,note,where,images:[...images.keys()],uiVersion:data.uiVersions?.[p]||''}]);
  try{await write(rows,images);$('modal').close();render();updateList(true);flash('已記錄 '+name+' 的 '+keys.length+' 個區域')}catch(e){msg.textContent=e.message}
 };
}
function groupedRows(){
 const grouped=new Map();
 for(const r of records.values()){
  if(r.general!==g.name||r.skill!==s.name||!(r.platform?allowed.includes(r.platform):!apple))continue;
  const key=JSON.stringify([r.platform,r.when,r.note,r.status,r.images,r.build,r.where,r.stamp]);
  if(!grouped.has(key))grouped.set(key,{...r,zones:[]});
  if(r.area)grouped.get(key).zones.push(areas[r.area][0]);
 }
 return [...grouped.values()].sort((a,b)=>b.when.localeCompare(a.when));
}
function historyView(){
 const rows=groupedRows();
 const archive=prior.filter(r=>r.general===g.name&&r.skill===s.name);
 $('content').innerHTML='<div class="stack" id="listHistory"></div>';
 if(!rows.length&&!archive.length)$('listHistory').innerHTML='<div class="box">這個技能尚未有審核或畫面紀錄。</div>';
 const choices=Object.values(areas).map(x=>x[0]).filter(z=>rows.some(r=>r.zones.includes(z)));
 if(choices.length){
  const bar=el('div','對照區域');bar.className='tracked';
  for(const z of ['全部',...choices]){
   const btn=el('button',z);btn.onclick=()=>{
    for(const b of bar.querySelectorAll('button'))b.classList.toggle('selected',b===btn);
    [...$('historyItems').children].forEach((e,i)=>e.hidden=z!=='全部'&&!rows[i].zones.includes(z));
   };
   if(z==='全部')btn.className='selected';
   bar.append(btn);
  }
  $('listHistory').append(bar);
 }
 const items=el('div','');items.className='compare';items.id='historyItems';$('listHistory').append(items);
 rows.forEach(r=>{
  const item=el('section','');item.className='box stack';
  const title=r.platform?platforms[r.platform][0]+' · '+r.zones.join('、'):'技能審核';
  item.innerHTML='<div class="title"><h2>'+esc(title)+'</h2>'+badge((live(r)?'':'舊版 · ')+(r.platform?states:decisionLabels)[r.status],['fail','fix'].includes(r.status)?'bad':'')+'</div>';
  if(r.proposal)item.append(el('strong',verdictText(r.proposal)),el('small','候選 '+r.proposal.key.slice(0,12)));
  item.append(el('small',[r.when.replace('T',' ').slice(0,19)+' UTC',r.build,r.where].filter(Boolean).join(' · ')),el('p',r.note||'未加註記'));
  if(r.images?.length){const box=el('div','');box.className='shots';showShots(box,new Map(r.images.map(k=>[k,photos.get(k)])));item.append(box)}
  items.append(item);
 });
 if(archive.length){
  const box=el('section','');box.className='box stack';
  box.append(el('h2','歷史 GUI 詢問截圖'),el('small','按資料夾中的武將與請求鍵配對。圖為過往詢問工具的產物，原報告結果只供回看，不列入本次實戰或畫面進度。'));
  const names={presented:'呈現',prompt:'詢問',after_invoke:'發動後',failed:'失敗時'};
  for(const row of archive){
   const title=el('div',row.time.replace('T',' ')+'　原報告 '+row.result);
   const grid=el('div','');grid.className='shots';
   for(const [phase,file] of Object.entries(row.images)){
    const wrap=el('div',''),pic=el('img','');pic.loading='lazy';pic.src='../../'+file.split('/').map(encodeURIComponent).join('/');pic.alt=names[phase];
    pic.onclick=()=>wrap.classList.toggle('expanded');
    pic.onerror=()=>pic.replaceWith(el('small','原檔無法開啟'));
    wrap.append(pic,el('small',names[phase]));grid.append(wrap);
   }
   box.append(title,el('small',row.file),grid);
  }
  $('listHistory').append(box);
 }
}
// Portable handoff and import.
const shell=document.documentElement.cloneNode(true);
shell.querySelector('#snapshot').textContent='';
function download(name,string,type){
 const a=document.createElement('a');a.href=URL.createObjectURL(new Blob([string],{type}));a.download=name;a.click();
 setTimeout(()=>URL.revokeObjectURL(a.href),30000);
}
function cloud(){
 const copy=shell.cloneNode(true);
 const portable={cloud:true,generals:[{...g,image:null}],details:{},ref:data.ref,head:data.head,
   catalog:{sha:data.catalog.sha,time:data.catalog.time},codeId:data.codeId,defaultSkill:s.name};
 copy.querySelector('#snapshot').textContent=JSON.stringify(portable).replace(/</g,'\\u003c');
 download('Grok-'+g.name+'-macOS-iOS.html','<!doctype html>\n'+copy.outerHTML,'text/html;charset=utf-8');
 flash('已匯出這名武將的 Apple 畫面任務，未傳送到外部。');
}
function exportRows(){
 const rows=[...records.values()].filter(r=>!apple||(generals.has(r.general)&&allowed.includes(r.platform)));
 if(!rows.length)return flash('目前沒有可匯出的紀錄。');
 const keys=new Set(rows.flatMap(r=>r.images||[]));
 const bundle={type:'qs-general-review',version:1,channel:apple?'grok':'local',rows,photos:Object.fromEntries([...keys].map(k=>[k,photos.get(k)]))};
 download((apple?'Grok-'+g.name:'QS-review')+'-'+Date.now()+'.json',JSON.stringify(bundle),'application/json');
}
async function importRows(file){
 if(!file)return;
 const json=JSON.parse(await file.text());
 if(json.type!=='qs-general-review'||json.version!==1||!Array.isArray(json.rows)||!json.rows.length||
   !['local','grok'].includes(json.channel))throw Error('無法辨識的審核紀錄格式。');
 const fresh=new Map(),conflicts=new Map(),pics=new Map(), seen=new Set();
 let stale=0,unknown=0;
 for(const raw of json.rows){
  const x=generals.get(raw.general),t=x&&units(x).find(t=>t.name===raw.skill);
  if(!t){unknown++;continue}
  const ui=!!raw.platform;
  if((ui&&(!allowed.includes(raw.platform)||!Object.hasOwn(areas,raw.area)))||
   (!ui&&(apple||raw.area))||(json.channel==='grok'&&!['mac','ios'].includes(raw.platform))||
   !Object.hasOwn(ui?states:decisionLabels,raw.status))throw Error('紀錄含不相符的客戶端、區域或結果。');
  const keys=['general','skill','stamp','ref','head','catalog','when','status','note'];
  if(ui)keys.push('platform','area','build','where','uiVersion');
  if(keys.some(k=>typeof raw[k]!=='string')||!Number.isFinite(Date.parse(raw.when)))throw Error('紀錄缺少必要欄位。');
  const r=Object.fromEntries(keys.map(k=>[k,raw[k]]));
  if(raw.proposal!==undefined||raw.status==='adopt')r.proposal=checkProposal(raw);
  if(ui){
   if(!Array.isArray(raw.images)||raw.images.length>4||!r.note.trim()||
     (['ok','fail'].includes(r.status)&&(!r.build.trim()||!(r.where.trim()||raw.images.length))))throw Error('畫面紀錄缺少版本、說明或證據。');
   r.images=raw.images;
   for(const k of raw.images){
    if(pics.has(k))continue;
    const img=json.photos?.[k];
    if(typeof k!=='string'||!/^[a-f0-9]{64}$/.test(k)||typeof img?.name!=='string'||typeof img?.src!=='string'||
     !/^data:image\/(png|jpeg|webp);base64,/.test(img.src)||img.src.length>17e6)throw Error('無效的螢幕截圖。');
    const bytes=Uint8Array.from(atob(img.src.split(',')[1]),ch=>ch.charCodeAt(0));
    if(await sha(bytes)!==k)throw Error('截圖雜湊不符。');
    pics.set(k,{src:img.src,name:img.name});
   }
  }
  const key=id(x,t,r.platform,r.area);
  if(seen.has(key))throw Error('同一區域有重複結果，請先確認。');
  seen.add(key);
  if(!live(r,t))stale++;
  const old=records.get(key);
  if(old&&!!old.proposal===!!r.proposal&&Object.keys(r).every(k=>JSON.stringify(old[k])===JSON.stringify(r[k])))continue;
  (old||drafts.has(key)?conflicts:fresh).set(key,r);
 }
 modal('匯入前確認','<div class="stack"><p>新增 '+fresh.size+' 項，已有不同紀錄 '+conflicts.size+' 項。來源不同 '+stale+' 項會標示舊版，未載入的武將或技能 '+unknown+' 項將略過。</p>'+
  (conflicts.size?'<label><input id="overwrite" type="checkbox"> 以匯入結果取代衝突項目（預設保留本機）</label><ul>'+[...conflicts.values()].slice(0,15).map(r=>'<li>'+esc([r.general,r.skill,r.platform,r.area,r.status].filter(Boolean).join(' / '))+'</li>').join('')+'</ul>':'')+
  '<button id="apply" class="primary">確認匯入</button></div>');
 $('apply').onclick=async()=>{
  try{
   const entries=new Map(fresh);
   if($('overwrite')?.checked)for(const [k,v] of conflicts)entries.set(k,v);
   const used=new Set([...entries.values()].flatMap(r=>r.images||[]));
   await write(entries,new Map([...pics].filter(([k])=>used.has(k))));
   for(const key of entries.keys())drafts.delete(key);
   $('modal').close();updateList(true);render();flash('已匯入 '+entries.size+' 項');
  }catch(e){error(e)}
 };
}
function jobs(){
 const items=[...records.values()].filter(r=>['fix','hold','adopt','fail','block'].includes(r.status));
 const show=items.map(r=>{
  const x=generals.get(r.general),t=x&&units(x).find(t=>t.name===r.skill);
  return [r,x,t];
 });
 modal('修改與待確認清單','<div class="stack"><div class="title"><span>全部武將 · '+items.length+' 項</span><button id="copyJobs">匯出 Markdown</button></div><div id="jobsList" class="stack"></div></div>');
 const lines=['# 武將審核意見',''];
 for(const [r,x,t] of show){
  const title=[x?label(x):r.general,r.general,t?.translation,r.skill,r.platform&&platforms[r.platform][0],r.area&&areas[r.area][0],
   (r.platform?states:decisionLabels)[r.status],(!t||!live(r,t))?'舊版待核':''].filter(Boolean).join(' · ');
  const b=el('button',title);b.style.textAlign='left';b.append(document.createElement('br'),el('small',decisionNote(r)));
  b.onclick=()=>{if(x&&t){$('modal').close();$('group').value='all';$('search').value='';$('state').value='';choose(x,t.name,r.platform?'history':r.proposal?'proposal':'review')}};
  $('jobsList').append(b);
  lines.push('## '+title,'',textOnly(t?.description||''),decisionNote(r),r.build||'',r.where||'',
   '工作樹基準 '+r.head+' / 參照 '+r.ref+' / 來源 '+r.stamp,'');
 }
 if(!items.length)$('jobsList').textContent='沒有待處理的紀錄。';
 $('copyJobs').onclick=()=>download('QS-review-actions.md',lines.join('\n'),'text/markdown;charset=utf-8');
}
function meta(){
 const lines=[['目錄來源',data.catalog.server||'雲端任務隨附內容'],['目錄匯出時間',data.catalog.time],
 ['程式 SHA-256',data.catalog.sha],['工作樹 HEAD',data.head],['參照提交',data.ref],['目錄 code ID',data.codeId],
 ...(apple?[]:[['產生時間',data.generated],['參照名稱',data.refName+'（本機 Git 參照）'],['AI origin/main',data.aiRevision?.ref||'未取得外部倉庫參照']]),
 ...Object.entries(data.files||{})];
 modal('版本與儲存位置','<div class="stack"><p>目錄記錄匯出當時的原生定義。技能判斷和畫面觀察分開記錄，畫面版本以填入的實機環境為準。</p>'+
 (apple?'<p>此包只含指定武將的資料和 macOS、iOS 紀錄介面。完成後用「匯出紀錄」交回 JSON。沒有實機請選受阻並說明原因。</p>':
 '<p>雙擊 review-generals.bat 會重新對照工作樹與本機 Git 參照，預設離線執行。加入 <code>--proposal</code> 直達張遼的候選對照。加入 <code>--refresh</code> 更新原生目錄。若已修改工作樹，左欄包含未提交的內容。</p>')+
 '<p>進度和截圖只存在目前瀏覽器的 IndexedDB，請先匯出紀錄再換瀏覽器或清理資料。匯入時可保留原有紀錄。</p><dl>'+lines.map(([k,v])=>'<div><dt>'+esc(k)+'</dt><dd>'+esc(v)+'</dd></div>').join('')+'</dl></div>');
}
async function init(){
 $('close').onclick=()=>$('modal').close();
 $('modal').onclose=()=>{$('modal').onpaste=null};
 $('meta').onclick=meta;$('apple').onclick=cloud;$('export').onclick=exportRows;
 $('queue').onclick=queue;
 $('load').onclick=()=>$('infile').click();
 $('infile').onchange=e=>{importRows(e.target.files[0]).catch(error);e.target.value=''};
 groupMenu();
 let last;
 try{db=await database();await loadStore('records',records);await loadStore('photos',photos);
 last=JSON.parse(localStorage.getItem('qsdesk-selection-'+(apple?'cloud':'local'))||'null')}catch(e){error(e)}
 function followLink(){
  const [name,skill,tab]=location.hash.slice(1).split('/');
  const x=generals.get(name);
  if(!x||!units(x).some(t=>t.name===skill))return false;
  $('group').value=standard(x)||apple?'focus':'all';$('search').value='';$('state').value='';
  choose(x,skill,views.includes(tab)?tab:'review');return true;
 }
 window.addEventListener('hashchange',followLink);
 const target=generals.get(last?.[0])||generals.get('zhangliao')||data.generals[0];
 if(last&&Array.from($('group').options).some(o=>o.value===last[3]))$('group').value=last[3];
 if(!apple&&!standard(target)&&$('group').value==='focus')$('group').value='all';
 if(!followLink())choose(target,last?.[1]||data.defaultSkill,views.includes(last?.[2])?last[2]:view);
 $('search').oninput=()=>updateList();$('group').onchange=$('state').onchange=()=>updateList();
 $('search').onkeydown=e=>{if(e.key==='Enter'&&filtered.length)choose(filtered[0])};
 $('reset').onclick=()=>{$('search').value='';$('state').value='';$('group').value='focus';updateList()};
 document.addEventListener('keydown',e=>{
  if(document.body.classList.contains('reading')&&!$('modal').open){
   if(e.key==='Escape')$('expand').click();
   return;
  }
  if(!$('modal').open&&e.ctrlKey&&e.key==='Enter'&&$('voteSave')){e.preventDefault();$('voteSave').click();return}
  if(!$('modal').open&&e.ctrlKey&&e.key==='Enter'&&$('advance')){e.preventDefault();$('advance').click();return}
  if($('modal').open||e.ctrlKey||e.metaKey||e.altKey||e.target.matches('input,textarea,select'))return;
  if(['1','2','3'].includes(e.key))document.querySelectorAll('[data-decide]')[Number(e.key)-1]?.click();
  if(e.key==='/'){e.preventDefault();if(view==='proposal')document.body.classList.add('withList');$('search').focus()}
 });
 if(data.serverChanged)flash('伺服器版本已變更，請刷新武將目錄。');
}
window.addEventListener('beforeunload',e=>{if(drafts.size||pending){e.preventDefault();e.returnValue=''}});
init().catch(error);
