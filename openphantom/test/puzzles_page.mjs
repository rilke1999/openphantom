// SPDX-License-Identifier: MIT
// Solves puzzles through the board's web page. Needs Node 22 and Chrome, and an emulated board: the safe build, or a motion
// build with its file for the hand (sim/esp32sim/README.md); then the moves are made by hand and the motors answer.
//   node test/puzzles_page.mjs http://127.0.0.1:8080 [HANDFILE]
import {spawn} from 'node:child_process';
import {mkdtempSync, rmSync, appendFileSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join} from 'node:path';
const BOARD=process.argv[2]||'http://127.0.0.1:8080',HAND=process.argv[3];
const CHROME=process.env.CHROME||'/Applications/Google Chrome.app/Contents/MacOS/Google Chrome';
const sleep=ms=>new Promise(f=>setTimeout(f,ms)),SLOW=HAND?90000:12000,SETUP=HAND?600000:12000;
let checks=0,fails=0;const begun=Date.now();
const check=(what,got,want=true)=>{checks++;const ok=JSON.stringify(got)===JSON.stringify(want);if(!ok)fails++;console.log((ok?'ok    ':'FAIL  ')+what+(ok?'':': got '+JSON.stringify(got)+', want '+JSON.stringify(want))+(HAND?'   '+Math.round((Date.now()-begun)/1000)+' s':''));return ok;};

const dir=mkdtempSync(join(tmpdir(),'page-'));
const chrome=spawn(CHROME,['--headless=new','--remote-debugging-port=0','--user-data-dir='+dir,'--no-first-run','--window-size=1200,900','about:blank'],{stdio:['ignore','ignore','pipe']});
const at=await new Promise((f,no)=>{let t='';chrome.stderr.on('data',d=>{t+=d;const m=/ws:\/\/\S+/.exec(t);if(m)f(m[0]);});setTimeout(()=>no(Error('no browser')),15000);});
const target=(await(await fetch('http://'+new URL(at).host+'/json/list')).json()).find(x=>x.type==='page');
const line=new WebSocket(target.webSocketDebuggerUrl);await new Promise(f=>line.onopen=f);
let n=0;const waits=new Map(),errors=[];
line.onmessage=e=>{const m=JSON.parse(e.data);if(m.id){waits.get(m.id)(m);waits.delete(m.id);}else if(m.method==='Runtime.exceptionThrown')errors.push(m.params.exceptionDetails.exception?.description||m.params.exceptionDetails.text);};
const cdp=(method,params={})=>new Promise(f=>{waits.set(++n,f);line.send(JSON.stringify({id:n,method,params}));});
const js=async t=>{const r=(await cdp('Runtime.evaluate',{expression:t,awaitPromise:true,returnByValue:true})).result;if(r.exceptionDetails)throw Error(t+': '+(r.exceptionDetails.exception?.description||r.exceptionDetails.text));return r.result.value;};
await cdp('Runtime.enable');await cdp('Page.enable');
const until=async(f,ms=SLOW)=>{const end=Date.now()+ms;let v;while(!(v=await f())&&Date.now()<end)await sleep(150);return !!v;};
const board=async p=>(await fetch(BOARD+'/api/v1'+p)).json(),post=async(p,b={})=>(await fetch(BOARD+'/api/v1'+p,{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(b)})).json();
const press=(box,label)=>js(`(()=>{const b=[...document.querySelectorAll('${box} button')].find(b=>b.textContent==='${label}');if(!b)return false;b.click();return true;})()`);
const note=t=>js(`$('notes').textContent.includes(${JSON.stringify(t)})`);
const load=async()=>{await cdp('Page.navigate',{url:BOARD+'/?'+(++n)});await sleep(500);check('the page has loaded',await until(()=>js("typeof game==='object'&&!!game.fen&&!!eng&&!!ws")));};
const quiet=async()=>{const s=await board('/status'),g=await board('/game');return !s.busy&&!s.queue_len&&!g.sorting&&(!HAND||g.board_matches);};
const moves=async()=>(await board('/game/moves')).moves;
// A move of the person, by hand if there is a hand, else on the page
async function move(m){
 await until(quiet);const ply=(await board('/game')).ply;await until(()=>js(`game.ply===${ply}&&pz.due===${ply}&&rec.legal.includes('${m}')`));
 if(!HAND)return js(`click('${m.slice(0,2)}');click('${m.slice(2,4)}')`);
 const at=await js('squares()');
 appendFileSync(HAND,(at[m.slice(2,4)]?m.slice(2,4)+'\n':'')+m.slice(0,2)+'\n');await sleep(900);appendFileSync(HAND,m.slice(2,4)+'='+at[m.slice(0,2)]+'\n');
}
const stands=async(what,m,ms=SLOW)=>check(what,await until(async()=>await quiet()&&await moves()===m,ms));
// A puzzle of our own, for what the chosen ones do not show
const own=async(fen,...sol)=>{await js(`(async()=>{await post('/game/new',{fen:'${fen}',practice:true});pz={id:'own',rating:1,mate:true,fen:'${fen}',sol:${JSON.stringify(sol)},band:0,wrong:0,help:0,done:false,said:'',due:-1};refresh(ALL);pzSync();})()`);check('set up',await until(quiet,SETUP));};
// Solves what is on the board from half-move k on
async function solve(sol,k=0){
 for(;k<sol.length;k+=2){await move(sol[k]);await stands('answered: '+sol.slice(0,k+2).join(' '),sol.slice(0,k+2).join(' '));}
}

try{
 await post('/engine',{enabled:true,side:'black',settings:{level:0}});await post('/game/new',{});
 check('begins with the usual position',await until(quiet,SETUP));
 await load();const kept=(await board('/games')).games.length;
 check('235 puzzles or so',await js('puzzles.length>200&&puzzles.every(p=>p.sol.length%2&&p.band>=0&&Object.keys(squares(p.fen)).length<=10)'));
 await js('openPuzzles()');check('it says how many',await js("$('pzcount').textContent.includes('puzzles.')"));
 await js("$('puzzles').elements.band.value='1';pzCount()");await press('#puzzles','Start');
 check('the puzzle begins',await until(()=>js('!!pz&&!!game.practice')));
 let z=await js('pz');console.log('      '+z.id+' '+z.fen+' '+z.sol.join(' '));
 let t=Date.now();check('the pieces stand',await until(quiet,SETUP));if(HAND)console.log('      set up in '+Math.round((Date.now()-t)/1000)+' s');
 check('Simon is not in it',await js("$('hint').hidden&&$('resign').hidden&&$('undo').hidden&&!simon()"));
 check('it says what to do',await until(()=>note('to move')));
 // A wrong move goes back, once and for all
 const bad=await js("rec.legal.find(m=>m!==pz.sol[0]&&m.length===4&&!squares()[m.slice(2,4)]&&'KRQ'.includes(squares()[m.slice(0,2)]))");
 await move(bad);check('the wrong move '+bad+' is noticed',await until(()=>js('pz.wrong===1')));await stands('and taken back','');
 check('counted once',await js('pz.wrong'),1);
 check('a hint is offered',await until(()=>press('#notes','Give me a hint')));check('the hint shows the piece',await js('sel===pz.sol[0].slice(0,2)'));await js('sel=null');
 check('then the move is offered',await until(()=>note('Show the move')));
 await move(z.sol[0]);await stands('the right one is answered',z.sol.slice(0,2).join(' '));
 // Loaded again in the middle
 await load();check('the page goes on with it',await until(()=>js(`!!pz&&pz.id==='${z.id}'`)));
 await solve(z.sol,2);check('solved',await until(()=>js('pz&&pz.done')));check('it says so',await until(()=>note('Solved, with help')));
 check('it is remembered',await js(`JSON.parse(localStorage.puzzles)['${z.id}']`),2);
 // The next one is near
 const way=await js("pzLeft(1).map(p=>pzWay(p,squares())).sort((a,b)=>a-b).slice(0,3)");
 t=Date.now();await press('#notes','Next puzzle');check('another one',await until(()=>js(`!!pz&&pz.id!=='${z.id}'&&!pz.done&&!!game.practice`)));
 check('the pieces stand',await until(quiet,SETUP));z=await js('pz');console.log('      '+way.join(', ')+' squares differ'+(HAND?', set up in '+Math.round((Date.now()-t)/1000)+' s':''));
 await until(()=>press('#notes','Give me a hint'));await until(()=>press('#notes','Show the move'));
 await stands('the page shows the move and the answer',z.sol.slice(0,2).join(' '));
 await solve(z.sol,2);check('solved',await until(()=>js('pz&&pz.done')));
 // Another mate than the one in the book; a move that ends the game without mate
 await own('6k1/5ppp/8/8/8/8/8/R3R1K1 w - - 0 1','a1a8');await move('e1e8');check('another mate counts',await until(()=>js('pz.done&&pz.wrong===0')));
 await own('7k/8/5K2/6Q1/8/8/8/8 w - - 0 1','g5g7');await move('g5g6');check('stalemate is wrong',await until(()=>js('pz.wrong===1')));
 await stands('set up once more','',SETUP);await move('g5g7');check('then the mate',await until(()=>js('pz.done')));
 // After Stop nothing moves until somebody says so
 await own('7k/8/5K2/8/8/8/8/6Q1 w - - 0 1','f6f7','h8h7','g1g7');await js('pzRuns=true');
 await post('/game/move',{move:'f6f7',physical:false});if(HAND){appendFileSync(HAND,'f6\n');await sleep(900);appendFileSync(HAND,'f7=K\n');}
 await post('/stop');await js('pzRuns=false;pzSync()');check('it says that it waits',await until(()=>note('The motors wait')));await sleep(4000);
 check('nothing has moved',await moves(),'f6f7');await press('#notes','Go on');await stands('then it goes on','f6f7 h8h7');
 // Lichess and puzzles keep out of each other's way
 check('no puzzle while a player is looked for',await js("(async()=>{li.wait={text:'x',old:[]};openPuzzles(true);const a=$('puzzles').hidden,z=pz;await pzStart(0);li.wait=null;return a&&pz===z;})()"));
 if(HAND){
  // A pawn on the last rank goes back as a pawn
  await own('7k/P7/5K2/6Q1/8/8/8/8 w - - 0 1','g5g7');await move('a7a8q');check('the wrong promotion is noticed',await until(()=>js('pz.wrong===1')));
  await stands('the pawn is back','',SETUP);check('and nothing went to the edge by mistake',Object.values((await board('/game')).lane).filter(x=>x==='Q').length,0);
  // The power goes before the first move
  const was=await js('pz.fen');await js("keepLi('puzzle','own');puzzles.push({...pz})");await post('/restart');await sleep(4000);
  check('the board is back',await until(async()=>{try{return (await board('/status')).homed&&await quiet();}catch(e){return false;}},SETUP));
  check('it still knows the exercise',await until(async()=>{const g=await board('/game');return g.practice===true&&(await board('/game/moves')).fen===was&&g.board_matches;}));
  check('and so does the page',await until(()=>js('!!pz&&pz.due===0')));await move('g5g7');check('solved after the restart',await until(()=>js('pz&&pz.done')));
 }
 // From the other end of the board
 const all=await js("puzzles.map(p=>pzTurn(pzTurn(p))).every((p,i)=>p.sol.join()===puzzles[i].sol.join()&&p.fen.split(' ')[0]===puzzles[i].fen.split(' ')[0])");check('turning twice changes nothing',all);
 if(!HAND){
  z=await js('pzTurn(puzzles[60])');await own(z.fen,...z.sol);await solve(z.sol);check('solved with Black',await until(()=>js('pz.done')));
  // Every puzzle by the rules of the board
  let wrong=[];const list=await js('puzzles.map(p=>[p.id,p.fen,p.sol])');
  for(const [id,fen,sol] of list){let e=(await post('/game/new',{fen,practice:true})).error;for(const m of sol)e=e||(await post('/game/move',{move:m,physical:false})).error;if(e)wrong.push(id+' '+e);}
  check('all '+list.length+' can be played to the end',wrong,[]);
 }
 // Somebody begins another game
 await js("pzStart(0)");check('a third one',await until(()=>js('!!pz&&!pz.done&&!!game.practice')));await sleep(500);
 await post('/game/new',{});check('the page lets it go',await until(()=>js('!pz&&!localStorage.puzzle')));
 check('nothing of it is kept',(await board('/games')).games.length,kept);
 check('Simon is back',await until(()=>js("simon()==='black'")));
 check('no errors in the page',errors,[]);
}catch(e){fails++;console.log('FAIL  '+e.stack);}
await post('/engine',{enabled:false});
chrome.kill();await sleep(500);rmSync(dir,{recursive:true,force:true,maxRetries:5});
console.log(checks+' checks, '+fails+' failed');process.exit(fails?1:0);
