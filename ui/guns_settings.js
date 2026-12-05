(function(root){
if(!root||!root.querySelector)return;
var C=window.__wsgunsCache||(window.__wsgunsCache={
  cat:null,
  chUri:'',chParts:[],chTotal:0,
  snUri:'',snParts:[],snTotal:0,
  skUri:'',skParts:[],skTotal:0
});
var S=null;
var PAGE_SZ=32;
var CH_WEAPONS=[
  {id:'24',label:'Deagle'},{id:'30',label:'AK-47'},{id:'31',label:'M4'},
  {id:'25',label:'Shotgun'},{id:'27',label:'SPAS-12'},{id:'26',label:'Sawed-off'},
  {id:'29',label:'MP5'},{id:'22',label:'Colt 45'},{id:'23',label:'Silenced'},
  {id:'28',label:'Uzi'},{id:'33',label:'Rifle'}
];
var SK_FIREARMS=[
  {id:'desert_eagle',label:'Deagle'},{id:'ak47',label:'AK-47'},{id:'m4',label:'M4'},
  {id:'sniper',label:'Sniper'},{id:'chromegun',label:'Shotgun'},{id:'shotgspa',label:'SPAS-12'},
  {id:'sawnoff',label:'Sawed-off'},{id:'mp5lng',label:'MP5'},{id:'colt45',label:'Colt 45'},
  {id:'silenced',label:'Silenced'},{id:'uzi',label:'Uzi'},{id:'cuntgun',label:'Rifle'}
];
var SK_MELEE=[
  {id:'knifecur',label:'Нож'},{id:'bat',label:'Бита'},{id:'brassknuckle',label:'Кастет'},
  {id:'shovel',label:'Лопата'},{id:'nitestick',label:'Дубинка'},{id:'poolcue',label:'Кий'}
];
var SK_ALL=SK_FIREARMS.concat(SK_MELEE);

function syncAtlasStyle(){
  var css='';
  if(C.chUri)css+='.wsg-spr-ch{background-image:url("'+C.chUri+'");}';
  if(C.snUri)css+='.wsg-spr-sn{background-image:url("'+C.snUri+'");}';
  if(C.skUri)css+='.wsg-spr-sk{background-image:url("'+C.skUri+'");}';
  var el=document.getElementById('wsg-atlas-css');
  if(!css){
    if(el&&el.parentNode)el.parentNode.removeChild(el);
    return;
  }
  if(!el){
    el=document.createElement('style');
    el.id='wsg-atlas-css';
    (document.head||document.body||root).appendChild(el);
  }
  if(el.textContent!==css)el.textContent=css;
}
syncAtlasStyle();

function esc(s){
  return String(s).replace(/&/g,'&amp;').replace(/</g,'&lt;').replace(/>/g,'&gt;').replace(/"/g,'&quot;');
}
function toMap(arr){
  var m={};
  if(arr)for(var i=0;i<arr.length;i++)m[arr[i]]=1;
  return m;
}
function svgStar(filled,sz){
  var s=sz||12;
  return '<svg width="'+s+'" height="'+s+'" viewBox="0 0 24 24" fill="'+(filled?'#FBBF24':'none')+'">'+
    '<path d="M12 2.5l2.9 5.88 6.5.94-4.7 4.58 1.11 6.48L12 17.32l-5.81 3.06 1.11-6.48-4.7-4.58 6.5-.94L12 2.5z" '+
    'stroke="'+(filled?'#FBBF24':'currentColor')+'" stroke-width="1.8" stroke-linejoin="round"/></svg>';
}
function svgCheck(sz){
  var s=sz||14;
  return '<svg width="'+s+'" height="'+s+'" viewBox="0 0 24 24" fill="none">'+
    '<path d="M5 12.5l4.5 4.5L19 7.5" stroke="currentColor" stroke-width="2.4" stroke-linecap="round" stroke-linejoin="round"/></svg>';
}
function svgClose(sz){
  var s=sz||12;
  return '<svg width="'+s+'" height="'+s+'" viewBox="0 0 24 24" fill="none">'+
    '<path d="M6 6l12 12M18 6L6 18" stroke="currentColor" stroke-width="2.2" stroke-linecap="round"/></svg>';
}
function getAssignedLabels(list,mapObj,id){
  var res=[];
  if(!mapObj)return res;
  for(var i=0;i<list.length;i++){
    if(mapObj[list[i].id]===id)res.push(list[i].label);
  }
  return res;
}
function formatBadge(labels,total){
  if(!labels.length)return '';
  if(labels.length===total)return 'Все';
  if(labels.length===1)return labels[0];
  return labels.length+' ор.';
}
function sprStyleScaled(am,idx,cellW,cellH){
  var col=idx%am.cols;
  var row=Math.floor(idx/am.cols);
  var bx=-(col*cellW);
  var by=-(row*cellH);
  var totW=am.cols*cellW;
  var totH=am.rows*cellH;
  return 'width:'+cellW+'px;height:'+cellH+'px;background-size:'+totW+'px '+totH+'px;background-position:'+bx+'px '+by+'px;';
}

function renderCrosshairs(){
  var modal=root.querySelector('#wsguns-modal');
  if(modal)modal.className='wsg-bg-'+(S.bg||'dark');
  var tgl=root.querySelector('#wsg-tgl');
  if(tgl)tgl.className='wsg-tgl'+(S.en?' on':'');
  var sz=root.querySelector('#wsg-sz');
  if(sz)sz.textContent=(S.sz||48)+' px';

  var bgs=['dark','light','game'];
  for(var bi=0;bi<bgs.length;bi++){
    var bel=root.querySelector('#wsg-bg-'+bgs[bi]);
    if(bel)bel.className='wsg-seg-btn'+(S.bg===bgs[bi]?' active':'');
  }

  var isSn=(S.cht==='sniper');
  var ctReg=root.querySelector('#wsg-ct-regular');
  var ctSn=root.querySelector('#wsg-ct-sniper');
  if(ctReg)ctReg.className='wsg-seg-btn'+(!isSn?' active accent':'');
  if(ctSn)ctSn.className='wsg-seg-btn'+(isSn?' active accent':'');
  if(C.cat){
    var regN=(C.cat.ch||[]).length;
    var snN=(C.cat.sn||[]).length;
    if(ctReg)ctReg.textContent='Обычные ('+regN+')';
    if(ctSn)ctSn.textContent='Снайперские ('+snN+')';
    var cntCh=root.querySelector('#wsg-cnt-ch');
    if(cntCh)cntCh.textContent=String(regN+snN);
  }

  var flts=['all','fav','assigned'];
  for(var fi=0;fi<flts.length;fi++){
    var fel=root.querySelector('#wsg-fl-'+flts[fi]);
    if(fel)fel.className='wsg-seg-btn'+(S.flt===flts[fi]?' active':'');
  }

  var wMap=S.w||{};
  var assignedCount=S.snip?1:0;
  for(var wi=0;wi<CH_WEAPONS.length;wi++){
    if(wMap[CH_WEAPONS[wi].id])assignedCount++;
  }
  var statEl=root.querySelector('#wsg-ch-stat');
  if(statEl)statEl.textContent='Назначено: '+assignedCount+' из 12';

  var footer=root.querySelector('#wsg-ch-footer');
  if(footer)footer.style.display=isSn?'none':'flex';

  var grid=root.querySelector('#wsg-grid');
  var pgLbl=root.querySelector('#wsg-pg-lbl');
  if(!grid)return;

  if(!C.cat){
    grid.innerHTML='<div class="wsg-empty">'+(S.busy?(S.st||'Скачивание каталога с GitHub...'):'Нажмите «Обновить» для загрузки каталога')+'</div>';
    if(pgLbl)pgLbl.textContent='Стр. 1 / 1';
    return;
  }

  var uri=isSn?C.snUri:C.chUri;
  var am=isSn?C.cat.as:C.cat.ac;
  if(!uri||!am){
    grid.innerHTML='<div class="wsg-empty">Загрузка атласа превью...</div>';
    if(pgLbl)pgLbl.textContent='Стр. 1 / 1';
    return;
  }

  var favM=toMap(isSn?S.favs:S.fav);
  var src=isSn?(C.cat.sn||[]):(C.cat.ch||[]);
  var list=[];
  for(var i=0;i<src.length;i++){
    var itemId=isSn?src[i].id:src[i];
    var labels=isSn?(S.snip===itemId?['Sniper']:[]):getAssignedLabels(CH_WEAPONS,wMap,itemId);
    if(S.flt==='fav'&&!favM[itemId])continue;
    if(S.flt==='assigned'&&!labels.length)continue;
    list.push({id:itemId,idx:i,name:isSn?src[i].name:('#'+itemId),labels:labels});
  }

  if(!list.length){
    grid.innerHTML='<div class="wsg-empty">Нет прицелов по выбранному фильтру</div>';
    if(pgLbl)pgLbl.textContent='Стр. 1 / 1 (0)';
    return;
  }

  var start=0;
  var end=list.length;
  if(!isSn){
    var totalPgs=Math.max(1,Math.ceil(list.length/PAGE_SZ));
    var pg=Math.max(0,Math.min(S.pg||0,totalPgs-1));
    if(pgLbl)pgLbl.textContent='Стр. '+(pg+1)+' / '+totalPgs+' ('+list.length+')';
    start=pg*PAGE_SZ;
    end=Math.min(list.length,start+PAGE_SZ);
  }

  var html='';
  for(var k=start;k<end;k++){
    var it=list[k];
    var isFav=!!favM[it.id];
    if(isSn){
      var isAct=(S.snip===it.id);
      var snCss=sprStyleScaled(am,it.idx,160,90);
      html+='<div class="wsg-sn-card'+(isAct?' assigned':'')+'">';
      if(isAct)html+='<div class="wsg-assign-badge">Sniper</div>';
      html+='<div class="wsg-fav-btn'+(isFav?' on':'')+'" data-ws-action="fav" data-ws-payload="sn:'+esc(it.id)+'">'+svgStar(isFav,12)+'</div>';
      html+='<div class="wsg-sn-hit" data-ws-action="toggle_sniper" data-ws-payload="'+esc(it.id)+'"><div class="wsg-sn-box"><div class="wsg-spr wsg-spr-sn" style="'+snCss+'"></div></div><div class="wsg-sn-name">'+esc(it.name)+'</div></div>';
      html+='</div>';
    }else{
      var badge=formatBadge(it.labels,CH_WEAPONS.length);
      var chCss=sprStyleScaled(am,it.idx,am.cw,am.ch);
      html+='<div class="wsg-ch-card'+(badge?' assigned':'')+'">';
      if(badge)html+='<div class="wsg-assign-badge">'+esc(badge)+'</div>';
      html+='<div class="wsg-fav-btn'+(isFav?' on':'')+'" data-ws-action="fav" data-ws-payload="ch:'+esc(it.id)+'">'+svgStar(isFav,12)+'</div>';
      html+='<div class="wsg-card-hit" data-ws-action="open_picker" data-ws-payload="ch:'+esc(it.id)+'"><div class="wsg-spr-box"><div class="wsg-spr wsg-spr-ch" style="'+chCss+'"></div></div></div>';
      html+='<div class="wsg-id-tag">#'+esc(it.id)+'</div>';
      html+='</div>';
    }
  }
  grid.innerHTML=html;
}

function renderSkins(){
  var tgl=root.querySelector('#wsg-sk-tgl');
  if(tgl)tgl.className='wsg-tgl'+(S.sen?' on':'');

  var skMap=S.skm||{};
  var used=0;
  for(var wi=0;wi<SK_ALL.length;wi++){
    if(skMap[SK_ALL[wi].id])used++;
  }
  var statEl=root.querySelector('#wsg-sk-stat');
  if(statEl)statEl.textContent='Установлено: '+used+' из '+SK_ALL.length+' пушек';

  var sflts=['all','fav','assigned'];
  for(var fi=0;fi<sflts.length;fi++){
    var fel=root.querySelector('#wsg-skfl-'+sflts[fi]);
    if(fel)fel.className='wsg-seg-btn'+(S.sflt===sflts[fi]?' active':'');
  }
  if(C.cat&&C.cat.sk){
    var nSk=C.cat.sk.length;
    var allBtn=root.querySelector('#wsg-skfl-all');
    if(allBtn)allBtn.textContent='Все ('+nSk+')';
    var cntSk=root.querySelector('#wsg-cnt-sk');
    if(cntSk)cntSk.textContent=String(nSk);
  }

  var grid=root.querySelector('#wsg-sk-grid');
  if(!grid)return;
  if(!C.cat){
    grid.innerHTML='<div class="wsg-empty">'+(S.busy?(S.st||'Скачивание каталога с GitHub...'):'Нажмите «Обновить» для загрузки каталога')+'</div>';
    return;
  }
  var src=C.cat.sk||[];
  if(!src.length){
    grid.innerHTML='<div class="wsg-empty">В catalog.json нет раздела 3D-скинов</div>';
    return;
  }
  if(!C.skUri||!C.cat.ak){
    grid.innerHTML='<div class="wsg-empty">Загрузка атласа 3D-скинов...</div>';
    return;
  }

  var favM=toMap(S.favk);
  var ak=C.cat.ak;
  var html='';
  var shown=0;
  for(var i=0;i<src.length;i++){
    var it=src[i];
    var isFav=!!favM[it.id];
    var labels=getAssignedLabels(SK_ALL,skMap,it.id);
    if(S.sflt==='fav'&&!isFav)continue;
    if(S.sflt==='assigned'&&!labels.length)continue;
    shown++;
    var badge=formatBadge(labels,SK_ALL.length);
    var skCss=sprStyleScaled(ak,i,80,80);
    html+='<div class="wsg-sk-card'+(badge?' assigned':'')+'">';
    if(badge)html+='<div class="wsg-assign-badge">'+esc(badge)+'</div>';
    html+='<div class="wsg-fav-btn'+(isFav?' on':'')+'" data-ws-action="fav" data-ws-payload="sk:'+esc(it.id)+'">'+svgStar(isFav,12)+'</div>';
    html+='<div class="wsg-sk-hit" data-ws-action="open_picker" data-ws-payload="sk:'+esc(it.id)+'"><div class="wsg-sk-box"><div class="wsg-spr wsg-spr-sk" style="'+skCss+'"></div></div><div class="wsg-sk-name">'+esc(it.name)+'</div></div>';
    html+='</div>';
  }
  if(!shown){
    grid.innerHTML='<div class="wsg-empty">Нет скинов по выбранному фильтру</div>';
    return;
  }
  grid.innerHTML=html;
}

function renderPicker(){
  var wrap=root.querySelector('#wsg-picker-wrap');
  var box=root.querySelector('#wsg-picker');
  if(!wrap||!box)return;
  if(!S.pk||!S.pid||!C.cat){
    wrap.className='';
    box.innerHTML='';
    return;
  }
  wrap.className='open';

  var kind=S.pk;
  var pid=S.pid;
  var title='';
  var sub='';
  var isFav=false;
  var previewHtml='';
  var bodyHtml='';
  var legend='';

  if(kind==='ch'){
    var chList=C.cat.ch||[];
    var chIdx=chList.indexOf(pid);
    if(chIdx<0){wrap.className='';box.innerHTML='';return;}
    var wMap=S.w||{};
    var assigned=getAssignedLabels(CH_WEAPONS,wMap,pid);
    title='Прицел #'+pid;
    sub=assigned.length?('Установлен на: '+assigned.join(', ')):'Не назначен ни на одно оружие';
    isFav=!!toMap(S.fav)[pid];
    if(C.cat.ac){
      previewHtml='<div class="wsg-spr wsg-spr-ch" style="'+sprStyleScaled(C.cat.ac,chIdx,48,48)+'"></div>';
    }
    bodyHtml+='<div class="wsg-pk-actions">';
    bodyHtml+='<div class="wsg-pk-cta cry-cta" data-ws-action="apply_ch_all" data-ws-payload="'+esc(pid)+'">Установить на всё оружие</div>';
    bodyHtml+='<div class="wsg-pk-clear" data-ws-action="clear_ch_item" data-ws-payload="'+esc(pid)+'">Снять везде</div>';
    bodyHtml+='</div>';
    bodyHtml+='<div class="wsg-pk-sec-lbl">ОГНЕСТРЕЛЬНОЕ ОРУЖИЕ (11)</div>';
    bodyHtml+='<div class="wsg-pk-grid">';
    for(var i=0;i<CH_WEAPONS.length;i++){
      var w=CH_WEAPONS[i];
      var cur=wMap[w.id]||'';
      var isOn=(cur===pid);
      var other=(!isOn&&cur!=='');
      bodyHtml+='<div class="wsg-wpn-chip'+(isOn?' on':'')+'" data-ws-action="toggle_ch_weapon" data-ws-payload="'+esc(w.id+':'+pid)+'">';
      bodyHtml+='<span>'+esc(w.label)+'</span>';
      if(isOn)bodyHtml+='<span class="wsg-wpn-chk">'+svgCheck(14)+'</span>';
      else if(other)bodyHtml+='<span class="wsg-wpn-dot"></span>';
      bodyHtml+='</div>';
    }
    bodyHtml+='</div>';
    legend='Серая точка - на оружии уже стоит другой прицел';
  }else if(kind==='sk'){
    var skList=C.cat.sk||[];
    var skIdx=-1,skObj=null;
    for(var ki=0;ki<skList.length;ki++){if(skList[ki].id===pid){skIdx=ki;skObj=skList[ki];break;}}
    if(!skObj){wrap.className='';box.innerHTML='';return;}
    var skMap=S.skm||{};
    var skAssigned=getAssignedLabels(SK_ALL,skMap,pid);
    title=skObj.name;
    sub=skAssigned.length?('Установлен на '+skAssigned.length+' из '+SK_ALL.length+' видов оружия'):'Выберите оружие для установки 3D-скина';
    isFav=!!toMap(S.favk)[pid];
    if(C.cat.ak){
      previewHtml='<div class="wsg-spr wsg-spr-sk" style="'+sprStyleScaled(C.cat.ak,skIdx,60,60)+'"></div>';
    }
    bodyHtml+='<div class="wsg-pk-actions">';
    bodyHtml+='<div class="wsg-pk-cta cry-cta" data-ws-action="apply_skin_all" data-ws-payload="'+esc(pid)+'">Установить на всё оружие</div>';
    bodyHtml+='<div class="wsg-pk-clear" data-ws-action="clear_skin_item" data-ws-payload="'+esc(pid)+'">Снять везде</div>';
    bodyHtml+='</div>';

    bodyHtml+='<div class="wsg-pk-sec-lbl">ОГНЕСТРЕЛЬНОЕ (12)</div><div class="wsg-pk-grid">';
    for(var fi=0;fi<SK_FIREARMS.length;fi++){
      var fw=SK_FIREARMS[fi];
      var fc=skMap[fw.id]||'';
      var fOn=(fc===pid);
      var fOth=(!fOn&&fc!=='');
      bodyHtml+='<div class="wsg-wpn-chip'+(fOn?' on':'')+'" data-ws-action="toggle_skin_weapon" data-ws-payload="'+esc(fw.id+':'+pid)+'">';
      bodyHtml+='<span>'+esc(fw.label)+'</span>';
      if(fOn)bodyHtml+='<span class="wsg-wpn-chk">'+svgCheck(14)+'</span>';
      else if(fOth)bodyHtml+='<span class="wsg-wpn-dot"></span>';
      bodyHtml+='</div>';
    }
    bodyHtml+='</div>';

    bodyHtml+='<div class="wsg-pk-sec-lbl">БЛИЖНИЙ БОЙ (6)</div><div class="wsg-pk-grid" style="margin-bottom:2px">';
    for(var mi=0;mi<SK_MELEE.length;mi++){
      var mw=SK_MELEE[mi];
      var mc=skMap[mw.id]||'';
      var mOn=(mc===pid);
      var mOth=(!mOn&&mc!=='');
      bodyHtml+='<div class="wsg-wpn-chip'+(mOn?' on':'')+'" data-ws-action="toggle_skin_weapon" data-ws-payload="'+esc(mw.id+':'+pid)+'">';
      bodyHtml+='<span>'+esc(mw.label)+'</span>';
      if(mOn)bodyHtml+='<span class="wsg-wpn-chk">'+svgCheck(14)+'</span>';
      else if(mOth)bodyHtml+='<span class="wsg-wpn-dot"></span>';
      bodyHtml+='</div>';
    }
    bodyHtml+='</div>';
    legend='Серая точка - на оружии уже стоит другой скин';
  }

  else{wrap.className='';box.innerHTML='';return;}

  var pkHtml='';
  pkHtml+='<div class="wsg-pk-head cry-copper">';
  pkHtml+=' <div class="wsg-pk-head-l">';
  pkHtml+='  <div class="wsg-pk-preview">'+previewHtml+'</div>';
  pkHtml+='  <div><div class="wsg-pk-title">'+esc(title)+'</div><div class="wsg-pk-sub">'+esc(sub)+'</div></div>';
  pkHtml+=' </div>';
  pkHtml+=' <div class="wsg-pk-head-r">';
  pkHtml+='  <div class="wsg-pk-fav'+(isFav?' on':'')+'" data-ws-action="fav" data-ws-payload="'+esc(kind+':'+pid)+'">';
  pkHtml+='   <span class="wsg-ico-mr">'+svgStar(isFav,12)+'</span><span>В избранное</span>';
  pkHtml+='  </div>';
  pkHtml+='  <div class="wsg-nav-close" data-ws-action="close_picker">'+svgClose(12)+'</div>';
  pkHtml+=' </div>';
  pkHtml+='</div>';
  pkHtml+='<div class="wsg-pk-body">'+bodyHtml+'</div>';
  pkHtml+='<div class="wsg-pk-foot">';
  pkHtml+=' <div class="wsg-pk-legend">'+esc(legend)+'</div>';
  pkHtml+=' <div class="wsg-pk-done" data-ws-action="close_picker">Готово</div>';
  pkHtml+='</div>';
  box.innerHTML=pkHtml;
}

function applyModalPos(){
  var m=root.querySelector('#wsguns-modal')||(root.id==='wsguns-modal'?root:null);
  if(m&&window.__wsgunsPos){
    m.style.left=window.__wsgunsPos.x+'px';
    m.style.top=window.__wsgunsPos.y+'px';
    m.style.marginLeft='0px';
    m.style.marginTop='0px';
  }
}

if(!window.__wsgunsDragBound){
  window.__wsgunsDragBound=true;
  var _drag=null;
  function findModal(){
    return document.querySelector('[data-ws-page="guns_settings"] #wsguns-modal')||
           document.querySelector('[data-ws-page] #wsguns-modal')||
           document.getElementById('wsguns-modal');
  }
  window.addEventListener('mousedown',function(e){
    if(e.button!==0)return;
    var srEl=findModal();
    var nbEl=srEl?srEl.querySelector('#wsg-navbar'):null;
    if(!srEl||!nbEl)return;
    var inNav=false;
    for(var n=e.target;n&&n.nodeType===1;n=n.parentNode){
      if(n.getAttribute&&n.getAttribute('data-ws-action'))return;
      if(n===nbEl){inNav=true;break;}
    }
    if(!inNav)return;
    var r=srEl.getBoundingClientRect();
    srEl.style.left=Math.round(r.left)+'px';
    srEl.style.top=Math.round(r.top)+'px';
    srEl.style.marginLeft='0px';
    srEl.style.marginTop='0px';
    _drag={dx:e.clientX-r.left,dy:e.clientY-r.top,w:r.width||820,h:r.height||620};
    if(e.preventDefault)e.preventDefault();
  });
  window.addEventListener('mousemove',function(e){
    if(!_drag)return;
    var srEl=findModal();
    if(!srEl){_drag=null;return;}
    var maxX=Math.max(0,(window.innerWidth||1280)-_drag.w);
    var maxY=Math.max(0,(window.innerHeight||720)-_drag.h);
    var x=Math.max(0,Math.min(maxX,Math.round(e.clientX-_drag.dx)));
    var y=Math.max(0,Math.min(maxY,Math.round(e.clientY-_drag.dy)));
    srEl.style.left=x+'px';
    srEl.style.top=y+'px';
    window.__wsgunsPos={x:x,y:y};
  });
  window.addEventListener('mouseup',function(){_drag=null;});
}
applyModalPos();

function render(){
  if(!S)return;
  applyModalPos();
  var isSkins=(S.mode==='skins');
  var mx=root.querySelector('#wsg-m-xhair');
  var ms=root.querySelector('#wsg-m-skins');
  if(mx)mx.className='wsg-pill-tab'+(!isSkins?' active':'');
  if(ms)ms.className='wsg-pill-tab'+(isSkins?' active':'');
  var px=root.querySelector('#wsg-pane-xhair');
  var ps=root.querySelector('#wsg-pane-skins');
  if(px)px.style.display=isSkins?'none':'flex';
  if(ps)ps.style.display=isSkins?'flex':'none';
  if(isSkins)renderSkins();
  else renderCrosshairs();
  renderPicker();
}

function feedChunk(partsKey,totalKey,uriKey,idx,total,chunk){
  if(idx===0||C[totalKey]!==total){C[partsKey]=[];C[totalKey]=total;}
  C[partsKey][idx]=chunk;
  if(idx+1===total){
    var parts=C[partsKey];
    for(var i=0;i<total;i++){if(typeof parts[i]!=='string')return;}
    C[uriKey]='data:image/png;base64,'+parts.join('');
    C[partsKey]=[];
    syncAtlasStyle();
    render();
  }
}

window.__wsguns={
  setCatalog:function(cat){
    C.cat=cat;
    render();
  },
  atlasChunk:function(kind,idx,total,chunk){
    if(kind==='ch')feedChunk('chParts','chTotal','chUri',idx,total,chunk);
    else if(kind==='sn')feedChunk('snParts','snTotal','snUri',idx,total,chunk);
    else if(kind==='sk')feedChunk('skParts','skTotal','skUri',idx,total,chunk);
  },
  setState:function(st){
    S=st;
    render();
  }
};
})
