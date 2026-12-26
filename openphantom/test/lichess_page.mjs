// SPDX-License-Identifier: MIT
// Plays games "on Lichess" through the board's web page, against a stand-in for Lichess that runs in here. Nothing goes to the
// real one. Needs Node 22 and Chrome, and a board: the emulator with the safe build, or with a motion build and its file for
// the hand (sim/esp32sim/README.md), and then the moves are made by hand and the motors answer.
//   node test/lichess_page.mjs http://127.0.0.1:8080 [HANDFILE]
import http from 'node:http';
import {spawn} from 'node:child_process';
import {mkdtempSync, rmSync, appendFileSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join} from 'node:path';
const BOARD=process.argv[2]||'http://127.0.0.1:8080',HAND=process.argv[3];
const CHROME=process.env.CHROME||'/Applications/Google Chrome.app/Contents/MacOS/Google Chrome';
const sleep=ms=>new Promise(f=>setTimeout(f,ms)),SLOW=HAND?90000:12000;
let checks=0,fails=0;
const check=(what,got,want=true)=>{checks++;const ok=JSON.stringify(got)===JSON.stringify(want);if(!ok)fails++;console.log((ok?'ok    ':'FAIL  ')+what+(ok?'':': got '+JSON.stringify(got)+', want '+JSON.stringify(want)));};

// --- the stand-in
const KEY='test-key',me={id:'anna',name:'Anna',rating:1500},you={id:'ben',name:'Ben',rating:752};
const events=new Set(),calls=[];let game=null,seeks=[],lose=0,refuse=0,next=1,agree=false,no=false;const asked=[];
const line=(r,o)=>r.write(JSON.stringify(o)+'\n');
const state=()=>({type:'gameState',moves:game.moves.join(' '),wtime:game.w,btime:game.b,winc:5000,binc:5000,status:game.status,...(game.winner?{winner:game.winner}:{}),...game.extra});
const full=()=>({type:'gameFull',id:game.id,variant:{key:'standard'},speed:'rapid',rated:false,clock:{initial:900000,increment:10000},initialFen:'startpos',white:game.me==='white'?me:you,black:game.me==='white'?you:me,state:state()});
const start=()=>({type:'gameStart',game:{gameId:game.id,fullId:game.id+'abcd',color:game.me,speed:'rapid',opponent:{id:'ben',username:'Ben',rating:752},compat:{bot:false,board:true}}});
const tell=()=>{for(const r of game.lines)line(r,state());if(game.status!=='started'){for(const r of game.lines)r.end();game.lines.clear();for(const r of events)line(r,{type:'gameFinish',game:{gameId:game.id,ratingDiff:7}});}};
const begin=(color,quiet,id)=>{game={id:id||'game000'+next++,me:color,moves:[],w:900000,b:900000,status:'started',lines:new Set(),extra:{}};if(!quiet)for(const r of events)line(r,start());};
const reply=m=>{game.moves.push(m);game.extra={};tell();};
const turn=()=>game.moves.length%2?'black':'white';
const server=http.createServer(async(q,r)=>{
 let body='';for await(const c of q)body+=c;
 const cors={'Access-Control-Allow-Origin':'*','Access-Control-Allow-Headers':'Authorization, Content-Type','Access-Control-Allow-Methods':'GET, POST, DELETE, OPTIONS'};
 const json=(s,o)=>{r.writeHead(s,{...cors,'Content-Type':'application/json'});r.end(JSON.stringify(o));};
 if(q.method==='OPTIONS'){r.writeHead(204,cors);return r.end();}
 const p=q.url.split('?')[0];calls.push(q.method+' '+p+(body?' '+body:''));
 if(p==='/api/bot/online'){r.writeHead(200,{...cors,'Content-Type':'application/x-ndjson'});return r.end(BOTS.map(b=>JSON.stringify(b)+'\n').join(''));}
 if(p==='/api/users/status')return json(200,new URL(q.url,'http://x').searchParams.get('ids').split(',').map(name=>({name,online:true,...(name==='OldBox'?{playing:true}:{})})));
 if(q.headers.authorization!=='Bearer '+KEY)return json(401,{error:'No such token'});
 const stream=set=>{r.writeHead(200,{...cors,'Content-Type':'application/x-ndjson'});r.write('\n');set.add(r);const t=setInterval(()=>r.write('\n'),5000);r.on('close',()=>{clearInterval(t);set.delete(r);});};
 if(p==='/api/account')return json(200,{id:me.id,username:me.name});
 if(p==='/api/account/playing')return json(200,{nowPlaying:game&&game.status==='started'?[{gameId:game.id,speed:'rapid'}]:[]});
 if(p==='/api/token')return json(200,{});
 if(p==='/api/stream/event'){for(const o of events)o.end();stream(events);if(game&&game.status==='started')line(r,start());return;}
 if(p==='/api/board/seek'){const s=new Set();stream(s);seeks.push(r);return;}
 let m;
 if((m=/^\/api\/challenge\/([\w-]+)$/.exec(p))){asked.push(m[1]);const s=new Set();stream(s);line(r,{id:'chal0007'});if(no){for(const e of events)line(e,{type:'challengeDeclined',challenge:{id:'chal0007',destUser:{name:m[1]},declineReason:'I only accept casual games.'}});line(r,{done:'declined'});return r.end();}line(r,{done:'accepted'});r.end();begin('black',false,'chal0007');return;}
 if((m=/^\/api\/challenge\/(\w+)\/(accept|decline)$/.exec(p))){json(200,{ok:true});if(m[2]==='accept')begin('black',false,m[1]);return;}
 if((m=/^\/api\/board\/game\/stream\/(\w+)$/.exec(p))){if(!game||m[1]!==game.id)return json(404,{error:'Not found'});stream(game.lines);line(r,full());if(game.status!=='started')r.end();return;}
 if((m=/^\/api\/board\/game\/(\w+)\/(.+)$/.exec(p))){
  if(m[1]!==game.id||game.status!=='started')return json(400,{error:'This game is over'});
  const a=m[2].split('/');
  if(a[0]==='move'){
   if(refuse){refuse--;return json(400,{error:'Piece on '+a[1].slice(0,2)+' cannot move to '+a[1].slice(2)});}
   if(turn()!==game.me)return json(400,{error:'Not your turn, or game already over'});
   game.moves.push(a[1]);game.extra={};
   if(lose){lose--;q.socket.destroy();return;}         // taken, but the answer never arrives
   tell();return json(200,{ok:true});
  }
  json(200,{ok:true});
  if(a[0]==='resign'){game.status='resign';game.winner=game.me==='white'?'black':'white';tell();}
  if(a[0]==='abort'){game.status='aborted';tell();}
  if(a[0]==='draw'){if(a[1]==='yes'&&game.extra.bdraw){game.status='draw';game.extra={};}else game.extra={};tell();}
  if(a[0]==='takeback'){if(a[1]==='yes'&&(game.extra.btakeback||agree))game.moves.splice(-1);agree=false;game.extra={};tell();}
  return;
 }
 json(404,{error:'Not found'});
});
await new Promise(f=>server.listen(0,'127.0.0.1',f));
const FAKE='http://127.0.0.1:'+server.address().port;

const bot=(username,rating,games,bio)=>({username,title:'BOT',perfs:{rapid:{games,rating}},...(bio?{profile:{bio}}:{})});
const BOTS=[bot('OldBox',1759,646,'CalcSim C64 1 MHZ Chessprogram'),bot('Evil-Bot',1500,9,'<img src=x onerror="window.hurt=1">'),bot('Fresh_1',3000,0),...Array.from({length:20},(_,i)=>bot('Filler'+i,1200+i,100+i,'plays chess'))];

// --- the browser
const dir=mkdtempSync(join(tmpdir(),'page-'));
const chrome=spawn(CHROME,['--headless=new','--remote-debugging-port=0','--user-data-dir='+dir,'--no-first-run','--window-size=1200,900','about:blank'],{stdio:['ignore','ignore','pipe']});
const ws=await new Promise((f,no)=>{let t='';chrome.stderr.on('data',d=>{t+=d;const m=/ws:\/\/\S+/.exec(t);if(m)f(m[0]);});setTimeout(()=>no(Error('no browser')),15000);});
const target=(await(await fetch('http://'+new URL(ws).host+'/json/list')).json()).find(x=>x.type==='page');
const line2=new WebSocket(target.webSocketDebuggerUrl);await new Promise(f=>line2.onopen=f);
let n=0;const waits=new Map(),errors=[];
line2.onmessage=e=>{const m=JSON.parse(e.data);if(m.id){waits.get(m.id)(m);waits.delete(m.id);}else if(m.method==='Runtime.exceptionThrown')errors.push(m.params.exceptionDetails.exception?.description||m.params.exceptionDetails.text);};
const cdp=(method,params={})=>new Promise(f=>{waits.set(++n,f);line2.send(JSON.stringify({id:n,method,params}));});
const js=async t=>{const r=(await cdp('Runtime.evaluate',{expression:t,awaitPromise:true,returnByValue:true})).result;if(r.exceptionDetails)throw Error(t+': '+(r.exceptionDetails.exception?.description||r.exceptionDetails.text));return r.result.value;};
await cdp('Runtime.enable');await cdp('Page.enable');
await cdp('Page.addScriptToEvaluateOnNewDocument',{source:`{const f=window.fetch;window.fetch=(u,o)=>f(String(u).replace('https://lichess.org','${FAKE}'),o);}`});
const until=async(f,ms=SLOW)=>{const end=Date.now()+ms;let v;while(!(v=await f())&&Date.now()<end)await sleep(100);return !!v;};
const board=async p=>(await fetch(BOARD+'/api/v1'+p)).json(),post=(p,b={})=>fetch(BOARD+'/api/v1'+p,{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(b)});
const press=(box,label)=>js(`(()=>{const b=[...document.querySelectorAll('${box} button')].find(b=>b.textContent==='${label}');if(!b)return false;b.click();return true;})()`);
const note=t=>js(`$('notes').textContent.includes(${JSON.stringify(t)})`);
const load=async()=>{await cdp('Page.navigate',{url:BOARD});await sleep(500);check('the page has loaded',await until(()=>js("typeof game==='object'&&!!game.fen&&!!eng&&!!ws")));};
// A move of the person: by hand if there is a hand, else on the page
let last={};
async function move(m,piece){
 if(HAND){const at=await js('squares()'),l=[];if(at[m.slice(2,4)])l.push(m.slice(2,4));l.push(m.slice(0,2));appendFileSync(HAND,l.map(x=>x+'\n').join(''));await sleep(900);appendFileSync(HAND,m.slice(2,4)+'='+at[m.slice(0,2)]+'\n');
  if('Kk'.includes(at[m.slice(0,2)])&&m==='e1g1'){await sleep(700);appendFileSync(HAND,'h1\n');await sleep(700);appendFileSync(HAND,'f1=R\n');}
 }else{await until(()=>js(`game.ply===${game.moves.length}&&rec.legal.includes('${m}')`));await js(`click('${m.slice(0,2)}');click('${m.slice(2,4)}')`);}
}
const same=async what=>check(what,await until(async()=>{const g=await board('/game/moves'),s=await board('/status');return !s.busy&&!s.queue_len&&g.moves===game.moves.map(x=>({e8h8:'e8g8'}[x]||x)).join(' ');}));
const calm=async()=>{if(HAND)check('the pieces stand right',await until(async()=>(await board('/game')).board_matches));};
const mine=async m=>{const k=game.moves.length;await calm();await move(m);check('Lichess gets '+m,await until(()=>game.moves[k]===m));};

try{
 await post('/engine',{enabled:true,side:'black',settings:{level:0}});
 await load();
 await js('openOnline()');await js("$('online').elements.key.value='wrong'");await press('#likey','Log in');
 check('a wrong key is refused',await until(()=>js("$('toast').textContent.includes('does not know this key')")));
 await js(`$('online').elements.key.value='${KEY}'`);await press('#likey','Log in');
 check('logged in',await until(()=>js("$('liuser').textContent==='Logged in as Anna.'&&!$('liplay').hidden")));
 check('listens for games',await until(()=>events.size===1));
 await js("$('lifind').click()");
 // Begun and broken off: the board is as before, and Simon answers again
 check('looks for a player first',await until(()=>seeks.length===1,HAND?200000:SLOW));await press('#notes','Cancel');
 check('cancelled',await until(async()=>{const g=await board('/game');return !g.online&&!(await js('!!li.wait'));}));
 seeks=[];await sleep(1500);await js("$('lifind').click()");
 check('looks for a player',await until(()=>seeks.length===1,HAND?200000:SLOW));
 check('with the time chosen',calls.find(x=>x.includes('/seek')).includes('time=15&increment=10'));
 begin('white',true);seeks.pop().end();             // the line that tells of new games says nothing: the page asks
 check('the game begins',await until(()=>js("!!net&&net.me==='white'&&net.live")));
 check('names on the board',await until(async()=>{const g=await board('/game');return g.online&&g.white==='Anna (1500)'&&g.black==='Ben (752)';}));
 check('the page has the board',await until(async()=>((await board('/game')).lease||{}).holder==='Web page'));
 await mine('e2e4');check('no hint',await js("$('hint').hidden&&$('lichess').hidden"));
 check('Simon keeps out',(await board('/game')).ply,1);
 reply('e7e5');await same('1... e5');
 check('the clock of Lichess',await js("$('cw').textContent.startsWith('1')&&!$('clocks').hidden"));
 await mine('g1f3');reply('b8c6');await same('2... Nc6');
 await mine('f1c4');await post('/stop');reply('g8f6');
 check('after Stop the motors wait',await until(()=>note('The motors wait')));await sleep(3500);check('nothing has moved',(await board('/game')).ply,5);
 await press('#notes','Go on');await same('3... Nf6');
 await mine('e1g1');reply('f6e4');await same('4... Nxe4, a piece taken');
 // One's own last move, taken back before the answer
 await mine('d2d3');agree=true;await js("$('undo').click()");
 check('taken back there',await until(()=>game.moves.length===8));await same('and on the board, not sent again');await sleep(3500);await same('it stays so');
 // The other player asks for things
 await mine('f1e1');game.extra={bdraw:true};tell();check('a draw is offered',await until(()=>note('Ben offers a draw')));
 await press('#notes','Decline');check('declined',await until(()=>calls.includes('POST /api/board/game/'+game.id+'/draw/no')));
 reply('e4d6');await same('5... Nd6');
 game.extra={btakeback:true};tell();check('asks to take back',await until(()=>note('take the last move back')));
 await press('#notes','Allow it');check('taken back there',await until(()=>game.moves.length===9));await same('taken back on the board');
 reply('e4d6');await same('5... Nd6 again');
 // The line breaks, and the other one moves meanwhile
 await mine('f3e5');for(const r of game.lines)r.destroy();game.moves.push('f8e7');await same('6... Be7 while the line was gone');
 // Lichess takes the move, but the answer is lost
 lose=1;await mine('c4f1');await sleep(2500);check('it is there once',game.moves.filter(x=>x==='c4f1').length,1);
 check('it stays on the board',(await board('/game')).ply,13);
 reply('c6e5');await same('7... Nxe5');
 // The page is loaded again
 await load();check('the game goes on after loading the page',await until(()=>js("!!net&&net.live")));
 await mine('e1e5');reply('e8h8');await same('8... O-O, written as king takes rook');
 // The board is switched off and on, and the other one waits
 await calm();await until(async()=>!(await board('/status')).busy);await sleep(1500);await post('/restart',{lease:await js('hold')});await sleep(3000);
 check('the board is back in the game',await until(async()=>{const g=await board('/game').catch(()=>({}));return g.online&&g.ply===game.moves.length;},HAND?150000:30000));
 if(HAND)await until(async()=>{const s=await board('/status');return s.homed&&!s.busy;});
 check('and the page too',await until(()=>js("!!ws&&ws.readyState===1&&!misses&&!!net"),40000));
 // Lichess says no
 await calm();refuse=2;const k=game.moves.length;await move('a2a3');check('refused',await until(()=>js("$('toast').textContent.includes('refuses this move')")));
 check('and taken back',await until(async()=>(await board('/game')).ply===k));await calm();
 await until(async()=>!(await board('/status')).busy);
 // Out of turn on the page
 await mine('d2d4');await js("click('e7');click('f6')");await sleep(800);check('not the other one\'s pieces',(await board('/game')).ply,game.moves.length);
 reply('e7f6');await same('9... Bf6');
 await js('void resign()');await sleep(300);await press('dialog','Resign');
 check('resigned there',await until(()=>game.status==='resign'));
 check('and on the board',await until(async()=>{const g=await board('/game');return g.result==='resigned'&&g.winner==='black'&&!g.lease;}));
 check('said so',await until(()=>js("$('toast').textContent.includes('Ben wins by resignation')&&$('toast').textContent.includes('+7')&&!net")));
 check('Simon may review it now',await until(()=>js("!$('reviewbtn').hidden")));

 // A rematch begun elsewhere, while the finished game is still on the board
 if(!HAND){
  begin('white');check('a game that runs already is offered',await until(()=>note('Your game with Ben goes on at Lichess')));
  await press('#notes','Play it here');check('taken over from the finished one',await until(async()=>{const g=await board('/game');return g.online&&g.ply===0&&g.result==='ongoing'&&(await js('!!net&&net.live'));}));
  await mine('e2e4');reply('c7c5');await same('1... c5');
  // The page is closed, somebody plays at the board, and the page is opened again: it asks
  await cdp('Page.navigate',{url:'about:blank'});await sleep(1000);await post('/game/new',{});await post('/game/move',{move:'d2d4'});await post('/game/move',{move:'d7d5'});await load();
  check('it does not end the game of others',await until(()=>note('The board plays another game now')));
  let g=await board('/game');check('that one goes on',[g.ply,!!g.online,g.lease],[2,false,null]);
  await press('#notes','Back to that game');await same('back to it');
  await cdp('Page.navigate',{url:'about:blank'});await sleep(1000);game.status='resign';game.winner='white';await post('/game/new',{});await post('/game/move',{move:'d2d4'});await load();
  check('over meanwhile: left alone',await until(()=>js("!net&&!localStorage.liGame")));g=await board('/game');check('the board too',[g.ply>0,!!g.online,g.result],[true,false,'ongoing']);
  await js('openOnline()');await until(()=>js("li.on&&!!li.user"));await until(()=>events.size===1);
 }

 // Invited, with Black, and won on time
 for(const r of events)line(r,{type:'challenge',challenge:{id:'chal0001',challenger:you,destUser:me,rated:false,timeControl:{type:'clock',limit:900,increment:10,show:'15+10'}},compat:{bot:false,board:true}});
 check('an invitation',await until(()=>note('Ben (752) invites you: 15+10.')));
 game=null;await press('#notes','Accept');
 if(HAND){                                              // what the hand has taken away, it has to bring back
  check('the page says that pieces are missing',await until(()=>note('Not all pieces stand right yet'),300000));
  const at=await js('squares()');for(const s of (await board('/game')).differs.missing)appendFileSync(HAND,s+'='+at[s]+'\n');
 }
 check('accepted',await until(()=>game&&game.me==='black',HAND?300000:SLOW));
 check('the board is turned',await until(()=>js("!!net&&net.me==='black'&&flip()")));
 reply('d2d4');await same('1. d4');await mine('d7d5');reply('c2c4');await same('2. c4');await mine('d5c4');
 game.status='outoftime';game.winner='black';tell();
 check('won on time',await until(async()=>{const g=await board('/game');return g.result==='time'&&g.winner==='black';}));
 check('said so',await until(()=>js("$('toast').textContent.includes('You win on time')")));
 check('Lichess is told nothing false',!calls.some(x=>/resign|abort/.test(x)&&x.includes(game.id)));

 // Against a bot, found by what it says about itself
 await js("openOnline(true);$('online').elements.whom.value='bot';liDraw()");
 check('the bots are listed',await until(()=>js("$('botinfo').textContent.startsWith('23 bots are online')&&$('bots').children.length===8")));
 const find=t=>js(`(()=>{const e=$('online').elements.bot;e.value=${JSON.stringify(t)};e.dispatchEvent(new Event('input'));return [...$('bots').children].map(b=>b.textContent);})()`);
 check('found by its description',(await find('calcsim c64')).length,1);check('it is in a game',await until(()=>js("$('bots').textContent==='OldBox 1759, playing nowCalcSim C64 1 MHZ Chessprogram'")));
 check('without a game: no rating',await find('fresh_1'),['Fresh_1 no rating yet']);
 await find('evil');check('a description is text only',await js("!window.hurt&&!$('bots').querySelector('img')&&$('bots').textContent.includes('<img')"));
 check('one that is not listed',await find('Nobody-7'),['Ask "Nobody-7" all the same']);
 await js("$('lifind').click()");check('nobody chosen',await until(()=>js("$('toast').textContent.includes('Choose a bot')&&!li.wait")));
 await find('calcsim');await js("$('bots').children[0].click();$('lifind').click()");no=true;
 check('it says no, and why',await until(()=>js("$('toast').textContent.includes('OldBox declines. I only accept casual games.')&&!li.wait"),HAND?300000:SLOW));no=false;
 check('it stays chosen and is remembered',await js("botSel==='OldBox'&&localStorage.bots==='OldBox'"));
 game=null;await js("$('lifind').click()");check('asked by its name',await until(()=>game&&game.me==='black',HAND?300000:SLOW));check('twice in all',asked,['OldBox','OldBox']);
 reply('e2e4');await same('the bot has begun: 1. e4');
 game.status='aborted';tell();check('broken off',await until(()=>js('!net')));if(HAND)await until(async()=>{const s=await board('/status'),g=await board('/game');return !s.busy&&!g.sorting&&g.board_matches;},300000);

 // Broken off before the first move
 if(!HAND){
  begin('white');await until(()=>note('Your game with Ben goes on at Lichess'));
  await press('#notes','Play it here');check('taken over',await until(async()=>{const g=await board('/game');return g.online&&g.ply===0&&(await js('!!net&&net.live'));}));await js('void resign()');await sleep(300);await press('dialog','Break it off');
  check('broken off',await until(()=>game.status==='aborted'));check('a new game on the board',await until(async()=>{const g=await board('/game');return !g.online&&g.ply===0&&!(await js('!!net'));}));
 }
 // The key is forgotten
 await js('void liForget()');await sleep(300);await press('dialog','Forget it');
 check('the key is gone',await until(()=>js("!li.key&&!localStorage.lichess&&!$('likey').hidden")));check('and useless',await until(()=>calls.includes('DELETE /api/token')));
 check('the board never saw it',!JSON.stringify([await board('/status'),await board('/game')]).includes(KEY));
 check('no errors on the page',errors,[]);
}catch(e){fails++;console.log('FAIL  '+e.stack);}
await post('/engine',{enabled:false});await post('/game/new',{white:'',black:'',tidy:false});
line2.close();chrome.kill();server.closeAllConnections();server.close();await sleep(500);try{rmSync(dir,{recursive:true,force:true});}catch(e){}
console.log(checks+' checks, '+fails+' failed');process.exit(fails?1:0);
