(() => {
  const el=id=>document.getElementById(id), endpoint='/api/v1/films';
  const tell=t=>{el('notice').textContent=t};
  let selected=null,saving=false;
  function choose(run){
    if(saving)return;
    selected=null;el('save').disabled=true;
    if(!/^\d{13}$/.test(run?.id)||!['webm','mp4'].includes(run.ext)||
       !(run.video instanceof Blob)||!(run.log instanceof Blob)||!run.video.size){
      el('selection').textContent='请选择同一编号的 MP4 或 WebM 和 JSONL 文件。';return;
    }
    selected=run;
    el('selection').textContent='拍摄编号 '+run.id+' · '+new Date(Number(run.id)).toLocaleString()+
       ' · '+((run.video.size+run.log.size)/1048576).toFixed(2)+' MiB';
    el('save').disabled=false;
  }
  el('files').onchange=()=>{
    const files=[...el('files').files],video=files.find(f=>/\.(mp4|webm)$/.test(f.name));
    if(!video||files.length!==2)return choose(null);
    const [id,ext]=video.name.split('.');
    choose({id,ext,video,log:files.find(f=>f.name===id+'.jsonl')});
  };
  const lan='http://192.168.4.1';
  window.addEventListener('message',e=>{
    if(e.origin===lan&&window.opener&&e.source===window.opener&&e.data?.type==='tree-film')choose(e.data.run);
  });
  window.opener?.postMessage('tree-film-ready',lan);
  async function refresh(){
    const box=el('runs');
    box.textContent='';
    try{
      const res=await fetch(endpoint);
      if(!res.ok)throw Error();
      const rows=await res.json();
      if(!rows.length)box.textContent='还没有保存的录像。';
      for(const r of rows){
        const p=document.createElement('p');
        p.textContent=new Date(Number(r.id)).toLocaleString()+' · '+(r.duration_ms/1000).toFixed(1)+' 秒 · 前摄 '+
          r.frames[0]+' 帧 / 右摄 '+r.frames[1]+' 帧 · 状态 '+r.samples+' 条　';
        for(const ext of [r.ext,'jsonl']){
          const a=document.createElement('a');
          a.href=endpoint+'/'+r.id+'/'+ext;a.textContent='下载 '+ext.toUpperCase()+'　';p.append(a);
        }
        box.append(p);
      }
    }catch{box.textContent='未能读取列表，请登录后刷新。'}
  }
  el('refresh').onclick=refresh;
  el('save').onclick=async()=>{
    if(saving||!selected)return;
    saving=true;el('save').disabled=true;
    try{
      const {video,log,ext,id}=selected,body=new FormData();
      body.append('video',video,id+'.'+ext);
      body.append('log',log,id+'.jsonl');
      tell('正在保存，请保留本地文件…');
      const res=await fetch(endpoint,{method:'POST',body});
      if(!res.ok){
        tell(({401:'请先登录，再回来重试',409:'编号已存在，原记录未覆盖',413:'文件过大或云端空间不足',422:'录像或数据不完整'})[res.status]||'保存失败，请检查文件和登录状态');
        return;
      }
      tell('已保存，拍摄编号 '+id);selected=null;await refresh();
    }catch{tell('网络中断，请刷新列表核对，再决定是否重试')}
    finally{saving=false;el('save').disabled=!selected}
  };
  refresh();
})();
