// Written training: the user writes sentences, the app turns them into a step plan.
// No AI: fixed words, works offline. Rules (also shown in the app):
//   - Sentences, new lines and "then" / "after that" / "next" run one after another.
//   - Inside a sentence, "and", commas, "while", "at the same time" run together.
//   - Body parts: head; right/left arm (= shoulder), right/left elbow; "both arms".
//   - Amounts: "halfway", "a little", "fully", "70%", "to 45 degrees", "by 20 degrees".
//   - Speed: "slowly", "quickly", "in 2 seconds".
//   - Also: "wait 1 second", "go home", saved moves by name ("do wave twice"),
//     "repeat 3 times" (the whole routine). Wheels come later.
import { MAX_STEP_MS, MAX_STEPS, allowedSpeed, autoFix, jointMap, validateSkill } from './engine.ts';
import { findSkill, homePose, makeSkillId, readySteps, type Pose } from './teach.ts';
import type { Joint, MechProfile, Mode, Skill, SkillStep } from './types';

export interface PlanItem {
  /** What the user wrote for this part. */
  text: string;
  /** What the robot will do, in plain words. */
  say: string;
  kind: 'move' | 'wait' | 'skill' | 'home' | 'repeat' | 'skip';
  /** Problems with this part (skipped words, limits hit, unknown parts). */
  notes: string[];
  ms?: number;
}

export interface ScriptResult {
  items: PlanItem[];
  /** Playable, limit-checked skill (with a "get ready" step first), if anything can be played. */
  skill?: Skill;
  /** Things that stop the plan from being played or saved. */
  errors: string[];
  repeat: number;
}

type Part = 'head' | 'shoulder' | 'elbow';
type Side = 'right' | 'left';

const NUMBER_WORDS: Record<string, string> = {
  one: '1', two: '2', three: '3', four: '4', five: '5', six: '6', seven: '7', eight: '8', nine: '9', ten: '10',
  fifteen: '15', twenty: '20', thirty: '30', forty: '40', fortyfive: '45', fifty: '50', sixty: '60', ninety: '90',
};

export function normaliseScript(text: string): string {
  let t = text
    .toLowerCase()
    .replace(/['’]/g, '')
    .replace(/°/g, ' degrees ')
    .replace(/%/g, ' percent ')
    .replace(/forty[ -]five/g, '45')
    .replace(/half a second/g, '0.5 seconds')
    .replace(/\ba (second|sec)\b/g, '1 seconds')
    .replace(/\bonce\b/g, '1 times')
    .replace(/\btwice\b/g, '2 times')
    .replace(/\bthrice\b/g, '3 times')
    .replace(/\b(\d+)\.(?!\d)/g, '$1 .'); // "2." at sentence end is not a decimal
  t = t.replace(/\b([a-z]+)\b/g, (w) => NUMBER_WORDS[w] ?? w);
  return t
    .replace(/[^a-z0-9.,;:!?\n ]/g, ' ')
    .replace(/[ \t]+/g, ' ')
    .trim();
}

const has = (t: string, ...words: string[]) => words.some((w) => new RegExp(`(^| )${w}( |$)`).test(t));
const num = (s: string) => parseFloat(s);
const pretty = (name: string) => name.replace(/_/g, ' ');
const clamp = (v: number, lo: number, hi: number) => Math.min(hi, Math.max(lo, v));
const secs = (ms: number) => `${(ms / 1000).toFixed(ms % 1000 === 0 ? 0 : 1)} s`;

/** Split into sentences / "then" parts (run one after another). */
function beats(t: string): string[] {
  return t
    .split(/(?:[\n;!?]|\.(?!\d)|,? and then |,? then |,? after that |,? afterwards |,? next |,? after this )/)
    .map((b) => b.replace(/^(and |first |firstly |finally |lastly |now |also |next )+/, '').replace(/[ ,.]+$/, '').trim())
    .filter(Boolean);
}

/** Split one sentence into actions that run together. */
function actions(beat: string): string[] {
  return beat
    .replace(/\b(at the same time|simultaneously|together)\b/g, ',')
    .split(/,| and | while | as well as | plus /)
    .map((a) => a.replace(/^(and |also |both at once )+/, '').trim())
    .filter(Boolean);
}

interface Timing {
  ms?: number; // explicit duration
  slow: boolean;
  fast: boolean;
  rest: string; // text with the timing words removed
}

function timingOf(a: string): Timing {
  let ms: number | undefined;
  let rest = a.replace(/\b(in|over|for|taking|within|during)? ?(\d+(?:\.\d+)?) ?(milliseconds|millisecond|ms|seconds|second|secs|sec|s)\b/, (_m, _w, n, unit) => {
    ms = /^m/.test(unit) ? num(n) : num(n) * 1000;
    return ' ';
  });
  const slow = /\b(slowly|slow|gently|carefully|softly|smoothly)\b/.test(rest);
  const fast = /\b(quickly|quick|fast|rapidly|sharply|suddenly)\b/.test(rest);
  rest = rest.replace(/\b(slowly|slow|gently|carefully|softly|smoothly|quickly|quick|fast|rapidly|sharply|suddenly)\b/g, ' ');
  return { ms, slow, fast, rest: rest.replace(/\s+/g, ' ').trim() };
}

function partOf(a: string): Part | undefined {
  if (has(a, 'head', 'face', 'neck', 'look', 'looks', 'looking')) return 'head';
  if (has(a, 'elbow', 'elbows', 'forearm', 'forearms', 'bend', 'bends', 'straighten', 'straightens', 'fold', 'unbend', 'flex', 'curl')) return 'elbow';
  if (has(a, 'arm', 'arms', 'hand', 'hands', 'shoulder', 'shoulders', 'fist', 'raise', 'raises', 'lift', 'lifts', 'lower', 'lowers', 'drop'))
    return 'shoulder';
  return undefined;
}

function sidesOf(a: string, part: Part): Side[] {
  if (part === 'head') return ['right'];
  if (has(a, 'both', 'arms', 'hands', 'elbows', 'shoulders', 'forearms')) return ['right', 'left'];
  if (has(a, 'left')) return ['left'];
  return ['right'];
}

/** Fraction of the way from home toward the limit, from words. */
function amountOf(a: string): number | undefined {
  const pct = a.match(/(\d+(?:\.\d+)?) ?percent/);
  if (pct) return clamp(num(pct[1]) / 100, 0, 1);
  if (has(a, 'halfway', 'half way', 'half', 'middle', 'partly')) return 0.5;
  if (has(a, 'a little', 'a bit', 'slightly', 'little', 'bit', 'tiny', 'touch')) return 0.3;
  if (has(a, 'fully', 'all the way', 'completely', 'max', 'maximum', 'full', 'highest', 'as high as', 'as far as', 'straight up')) return 1;
  return undefined;
}

const upSign = (j: Joint) => (j.reverse ? -1 : 1);
const upLimit = (j: Joint) => (upSign(j) > 0 ? j.max_angle : j.min_angle);
const downLimit = (j: Joint) => (upSign(j) > 0 ? j.min_angle : j.max_angle);
function towards(j: Joint, frac: number): number {
  const limit = frac >= 0 ? upLimit(j) : downLimit(j);
  return Math.round(j.home_angle + Math.abs(frac) * (limit - j.home_angle));
}

/** +1 = up / bent / left, -1 = down / straight / right, 0 = home (center / rest). */
function directionOf(a: string, part: Part): { dir?: 1 | -1 | 0; word: string } {
  if (part === 'head') {
    if (has(a, 'center', 'centre', 'straight', 'forward', 'forwards', 'front', 'ahead', 'middle', 'back')) return { dir: 0, word: 'ahead' };
    if (has(a, 'left')) return { dir: 1, word: 'left' };
    if (has(a, 'right')) return { dir: -1, word: 'right' };
    return { word: '' };
  }
  if (part === 'elbow') {
    if (has(a, 'straighten', 'straightens', 'straight', 'extend', 'extends', 'open', 'unbend', 'stretch')) return { dir: -1, word: 'straight' };
    if (has(a, 'bend', 'bends', 'fold', 'flex', 'curl', 'close')) return { dir: 1, word: 'bent' };
    if (has(a, 'up', 'raise', 'lift')) return { dir: 1, word: 'bent' };
    if (has(a, 'down', 'lower', 'relax', 'rest')) return { dir: 0, word: 'relaxed' };
    return { word: '' };
  }
  if (has(a, 'raise', 'raises', 'lift', 'lifts', 'up', 'higher', 'high', 'forward', 'out')) return { dir: 1, word: 'up' };
  if (has(a, 'lower', 'lowers', 'down', 'drop', 'relax', 'rest')) return { dir: 0, word: 'down' };
  return { word: '' };
}

/** Default fraction when no amount is given. */
const DEFAULT_FRAC: Record<string, number> = { up: 0.75, bent: 0.75, left: 0.7, right: 0.7, straight: 0.9 };

const isWheels = (a: string, part?: Part) =>
  !part &&
  /\b(drive|roll|go|move|walk|run|spin|reverse|turn|rotate)\b/.test(a) &&
  /\b(forward|forwards|backward|backwards|back|ahead|left|right|around|reverse|spin)\b/.test(a);

const HOME_RE = /\b(home|rest position|start position|starting position|neutral|reset|default position|stand still|stand straight|relax everything|relax|at ease)\b/;
const WAIT_RE = /^(wait|pause|hold|stay|freeze|stop for|rest for|keep still|hold still|hold it|hold that)\b/;
const REPEAT_RE = /^(repeat|loop|do (it|this|that|everything|all of (it|this)|the whole thing) again)\b/;
const SKILL_VERB_RE = /^(do|play|perform|run|show|make|start)( (a|an|the|your|my))? /;

export interface ScriptContext {
  profile: MechProfile;
  mode?: Mode;
  skills: Skill[];
}

/**
 * Turn written instructions into a plan and a playable skill.
 * The plan starts from the home pose ("get ready" step) so it plays the same every time.
 */
export function parseScript(text: string, ctx: ScriptContext): ScriptResult {
  const { profile, mode, skills } = ctx;
  const joints = jointMap(profile);
  const enabled = profile.joints.filter((j) => j.enabled);
  const items: PlanItem[] = [];
  const errors: string[] = [];
  const steps: SkillStep[] = [];
  const start: Pose = homePose(profile);
  const pose: Pose = { ...start };
  let repeat = 1;

  const pushWait = (ms: number) => {
    const j = enabled[0];
    if (!j) return;
    for (let left = ms; left > 0; left -= MAX_STEP_MS) {
      steps.push({ joint: j.name, target_angle: Math.round(pose[j.name]), duration_ms: Math.max(50, Math.min(left, MAX_STEP_MS)) });
    }
  };

  /** Steps for a set of joint targets that move together. Returns the duration used. */
  const pushTogether = (targets: Pose, t: Timing): number => {
    const names = Object.keys(targets).filter((k) => Math.round(targets[k]) !== Math.round(pose[k]));
    if (names.length === 0) return 0;
    let ms = 300;
    for (const k of names) {
      const j = joints.get(k)!;
      const speed = allowedSpeed(j, mode) * (t.fast ? 1 : t.slow ? 0.3 : 0.6);
      ms = Math.max(ms, Math.ceil(((Math.abs(targets[k] - pose[k]) / speed) * 1000) / 10) * 10);
    }
    if (t.fast) ms = Math.max(150, ms);
    if (t.ms !== undefined) ms = Math.round(t.ms);
    ms = clamp(ms, 50, MAX_STEP_MS);
    names.forEach((k, i) => {
      steps.push({ joint: k, target_angle: Math.round(targets[k]), duration_ms: ms, ...(i > 0 ? { with_previous: true } : {}) });
      pose[k] = Math.round(targets[k]);
    });
    return ms;
  };

  /** One body-part action -> target angles (merged into `targets`). Returns a description or a problem. */
  const jointAction = (a: string, part: Part, targets: Pose, notes: string[]): string | undefined => {
    const said: string[] = [];
    for (const side of sidesOf(a, part)) {
      const name = part === 'head' ? 'head' : `${side}_${part}`;
      const j = joints.get(name);
      if (!j) {
        notes.push(`This robot has no ${pretty(name)}.`);
        continue;
      }
      if (!j.enabled) {
        notes.push(`The ${pretty(name)} isn't wired yet (turn it on in Setup), skipped.`);
        continue;
      }
      const cur = targets[name] ?? pose[name];
      const { dir, word } = directionOf(a, part);
      const abs = a.match(/\bto (\d+(?:\.\d+)?) ?(degrees|degree|deg)?\b/);
      const rel = a.match(/\b(?:by )?(\d+(?:\.\d+)?) ?(degrees|degree|deg)\b/);
      let target: number;
      if (abs && (abs[2] || !rel)) {
        target = num(abs[1]);
      } else if (rel && dir !== undefined && dir !== 0) {
        target = cur + num(rel[1]) * dir * upSign(j);
      } else if (dir === 0 && part !== 'head' && amountOf(a) === 0.3) {
        target = cur - 15 * upSign(j); // "lower it a little": from where it is now
      } else if (dir === 0) {
        target = has(a, 'fully', 'all the way', 'completely') && part === 'shoulder' ? downLimit(j) : j.home_angle;
      } else if (dir !== undefined) {
        const frac = amountOf(a) ?? DEFAULT_FRAC[word] ?? 0.75;
        target = towards(j, dir * frac);
      } else {
        notes.push(`Not sure which way to move the ${pretty(name)} in "${a}". Try raise/lower, bend/straighten, look left/right.`);
        continue;
      }
      const safe = clamp(Math.round(target), j.min_angle, j.max_angle);
      if (safe !== Math.round(target)) notes.push(`${pretty(name)} stopped at its safe limit (${safe}°).`);
      if (targets[name] !== undefined && targets[name] !== safe) notes.push(`${pretty(name)} was given two positions in one sentence; using the last.`);
      targets[name] = safe;
      said.push(`${pretty(name)} ${word || 'to'} (${safe}°)`);
    }
    return said.length ? said.join(', ') : undefined;
  };

  const text2 = normaliseScript(text);
  for (const beat of beats(text2)) {
    const targets: Pose = {};
    const sayParts: string[] = [];
    const notes: string[] = [];
    let timing: Timing = { slow: false, fast: false, rest: '' };
    const afterBeat: (() => void)[] = []; // waits / saved moves written inside the sentence run after it

    for (const raw of actions(beat)) {
      const t = timingOf(raw);
      const a = t.rest;
      if (!a && t.ms !== undefined) {
        // "..., for 2 seconds" on its own: timing for the sentence
        timing = { ...timing, ms: t.ms };
        continue;
      }
      if (REPEAT_RE.test(a)) {
        const m = a.match(/(\d+) times/);
        repeat = clamp(m ? parseInt(m[1], 10) : 2, 1, 10);
        items.push({ text: raw, say: `Repeat the whole routine ${repeat} times`, kind: 'repeat', notes: [] });
        continue;
      }
      if (WAIT_RE.test(a) && !partOf(a.replace(WAIT_RE, ''))) {
        const ms = clamp(Math.round(t.ms ?? 1000), 50, 60000);
        afterBeat.push(() => {
          pushWait(ms);
          items.push({ text: raw, say: `Wait ${secs(ms)}`, kind: 'wait', notes: [], ms });
        });
        continue;
      }
      // A saved move by name ("do wave 2 times", "jab", "play the nod")
      const times = a.match(/(\d+) times?/);
      const name = a.replace(/(\d+) times?/, '').replace(SKILL_VERB_RE, '').replace(/\b(move|dance|again)\b/g, '').trim();
      const sk = findSkill(name, skills) ?? findSkill(a, skills);
      if (sk) {
        const n = clamp(times ? parseInt(times[1], 10) : 1, 1, 10);
        afterBeat.push(() => {
          for (let r = 0; r < n * Math.max(1, sk.repeat ?? 1); r++) {
            for (const st of sk.steps) {
              steps.push({ ...st });
              pose[st.joint] = st.target_angle;
            }
          }
          items.push({ text: raw, say: `Do the saved move "${sk.name ?? sk.skill_id}"${n > 1 ? ` ${n} times` : ''}`, kind: 'skill', notes: [] });
        });
        continue;
      }
      const part = partOf(a);
      if (HOME_RE.test(a) && !part) {
        for (const j of enabled) targets[j.name] = j.home_angle;
        sayParts.push('everything back to rest');
        timing = { ms: t.ms ?? timing.ms, slow: timing.slow || t.slow, fast: timing.fast || t.fast, rest: '' };
        continue;
      }
      if (isWheels(a, part)) {
        notes.push(`Wheels aren't fitted yet, skipped "${raw}".`);
        continue;
      }
      if (!part) {
        notes.push(`Didn't understand "${raw}". Name a part (head, right arm, left elbow…) and what to do.`);
        continue;
      }
      const said = jointAction(a, part, targets, notes);
      if (said) sayParts.push(said);
      timing = { ms: t.ms ?? timing.ms, slow: timing.slow || t.slow, fast: timing.fast || t.fast, rest: '' };
    }

    if (Object.keys(targets).length) {
      const ms = pushTogether(targets, timing);
      const speed = timing.ms !== undefined ? '' : timing.slow ? ' slowly' : timing.fast ? ' quickly' : '';
      items.push({
        text: beat,
        say: ms ? `${sayParts.join(' + ')}${speed}, ${secs(ms)}` : `${sayParts.join(' + ')} (already there)`,
        kind: sayParts[0] === 'everything back to rest' && sayParts.length === 1 ? 'home' : 'move',
        notes,
        ms,
      });
    } else if (notes.length) {
      items.push({ text: beat, say: 'Skipped', kind: 'skip', notes });
    }
    afterBeat.forEach((f) => f());
  }

  if (steps.length === 0) {
    errors.push(items.length ? 'Nothing the robot can do yet: see the notes.' : 'Write what the robot should do, e.g. "raise right arm, then turn head left".');
    return { items, errors, repeat };
  }
  const ready = readySteps(start, profile, mode);
  if (ready.length + steps.length > MAX_STEPS) {
    errors.push(`Too long: ${ready.length + steps.length} steps, the robot takes at most ${MAX_STEPS}. Split it into two moves.`);
    return { items, errors, repeat };
  }
  const skill = autoFix(
    { skill_id: 'script_preview', name: 'Written move', version: 1, stat: 'agility', ...(repeat > 1 ? { repeat } : {}), steps: [...ready, ...steps] },
    profile,
    mode,
  );
  const v = validateSkill(skill, profile, mode);
  if (!v.ok) errors.push(...v.errors.map((e) => e.message));
  return { items, skill: v.ok ? skill : undefined, errors, repeat };
}

/** Make the parsed plan into a skill to save on the phone (keeps the text so it can be edited later). */
export function buildScriptSkill(name: string, text: string, ctx: ScriptContext): { skill?: Skill; error?: string } {
  const id = makeSkillId(name);
  if (!id) return { error: 'Give the move a name.' };
  if (ctx.skills.some((s) => s.skill_id === id)) return { error: `A move called "${id}" already exists. Pick another name.` };
  const r = parseScript(text, ctx);
  if (!r.skill) return { error: r.errors[0] ?? 'Nothing to save.' };
  return { skill: { ...r.skill, skill_id: id, name: name.trim(), version: 1, script: text.trim() } };
}

export const SCRIPT_EXAMPLES = [
  'Raise right arm. Then bend right elbow halfway and turn head left at the same time. Wait 1 second. Go home.',
  'Look left slowly, then look right quickly, then look ahead. Repeat 2 times.',
  'Raise right arm fully in 2 seconds, straighten right elbow, wait half a second, lower right arm.',
  'Do wave twice, then nod.',
];
