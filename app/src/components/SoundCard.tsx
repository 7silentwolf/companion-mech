// Robot tab: sounds (each with a matching face), volume, reaction sounds, speaker check.
// The SD card was dropped (2026-12-05): moves are saved on the phone. Needs comms-0.6 or newer. Protocol: kb/docs/app-robot-protocol.md
import Slider from '@react-native-community/slider';
import { useState } from 'react';
import { Alert, Switch, Text, View } from 'react-native';
import { useRobot } from '../lib/robot';
import { Button, Card, Chip, Muted, Row, colors } from './ui';

// Each sound shows a matching face while it plays (comms-0.7+), and the mouth moves with it.
const SOUNDS = ['beep', 'chirp', 'happy', 'sad', 'alert', 'confused', 'wake', 'yawn', 'levelup', 'scale', 'tone'];

interface PinCheck {
  changes: number;
  stuck: 'no' | 'high' | 'low';
}
interface SoundDiag {
  i2s_started: boolean;
  volume: number;
  bclk?: PinCheck;
  lrc?: PinCheck;
  din?: PinCheck;
}


export function SoundCard() {
  const robot = useRobot();
  const connected = robot.conn === 'connected';
  const status = robot.status;
  // While sliding, show the slider's value; otherwise the robot's saved volume.
  const [dragVolume, setDragVolume] = useState<number | null>(null);
  const volume = dragVolume ?? status?.volume ?? 60;
  const [soundResult, setSoundResult] = useState('');
  const [busy, setBusy] = useState(false);

  if (!connected) return null;
  if (status && status.volume === undefined) {
    return (
      <Card title="Sound">
        <Muted>This robot&apos;s firmware ({robot.info.fw ?? '?'}) has no sound support yet. Flash comms-0.6.0 or newer.</Muted>
      </Card>
    );
  }

  const run = async (label: string, fn: () => Promise<unknown>) => {
    setBusy(true);
    try {
      await fn();
    } catch (e: any) {
      Alert.alert(label, e?.message ?? String(e));
    } finally {
      setBusy(false);
    }
  };

  const checkSpeaker = () =>
    run('Speaker check', async () => {
      setSoundResult('');
      const r = await robot.request({ type: 'diag_sound' });
      const d: SoundDiag = r.sound;
      if (!d) throw new Error('This firmware has no speaker check. Flash comms-0.6.1 or newer.');
      if (!d.i2s_started) return setSoundResult('✗ The sound driver did not start on the robot. Restart the robot.');
      const pins = (['bclk', 'lrc', 'din'] as const).filter((k) => d[k]?.stuck !== 'no');
      if (pins.length)
        return setSoundResult(
          `✗ ${pins.map((k) => `${k.toUpperCase()} stuck ${d[k]?.stuck}`).join(', ')}: that wire is shorted or the pin is wrong. BCLK → GPIO5, LRC → GPIO6, DIN → GPIO7.`,
        );
      setSoundResult(
        `✓ The robot is sending sound (BCLK, LRC and DIN all active, volume ${d.volume}%). If you heard nothing during the 1 s tone, the problem is at the amp: ` +
          '1) VIN has 5V and GND is connected (try VIN on PCA9685 channel 14 middle pin, GND on its outer pin), ' +
          "2) the amp's SD pin is NOT connected to anything (to GND = amp off), " +
          '3) header pins are soldered on the amp, not just pushed through, ' +
          "4) speaker wires on the amp's + and − terminals.",
      );
    });

  return (
    <Card title="Sound">
      <Text style={{ fontWeight: '700', color: colors.text }}>🔊 Speaker</Text>
      <Row>
        <Text style={{ width: 70, color: colors.text }}>Volume</Text>
        <Slider
          style={{ flex: 1, height: 36 }}
          minimumValue={0}
          maximumValue={100}
          step={5}
          value={volume}
          onValueChange={setDragVolume}
          onSlidingComplete={(v) =>
            run('Volume', async () => {
              await robot.request({ type: 'set_volume', volume: Math.round(v) });
              setDragVolume(null);
              await robot.request({ type: 'play_sound', sound: 'beep' });
            })
          }
          minimumTrackTintColor={colors.primary}
        />
        <Text style={{ width: 40, textAlign: 'right', color: colors.text }}>{Math.round(volume)}%</Text>
      </Row>
      <Row style={{ justifyContent: 'flex-start', flexWrap: 'wrap' }}>
        {SOUNDS.map((s) => (
          <Chip key={s} label={s} onPress={() => run('Sound', () => robot.request({ type: 'play_sound', sound: s }))} />
        ))}
      </Row>
      {status?.sound_fx !== undefined ? (
        <Row>
          <View style={{ flex: 1 }}>
            <Muted>Reaction sounds: waking, yawning, level up, new move, confused, STOP, hello</Muted>
          </View>
          <Switch value={status.sound_fx} onValueChange={(v) => run('Reaction sounds', () => robot.request({ type: 'set_sound_fx', on: v }))} />
        </Row>
      ) : null}
      <Button label="No sound? Check speaker signals" variant="secondary" small onPress={checkSpeaker} disabled={busy} />
      {soundResult ? <Text style={{ color: soundResult.startsWith('✓') ? colors.good : colors.danger }}>{soundResult}</Text> : null}

    </Card>
  );
}
