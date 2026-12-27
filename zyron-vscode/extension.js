const v = require('vscode');
const help = {
 async:'Объявляет асинхронную функцию. Вызов создаёт задачу.',
 await:'Приостанавливает текущую корутину до получения результата задачи.',
 func:'Объявляет функцию.',give:'Возвращает значение из функции.',emit:'Выдаёт очередное значение генератора.',
 when:'Выполняет блок, если условие истинно.',maybe:'Проверяет следующее условие.',else:'Выполняется, если предыдущие условия ложны.',
 cycle:'Перебирает элементы последовательности.',within:'Задаёт источник элементов для cycle.',until:'Повторяет блок до выполнения условия.',
 stop:'Завершает цикл.',skip:'Переходит к следующей итерации.',seal:'Создаёт неизменяемую привязку имени.',
 attempt:'Открывает блок обработки ошибок.',rescue:'Перехватывает исключение, включая CancelledError.',
 ensure:'Выполняет завершающий блок при выходе, в том числе при мягкой отмене начавшейся задачи.',
 trigger:'Вызывает исключение.',blueprint:'Объявляет класс.',this:'Текущий экземпляр.',use:'Подключает модуль.',
 true:'Истина.',false:'Ложь.',nil:'Отсутствие значения.',null:'Ключевое слово ZYRON.',
 and:'Логическое И.',or:'Логическое ИЛИ.',not:'Логическое отрицание.',shl:'Сдвиг влево.',shr:'Сдвиг вправо.',
 text:'Строка.',whole:'Целое число.',logic:'Логическое значение.',real:'Вещественное число.',rune:'Символ.',
 show:'Выводит значения на экран.',cancel:'Запрашивает отмену задачи. Возвращает false при повторной отмене или после завершения.',
 iter:'Создаёт итератор.',next:'Получает следующий элемент итератора.',span:'Создаёт диапазон значений.'
};
const calls={show:'value',cancel:'task',iter:'items',next:'iterator',span:'start, end'};
const K=v.CompletionItemKind;
const modules=new Map();
function loadModules(ctx){
 const fs=require('node:fs'),path=require('node:path');
 const folder=ctx.asAbsolutePath('stdlib');
 if(!fs.existsSync(folder))return;
 for(const file of fs.readdirSync(folder).filter(f=>f.endsWith('.zy'))){
  const name=file.slice(0,-3),members=new Map();
  const source=fs.readFileSync(path.join(folder,file),'utf8');
  for(const match of source.matchAll(/^(async func|func|blueprint)\s+(\w+)(?:\(([^)]*)\))?/gm)){
   const cls=match[1]==='blueprint';
   const init=cls&&source.slice(match.index+match[0].length).match(/^:\s+func init\(this(?:,\s*([^)]*))?\)/);
   members.set(match[2],{kind:cls?K.Class:K.Function,info:name+' · '+match[1],args:cls?(init?.[1]||''):match[3]});
  }
  modules.set(name,{kind:K.Module,info:'Модуль ZYRON · '+name,members});
 }
}
function context(doc,pos){
 const entries=new Map(Object.entries(help).map(([name,info])=>[name,{info,kind:K.Keyword}]));
 for(const [name,args] of Object.entries(calls))
   entries.set(name,{info:help[name],args,kind:K.Function});
 let block=false;
 for(let i=0;i<=pos.line;i++){
   let s=doc.lineAt(i).text;
   if(i===pos.line)s=s.slice(0,pos.character);
   let code='',quote='';
   for(let j=0;j<s.length;j++){
     if(block){if(s.startsWith('<<<',j)){block=false;j+=2;}continue;}
     if(quote){if(s[j]==='\\')j++;else if(s[j]===quote)quote='';continue;}
     if(s.startsWith('>>>',j)){block=true;j+=2;continue;}
     if(s.startsWith('>>',j)){if(i===pos.line)return;break;}
     if(s[j]==='"'||s[j]==="'"){quote=s[j];continue;}
     code+=s[j];
   }
   if(i===pos.line&&(block||quote))return;
   if(i===pos.line){
    if(/^\s*use\s+\w*$/.test(code))return modules;
    const member=code.match(/\b(\w+)\.\w*$/);
    if(member)return entries.get(member[1])?.members;
   }
   const imported=code.match(/^\s*use\s+(\w+)\s*$/);
   if(imported&&modules.has(imported[1]))entries.set(imported[1],modules.get(imported[1]));
   const f=code.match(/^\s*(async\s+)?func\s+(\w+)\s*\(([^)]*)\)/);
   const a=code.match(/^\s*(?:seal\s+)?(\w+)(?:\s*:\s*\w+)?\s*=(?!=)/);
   const c=code.match(/^\s*blueprint\s+(\w+)/);
   if(f)entries.set(f[2],{kind:K.Function,args:f[3],info:f[1]?'Асинхронная функция':'Функция'});
   if(a)entries.set(a[1],{kind:K.Variable,info:'Переменная'});
   if(c)entries.set(c[1],{kind:K.Class,info:'Класс'});
 }
 return entries;
}
const signature=(n,e)=>e.args===undefined?n:n+'('+e.args+')';
exports.activate=ctx=>{
 loadModules(ctx);
 require('./compiler').register(ctx);
 ctx.subscriptions.push(v.languages.registerCompletionItemProvider('zyron',{
  provideCompletionItems(doc,pos,token,request){
   if(request?.triggerCharacter===' '&&!/^\s*use\s+$/.test(doc.lineAt(pos.line).text.slice(0,pos.character)))return;
   const after=doc.lineAt(pos.line).text.slice(pos.character);
   return Array.from(context(doc,pos)||[],([name,e])=>{
    const item=new v.CompletionItem(name,e.kind);
    item.detail=signature(name,e)+' — '+e.info;
    if(e.args!==undefined&&!after.startsWith('(')){
      const args=e.args.trim()?e.args.split(',').map((x,i)=>'$'+'{'+(i+1)+':'+x.trim().split(/[:=]/)[0].trim()+'}').join(', '):'';
      item.insertText=new v.SnippetString(name+'('+args+')$0');
    }
    return item;
   });
  }
 },'.',' '),v.languages.registerHoverProvider('zyron',{
  provideHover(doc,pos){
   const range=doc.getWordRangeAtPosition(pos);
   if(!range)return;
   const name=doc.getText(range),e=context(doc,pos)?.get(name);
   if(!e)return;
   const md=new v.MarkdownString();
   md.appendCodeblock(signature(name,e),'zyron');
   md.appendText(e.info);
   return new v.Hover(md,range);
  }
 }));
};
