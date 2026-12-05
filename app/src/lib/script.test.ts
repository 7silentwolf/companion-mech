import { test } from 'node:test';
import assert from 'node:assert/strict';
import { DEFAULT_MODES, DEFAULT_PROFILE, DEFAULT_SKILLS } from './defaults.ts';
import { timeline, validateSkill } from './engine.ts';
import { buildScriptSkill, parseScript, SCRIPT_EXAMPLES } from './script.ts';
import type { MechProfile } from './types';

const ctx = { profile: DEFAULT_PROFILE, mode: DEFAULT_MODES[0], skills: DEFAULT_SKILLS };
/** Steps after the 3 "get ready" steps (head, right shoulder, right elbow). */
const body = (text: string, c = ctx) => parseScript(text, c).skill!.steps.slice(3);

test('sentences run in order, "and" runs together', () => {
  const st = body('Raise right arm. Then bend right elbow halfway and turn head left at the same time.');
  assert.deepEqual(
    st.map((s) => [s.joint, s.target_angle, !!s.with_previous]),
    [
      ['right_shoulder', 143, false], // 90 + 0.75 * 70
      ['right_elbow', 125, false], // 90 + 0.5 * 70
      ['head', 132, true], // 90 + 0.7 * 60
    ],
  );
});

test('amounts: degrees, percent, fully, a little', () => {
  assert.equal(body('raise right arm to 120 degrees')[0].target_angle, 120);
  assert.equal(body('raise right arm 50%')[0].target_angle, 125);
  assert.equal(body('raise right arm fully')[0].target_angle, 160);
  const st = body('raise right arm fully, then lower it a little right arm');
  assert.equal(st[1].target_angle, 145);
  const rel = body('look left. then turn head left by 10 degrees');
  assert.equal(rel[1].target_angle, rel[0].target_angle + 10);
});

test('never past the limits, and says so', () => {
  const r = parseScript('raise right arm to 200 degrees', ctx);
  assert.equal(r.skill!.steps[3].target_angle, 160);
  assert.match(r.items[0].notes[0], /safe limit/);
});

test('waits, speed words and explicit time', () => {
  const r = parseScript('look left slowly. wait 2 seconds. look right in 1.5 seconds', ctx);
  const st = r.skill!.steps.slice(3);
  assert.equal(st[1].duration_ms, 2000); // the wait holds the head where it is
  assert.equal(st[1].target_angle, st[0].target_angle);
  assert.equal(st[2].duration_ms, 1500);
  assert.ok(st[0].duration_ms > 300);
  assert.deepEqual(r.items.map((i) => i.kind), ['move', 'wait', 'move']);
});

test('repeat, home and saved moves', () => {
  const r = parseScript('do wave twice, then go home. repeat 3 times', ctx);
  assert.equal(r.repeat, 3);
  assert.equal(r.skill!.repeat, 3);
  const wave = DEFAULT_SKILLS.find((s) => s.skill_id === 'wave')!;
  assert.equal(r.skill!.steps.length, 3 + wave.steps.length * 2);
  assert.deepEqual(r.items.map((i) => i.kind), ['skill', 'home', 'repeat']); // wave ends at home: no extra steps
});

test('unknown words, wheels and unwired parts are reported, not guessed', () => {
  const r = parseScript('fly to the moon. drive forward 2 seconds. raise left arm. look left', ctx);
  const notes = r.items.flatMap((i) => i.notes).join(' | ');
  assert.match(notes, /Didn.t understand "fly to the moon"/);
  assert.match(notes, /Wheels aren.t fitted yet/);
  assert.match(notes, /left shoulder isn.t wired yet/);
  assert.ok(r.skill, 'the parts it understood still play');
});

test('both arms when the left arm is wired; reversed servo', () => {
  const p: MechProfile = {
    ...DEFAULT_PROFILE,
    joints: DEFAULT_PROFILE.joints.map((j) => (j.name.startsWith('left') ? { ...j, enabled: true } : j.name === 'right_shoulder' ? { ...j, reverse: true } : j)),
  };
  const r = parseScript('raise both arms', { ...ctx, profile: p });
  const st = r.skill!.steps.slice(5);
  assert.deepEqual(st.map((s) => [s.joint, s.target_angle]), [
    ['right_shoulder', 38], // reversed: up = smaller angle
    ['left_shoulder', 143],
  ]);
  assert.equal(st[1].with_previous, true);
});

test('every example plays within the limits', () => {
  for (const ex of SCRIPT_EXAMPLES) {
    const r = parseScript(ex, ctx);
    assert.ok(r.skill, `${ex}: ${r.errors.join(', ')}`);
    assert.deepEqual(validateSkill(r.skill!, DEFAULT_PROFILE, DEFAULT_MODES[0]).errors, []);
    assert.ok(timeline(r.skill!.steps).passMs > 0);
  }
});

test('saving keeps the text and needs a new name', () => {
  const s = buildScriptSkill('Hello move', 'raise right arm then go home', ctx);
  assert.equal(s.skill!.skill_id, 'hello_move');
  assert.equal(s.skill!.script, 'raise right arm then go home');
  assert.match(buildScriptSkill('Wave', 'raise right arm', ctx).error!, /already exists/);
  assert.match(buildScriptSkill('x', 'hello there', ctx).error!, /Nothing|Write/);
});
