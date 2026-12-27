const v = require('vscode');
const path = require('node:path');
const fs = require('node:fs');
const os = require('node:os');
const { execFile, spawn } = require('node:child_process');
const config = () => v.workspace.getConfiguration('zyron');

function compiler(ctx) {
  const setting = config().get('compilerPath', '').trim();
  if (setting) {
    if (!path.isAbsolute(setting)) throw Error('Укажите абсолютный путь в zyron.compilerPath');
    if (!fs.existsSync(setting)) throw Error('Не найден компилятор ' + setting);
    return setting;
  }
  const exe = ctx.asAbsolutePath(process.platform === 'win32' ? 'bin/zyron.exe' : 'bin/zyron');
  if (!fs.existsSync(exe)) throw Error('Не найден встроенный компилятор ZYRON');
  return exe;
}

function runtime(ctx, exe) {
  const env = {...process.env};
  if (process.platform === 'win32' && !config().get('compilerPath', '').trim()) {
    const bin = path.dirname(exe);
    env.GSETTINGS_SCHEMA_DIR = path.join(bin,'share/glib-2.0/schemas');
    env.GIO_EXTRA_MODULES = path.join(bin,'lib/gio/modules');
    const cert = path.join(bin,'ca-bundle.crt');
    if (fs.existsSync(cert)) env.SSL_CERT_FILE = cert;
  }
  if (process.platform === 'darwin') {
    const prefix = process.arch === 'arm64' ? '/opt/homebrew' : '/usr/local';
    env.XDG_DATA_DIRS = [prefix + '/share', env.XDG_DATA_DIRS || '/usr/local/share:/usr/share'].join(':');
  }
  return env;
}

function diagnostic(doc, text) {
  const m = text.trim().match(/^.*?:(\d+):(\d+):\s*(.*)$/m);
  const line = doc.lineAt(Math.min(doc.lineCount-1, Math.max(0,m ? Number(m[1])-1 : 0)));
  // CLI columns count Unicode characters; VS Code uses UTF-16 offsets.
  const index = m ? [...line.text].slice(0,Math.max(0,Number(m[2])-1)).join('').length : 0;
  const start = new v.Position(line.lineNumber,index);
  const range = doc.getWordRangeAtPosition(start) ||
    new v.Range(start, start.translate(0, (String.fromCodePoint(line.text.codePointAt(index) || 32)).length));
  const d = new v.Diagnostic(range,m ? m[3] : text.trim(),v.DiagnosticSeverity.Error);
  d.source = 'ZYRON';
  return d;
}

exports.register = ctx => {
  const errors = v.languages.createDiagnosticCollection('zyron');
  const checks = new Map();
  const output = v.window.createOutputChannel('ZYRON');
  let running;
  function stop() {
    if (running) running.kill();
  }
  ctx.subscriptions.push(output,{dispose:stop},v.commands.registerCommand('zyron.stop',stop));
  let warned = false;
  function cancel(doc) {
    checks.get(doc)?.abort();
    checks.delete(doc);
    errors.delete(doc.uri);
  }
  async function check(doc, notify=false) {
    if (!v.workspace.isTrusted || doc.languageId !== 'zyron' || doc.uri.scheme !== 'file' || doc.isDirty) return;
    cancel(doc);
    const ctl = new AbortController();
    checks.set(doc,ctl);
    let tmp;
    try {
      const exe = compiler(ctx);
      tmp = await fs.promises.mkdtemp(path.join(os.tmpdir(),'zyron-'));
      if (ctl.signal.aborted) return;
      const result = await new Promise(resolve => {
        execFile(exe,['compile',path.basename(doc.fileName),'-o',path.join(tmp,'out.zybc')],
          {cwd:path.dirname(doc.fileName),env:runtime(ctx,exe),windowsHide:true,timeout:15000,signal:ctl.signal},
          (err,stdout,stderr)=>resolve({err,stderr}));
      });
      if (ctl.signal.aborted || doc.isClosed || doc.isDirty) return;
      if (result.err) {
        if (result.err.code !== 1 || !result.stderr.trim()) throw result.err;
        const d = diagnostic(doc,result.stderr);
        errors.set(doc.uri,[d]);
        if (notify) v.window.showErrorMessage('ZYRON · ' + d.message);
        return false;
      }
      if (notify) v.window.setStatusBarMessage('$(check) ZYRON · Проверка пройдена',3000);
      return true;
    } catch(e) {
      if (!ctl.signal.aborted && (notify || !warned)) {
        warned = true;
        v.window.showErrorMessage('ZYRON · ' + e.message);
      }
    } finally {
      if (checks.get(doc) === ctl) checks.delete(doc);
      if (tmp) await fs.promises.rm(tmp,{recursive:true,force:true,maxRetries:3}).catch(e=>console.warn(e.message));
    }
  }
  function auto(doc) {
    if (config().get('checkOnSave',true)) void check(doc);
  }
  async function command(run) {
    if (!v.workspace.isTrusted) return;
    let doc = v.window.activeTextEditor?.document;
    if (doc?.languageId !== 'zyron') return;
    if (doc.isDirty || doc.isUntitled) {
      if (!await doc.save()) return;
      doc=v.window.activeTextEditor?.document;
    }
    if (doc?.languageId !== 'zyron' || doc.uri.scheme !== 'file') return;
    if (!run) return check(doc,true);
    if (running) return v.window.showWarningMessage('ZYRON · Сначала остановите запущенную программу.');
    const cwd=path.dirname(doc.fileName);
    output.clear();
    output.show(true);
    const exe=compiler(ctx);
    const child=spawn(exe,['run',path.basename(doc.fileName),'-I',ctx.asAbsolutePath('stdlib')],
      {cwd,env:runtime(ctx,exe),windowsHide:true,stdio:['ignore','pipe','pipe']});
    running=child;
    void v.commands.executeCommand('setContext','zyron.running',true);
    for (const stream of [child.stdout,child.stderr]) {
      stream.setEncoding('utf8');
      stream.on('data',chunk=>output.append(chunk));
    }
    child.on('error',e=>output.appendLine(e.message));
    return new Promise(resolve=>child.once('close',code=>{
      running=undefined;
      void v.commands.executeCommand('setContext','zyron.running',false);
      output.appendLine(child.killed?'[Остановлено]':'[Код выхода: '+code+']');
      resolve(code);
    }));
  }
  ctx.subscriptions.push(errors,
    v.workspace.onDidOpenTextDocument(auto),
    v.workspace.onDidSaveTextDocument(auto),
    v.workspace.onDidCloseTextDocument(cancel),
    v.workspace.onDidChangeTextDocument(e=>{if(e.contentChanges.length)cancel(e.document)}),
    v.workspace.onDidGrantWorkspaceTrust(()=>v.workspace.textDocuments.forEach(auto)),
    v.commands.registerCommand('zyron.check',()=>command(false)),
    v.commands.registerCommand('zyron.run',()=>command(true)));
  v.workspace.textDocuments.forEach(auto);
};
