import fs from "node:fs";
import path from "node:path";
import {fileURLToPath} from "node:url";
import {randomUUID} from "node:crypto";
import {cardById, parallelBatch, readyCards, transition, validate} from "./board_state.mjs";
import {markdown, promptFor, summary} from "./board_view.mjs";

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "..");
const dataPath = path.join(root, "planning", "board.json");
const viewPath = path.join(root, "docs", "development_board.md");
const [command = "status", id, ...rest] = process.argv.slice(2);
const arg = rest.join(" ");
const read = () => JSON.parse(fs.readFileSync(dataPath, "utf8"));

function atomicWrite(file, body) {
  const temp = file + "." + randomUUID() + ".tmp";
  try {
    fs.writeFileSync(temp, body, {encoding: "utf8", flag: "wx", flush: true});
    fs.renameSync(temp, file);
  } finally {
    fs.rmSync(temp, {force: true});
  }
}

function confirmSource(value) {
  if (/^https:\/\//.test(value)) {
    new URL(value);
    return; // The reviewer checks external contents and access before acceptance.
  }
  if (path.isAbsolute(value)) throw new Error("Use a repository-relative evidence path.");
  const filename = path.resolve(root, value);
  const local = path.relative(root, filename);
  if (!local || local.startsWith(".." + path.sep) || path.isAbsolute(local) || !fs.statSync(filename).isFile()) {
    throw new Error("Evidence file must exist in the repository: " + value);
  }
}

function checkProductCoverage(board) {
  const architecture = fs.readFileSync(path.join(root, "docs", "architecture.md"), "utf8");
  const match = architecture.match(/\x60\x60\x60text\r?\nworkbench\/\r?\n([\s\S]*?)\r?\n\x60\x60\x60/);
  if (!match) throw new Error("Cannot find the planned product tree.");
  const stack = [], leaves = [];
  for (const line of match[1].split(/\r?\n/)) {
    const branch = line.match(/^((?:│   |    )*)(?:├── |└── )(.+)$/);
    if (!branch) throw new Error("Unexpected file-tree line: " + line);
    stack.length = branch[1].length / 4;
    stack.push(branch[2].replace(/\/$/, ""));
    if (!branch[2].endsWith("/")) leaves.push(stack.join("/"));
  }
  const assigned = new Set(board.cards.flatMap(c => c.writes));
  const missing = leaves.filter(f => !assigned.has(f));
  if (missing.length) throw new Error("Product files without cards: " + missing.join(", "));
  return leaves.length;
}

function writeLocked(callback) {
  const file = dataPath + ".lock";
  let fd;
  try {
    fd = fs.openSync(file, "wx");
  } catch (err) {
    if (err.code === "EEXIST") throw new Error("Another board write holds " + file + ". If interrupted, verify its process has exited before removing this lock.");
    throw err;
  }
  try {
    fs.writeFileSync(fd, String(process.pid));
    return callback();
  } finally {
    fs.closeSync(fd);
    fs.unlinkSync(file);
  }
}

function run() {
  const actions = ["start", "record", "review", "rework", "verify", "block", "unblock", "park", "reopen"];
  if (command === "render" || actions.includes(command)) {
    writeLocked(() => {
      const b = read();
      validate(b);
      if (command !== "render") {
        let proofs;
        if (command === "record" || (command === "verify" && arg)) {
          if (!arg) throw new Error("Supply the JSON proof file.");
          proofs = JSON.parse(fs.readFileSync(path.resolve(arg), "utf8"));
          if (!Array.isArray(proofs)) throw new Error("Expected a proof array.");
          for (const row of proofs) confirmSource(row.source);
        }
        if (command === "verify" && !proofs) for (const row of cardById(b, id).evidence) confirmSource(row.source);
        transition(b, command, id, arg, proofs);
        validate(b);
        atomicWrite(dataPath, JSON.stringify(b, null, 2) + "\n");
      }
      atomicWrite(viewPath, markdown(b, root));
      console.log(summary(b));
    });
    return;
  }
  const b = read();
  validate(b);
  switch (command) {
    case "status": console.log(summary(b)); break;
    case "ready":
      console.log("Eligible: " + readyCards(b).map(c => c.id + " · " + c.title).join("\n          "));
      console.log("File-disjoint group: " + parallelBatch(b).map(c => c.id).join(", "));
      break;
    case "prompt": console.log(promptFor(b, cardById(b, id), root)); break;
    case "check": {
      for (const c of b.cards) for (const e of c.evidence) confirmSource(e.source);
      const files = checkProductCoverage(b);
      if (fs.readFileSync(viewPath, "utf8").replace(/\r\n/g, "\n") !== markdown(b, root)) throw new Error("Generated view is stale. Run render.");
      console.log(summary(b) + " Product file coverage: " + files + "/" + files + ". Generated board is current.");
      break;
    }
    default: throw new Error("Commands: status, ready, prompt, check, render, start, record, review, rework, verify, block, unblock, park, reopen.");
  }
}
try { run(); } catch (err) { console.error(err.message); process.exitCode = 1; }
