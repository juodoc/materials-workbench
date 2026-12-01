import test from "node:test";
import assert from "node:assert/strict";
import fs from "node:fs";
import os from "node:os";
import path from "node:path";
import {spawnSync} from "node:child_process";
import {fileURLToPath} from "node:url";
import {counts, readyCards, parallelBatch, transition, validate} from "./board_state.mjs";
import {promptFor} from "./board_view.mjs";

const dir = path.dirname(fileURLToPath(import.meta.url));
const root = path.resolve(dir, "..");
const original = JSON.parse(fs.readFileSync(path.join(dir, "board.json"), "utf8"));
const make = (id, deps, writes) => ({id, title:id, owner:"Core", kind:"test", prompt:"Exercise behavior", depends:deps, writes, checks:["One", "Two"], state:"queued", evidence:[]});
const fixture = () => ({version:1, stages:{T:["Temporary","Test only"]}, cards:[make("T01",[],["one.cpp"]),make("T02",[],["one.cpp"]),make("T03",["T01"],["three.cpp"]),make("T04",[],["four.cpp"])]});
const proof = i => ({check:i, observed:"Inspected the reference output and confirmed the expected value.", source:"evidence.md"});
const done = (b, id) => {
  transition(b,"start",id,"");
  transition(b,"review",id,"");
  transition(b,"verify",id,"",[proof(1),proof(2)]);
};

test("readiness respects prerequisites and exclusive file reservations", () => {
  const b = fixture(); validate(b);
  assert.deepEqual(readyCards(b).map(c=>c.id), ["T01","T02","T04"]);
  assert.deepEqual(parallelBatch(b).map(c=>c.id), ["T01","T04"]);
  transition(b,"start","T01","");
  assert.throws(()=>transition(b,"start","T02",""));
  assert.throws(()=>transition(b,"start","T03",""));
  transition(b,"block","T01","physical input missing");
  assert(!readyCards(b).some(c=>c.id==="T02"));
  transition(b,"unblock","T01","input received");
  done(b,"T01");
  assert(readyCards(b).some(c=>c.id==="T03"));
});
test("proof belongs to individual checks and completion is gated", () => {
  const b=fixture(); transition(b,"start","T01","");
  transition(b,"record","T01","",[proof(2)]);
  assert.equal(counts(b.cards).proven,1); assert.equal(counts(b.cards).verified,0);
  transition(b,"review","T01","");
  assert.throws(()=>transition(b,"verify","T01",""));
  assert.throws(()=>transition(b,"verify","T01","",[proof(2),proof(2)]));
  assert.throws(()=>transition(b,"record","T01","",[{...proof(1),observed:""}]));
  transition(b,"record","T01","",[proof(1)]);
  transition(b,"verify","T01","");
  assert.equal(counts(b.cards).left,3); validate(b);
});
test("rework and reopening preserve evidence history and invalidate descendants", () => {
  const b=fixture(); done(b,"T01"); transition(b,"start","T03","");
  assert.throws(()=>transition(b,"reopen","T01","oracle changed"),/Park/);
  transition(b,"park","T03","saved work on a branch"); done(b,"T03");
  transition(b,"reopen","T01","oracle changed"); validate(b);
  assert.equal(counts(b.cards).verified,0); assert.equal(counts(b.cards).proven,0);
  assert.equal(b.cards[2].history.at(-1).evidence.length,2);
  transition(b,"start","T01",""); transition(b,"record","T01","",[proof(1)]); transition(b,"review","T01","");
  transition(b,"rework","T01","calibration differed"); assert.equal(counts(b.cards).proven,0);
});
test("invalid dependencies, duplicate IDs and lost prerequisites fail validation", () => {
  const b=fixture(); b.cards[0].depends=["T03"]; assert.throws(()=>validate(b),/cycle/);
  b.cards[0].depends=["T99"]; assert.throws(()=>validate(b),/Unknown/);
  b.cards[0].depends=[]; b.cards[2].state="active"; assert.throws(()=>validate(b),/prerequisite/);
  b.cards[2].state="queued"; b.cards.push(b.cards[0]); assert.throws(()=>validate(b),/Invalid card/);
});
test("real graph can reach release in waves without a double writer", () => {
  const b=structuredClone(original);
  for(const c of b.cards){c.state="queued";c.evidence=[];delete c.holdWrites;}
  for(let wave=0;counts(b.cards).left;wave++){
    assert(wave<b.cards.length); const batch=parallelBatch(b); assert(batch.length);
    for(const c of batch)transition(b,"start",c.id,""); validate(b);
    for(const c of batch){
      transition(b,"review",c.id,"");
      transition(b,"verify",c.id,"",c.checks.map((_,i)=>proof(i+1)));
    }
  }
  assert.equal(counts(b.cards).left,0); validate(b);
});
test("copyable prompts carry scope, role, prerequisites, checks and handoff", () => {
  for(const c of original.cards){
    const prompt=promptFor(original,c,root);
    for(const fragment of [root,c.id,c.owner,c.prompt,...c.depends,...c.writes,...c.checks,"Handoff:"])assert(prompt.includes(fragment));
  }
});
test("CLI updates a disposable board and refuses missing proof files", () => {
  const temp=fs.mkdtempSync(path.join(os.tmpdir(),"workbench-board-test-"));
  try {
    for(const folder of ["docs","planning"])fs.mkdirSync(path.join(temp,folder));
    for(const n of ["board.mjs","board_view.mjs","board_state.mjs"])fs.copyFileSync(path.join(dir,n),path.join(temp,"planning",n));
    fs.writeFileSync(path.join(temp,"planning","board.json"),JSON.stringify(fixture()));
    fs.writeFileSync(path.join(temp,"docs","architecture.md"),["\x60\x60\x60text","workbench/","└── one.cpp","\x60\x60\x60"].join("\n"));
    const run=(...args)=>spawnSync(process.execPath,[path.join(temp,"planning","board.mjs"),...args],{cwd:temp,encoding:"utf8"});
    assert.equal(run("render").status,0); assert.equal(run("start","T01").status,0);
    fs.writeFileSync(path.join(temp,"proofs.json"),JSON.stringify([proof(1),proof(2)]));
    assert.equal(run("review","T01").status,0);
    assert.notEqual(run("verify","T01","proofs.json").status,0);
    fs.writeFileSync(path.join(temp,"evidence.md"),"Independent fixture observations.");
    assert.equal(run("verify","T01","proofs.json").status,0);
    assert.equal(run("check").status,0);
    assert.match(fs.readFileSync(path.join(temp,"docs","development_board.md"),"utf8"),/1\/4 cards verified/);
  } finally {
    const resolved = fs.realpathSync(temp);
    assert.equal(path.dirname(resolved), fs.realpathSync(os.tmpdir()));
    assert(path.basename(resolved).startsWith("workbench-board-test-"));
    fs.rmSync(resolved, {recursive:true, force:true});
  }
});
