(function(root){
if(!root||!root.querySelector)return;
var C=window.__wsgunsCache||(window.__wsgunsCache={
  cat:null,chUri:'',chParts:[],chTotal:0,snUri:'',snParts:[],snTotal:0
});
var S=null;
var PAGE_SZ=35;
var SN_PAGE_SZ=12;
var SLOT_NAMES={
  'default':'Основной','kill':'Убийство','sniper':'Снайперка',
  '24':'Deagle','31':'M4','30':'AK-47','25':'Shotgun','29':'MP5','33':'Rifle'
};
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
function render(){
  if(!S)return;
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
  var stEl=root.querySelector('#wsg-st');
  if(stEl)stEl.textContent=S.st||'Готово';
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
    var sprStyle='width:'+am.cw+'px;height:'+am.ch+'px;background-image:url(\''+uri+'\');background-size:'+am.w+'px '+am.h+'px;background-position:'+bx+'px '+by+'px;';
    if(isSn){
      html+='<div class="wsg-sn-card'+(isAct?' wsg-sn-card--active':'')+(isCch?' wsg-card--cached':'')+'">';
      html+='<div class="wsg-cached-tag"></div>';
      html+='<div class="wsg-fav-btn'+(isFav?' wsg-fav-btn--on':'')+'" data-ws-action="fav" data-ws-payload="'+esc(it.id)+'">&#9733;</div>';
      html+='<div class="wsg-sn-click" data-ws-action="select" data-ws-payload="'+esc(it.id)+'"><div class="wsg-sn-box"><div class="wsg-spr" style="'+sprStyle+'"></div></div></div>';
      html+='<div class="wsg-sn-name">'+esc(it.name)+'</div>';
      html+='</div>';
    }else{
      html+='<div class="wsg-card'+(isAct?' wsg-card--active':'')+(isCch?' wsg-card--cached':'')+'">';
      html+='<div class="wsg-cached-tag"></div>';
      html+='<div class="wsg-fav-btn'+(isFav?' wsg-fav-btn--on':'')+'" data-ws-action="fav" data-ws-payload="'+esc(it.id)+'">&#9733;</div>';
      html+='<div class="wsg-cell-click" data-ws-action="select" data-ws-payload="'+esc(it.id)+'"><div class="wsg-spr-box"><div class="wsg-spr" style="'+sprStyle+'"></div></div></div>';
      html+='<div class="wsg-id-tag">#'+esc(it.id)+'</div>';
      html+='</div>';
    }
  }
  grid.innerHTML=html;
}
window.__wsguns={
  setCatalog:function(cat){
    C.cat=cat;
    render();
  },
  atlasChunk:function(kind,idx,total,chunk){
    if(kind==='ch'){
      if(idx===0||C.chTotal!==total){C.chParts=[];C.chTotal=total;}
      C.chParts[idx]=chunk;
      if(idx+1===total){
        var ok=true;
        for(var i=0;i<total;i++){if(typeof C.chParts[i]!=='string'){ok=false;break;}}
        if(ok){C.chUri='data:image/png;base64,'+C.chParts.join('');C.chParts=[];render();}
      }
    }else if(kind==='sn'){
      if(idx===0||C.snTotal!==total){C.snParts=[];C.snTotal=total;}
      C.snParts[idx]=chunk;
      if(idx+1===total){
        var ok2=true;
        for(var j=0;j<total;j++){if(typeof C.snParts[j]!=='string'){ok2=false;break;}}
        if(ok2){C.snUri='data:image/png;base64,'+C.snParts.join('');C.snParts=[];render();}
      }
    }
  },
  setState:function(st){
    S=st;
    render();
  }
};
})
