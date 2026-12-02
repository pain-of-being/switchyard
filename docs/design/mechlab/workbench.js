'use strict';
const $ = id => document.getElementById(id);
const regions = ['Center torso','Head','Left arm','Right arm','Left leg','Right leg','Left torso','Right torso'];
const regionOrder = [2,3,6,7,0,1,4,5];
const families = ['','Energy','Ballistic','Missile','AMS'];
const feeds = ['Machine gun','LRM','AMS','IS Gauss','SRM','Clan Gauss','AC/5','AC/10'];
const names = {TimberWolf:'Timber Wolf','VTR-DS':'Victor'};
const labels = {ERLargeLaser:'ER large laser',ERMediumLaser:'ER medium laser',MediumPulseLaser:'Medium pulse laser',ClanLargePulseLaser:'Large pulse laser',MachineGun:'Machine gun',LRM20:'LRM 20',GaussRifle:'Gauss rifle',ISGaussRifle:'Gauss rifle',ISMediumPulseLaser:'Medium pulse laser',LargePulseLaser:'Large pulse laser',ISSmallLaser:'Small laser',ISMediumLaser:'Medium laser',ISLargeLaser:'Large laser'};
const clone = obj => JSON.parse(JSON.stringify(obj));
const bays = {};
for (const [id, chassis] of Object.entries(STOCK)) {
  const installed = {guns:chassis.mounts.map(m=>m.item),armor:chassis.armor.map(a=>a.slice(0,2)),bins:chassis.bins.map(b=>b[2])};
  bays[id] = {factory:installed, saved:clone(installed), draft:clone(installed), history:[]};
}
let id='TimberWolf', tab='Weapons', tool='', slot=null, filter=true, search='', notice='', binType=0, moving=false, locating=false, confirmAction=null;
const chassis = () => STOCK[id], bay = () => bays[id], draft = () => bay().draft;
const item = key => chassis().items.find(i=>i.id===key);
const nameOf = key => labels[key] || item(key)?.label || 'Empty';
const mountName = i => {const m=chassis().mounts[i];return regions[m.region]+' · '+families[m.family]+' '+m.number;};
const tons = n => n.toFixed(2)+' t';
const signed = n => (n>=0?'+':'−')+tons(Math.abs(n));
const btn = (label,attrs='',css='') => '<button class="'+css+'" '+attrs+'>'+label+'</button>';
const sum = a => a.reduce((s,n)=>s+n,0);
function mass(f){
  const {factory}=bay(), c=chassis();
  const deltaGun=sum(f.guns.map((k,i)=>(item(k)?.tons||0)-(item(factory.guns[i])?.tons||0)));
  return c.mass+deltaGun+(sum(f.armor.flat())-sum(factory.armor.flat()))/c.pointsPerTon+sum(f.bins)-sum(factory.bins);
}
function changes(){
  const old=bay().saved, f=draft(), lines=[];
  f.guns.forEach((k,i)=>{if(k!==old.guns[i])lines.push([mountName(i),nameOf(old.guns[i])+' → '+nameOf(k)]);});
  f.armor.forEach((pair,r)=>pair.forEach((v,a)=>{if(v!==old.armor[r][a])lines.push([regions[r]+' · '+(a?'rear':'front')+' armor',old.armor[r][a]+' → '+v]);}));
  f.bins.forEach((v,i)=>{if(v!==old.bins[i])lines.push([regions[chassis().bins[i][0]]+' · '+feeds[chassis().bins[i][1]]+' ammo',old.bins[i]+' → '+v+' bins']);});
  return lines;
}
function stage(fn,msg){
  bay().history.push(clone(draft())); fn(draft()); notice=msg;
  render();
}
// Anchor the section shortcuts to the photographed chassis as the preview is cropped.
const anchors={
  TimberWolf:{2:[.78,.47],3:[.25,.47],6:[.65,.19],7:[.38,.19],0:[.51,.41]},
  'VTR-DS':{2:[.82,.38],3:[.15,.40],6:[.66,.29],7:[.34,.29],0:[.51,.33]}
};
function updatePins(){
  const photo=$('hero'), box=photo.parentElement, button=$('locate');
  button.setAttribute('aria-pressed',String(locating));button.textContent=locating?'Hide locations':'Locate mounts';
  if(!locating||!photo.naturalWidth){$('pins').innerHTML='';return;}
  const scale=Math.max(box.clientWidth/photo.naturalWidth,box.clientHeight/photo.naturalHeight);
  const w=photo.naturalWidth*scale,h=photo.naturalHeight*scale;
  const short={0:'CT',2:'LA',3:'RA',6:'LT',7:'RT'};
  $('pins').innerHTML=Object.entries(anchors[id]).map(([r,[x,y]])=>{
    const target=chassis().mounts.some(m=>m.region===Number(r)&&(!tool||m.family===item(tool)?.family));
    if(!target)return '';
    return btn(short[r], 'data-region="'+r+'" aria-label="Locate '+regions[r]+'" title="'+regions[r]+'" style="left:'+((box.clientWidth-w)/2+x*w)+'px;top:'+((box.clientHeight-h)*.49+y*h)+'px"','mapPin');
  }).join('');
}
function show(title,html,actions=''){
  const dlg=$('dialog');
  $('dialogBody').innerHTML='<div class="line"><h2 id="dialogTitle">'+title+'</h2>'+btn('×','data-dismiss aria-label="Close"','ghost')+'</div>'+html+'<div class="actions">'+actions+'</div>';
  dlg.setAttribute('aria-labelledby','dialogTitle'); if(!dlg.open)dlg.showModal();
}
function dismiss(){if($('dialog').open)$('dialog').close();confirmAction=null;}
function undo(){if(!bay().history.length)return; bay().draft=bay().history.pop();notice='Last edit undone.';render();}
function showMass(){
  const f=draft(),c=chassis(),guns=sum(f.guns.map(k=>item(k)?.tons||0)), bins=sum(f.bins),armor=sum(f.armor.flat())/c.pointsPerTon;
  const parts=[['Weapons',guns],['Ammunition',bins],['Armor',armor],['Chassis, engine and equipment',mass(f)-guns-bins-armor]];
  show('Mass breakdown',parts.map(([label,m])=>'<div class="line entry"><span>'+label+'</span><b>'+tons(m)+'</b></div>').join('')+'<div class="line entry"><strong>Total</strong><b>'+tons(mass(f))+' / '+c.limit+' t</b></div>',btn('Edit ammo','data-jump="Ammo"')+btn('Edit armor','data-jump="Armor"')+btn('Edit weapons','data-jump="Weapons"'));
}
function showBays(){
  show('Owned mechs',Object.keys(bays).map(k=>btn('<img src="'+k+'.jpg" alt=""><span><b>'+names[k]+'</b><small>'+STOCK[k].limit+' t · '+(k==='TimberWolf'?'Prime':'Dragon Slayer')+'</small></span><span class="grow"></span><small>'+(JSON.stringify(bays[k].draft)!==JSON.stringify(bays[k].saved)?'Draft':k===id?'Selected':'')+'</small>','data-bay="'+k+'"','bay')).join('')+'<p class="hint">Each bay keeps its draft while you switch.</p>');
}
function review(){
  const diff=changes(), over=mass(draft())-chassis().limit;
  show('Review changes',diff.map(([a,b])=>'<div class="change"><small>'+a+'</small><div>'+b+'</div></div>').join('')+
    '<div class="entry line"><b>New mass</b><span class="spec">'+tons(mass(draft()))+'</span></div>'+
    (over>.001?'<p class="warn">Remove '+tons(over)+' before applying. You can keep editing this draft.</p>':''),
    (over>.001?btn('Find weight to free','id="massDetails"'):'')+btn('Discard edits','id="discard"')+btn('Apply draft','id="apply" '+(over>.001?'disabled':''),'primary'));
}
function propose(i,newId){
  const old=draft().guns[i], w=item(newId), prev=item(old), dest=chassis().mounts[i];
  if(w && w.family!==dest.family){notice='Choose a '+families[w.family].toLowerCase()+' hardpoint for '+nameOf(newId)+'.';render();return;}
  if(old===newId){notice=nameOf(newId)+' is already in this mount.';render();return;}
  const delta=(w?.tons||0)-(prev?.tons||0), after=mass(draft())+delta;
  const verb=!newId?'Remove':old?'Replace':'Install';
  const metrics=[['Damage / trigger','damage'],['Heat / trigger','heat'],['Optimal range (m)','range']];
  const comparison=w&&prev?metrics.map(([label,key])=>'<div class="line comparison"><span>'+label+'</span><span>'+prev[key]+' → <b>'+w[key]+'</b></span></div>').join(''):'';
  show(verb+' weapon','<p class="eyebrow">'+mountName(i)+'</p><div class="entry"><small>Currently installed</small><h3>'+nameOf(old)+'</h3></div><div class="entry"><small>After this edit</small><h3>'+nameOf(newId)+'</h3></div>'+
       comparison+'<div class="entry line"><span>Projected mass</span><b>'+tons(after)+' ('+signed(delta)+')</b></div>'+
       (after>chassis().limit+.001?'<p class="warn">Draft will be '+tons(after-chassis().limit)+' overweight. Apply becomes available when the draft is legal.</p>':''),
       btn('Cancel','data-dismiss')+btn(verb+' in draft','id="commit"','primary'));
  confirmAction=()=>{dismiss();moving=false;tool='';slot=null;stage(f=>f.guns[i]=newId,verb+' edit staged.');};
}
function editMount(i){
  const m=chassis().mounts[i], w=item(tool);
  if(moving && slot!==null){
    const source=slot;
    if(source===i || chassis().mounts[source].family!==m.family){notice='Choose another '+families[chassis().mounts[source].family].toLowerCase()+' hardpoint.';render();return;}
    const from=draft().guns[source],to=draft().guns[i];
    if(from===to){notice='Both mounts already hold the same weapon.';render();return;}
    const verb=to?'Swap':'Move';
    show(verb+' fitted weapon'+(to?'s':''),'<div class="entry"><b>'+mountName(source)+'</b><small>'+nameOf(from)+' → '+nameOf(to)+'</small></div><div class="entry"><b>'+mountName(i)+'</b><small>'+nameOf(to)+' → '+nameOf(from)+'</small></div><p class="hint">Mass stays at '+tons(mass(draft()))+'.</p>',btn('Cancel','data-dismiss')+btn(verb+' in draft','id="commit"','primary'));
    confirmAction=()=>{dismiss();moving=false;slot=null;stage(f=>{f.guns[source]=to;f.guns[i]=from;},verb+' staged.');};return;
  }
  if(w){propose(i,w.id);return;}
  slot=slot===i?null:i;notice='';render();
  if(slot!==null && matchMedia('(max-width:700px)').matches)$('shelfHead').scrollIntoView({block:'start'});
}
function weapons(){
  const c=chassis(), w=item(tool);
  $('editorLabel').textContent='Hardpoints'; $('editorTitle').textContent=w||moving?'Choose a destination':'Installed weapons';
  $('context').innerHTML=moving?'<span class="choice">'+nameOf(draft().guns[slot])+'</span> · Choose the other mount. '+btn('Cancel','data-clear','ghost'):w?'<span class="choice">'+nameOf(tool)+'</span> · Select a marked mount. '+btn('Cancel','data-clear','ghost'):
    slot!==null?'<span class="choice">'+mountName(slot)+'</span> · Choose equipment. '+(draft().guns[slot]?btn('Move / swap','id="moveSlot"','ghost')+btn('Remove','id="removeSlot"','ghost'):'')+btn('Clear selection','data-clear','ghost'):
    'Select a mount here or pick a weapon from the catalog.';
  $('stations').innerHTML=regionOrder.map(r=>{
    const slots=c.mounts.map((m,i)=>({...m,i})).filter(m=>m.region===r);
    return slots.length?'<div class="group">'+regions[r]+'</div>'+slots.map(m=>{
      const fits=moving?(m.i!==slot && chassis().mounts[slot].family===m.family):w?.family===m.family, k=draft().guns[m.i];
      const intent=moving?(fits?(k?'Swap →':'Move →'):''):w?(fits?(k===tool?'Already fitted':k?'Replace →':'Install →'):'Needs '+families[m.family]):'›';
      return btn('<i class="sig"></i><span class="type">'+families[m.family].toUpperCase()+' '+m.number+'</span><span class="name">'+nameOf(k)+'</span><span class="end">'+intent+'</span>','data-mount="'+m.i+'" aria-pressed="'+(slot===m.i)+'"','slot f'+m.family+(fits?' target':'')+(slot===m.i?' sel':''));
    }).join(''):'';
  }).join('');
  $('shelfHead').innerHTML='<div class="eyebrow">Equipment</div><h2>Weapon catalog</h2><input id="search" class="search" type="search" placeholder="Search weapons" aria-label="Search weapons"><label class="filter"><input id="compatible" type="checkbox" '+(filter?'checked':'')+'> Compatible with this mech</label>';
  $('search').value=search;catalog();
}
function catalog(){
  const c=chassis();const groups=families.slice(1).map((fam,j)=>{
    const f=j+1, count=c.mounts.filter(m=>m.family===f).length;
    const options=c.items.filter(w=>w.family===f&&(!filter||count)&&nameOf(w.id).toLowerCase().includes(search.trim().toLowerCase()));
    return options.length?'<div class="group">'+fam+'</div>'+options.map(w=>btn('<i class="sig"></i><span class="name">'+nameOf(w.id)+'<small>'+ (count?'Fits '+count+' mount'+(count===1?'':'s'):'No matching mount')+' · '+(w.range?w.range+' m':'Point defense')+'</small></span><span class="end">'+w.tons+' t</span>','data-item="'+w.id+'" '+(!count?'disabled':'')+' aria-pressed="'+(tool===w.id)+'"','item f'+f+(w.id===tool?' sel':''))).join(''):'';
  });
  $('shelfBody').innerHTML=groups.join('')||'<p class="hint">No matching weapons. Try another search.</p>';
}
function chooseItem(k){
  const w=item(k); if(!w)return;
  moving=false;
  if(slot!==null && chassis().mounts[slot].family===w.family){propose(slot,k);return;}
  slot=null;tool=k;notice='';render();
  if(matchMedia('(max-width:700px)').matches)$('editorTitle').scrollIntoView({block:'start'});
}
function step(value,attrs,min,max){
  return '<span class="controls">'+btn('−',attrs+' data-delta="-1" aria-label="Decrease" '+(value<=min?'disabled':''))+'<b class="spec">'+value+'</b>'+btn('+',attrs+' data-delta="1" aria-label="Increase" '+(value>=max?'disabled':''))+'</span>';
}
function protection(){
  const f=draft(), c=chassis();$('editorLabel').textContent='Protection';$('editorTitle').textContent='Armor allocation';
  $('context').textContent='Front and rear armor share each torso’s allowance.';
  $('stations').innerHTML=regionOrder.map(r=>'<div class="group">'+regions[r]+' · '+sum(f.armor[r])+' / '+c.armor[r][2]+'</div>'+f.armor[r].map((v,a)=>a&&![0,6,7].includes(r)?'':'<div class="line entry"><span>'+(a?'Rear':'Front')+'</span>'+step(v,'data-armor="'+r+'-'+a+'"',0,c.armor[r][2]-f.armor[r][1-a])+'</div>').join('')).join('');
  $('shelfHead').innerHTML='<div class="eyebrow">Protection</div><h2>Armor summary</h2>';
  const total=sum(f.armor.flat());$('shelfBody').innerHTML='<div class="entry line"><span>Allocated points</span><b>'+total+'</b></div><div class="entry line"><span>Armor mass</span><b>'+tons(total/c.pointsPerTon)+'</b></div>';
}
function ammo(){
  const c=chassis(), f=draft(), types=[...new Set(c.bins.map(b=>b[1]))];if(!types.includes(binType))binType=types[0];
  const rows=c.bins.map((b,i)=>({b,i})).filter(v=>v.b[1]===binType);
  $('editorLabel').textContent='Ammunition';$('editorTitle').textContent=feeds[binType]+' bins';$('context').textContent='One ton per bin. Choose where to store the ammunition.';
  $('stations').innerHTML=rows.map(({b,i})=>{const others=sum(c.bins.map((x,k)=>k!==i&&x[0]===b[0]?f.bins[k]:0));return '<div class="line entry"><span>'+regions[b[0]]+'<small>'+f.bins[i]*b[3]+' rounds</small></span>'+step(f.bins[i],'data-bin="'+i+'"',0,4-others)+'</div>';}).join('');
  $('shelfHead').innerHTML='<div class="eyebrow">Ammunition</div><h2>Ammo families</h2>';
  $('shelfBody').innerHTML=types.map(t=>btn('<span class="name">'+feeds[t]+'<small>'+sum(c.bins.map((b,i)=>b[1]===t?f.bins[i]*b[3]:0))+' rounds loaded</small></span><span>›</span>','data-feed="'+t+'"','item'+(binType===t?' sel':''))).join('');
}
function render(){
  const c=chassis(), f=draft(), used=mass(f), free=c.limit-used, diff=changes();
  const p=$('stations').scrollTop,q=$('shelfBody').scrollTop;
  $('hero').src=id+'.jpg';$('hero').alt=names[id]+' in the Switchyard hangar';$('machineName').textContent=names[id];
  $('machineInfo').textContent=id==='TimberWolf'?'TBR–PRIME':'VTR–DS';
  $('machineClass').textContent=id==='TimberWolf'?'Clan heavy · 75 tons':'Dragon Slayer · 80-ton assault';
  $('budget').innerHTML='<div class="eyebrow">Loadout mass</div><div><span class="mass">'+used.toFixed(2)+'</span> / '+c.limit+' t</div><div class="meter '+(free<-.001?'bad':'')+'"><i style="width:'+Math.min(100,used/c.limit*100)+'%"></i></div><span class="'+(free<-.001?'warn':'ok')+'">'+tons(Math.abs(free))+(free<-.001?' overweight':' remaining')+'</span> '+btn('Mass breakdown','id="massDetails"','ghost');
  document.querySelectorAll('[data-tab]').forEach(b=>b.setAttribute('aria-pressed',b.dataset.tab===tab));
  if(tab==='Weapons')weapons();else if(tab==='Armor')protection();else ammo();
  $('stations').scrollTop=p;$('shelfBody').scrollTop=q;
  $('status').innerHTML='<strong>'+(diff.length?diff.length+' pending change'+(diff.length>1?'s':''):'Applied loadout')+'</strong><span class="quiet">'+(notice||(diff.length?(free<-.001?'Overweight · reduce mass before applying.':'Draft ready to review.'):'No pending edits.'))+'</span>';
  updatePins();
  $('review').disabled=!diff.length;$('undo').disabled=!bay().history.length;
}
document.addEventListener('input',e=>{if(e.target.id==='search'){search=e.target.value;catalog();}});
document.addEventListener('change',e=>{if(e.target.id==='compatible'){filter=e.target.checked;catalog();}});
document.addEventListener('click',e=>{
 const el=e.target.closest('button');if(!el||el.disabled)return; const a=el.dataset;
 if(el.id==='locate'){locating=!locating;updatePins();return;}
 if('region'in a){
    tab='Weapons'; const target=chassis().mounts.findIndex(m=>m.region===Number(a.region)&&(!tool||item(tool).family===m.family));
    if(target!==-1){if(!tool&&!moving)slot=target;render();const row=document.querySelector('[data-mount="'+target+'"]');row?.scrollIntoView({block:'nearest'});row?.focus();}return;
 }
 if('dismiss'in a){dismiss();return;}
 if(el.id==='commit'){confirmAction?.();return;}
 if(el.id==='baySwitch'){showBays();return;}
 if('bay'in a){dismiss();id=a.bay;tab='Weapons';moving=false;tool='';slot=null;search='';notice='';render();return;}
 if(el.id==='massDetails'){showMass();return;}
 if(el.id==='moveSlot'){moving=true;tool='';render();return;}
 if('jump'in a){dismiss();tab=a.jump;render();return;}
 if(el.id==='guide'){show('About this study','<p>Try two stock bays. Pick a weapon, choose a mount, and review the replacement. Armor and ammo also affect the weight budget.</p><p class="hint">Example edits stay in this browser tab. Ammo counts are manual in this study; the game also validates critical slots and supports automatic bins.</p>',btn('Back to MechLab','data-dismiss','primary'));return;}
 if('tab'in a){tab=a.tab;notice='';render();$('stations').scrollTop=0;$('shelfBody').scrollTop=0;return;}
 if('item'in a){chooseItem(a.item);return;} if('mount'in a){editMount(+a.mount);return;}
 if('clear'in a){moving=false;tool='';slot=null;notice='';render();return;} if(el.id==='removeSlot'){propose(slot,'');return;}
 if('feed'in a){binType=+a.feed;render();return;}
 if('armor'in a){const [r,side]=a.armor.split('-').map(Number);stage(f=>f.armor[r][side]+=Number(a.delta),'Armor updated.');document.querySelector('[data-armor="'+a.armor+'"][data-delta="'+a.delta+'"]:not(:disabled)')?.focus();return;}
 if('bin'in a){stage(f=>f.bins[+a.bin]+=Number(a.delta),'Ammo updated.');document.querySelector('[data-bin="'+a.bin+'"][data-delta="'+a.delta+'"]:not(:disabled)')?.focus();return;}
 if(el.id==='undo'){undo();return;} if(el.id==='review'){review();return;}
 if(el.id==='discard'){dismiss();bay().draft=clone(bay().saved);bay().history=[];notice='Edits discarded.';render();return;}
 if(el.id==='apply' && mass(draft())<=chassis().limit+.001){dismiss();bay().saved=clone(draft());bay().history=[];notice='Loadout applied in this prototype.';render();}
});
document.addEventListener('keydown',e=>{if(!$('dialog').open && e.key==='Escape'){moving=false;tool='';slot=null;render();}if((e.ctrlKey||e.metaKey)&&e.key.toLowerCase()==='z'&&!$('dialog').open&&document.activeElement?.tagName!=='INPUT'){e.preventDefault();undo();}});
$('hero').addEventListener('load',updatePins);
new ResizeObserver(updatePins).observe($('hero').parentElement);
render();
