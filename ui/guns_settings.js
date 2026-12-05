(function(root){
if(!root||!root.querySelector)return;
var C=window.__wsgunsCache||(window.__wsgunsCache={
  cat:null,
  chUri:'',chParts:[],chTotal:0,
  snUri:'',snParts:[],snTotal:0,
  skUri:'',skParts:[],skTotal:0
});
var S=null;
var PAGE_SZ=35;
var SN_PAGE_SZ=12;
var SK_PAGE_SZ=12;
var SLOT_NAMES={
  'default':'Основной','kill':'Убийство','sniper':'Снайперка',
  '24':'Deagle','31':'M4','30':'AK-47','25':'Shotgun','29':'MP5','33':'Rifle'
};
var SKIN_WEAPONS={
  'desert_eagle':'Deagle','ak47':'AK-47','m4':'M4','sniper':'Sniper',
  'chromegun':'Shotgun','shotgspa':'SPAS-12','mp5lng':'MP5','colt45':'Colt 45',
  'silenced':'Silenced','uzi':'Uzi','tec9':'Tec-9','cuntgun':'Rifle',
  'knifecur':'Нож','katana':'Катана','bat':'Бита'
};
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
function curSlotId(){
  if(!S)return '';
  if(S.slot==='default')return S.def||'';
  if(S.slot==='kill')return S.kill||'';
  if(S.slot==='sniper')return S.snip||'';
  return (S.w&&S.w[S.slot])?S.w[S.slot]:'';
}
function slotHasVal(sl){
  if(!S)return false;
  if(sl==='default')return !!S.def;
  if(sl==='kill')return !!S.kill;
  if(sl==='sniper')return !!S.snip;
  return !!(S.w&&S.w[sl]);
}
function renderSkins(){
  var tgl=root.querySelector('#wsg-sk-tgl');
  if(tgl)tgl.className='wsg-tgl'+(S.sen?' wsg-tgl--on':'');
  var skMap=S.skm||{};
  var activeW=S.sw||'desert_eagle';
  var activeSkinId=skMap[activeW]||'';
  var wKeys=Object.keys(SKIN_WEAPONS);
  for(var wi=0;wi<wKeys.length;wi++){
    var wk=wKeys[wi];
    var wel=root.querySelector('#wsg-sw-'+wk);
    if(wel){
      var wc='wsg-pill';
      if(activeW===wk)wc+=' wsg-pill--on';
      if(skMap[wk])wc+=' wsg-pill--assigned';
      wel.className=wc;
    }
  }
  var info=root.querySelector('#wsg-sk-info');
  var activeName='';
  if(C.cat&&C.cat.sk&&activeSkinId){
    for(var si=0;si<C.cat.sk.length;si++){
      if(C.cat.sk[si].id===activeSkinId){activeName=C.cat.sk[si].name;break;}
    }
  }
  if(info){
    var wLbl=SKIN_WEAPONS[activeW]||activeW;
    info.textContent='Оружие: '+wLbl+(activeSkinId?(' ('+(activeName||('#'+activeSkinId))+')'):' (не задан)');
  }
  var grid=root.querySelector('#wsg-sk-grid');
  var pgLbl=root.querySelector('#wsg-pg-lbl');
  if(!grid)return;
  if(!C.cat){
    grid.innerHTML='<div class="wsg-empty">'+(S.busy?'Скачивание каталога с GitHub...':'Нажмите «Обновить базу» для загрузки каталога')+'</div>';
    if(pgLbl)pgLbl.textContent='Стр. 1 / 1';
    return;
  }
  var list=C.cat.sk||[];
  if(!list.length){
    grid.innerHTML='<div class="wsg-empty">В catalog.json ещё нет раздела 3D-скинов — нажмите «Обновить базу»</div>';
    if(pgLbl)pgLbl.textContent='Стр. 1 / 1';
    return;
  }
  if(!C.skUri||!C.cat.ak){
    grid.innerHTML='<div class="wsg-empty">Загрузка атласа 3D-скинов...</div>';
    if(pgLbl)pgLbl.textContent='Стр. 1 / 1';
    return;
  }
  var totalPgs=Math.max(1,Math.ceil(list.length/SK_PAGE_SZ));
  var pg=Math.max(0,Math.min(S.spg||0,totalPgs-1));
  if(pgLbl)pgLbl.textContent='Стр. '+(pg+1)+' / '+totalPgs+' ('+list.length+')';
  var cacheM=toMap(S.csk);
  var ak=C.cat.ak;
  var start=pg*SK_PAGE_SZ;
  var end=Math.min(list.length,start+SK_PAGE_SZ);
  var html='';
  for(var k=start;k<end;k++){
    var it=list[k];
    var col=k%ak.cols;
    var row=Math.floor(k/ak.cols);
    var bx=-(col*ak.cw);
    var by=-(row*ak.ch);
    var isAct=(activeSkinId===it.id);
    var isCch=!!cacheM[it.id];
    var sprStyle='width:'+ak.cw+'px;height:'+ak.ch+'px;background-size:'+ak.w+'px '+ak.h+'px;background-position:'+bx+'px '+by+'px;';
    html+='<div class="wsg-sk-card'+(isAct?' wsg-sk-card--active':'')+(isCch?' wsg-card--cached':'')+'" data-ws-action="select_skin" data-ws-payload="'+esc(it.id)+'">';
    html+='<div class="wsg-cached-tag"></div>';
    html+='<div class="wsg-sk-box"><div class="wsg-spr wsg-spr-sk" style="'+sprStyle+'"></div></div>';
    html+='<div class="wsg-sk-name">'+esc(it.name)+'</div>';
    html+='</div>';
  }
  grid.innerHTML=html;
}
function renderXhair(){
  var modal=root.querySelector('#wsguns-modal');
  if(modal)modal.className='wsg-bg-'+(S.bg||'dark');
  var tgl=root.querySelector('#wsg-tgl');
  if(tgl)tgl.className='wsg-tgl'+(S.en?' wsg-tgl--on':'');
  var sz=root.querySelector('#wsg-sz');
  if(sz)sz.textContent=(S.sz||48)+' px';
  var bgs=['dark','light','game'];
  for(var bi=0;bi<bgs.length;bi++){
    var bel=root.querySelector('#wsg-bg-'+bgs[bi]);
    if(bel)bel.className='wsg-pill'+(S.bg===bgs[bi]?' wsg-pill--on':'');
  }
  var slots=['default','kill','sniper','24','31','30','25','29','33'];
  for(var si=0;si<slots.length;si++){
    var sl=slots[si];
    var sel=root.querySelector('#wsg-sl-'+sl);
    if(sel){
      var cls='wsg-pill';
      if(S.slot===sl)cls+=' wsg-pill--on';
      if(slotHasVal(sl))cls+=' wsg-pill--assigned';
      sel.className=cls;
    }
  }
  var flts=['all','fav','cached'];
  for(var fi=0;fi<flts.length;fi++){
    var fel=root.querySelector('#wsg-fl-'+flts[fi]);
    if(fel)fel.className='wsg-pill'+(S.flt===flts[fi]?' wsg-pill--on':'');
  }
  var activeId=curSlotId();
  var infoEl=root.querySelector('#wsg-active-info');
  if(infoEl){
    infoEl.textContent='Слот: '+(SLOT_NAMES[S.slot]||S.slot)+(activeId?(' (#'+activeId+')'):' (не задан)');
  }
  var grid=root.querySelector('#wsg-grid');
  var pgLbl=root.querySelector('#wsg-pg-lbl');
  if(!grid)return;
  if(!C.cat){
    grid.innerHTML='<div class="wsg-empty">'+(S.busy?'Скачивание каталога прицелов с GitHub...':'Нажмите «Обновить базу» для загрузки каталога')+'</div>';
    if(pgLbl)pgLbl.textContent='Стр. 1 / 1';
    return;
  }
  var isSn=(S.slot==='sniper');
  var favM=toMap(S.fav);
  var cacheM=toMap(isSn?S.csn:S.cch);
  var src=isSn?(C.cat.sn||[]):(C.cat.ch||[]);
  var list=[];
  for(var i=0;i<src.length;i++){
    var itemId=isSn?src[i].id:src[i];
    if(S.flt==='fav'&&!favM[itemId])continue;
    if(S.flt==='cached'&&!cacheM[itemId])continue;
    list.push({id:itemId,idx:i,name:isSn?src[i].name:('#'+itemId)});
  }
  var perPg=isSn?SN_PAGE_SZ:PAGE_SZ;
  var totalPgs=Math.max(1,Math.ceil(list.length/perPg));
  var pg=Math.max(0,Math.min(S.pg||0,totalPgs-1));
  if(pgLbl)pgLbl.textContent='Стр. '+(pg+1)+' / '+totalPgs+' ('+list.length+')';
  if(!list.length){
    grid.innerHTML='<div class="wsg-empty">По текущему фильтру ничего не найдено</div>';
    return;
  }
  var uri=isSn?C.snUri:C.chUri;
  if(!uri){
    grid.innerHTML='<div class="wsg-empty">Загрузка атласа превью...</div>';
    return;
  }
  var am=isSn?C.cat.as:C.cat.ac;
  var start=pg*perPg;
  var end=Math.min(list.length,start+perPg);
  var html='';
  for(var k=start;k<end;k++){
    var it=list[k];
    var col=it.idx%am.cols;
    var row=Math.floor(it.idx/am.cols);
    var bx=-(col*am.cw);
    var by=-(row*am.ch);
    var isAct=(activeId===it.id);
    var isFav=!!favM[it.id];
    var isCch=!!cacheM[it.id];
    var sprStyle='width:'+am.cw+'px;height:'+am.ch+'px;background-size:'+am.w+'px '+am.h+'px;background-position:'+bx+'px '+by+'px;';
    if(isSn){
      html+='<div class="wsg-sn-card'+(isAct?' wsg-sn-card--active':'')+(isCch?' wsg-card--cached':'')+'">';
      html+='<div class="wsg-cached-tag"></div>';
      html+='<div class="wsg-fav-btn'+(isFav?' wsg-fav-btn--on':'')+'" data-ws-action="fav" data-ws-payload="'+esc(it.id)+'">&#9733;</div>';
      html+='<div class="wsg-sn-click" data-ws-action="select" data-ws-payload="'+esc(it.id)+'"><div class="wsg-sn-box"><div class="wsg-spr wsg-spr-sn" style="'+sprStyle+'"></div></div></div>';
      html+='<div class="wsg-sn-name">'+esc(it.name)+'</div>';
      html+='</div>';
    }else{
      html+='<div class="wsg-card'+(isAct?' wsg-card--active':'')+(isCch?' wsg-card--cached':'')+'">';
      html+='<div class="wsg-cached-tag"></div>';
      html+='<div class="wsg-fav-btn'+(isFav?' wsg-fav-btn--on':'')+'" data-ws-action="fav" data-ws-payload="'+esc(it.id)+'">&#9733;</div>';
      html+='<div class="wsg-cell-click" data-ws-action="select" data-ws-payload="'+esc(it.id)+'"><div class="wsg-spr-box"><div class="wsg-spr wsg-spr-ch" style="'+sprStyle+'"></div></div></div>';
      html+='<div class="wsg-id-tag">#'+esc(it.id)+'</div>';
      html+='</div>';
    }
  }
  grid.innerHTML=html;
}
function render(){
  if(!S)return;
  var isSkins=(S.mode==='skins');
  var mx=root.querySelector('#wsg-m-xhair');
  var ms=root.querySelector('#wsg-m-skins');
  if(mx)mx.className='wsg-mtab'+(!isSkins?' wsg-mtab--on':'');
  if(ms)ms.className='wsg-mtab'+(isSkins?' wsg-mtab--on':'');
  var px=root.querySelector('#wsg-pane-xhair');
  var ps=root.querySelector('#wsg-pane-skins');
  if(px)px.style.display=isSkins?'none':'block';
  if(ps)ps.style.display=isSkins?'block':'none';
  var stEl=root.querySelector('#wsg-st');
  if(stEl)stEl.textContent=S.st||'Готово';
  if(isSkins)renderSkins();
  else renderXhair();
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
