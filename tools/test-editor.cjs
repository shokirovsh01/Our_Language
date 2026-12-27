const assert = require('node:assert/strict');
const path = require('node:path');
const fs = require('node:fs');
const os = require('node:os');

if (require.main === module) {
  const {runTests,downloadAndUnzipVSCode} = require('@vscode/test-electron');
  async function launch() {
    let vscodeExecutablePath = await downloadAndUnzipVSCode('stable');
    if (process.platform === 'darwin' && !fs.existsSync(vscodeExecutablePath)) {
      const dir = path.resolve(path.dirname(vscodeExecutablePath), '../../..');
      const app = fs.readdirSync(dir).find(entry=>entry.endsWith('.app'));
      assert(app, 'No VS Code application in '+dir);
      const contents = path.join(dir,app,'Contents');
      const exe = require('node:child_process').execFileSync('/usr/libexec/PlistBuddy',
        ['-c','Print :CFBundleExecutable',path.join(contents,'Info.plist')],{encoding:'utf8'}).trim();
      vscodeExecutablePath = path.join(contents,'MacOS',exe);
    }
    await runTests({
      vscodeExecutablePath,
      extensionDevelopmentPath: path.resolve('unpack/extension'),
      extensionTestsPath: __filename,
      launchArgs: ['--no-sandbox','--disable-gpu','--disable-workspace-trust','--skip-welcome']
    });
  }
  launch().catch(e => {console.error(e); process.exitCode=1;});
}

exports.run = async function() {
  const vscode = require('vscode');
  const ext = vscode.extensions.getExtension('shokirovsh01.zyron-language');
  assert(ext);
  await ext.activate();
  const tmp = fs.mkdtempSync(path.join(os.tmpdir(),'zyron-editor '));
  try {
    async function open(name, text) {
      const file=path.join(tmp, name + '.zy');
      fs.writeFileSync(file, text);
      const doc=await vscode.workspace.openTextDocument(file);
      await vscode.window.showTextDocument(doc);
      assert.equal(doc.languageId,'zyron');
      return doc;
    }
    const hints=await open('modules','use math\nuse random\nuse asyncio\nuse \nmath.\nrandom.\nasyncio.\n');
    for(const [line,want] of [[3,'math'],[4,'sqrt'],[5,'integer'],[6,'sleep']]){
      const items=await vscode.commands.executeCommand('vscode.executeCompletionItemProvider',hints.uri,hints.lineAt(line).range.end);
      assert(items.items.some(x=>x.label===want),want);
      if(line===3)assert.equal(items.items.filter(x=>x.kind===vscode.CompletionItemKind.Module).length,27);
    }
    const doc=await open('пример', 'use math\nuse asyncio\nuse fs\nawait asyncio.sleep(2)\nfs.write("answer.txt", text(math.floor(math.sqrt(81))))\n');
    assert.equal(await vscode.commands.executeCommand('zyron.check'),true);
    const items=await vscode.commands.executeCommand('vscode.executeCompletionItemProvider',doc.uri,new vscode.Position(0,0));
    assert(items.items.some(x=>x.label==='async'));
    assert.equal(await vscode.commands.executeCommand('zyron.run'),0);
    assert.equal(fs.readFileSync(path.join(tmp,'answer.txt'),'utf8'),'9');
    const bad=await open('error',"show('hello')\n");
    assert.equal(await vscode.commands.executeCommand('zyron.check'),false);
    assert(vscode.languages.getDiagnostics(bad.uri).some(x=>x.message.includes('LexicalError')));
    console.log('PASS VS Code - language, completion, compiler, run, diagnostics');
  } finally {
    fs.rmSync(tmp,{recursive:true,force:true,maxRetries:5});
  }
};
