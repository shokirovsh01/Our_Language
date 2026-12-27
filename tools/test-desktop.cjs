// Run only the files extracted from the target-specific VSIX.
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const net = require('node:net');
const {promisify} = require('node:util');
const exec = promisify(require('node:child_process').execFile);
const assert = require('node:assert/strict');
const root = path.resolve(process.argv[2]);
const bin = path.join(root,'bin');
const exe = path.join(bin, process.platform === 'win32' ? 'zyron.exe' : 'zyron');
const lib = path.join(root,'stdlib');
const read = p => fs.readFileSync(p,'utf8').replace(/\r\n/g,'\n');
const tmp = fs.mkdtempSync(path.join(os.tmpdir(),'zyron test '));
const env = {...process.env, ZY_TEST:'yes', NO_PROXY:'127.0.0.1'};
if (process.platform === 'win32') {
  env.GSETTINGS_SCHEMA_DIR = path.join(bin,'share/glib-2.0/schemas');
  env.GIO_EXTRA_MODULES = path.join(bin,'lib/gio/modules');
}
if (process.platform === 'darwin') env.XDG_DATA_DIRS = (process.arch === 'arm64' ? '/opt/homebrew' : '/usr/local') + '/share:/usr/share';
async function cli(cwd,...args) {
  const {stdout} = await exec(exe,args,{cwd,env,windowsHide:true,timeout:30000});
  return stdout.replace(/\r\n/g,'\n');
}
const listen = server => new Promise((resolve,reject)=>{
  server.once('error',reject);
  server.listen(0,'127.0.0.1',()=>resolve(server.address().port));
});
async function main() {
  assert.equal(process.platform+'-'+process.arch,process.env.TARGET);
  const files=fs.readdirSync(lib).filter(f=>f.endsWith('.zy'));
  assert.equal(files.length,27);
  const echo=net.createServer(sock=>sock.pipe(sock));
  try {
    const tcp=await listen(echo);
    for (const mode of ['run','exec']) {
      const cwd=path.join(tmp,mode);
      fs.mkdirSync(cwd);
      const flags=mode==='run' ? ['-I',lib] : [];
      if(mode==='exec') for(const f of files) await cli(cwd,'compile',path.join(lib,f),'-o',f+'bc');
      const spare=net.createServer();
      const port=await listen(spare);
      await new Promise(r=>spare.close(r));
      const programs={
        server:'use zyweb\nzyweb.serve({"/": 42}, '+port+', 2)\n',
        demo:'x = 10\n',
        main:read('tests/stdlib/all.zy.in').replaceAll('TCPPORT',tcp).replaceAll('WEBPORT',port).replaceAll('MODE',mode),
        async_test:read('tests/asyncio/main.zy'),
        'пример':read('examples/stdlib/demo.zy')
      };
      for (const [name,src] of Object.entries(programs)) {
        fs.writeFileSync(path.join(cwd,name+'.zy'),src);
        if(mode==='exec') {
          await cli(cwd,'compile',name+'.zy');
          if(name!=='demo') fs.unlinkSync(path.join(cwd,name+'.zy'));
        }
      }
      const run=name=>cli(cwd,mode,name+(mode==='run'?'.zy':'.zybc'),...flags);
      assert.equal(await run('async_test'),read('tests/asyncio/expected.txt'));
      assert.deepEqual(JSON.parse(await run('пример')),{results:[9,4]});
      const server=run('server');
      const client=new Promise(r=>setTimeout(r,650)).then(()=>run('main'));
      const [,result]=await Promise.all([server,client]);
      assert.equal(result,'caught\ninvalid token\ninvalid token\nprotected\nunequal\ninvalid key\npassed\n');
      console.log(process.env.TARGET,mode,'PASS 27 modules');
    }
  } finally {
    echo.close();
    fs.rmSync(tmp,{recursive:true,force:true,maxRetries:10});
  }
}
main().catch(e=>{console.error(e);process.exitCode=1});
