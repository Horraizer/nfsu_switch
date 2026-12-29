'use strict';
const $ = q => document.querySelector(q);
const all = q => Array.from(document.querySelectorAll(q));
const key = $('meta[name=builder]').content;
const names = {switch:'Switch',vita:'PS Vita','3ds':'New 3DS'};
const paths = {
 switch:'nfsu/\nswitch/nfsu-switch/NFSU_switch.nro',
 vita:'ux0/data/nfsu/\nNFSU-Vita.vpk',
 '3ds':'3ds/UGCareer50/UGCareer50.3dsx\n3ds/UGData/ + \u0434\u0430\u043d\u043d\u044b\u0435 \u0442\u0440\u0430\u0441\u0441'
};
const instructions = {
 switch:'\u0421\u043a\u043e\u043f\u0438\u0440\u0443\u0439 \u043f\u0430\u043f\u043a\u0438 nfsu \u0438 switch \u0432 \u043a\u043e\u0440\u0435\u043d\u044c SD-\u043a\u0430\u0440\u0442\u044b. \u0417\u0430\u043f\u0443\u0441\u043a\u0430\u0439 \u0432 \u0440\u0435\u0436\u0438\u043c\u0435 \u043f\u0440\u0438\u043b\u043e\u0436\u0435\u043d\u0438\u044f.',
 vita:'\u0421\u043a\u043e\u043f\u0438\u0440\u0443\u0439 ux0/data/nfsu \u043d\u0430 Vita. \u0423\u0441\u0442\u0430\u043d\u043e\u0432\u0438 NFSU-Vita.vpk \u0447\u0435\u0440\u0435\u0437 VitaShell.',
 '3ds':'\u0421\u043a\u043e\u043f\u0438\u0440\u0443\u0439 \u0432\u0441\u044e \u043f\u0430\u043f\u043a\u0443 3ds \u043d\u0430 SD-\u043a\u0430\u0440\u0442\u0443. \u0417\u0430\u043f\u0443\u0441\u0442\u0438 UGCareer50 \u0432 Homebrew Launcher.'
};
let target = 'switch', zip = false, busy = false, closed = false, lastState = 'idle';
let model = {state:'idle',fields:{}};
const original = {};
function note(message='') {
  $('#error').textContent=message;
  $('#error').hidden=!message;
}
async function api(route, payload={}) {
  const response=await fetch('/'+route, {method:'POST', headers:{'Content-Type':'application/json','X-Builder':key}, body:JSON.stringify(payload)});
  const value=await response.json();
  if(!response.ok) throw new Error(value.error||'\u0417\u0430\u043f\u0443\u0441\u0442\u0438 Web.cmd \u0435\u0449\u0451 \u0440\u0430\u0437.');
  return value;
}
function titleFor(slot, info) {
  if(slot==='output') return info.path;
  return slot==='mw'?'BMW M3 GTR / '+info.label:info.label;
}
function resetResult(){
  model.state='idle'; model.error=''; model.result='';
  note(); draw();
}
function stageText(line){
  if(!line)return '\u041f\u043e\u0434\u0433\u043e\u0442\u043e\u0432\u043a\u0430 \u0444\u0430\u0439\u043b\u043e\u0432...';
  const phases={field:'\u041f\u043e\u0434\u0433\u043e\u0442\u043e\u0432\u043a\u0430 \u0433\u043e\u043d\u043e\u043a \u0438 \u0441\u043e\u043f\u0435\u0440\u043d\u0438\u043a\u043e\u0432',cars:'\u0421\u0431\u043e\u0440\u043a\u0430 \u043c\u043e\u0434\u0435\u043b\u0435\u0439 \u043c\u0430\u0448\u0438\u043d',ui:'\u041f\u043e\u0434\u0433\u043e\u0442\u043e\u0432\u043a\u0430 \u0438\u043d\u0442\u0435\u0440\u0444\u0435\u0439\u0441\u0430',olympic:'\u0421\u0431\u043e\u0440\u043a\u0430 Olympic Square',roads:'\u041f\u043e\u0434\u0433\u043e\u0442\u043e\u0432\u043a\u0430 \u0442\u0440\u0430\u0441\u0441 \u0438 \u0441\u0442\u0430\u0440\u0442\u043e\u0432\u044b\u0445 \u043f\u043e\u0437\u0438\u0446\u0438\u0439'};
  const phase=line.match(/^Running (\w+)\. See /);
  if(phase && phases[phase[1]])return phases[phase[1]];
  const counter=line.match(/^\[(\d+)\/(\d+)\] (.+)/);
  if(counter){
    const label=counter[3].match(/^(Building|Linking|Generating|Compiling) /)?'\u0421\u0431\u043e\u0440\u043a\u0430 \u043a\u043e\u043d\u0432\u0435\u0440\u0442\u0435\u0440\u043e\u0432':'\u041e\u0431\u0440\u0430\u0431\u043e\u0442\u043a\u0430 \u0440\u0435\u0441\u0443\u0440\u0441\u043e\u0432';
    return label+' \u00b7 '+counter[1]+' \u0438\u0437 '+counter[2];
  }
  return line.replace(/^Building grid /,'\u0421\u0442\u0430\u0440\u0442\u043e\u0432\u044b\u0435 \u043f\u043e\u0437\u0438\u0446\u0438\u0438 \u0434\u043b\u044f ').replace(/^Building motion /,'\u041f\u043e\u0434\u0433\u043e\u0442\u043e\u0432\u043a\u0430 \u0434\u0432\u0438\u0436\u0435\u043d\u0438\u044f \u043d\u0430 \u0442\u0440\u0430\u0441\u0441\u0435 ').replace(/^Grids /,'\u0421\u0442\u0430\u0440\u0442\u043e\u0432\u044b\u0435 \u043f\u043e\u0437\u0438\u0446\u0438\u0438 ').replace(/^Packing BMW/,'\u0421\u0431\u043e\u0440\u043a\u0430 BMW').replace(/^Copying (\d+) Underground files.*/,'\u041a\u043e\u043f\u0438\u0440\u043e\u0432\u0430\u043d\u0438\u0435 \u0444\u0430\u0439\u043b\u043e\u0432 Underground ($1)').replace(/^Packing RomFS.*/,'\u0423\u043f\u0430\u043a\u043e\u0432\u043a\u0430 \u0440\u0435\u0441\u0443\u0440\u0441\u043e\u0432 \u0434\u043b\u044f New 3DS...');
}
function draw(){
  const waiting=model.state==='running';
  const disabled=busy||closed||waiting;
  all('button').forEach(b=>b.disabled=disabled);
  all('[data-target]').forEach(b=>b.setAttribute('aria-pressed',String(target===b.dataset.target)));
  all('[data-zip]').forEach(b=>b.setAttribute('aria-pressed',String(zip===(b.dataset.zip==='yes'))));
  all('.entry').forEach(row=>{
    const r=row.dataset.role, info=model.fields[r], icon=row.querySelector('svg use');
    row.classList.toggle('selected',!!info);
    if(row.querySelector('.pair')){
      row.querySelector('.clear').hidden=!info;
      row.querySelector('.pair').hidden=!!info;
      icon.setAttribute('href',info?'#check':r==='mw'?'#car':'#disc');
    }
    const text=row.querySelector('.info');
    if(info){
      text.querySelector('strong').textContent=titleFor(r,info);
      text.querySelector('small').textContent=r==='output'?'\u0421\u0432\u043e\u0431\u043e\u0434\u043d\u043e '+(info.free/2**30).toFixed(1)+' \u0413\u0411':info.name||info.path;
      text.title=info.name||info.path;
    } else if(text.innerHTML!==original[r]) {
      text.innerHTML=original[r];text.title='';
    }
  });
  $('#out-name').textContent='UG-'+target+'-'+$('#release').textContent+(zip?'.zip':'/');
  $('#out-files').textContent=paths[target];
  $('#build').disabled=disabled||!model.fields.pc;
  $('#build span').textContent=waiting?'\u0418\u0434\u0451\u0442 \u0441\u0431\u043e\u0440\u043a\u0430...':'\u0421\u043e\u0431\u0440\u0430\u0442\u044c \u0434\u043b\u044f '+names[target];
  let hint=(!model.fields.pc?'\u0421\u043d\u0430\u0447\u0430\u043b\u0430 \u0432\u044b\u0431\u0435\u0440\u0438 Underground':!model.fields.output?'\u0412\u044b\u0431\u0435\u0440\u0438 \u043f\u0430\u043f\u043a\u0443 \u0434\u043b\u044f \u0440\u0435\u0437\u0443\u043b\u044c\u0442\u0430\u0442\u0430':
     target==='3ds'?'\u0414\u043b\u044f \u043a\u043e\u043d\u0432\u0435\u0440\u0442\u0430\u0446\u0438\u0438 \u0436\u0435\u043b\u0430\u0442\u0435\u043b\u044c\u043d\u043e 15-20 \u0413\u0411':'\u0421\u0443\u0449\u0435\u0441\u0442\u0432\u0443\u044e\u0449\u0438\u0435 \u043f\u0430\u043f\u043a\u0438 \u0441\u043e\u0445\u0440\u0430\u043d\u044f\u0442\u0441\u044f');
  if(model.fields.mw && model.fields.pc && target!=='3ds' && model.fields.output) hint='\u0412 \u043a\u043e\u043c\u043f\u043b\u0435\u043a\u0442\u0435 BMW M3 GTR';
  $('#hint').textContent=busy?'\u041f\u043e\u0434\u0433\u043e\u0442\u043e\u0432\u043a\u0430...':waiting?'\u041c\u043e\u0436\u043d\u043e \u043e\u0441\u0442\u0430\u0432\u0438\u0442\u044c \u0432\u043a\u043b\u0430\u0434\u043a\u0443 \u0432 \u0444\u043e\u043d\u0435':hint;
  const p=$('#progress');
  p.hidden=model.state==='idle';
  if(p.hidden){lastState=model.state;return;}
  const lines=model.log||[], tail=lines[lines.length-1]||'';
  const done=model.state==='done';
  const failed=model.state==='error';
  $('#phase').textContent=done?'\u0421\u0431\u043e\u0440\u043a\u0430 \u0433\u043e\u0442\u043e\u0432\u0430':failed?'\u0421\u0431\u043e\u0440\u043a\u0430 \u043f\u0440\u0435\u0440\u0432\u0430\u043d\u0430':'\u0421\u0431\u043e\u0440\u043a\u0430 \u0434\u043b\u044f '+names[target];
  $('#time').textContent=[Math.floor(model.elapsed/3600),Math.floor(model.elapsed/60)%60,model.elapsed%60].map(x=>String(x).padStart(2,'0')).join(':');
  $('#bar').hidden=failed;
  const m=tail.match(/^(?:(?:Grids|ZIP) |\[)(\d+)\/(\d+)/);
  if(done)$('#bar').value=100;
  else if(m)$('#bar').value=100*Number(m[1])/Number(m[2]);
  else $('#bar').removeAttribute('value');
  $('#show').hidden=!done;
  const results=done?model.result+'\n'+(zip?'\u0420\u0430\u0441\u043f\u0430\u043a\u0443\u0439 ZIP. ':'')+instructions[target]:failed?model.error:stageText(tail);
  $('#result').textContent=results;
  const log=$('#log'),value=lines.join('\n');
  if(log.textContent!==value){log.textContent=value;log.scrollTop=log.scrollHeight;}
  if(model.state!==lastState)p.scrollIntoView({block:'nearest',behavior:'smooth'});
  lastState=model.state;
}
async function sync(){
  model=await api('status');
  if(lastState==='init'||model.state!=='idle'){target=model.target;zip=model.zip;}
  draw();
}
async function choose(role,mode){
  // Cancel leaves the last job on the server. Fetching it again here
  // would undo the user's next target and format. A clear also returns
  // null, but changes the selection and still needs a refresh.
  return (await api('choose',{role,mode}))!==null;
}
async function job(task){
  if(busy||closed||model.state==='running')return;
  busy=true; note(); draw();
  try {
    const changed=await task();
    if(changed!==false && !closed)await sync();
  }
  catch(e){note(e.message);}
  finally {busy=false;draw();}
}
function upload(role,file) {
  return new Promise((resolve,reject)=>{
    const req=new XMLHttpRequest();
    req.open('POST','/drop');
    req.setRequestHeader('X-Role',role);
    req.setRequestHeader('X-Name',encodeURIComponent(file.name));
    req.setRequestHeader('X-Builder',key);
    req.upload.onprogress=e=>{
      if(e.lengthComputable)$('#hint').textContent='\u041b\u043e\u043a\u0430\u043b\u044c\u043d\u0430\u044f \u043a\u043e\u043f\u0438\u044f '+Math.round(100*e.loaded/e.total)+'%';
    };
    req.onerror=()=>reject(new Error('\u041d\u0435 \u0443\u0434\u0430\u043b\u043e\u0441\u044c \u043f\u0440\u043e\u0447\u0438\u0442\u0430\u0442\u044c \u0444\u0430\u0439\u043b. \u0412\u044b\u0431\u0435\u0440\u0438 \u0435\u0433\u043e \u0447\u0435\u0440\u0435\u0437 \u043a\u043d\u043e\u043f\u043a\u0443 \u00ab\u041e\u0431\u0440\u0430\u0437\u00bb.'));
    req.onload=()=>{
      if(req.status===200)return resolve();
      let reason;try{reason=JSON.parse(req.responseText).error;}catch{}
      reject(new Error(reason||'\u041d\u0435 \u0443\u0434\u0430\u043b\u043e\u0441\u044c \u043f\u0440\u043e\u0447\u0438\u0442\u0430\u0442\u044c \u043e\u0431\u0440\u0430\u0437.'));
    };
    req.send(file);
  });
}
for(const row of all('.entry')){
  const role=row.dataset.role;
  original[role]=row.querySelector('.info').innerHTML;
  row.querySelectorAll('[data-mode]').forEach(b=>b.onclick=()=>job(()=>choose(role,b.dataset.mode)));
  if(role==='output')continue;
  row.querySelector('.clear').onclick=()=>job(()=>api('select',{role,path:null}));
  row.ondragover=e=>{e.preventDefault();row.classList.add('drag');};
  row.ondragleave=()=>row.classList.remove('drag');
  row.ondrop=e=>{
    e.preventDefault();row.classList.remove('drag');
    const files=e.dataTransfer.files;
    if(files.length!==1||e.dataTransfer.items[0]?.webkitGetAsEntry?.()?.isDirectory){
      note('\u041f\u0435\u0440\u0435\u0442\u0430\u0449\u0438 \u043e\u0434\u0438\u043d \u043e\u0431\u0440\u0430\u0437 \u0438\u043b\u0438 \u0432\u044b\u0431\u0435\u0440\u0438 \u0443\u0441\u0442\u0430\u043d\u043e\u0432\u043b\u0435\u043d\u043d\u0443\u044e \u0438\u0433\u0440\u0443 \u0447\u0435\u0440\u0435\u0437 \u043a\u043d\u043e\u043f\u043a\u0443 \u00ab\u041f\u0430\u043f\u043a\u0430\u00bb.');return;
    }
    const file=files[0];
    if(!/\.(iso|zip|7z|xiso|gcm)$/i.test(file.name))return note('\u0412\u044b\u0431\u0435\u0440\u0438 ISO, GCM, XISO, ZIP \u0438\u043b\u0438 7z.');
    if(file.size>9*2**30)return note('\u0414\u043b\u044f \u0431\u043e\u043b\u044c\u0448\u043e\u0433\u043e \u043e\u0431\u0440\u0430\u0437\u0430 \u0438\u0441\u043f\u043e\u043b\u044c\u0437\u0443\u0439 \u043a\u043d\u043e\u043f\u043a\u0443 \u00ab\u041e\u0431\u0440\u0430\u0437\u00bb.');
    job(()=>upload(role,file));
  };
}
window.ondragover=e=>e.preventDefault();
window.ondrop=e=>e.preventDefault();
all('[data-target]').forEach(b=>b.onclick=()=>{target=b.dataset.target;resetResult();});
all('[data-zip]').forEach(b=>b.onclick=()=>{zip=b.dataset.zip==='yes';resetResult();});
$('#build').onclick=()=>job(async()=>{
  if(!model.fields.output && !await choose('output','folder'))return false;
  await api('build',{target,zip});
});
$('#show').onclick=()=>job(()=>api('show'));
$('#exit').onclick=()=>job(async()=>{
  await api('close');closed=true;
  $('#direct').textContent='\u0421\u0431\u043e\u0440\u0449\u0438\u043a \u043e\u0441\u0442\u0430\u043d\u043e\u0432\u043b\u0435\u043d. \u042d\u0442\u0443 \u0432\u043a\u043b\u0430\u0434\u043a\u0443 \u043c\u043e\u0436\u043d\u043e \u0437\u0430\u043a\u0440\u044b\u0442\u044c.';$('#direct').hidden=false;
});
async function poll(){
  if(closed)return;
  try{
    if(!busy && (model.state==='running'||lastState==='init'))await sync();
    else if(!busy)await api('status');
  }catch{
    note('\u041d\u0435\u0442 \u0441\u0432\u044f\u0437\u0438 \u0441 \u043b\u043e\u043a\u0430\u043b\u044c\u043d\u044b\u043c \u0441\u0431\u043e\u0440\u0449\u0438\u043a\u043e\u043c. \u041e\u0442\u043a\u0440\u043e\u0439 Web.cmd.');
  }
  if(!closed)setTimeout(poll,1500);
}
if(location.protocol==='file:'||key==='__LOCAL'+'_KEY__'){
  closed=true;$('#direct').hidden=false;draw();
}else{
  lastState='init';poll();
}
