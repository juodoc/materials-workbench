import assert from 'node:assert/strict';
import { execFileSync } from 'node:child_process';
import { mkdtempSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';

const [runner, desktop, fixturePath] = process.argv.slice(2);
const temp = mkdtempSync(join(tmpdir(), 'wb-repeatability-'));
const read = path => JSON.parse(readFileSync(path, 'utf8'));
const canon = value => JSON.parse(JSON.stringify(value));
const run = (exe, args) => execFileSync(exe, args, {encoding: 'utf8', timeout: 90000, windowsHide: true, maxBuffer: 8 * 1024 * 1024});
let numericChecks = 0;
function agree(a, b, where) {
  if (typeof a === 'number') {
    assert.equal(typeof b, 'number', where);
    const tolerance = 1e-11 * Math.max(1, Math.abs(a));
    assert.ok(Math.abs(a - b) <= tolerance, `${where}: ${a} vs ${b}`);
    numericChecks++;
  } else if (a && typeof a === 'object') {
    assert.ok(b && typeof b === 'object', where);
    assert.deepEqual(Object.keys(a).sort(), Object.keys(b).sort(), where);
    for (const k of Object.keys(a)) agree(a[k], b[k], `${where}.${k}`);
  } else assert.deepEqual(a, b, where);
}
function experiment(name, fixture) {
  const def=join(temp,name+'.json'), study=join(temp,name+'.wbstudy'), exported=join(temp,name+'-view.json');
  writeFileSync(def,JSON.stringify(fixture));
  const summary=JSON.parse(run(runner,['run',study,def]));
  const args=['replay',study,fixture.study_id,fixture.replay.sample_id];
  const cli=JSON.parse(run(runner,args)).observation;
  run(desktop,['--study',study,'--report',fixture.study_id,'--observation',fixture.replay.sample_id,'--export-observation',exported]);
  const gui=read(exported);
  for (const k of ['left','right','sample','plot']) agree(gui[k],cli[k],name+'.'+k);
  assert.deepEqual(JSON.parse(run(runner,args)).observation,cli,'Fresh GUI replay changed saved source');
  return {cli,summary};
}
try {
  const fixture=read(fixturePath);
  const a=experiment('baseline-one',fixture),b=experiment('baseline-two',fixture);
  assert.deepEqual(a.cli,b.cli,'Same pinned inputs changed output');
  const camera=canon(fixture);
  camera.replay.camera_position_m=[.42,-.15,.33];
  const cameraOnly=experiment('camera-only',camera);
  assert.notDeepEqual(a.cli.left.camera.position,cameraOnly.cli.left.camera.position);
  assert.deepEqual(a.cli.plot,cameraOnly.cli.plot);
  assert.deepEqual(a.cli.sample,cameraOnly.cli.sample);
  const changed=canon(fixture);
  changed.initial.realized_tag_center_fraction=[.83,.8,.55];
  const shifted=experiment('shifted-one',changed),shiftRepeat=experiment('shifted-two',changed);
  assert.deepEqual(shifted.cli,shiftRepeat.cli,'Controlled placement must reproduce');
  assert.notDeepEqual(a.cli.sample.mean,shifted.cli.sample.mean,'Placement failed to change local sample');
  assert.equal(a.cli.plot.left.length,21);assert.equal(a.cli.plot.right.length,21);
  console.log(JSON.stringify({independent_studies:5,gui_cli_numeric_comparisons:numericChecks,reference_sample:a.cli.sample.mean,shifted_sample:shifted.cli.sample.mean,plot_steps_per_side:21,absolute_relative_tolerance:1e-11}));
} finally {rmSync(temp,{recursive:true,force:true});}
