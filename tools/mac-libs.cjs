// Relocate only the dynamic libraries actually used by the CLI and GIO TLS.
const fs=require('node:fs'), p=require('node:path');
const {execFileSync: run}=require('node:child_process');
const prefix=process.env.CONDA_PREFIX, bin=p.resolve('zyron-vscode/bin');
const lib=p.join(bin,'lib'), gio=p.join(lib,'gio/modules');
const share=p.join(bin,'share/glib-2.0/schemas');
for (const dir of [gio,share]) fs.mkdirSync(dir,{recursive:true});
fs.copyFileSync(p.join(prefix,'share/glib-2.0/schemas/gschemas.compiled'),p.join(share,'gschemas.compiled'));
const seen=new Set();
function relocate(src,dest) {
  if(seen.has(dest))return;
  seen.add(dest);
  fs.copyFileSync(src,dest);
  fs.chmodSync(dest,0o755);
  const changes=[];
  if(dest.endsWith('.dylib'))changes.push('-id','@rpath/'+p.basename(dest));
  const list=run('otool',['-L',dest],{encoding:'utf8'}).split('\n').slice(1);
  for (const line of list){
    const dep=line.trim().split(' (compatibility')[0];
    if(!dep || dep.startsWith('/usr/lib/') || dep.startsWith('/System/'))continue;
    const file=p.basename(dep);
    if(file===p.basename(dest))continue;
    const target=p.join(lib,file);
    if(!file.endsWith('.dylib'))throw Error('Unexpected dependency '+dep);
    relocate(p.join(prefix,'lib',file),target);
    changes.push('-change',dep,'@loader_path/'+p.relative(p.dirname(dest),target));
  }
  if(changes.length)run('install_name_tool',[...changes,dest],{stdio:'inherit'});
  run('codesign',['--force','--sign','-',dest]);
}
relocate('build/native/zyron',p.join(bin,'zyron'));
const mods=p.join(prefix,'lib/gio/modules');
for (const file of fs.readdirSync(mods)) if (/(?:tls|openssl).*\.(so|dylib)$/.test(file)) relocate(p.join(mods,file),p.join(gio,file));
if(!fs.readdirSync(gio).length) throw Error('Missing TLS provider in '+fs.readdirSync(mods).join(', '));
const ca = p.join(prefix,'ssl/cacert.pem');
if (fs.existsSync(ca)) fs.copyFileSync(ca,p.join(bin,'ca-bundle.crt'));
console.log('Bundled',seen.size,'Mach-O files');
