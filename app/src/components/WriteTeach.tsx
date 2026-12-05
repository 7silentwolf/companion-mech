// Teach tab → "Write it": write what the robot should do in sentences. The app turns it
// into a step plan (lib/script.ts), shows it, plays it, and saves it on the phone.
import { useMemo, useState } from 'react';
import { Alert, Text, TextInput, View } from 'react-native';
import { skillDurationMs } from '../lib/engine';
import { useRobot } from '../lib/robot';
import { SCRIPT_EXAMPLES, buildScriptSkill, parseScript } from '../lib/script';
import { useStore } from '../lib/store';
import { Button, Card, Chip, Field, Muted, Row, Screen, colors, styles } from './ui';

const PART_WORDS: Record<string, string> = {
  head: 'head (look left / right / ahead)',
  right_shoulder: 'right arm (raise / lower)',
  right_elbow: 'right elbow (bend / straighten)',
  left_shoulder: 'left arm (raise / lower)',
  left_elbow: 'left elbow (bend / straighten)',
};

export function WriteTeach() {
  const { data, activeMode, saveSkill } = useStore();
  const robot = useRobot();
  const connected = robot.conn === 'connected';
  const [text, setText] = useState('');
  const [name, setName] = useState('');
  const [busy, setBusy] = useState(false);

  const ctx = useMemo(() => ({ profile: data.profile, mode: activeMode, skills: data.skills }), [data.profile, activeMode, data.skills]);
  const result = useMemo(() => (text.trim() ? parseScript(text, ctx) : null), [text, ctx]);
  const written = data.skills.filter((s) => s.script);

  const play = async () => {
    if (!result?.skill) return;
    setBusy(true);
    try {
      await robot.play(result.skill);
    } catch (e: any) {
      Alert.alert("Couldn't play", e?.message ?? String(e));
    } finally {
      setBusy(false);
    }
  };

  const save = () => {
    const r = buildScriptSkill(name, text, ctx);
    if (!r.skill) return Alert.alert('Not saved', r.error);
    saveSkill(r.skill);
    if (connected) robot.request({ type: 'react', event: 'taught' }).catch(() => {});
    setName('');
    Alert.alert('Saved on your phone', `"${r.skill.name}" is in your moves (Robot tab and Skills tab). The app sends it to the robot each time you play it.`);
  };

  const load = (id: string) => {
    const s = data.skills.find((x) => x.skill_id === id);
    if (s?.script) setText(s.script);
  };

  return (
    <Screen>
      <Card title="Write a move">
        <Muted>
          Write what the robot should do. New sentence or &quot;then&quot; = next step. &quot;and&quot; or &quot;at the same time&quot; = together. Add amounts
          (halfway, a little, fully, 70%, to 45 degrees), speed (slowly, quickly, in 2 seconds), &quot;wait 1 second&quot;, &quot;go home&quot;, saved moves by
          name, or &quot;repeat 3 times&quot;.
        </Muted>
        <Muted>
          Parts:{' '}
          {data.profile.joints.map((j) => `${PART_WORDS[j.name] ?? j.name.replace(/_/g, ' ')}${j.enabled ? '' : ' (not wired)'}`).join(' · ')}
        </Muted>
        <TextInput
          value={text}
          onChangeText={setText}
          multiline
          placeholder="Raise right arm. Then bend right elbow halfway and turn head left. Wait 1 second. Go home."
          placeholderTextColor={colors.muted}
          autoCapitalize="sentences"
          style={[styles.input, { minHeight: 130, textAlignVertical: 'top' }]}
        />
        <Row style={{ justifyContent: 'flex-start', flexWrap: 'wrap' }}>
          {SCRIPT_EXAMPLES.map((ex, i) => (
            <Chip key={i} label={`Example ${i + 1}`} onPress={() => setText(ex)} />
          ))}
          {text ? <Chip label="Clear" onPress={() => setText('')} /> : null}
        </Row>
      </Card>

      {result ? (
        <Card title={result.skill ? `Plan · ${(skillDurationMs(result.skill) / 1000).toFixed(1)} s${result.repeat > 1 ? ` × ${result.repeat}` : ''}` : 'Plan'}>
          <Muted>0. Get ready: every joint to its rest position</Muted>
          {result.items.map((it, i) => (
            <View key={i} style={{ gap: 2 }}>
              <Text style={{ color: it.kind === 'skip' ? colors.muted : colors.text }}>
                {i + 1}. {it.say}
              </Text>
              <Text style={{ color: colors.muted, fontSize: 12 }}>“{it.text}”</Text>
              {it.notes.map((n, k) => (
                <Text key={k} style={{ color: colors.warn, fontSize: 13 }}>
                  ⚠ {n}
                </Text>
              ))}
            </View>
          ))}
          {result.errors.map((e, i) => (
            <Text key={i} style={styles.error}>
              {e}
            </Text>
          ))}
          <Row>
            <Button label={busy ? 'Playing…' : '▶ Play on robot'} onPress={play} disabled={!result.skill || !connected || busy} style={{ flex: 1 }} />
            <Button label="■ Stop" variant="secondary" onPress={() => robot.request({ type: 'stop' }).catch(() => robot.estop())} disabled={!connected} />
          </Row>
          {!connected ? <Muted>Connect to the robot (Robot tab) to try it.</Muted> : null}
          <Text style={{ fontWeight: '700', color: colors.text, marginTop: 6 }}>Happy with it? Save it on your phone</Text>
          <Row>
            <View style={{ flex: 1 }}>
              <Field label="Name" value={name} onChangeText={setName} placeholder="hello move" autoCapitalize="none" />
            </View>
            <Button label="Save" variant="good" onPress={save} disabled={!result.skill || !name.trim()} />
          </Row>
        </Card>
      ) : null}

      {written.length ? (
        <Card title="Your written moves">
          <Muted>Tap one to load its text here, change it, and save it under a new name.</Muted>
          <Row style={{ justifyContent: 'flex-start', flexWrap: 'wrap' }}>
            {written.map((s) => (
              <Chip key={s.skill_id} label={s.name ?? s.skill_id} onPress={() => load(s.skill_id)} />
            ))}
          </Row>
        </Card>
      ) : null}
    </Screen>
  );
}
