const liveStates = new Set(["active", "review"]);
const validStates = new Set(["queued", "active", "review", "blocked", "verified"]);

export function cardById(board, id) {
  const card = board.cards.find(item => item.id === id);
  if (!card) throw new Error("Unknown card " + id);
  return card;
}

function isReserved(card) {
  return liveStates.has(card.state) || (card.state === "blocked" && card.holdWrites);
}

export function overlaps(a, b) {
  return a.writes.filter(path => b.writes.includes(path));
}

export function waitingFor(board, card) {
  return card.depends.filter(id => cardById(board, id).state !== "verified");
}

export function conflicts(board, card) {
  return board.cards.filter(other => other.id !== card.id && isReserved(other) && overlaps(card, other).length);
}

export function readyCards(board) {
  return board.cards.filter(card => card.state === "queued" && !waitingFor(board, card).length && !conflicts(board, card).length);
}

export function parallelBatch(board) {
  const selected = [];
  for (const card of readyCards(board)) {
    if (selected.every(other => !overlaps(card, other).length)) selected.push(card);
  }
  return selected;
}

export function counts(cards) {
  const verified = cards.filter(card => card.state === "verified");
  return {
    total: cards.length, verified: verified.length, left: cards.length - verified.length,
    checks: cards.reduce((sum, card) => sum + card.checks.length, 0),
    proven: cards.reduce((sum, card) => sum + card.evidence.length, 0)
  };
}

function requireProof(card, rows, complete = true) {
  if (!Array.isArray(rows) || !rows.length || (complete && rows.length !== card.checks.length)) throw new Error("Supply one passing proof per check.");
  const seen = new Set();
  for (const row of rows) {
    if (!Number.isInteger(row.check) || row.check < 1 || row.check > card.checks.length || seen.has(row.check)) {
      throw new Error("Invalid or duplicate check number.");
    }
    if (typeof row.observed !== "string" || !row.observed.trim() || typeof row.source !== "string" || !row.source.trim()) {
      throw new Error("Every proof needs the observed result and a retrievable source.");
    }
    seen.add(row.check);
  }
}

export function validate(board) {
  if (board.version !== 1 || !Array.isArray(board.cards) || !board.cards.length) throw new Error("Unknown or empty board.");
  const ids = new Set();
  for (const c of board.cards) {
    if (ids.has(c.id) || !/^[A-Z]\d\d$/.test(c.id) || !board.stages[c.id[0]]) throw new Error("Invalid card " + c.id);
    ids.add(c.id);
    if (![c.title, c.prompt, c.owner, c.kind].every(x => typeof x === "string" && x.trim())) throw new Error("Incomplete prompt " + c.id);
    if (!validStates.has(c.state) || !Array.isArray(c.depends) || !Array.isArray(c.writes) || !c.checks?.length || !c.checks.every(x => typeof x === "string" && x.trim())) throw new Error("Incomplete card " + c.id);
    if (new Set(c.writes).size !== c.writes.length || new Set(c.depends).size !== c.depends.length) throw new Error("Duplicate path or prerequisite " + c.id);
    if (!Array.isArray(c.evidence)) throw new Error("Missing evidence list " + c.id);
    if (c.evidence.length || c.state === "verified") requireProof(c, c.evidence, c.state === "verified");
  }
  const visiting = new Set(), visited = new Set();
  function visit(id) {
    if (visiting.has(id)) throw new Error("Dependency cycle involving " + id);
    if (visited.has(id)) return;
    visiting.add(id);
    for (const dep of cardById(board, id).depends) visit(dep);
    visiting.delete(id);
    visited.add(id);
  }
  for (const c of board.cards) {
    visit(c.id);
    if ((c.state === "verified" || liveStates.has(c.state)) && waitingFor(board, c).length) throw new Error("Unverified prerequisite for " + c.id);
    if (isReserved(c) && conflicts(board, c).length) throw new Error("Conflicting writers for " + c.id);
  }
}

export function transition(board, command, id, argument, proofs) {
  const c = cardById(board, id);
  const original = c.state;
  if (command === "start") {
    if (c.state !== "queued" || waitingFor(board, c).length || conflicts(board, c).length) throw new Error("Card is not ready to start.");
    c.state = "active";
  } else if (command === "review") {
    if (c.state !== "active") throw new Error("Only an active card may enter review.");
    c.state = "review";
  } else if (command === "record") {
    if (!liveStates.has(c.state)) throw new Error("Record check evidence on an active card or during review.");
    requireProof(c, proofs, false);
    const indexed = new Map(c.evidence.map(row => [row.check, row]));
    for (const row of proofs) indexed.set(row.check, row);
    c.evidence = [...indexed.values()].sort((a, b) => a.check - b.check);
  } else if (command === "rework") {
    if (c.state !== "review" || !argument.trim()) throw new Error("Rework needs a review finding.");
    (c.history ??= []).push({at: new Date().toISOString(), invalidated: c.evidence, reason: argument});
    c.evidence = [];
    c.state = "active";
  } else if (command === "verify") {
    if (c.state !== "review") throw new Error("Review the card before verifying.");
    requireProof(c, proofs ?? c.evidence);
    c.evidence = proofs ?? c.evidence;
    c.state = "verified";
  } else if (command === "park") {
    if (!isReserved(c) || !argument.trim()) throw new Error("Park requires a stopped worker and a handoff note.");
    (c.history ??= []).push({at: new Date().toISOString(), invalidated: c.evidence, reason: argument});
    c.evidence = [];
    c.state = "queued";
    c.note = argument;
    delete c.holdWrites;
  } else if (command === "block") {
    if (!["active", "queued", "review"].includes(c.state) || !argument.trim()) throw new Error("Specify a blocker on an open card.");
    c.holdWrites = liveStates.has(c.state);
    c.note = argument;
    c.state = "blocked";
  } else if (command === "unblock") {
    if (c.state !== "blocked" || !argument.trim()) throw new Error("Record how the blocker was cleared.");
    c.state = "queued";
    delete c.holdWrites;
    delete c.note;
  } else if (command === "reopen") {
    if (c.state !== "verified" || !argument.trim()) throw new Error("Reopening a verified card requires a reason.");
    const affected = new Set([id]);
    for (let size = 0; size < affected.size;) {
      size = affected.size;
      for (const item of board.cards) if (item.depends.some(dep => affected.has(dep))) affected.add(item.id);
    }
    if (board.cards.some(item => affected.has(item.id) && isReserved(item))) throw new Error("Park dependent workers and preserve their work before reopening. Use park with a handoff note.");
    for (const item of board.cards.filter(item => affected.has(item.id))) {
      if (item.state === "queued" && !item.evidence.length) continue;
      const nextState = item.state === "blocked" ? "blocked" : "queued";
      (item.history ??= []).push({at: new Date().toISOString(), from: item.state, to: nextState, reason: argument, evidence: item.evidence, previousNote: item.note});
      item.state = nextState;
      item.note = (nextState === "blocked" ? item.note + " " : "") + "Recheck after " + id + ". " + argument;
      item.evidence = [];
      delete item.holdWrites;
    }
    return;
  } else {
    throw new Error("Unknown transition " + command);
  }
  (c.history ??= []).push({at: new Date().toISOString(), from: original, to: c.state, reason: argument || command});
  if (command === "start" || command === "verify") delete c.note;
}
