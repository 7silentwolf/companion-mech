// Robot tab: speaker test (sounds + volume) and microSD card (check, test, erase).
// Needs robot firmware comms-0.6 or newer. Protocol: kb/docs/app-robot-protocol.md
import Slider from '@react-native-community/slider';
import { useState } from 'react';
import { Alert, Switch, Text, View } from 'react-native';
import { useRobot } from '../lib/robot';
import { Button, Card, Chip, Muted, Row, colors, styles } from './ui';

// Each sound shows a matching face while it plays (comms-0.7+), and the mouth moves with it.
const SOUNDS = ['beep', 'chirp', 'happy', 'sad', 'alert', 'confused', 'wake', 'yawn', 'levelup', 'scale', 'tone'];

interface SdEntry {
  name: string;
  dir?: boolean;
  size?: number;
}
interface SdInfo {
  state: 'ok' | 'none' | 'unreadable' | 'busy';
  type?: string;
  card_mb?: number;
  total_mb?: number;
  used_mb?: number;
  entries?: SdEntry[];
  count?: number;
  last_result?: string;
  /** Only when the card can't be opened: does a card answer, and what's on it (comms-0.6.1+). */
  probe?: { card_found: boolean; type?: string; card_mb?: number; format?: string };
}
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

/** Plain-language advice from the robot's SD probe. */
function probeAdvice(p: NonNullable<SdInfo['probe']>): { text: string; canFormat: boolean } {
  if (!p.card_found)
    return {
      text: 'No card answered. Push the card in until it clicks, check the servo adapter is on (SD power comes from PCA9685 channel 15), and the wires: CS → GPIO13, SCK → GPIO15, MOSI → GPIO4, MISO → GPIO14.',
      canFormat: false,
    };
  const size = p.card_mb !== undefined ? (p.card_mb >= 1024 ? `${(p.card_mb / 1024).toFixed(1)} GB` : `${p.card_mb} MB`) : '?';
  const what = `Card found: ${p.type ?? 'SD'}, ${size}, format: ${p.format ?? 'unknown'}.`;
  if (p.format?.startsWith('could not read')) return { text: `${what} Reading failed: check the MISO, MOSI and SCK wires.`, canFormat: false };
  return { text: `${what} The robot can only use FAT/FAT32. Tap "Format card" to make it usable (anything on it is lost).`, canFormat: true };
}

const SD_STATE_TEXT: Record<string, string> = {
  ok: 'Card ready',
  none: 'Not checked yet',
  unreadable: 'Card can\'t be opened yet',
  busy: 'Erasing… (this can take a minute for a format)',
};

function size(bytes?: number) {
  if (bytes === undefined) return '';
  if (bytes < 1024) return `${bytes} B`;
  if (bytes < 1048576) return `${(bytes / 1024).toFixed(0)} KB`;
  return `${(bytes / 1048576).toFixed(1)} MB`;
}

export function SoundSdCard() {
  const robot = useRobot();
  const connected = robot.conn === 'connected';
  const status = robot.status;
  // While sliding, show the slider's value; otherwise the robot's saved volume.
  const [dragVolume, setDragVolume] = useState<number | null>(null);
  const volume = dragVolume ?? status?.volume ?? 60;
  const [sd, setSd] = useState<SdInfo | null>(null);
  const [testResult, setTestResult] = useState('');
  const [soundResult, setSoundResult] = useState('');
  const [busy, setBusy] = useState(false);

  if (!connected) return null;
  if (status && status.volume === undefined) {
    return (
      <Card title="Sound & SD card">
        <Muted>This robot&apos;s firmware ({robot.info.fw ?? '?'}) has no sound or SD support yet. Flash comms-0.6.0 or newer.</Muted>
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

  const checkCard = () =>
    run('SD card', async () => {
      setTestResult('');
      const r = await robot.request({ type: 'get_sd' });
      setSd(r.sd);
    });

  const testCard = () =>
    run('SD test', async () => {
      setTestResult('');
      try {
        const r = await robot.request({ type: 'sd_test' });
        setSd(r.sd);
        const t = r.test ?? {};
        const kbps = (ms: number) => (ms > 0 ? `${Math.round(t.bytes / 1024 / (ms / 1000))} KB/s` : 'fast');
        setTestResult(`✓ Wrote, read back and checked ${size(t.bytes)}. Write ${kbps(t.write_ms)}, read ${kbps(t.read_ms)}.`);
      } catch (e: any) {
        setTestResult(`✗ ${e?.message ?? e}`);
      }
    });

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

  const eraseCard = () => {
    const sdState = sd?.state ?? status?.sd;
    const what =
      sdState === 'ok'
        ? `This deletes ALL ${sd?.count ?? ''} items on the SD card (files and folders), including anything from before MechaKin.`
        : 'The card can\'t be read, so it will be FORMATTED (FAT32, or FAT16 on small cards). Anything on it is lost. If no card answers, nothing happens.';
    Alert.alert(sdState === 'ok' ? 'Erase SD card?' : 'Format SD card?', `${what}\n\nThis can't be undone. The robot's own flash (skills, modes) is not touched.`, [
      { text: 'Cancel', style: 'cancel' },
      {
        text: sdState === 'ok' ? 'Erase everything' : 'Format',
        style: 'destructive',
        onPress: () =>
          run('Erase SD', async () => {
            setTestResult('');
            await robot.request({ type: 'sd_erase', confirm: 'ERASE' });
            // The robot erases in the background; ask every second until it's done (max 5 min).
            for (let i = 0; i < 300; i++) {
              await new Promise((r) => setTimeout(r, 1000));
              try {
                const r = await robot.request({ type: 'get_sd' });
                setSd(r.sd);
                Alert.alert('SD card', r.sd?.last_result ?? 'Done');
                return;
              } catch (e: any) {
                if (!/busy/i.test(e?.message ?? '')) throw e;
              }
            }
            throw new Error('Still erasing after 5 minutes. Check the card with "Check card" later.');
          }),
      },
    ]);
  };

  const sdState = status?.sd === 'busy' ? 'busy' : (sd?.state ?? status?.sd ?? 'none');
  const freeMb = sd?.total_mb !== undefined && sd?.used_mb !== undefined ? sd.total_mb - sd.used_mb : undefined;

  return (
    <Card title="Sound & SD card">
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

      <View style={{ height: 1, backgroundColor: colors.border, marginVertical: 4 }} />
      <Text style={{ fontWeight: '700', color: colors.text }}>💾 microSD card</Text>
      <Text style={sdState === 'unreadable' ? styles.error : { color: sdState === 'ok' ? colors.good : colors.muted }}>
        {SD_STATE_TEXT[sdState] ?? sdState}
      </Text>
      {sd?.state === 'ok' ? (
        <>
          <Muted>
            {sd.type} · {((sd.card_mb ?? 0) / 1024).toFixed(1)} GB card · used {sd.used_mb} MB · free {freeMb !== undefined ? `${(freeMb / 1024).toFixed(1)} GB` : '?'}
          </Muted>
          {sd.count ? (
            <>
              <Muted>{`Top folder has ${sd.count} item${sd.count === 1 ? '' : 's'}${sd.count > (sd.entries?.length ?? 0) ? ` (first ${sd.entries?.length} shown)` : ''}:`}</Muted>
              {sd.entries?.map((e) => (
                <Text key={e.name} style={{ fontSize: 12, color: colors.muted, fontFamily: 'monospace' }}>
                  {e.dir ? '📁 ' : '📄 '}
                  {e.name}
                  {e.dir ? '/' : `  ${size(e.size)}`}
                </Text>
              ))}
            </>
          ) : (
            <Muted>The card is empty.</Muted>
          )}
        </>
      ) : null}
      {sdState === 'unreadable' && sd?.probe ? <Text style={{ color: colors.text }}>{probeAdvice(sd.probe).text}</Text> : null}
      {sdState === 'unreadable' && !sd?.probe ? <Muted>Tap &quot;Check card&quot; to find out why.</Muted> : null}
      {testResult ? <Text style={{ color: testResult.startsWith('✓') ? colors.good : colors.danger }}>{testResult}</Text> : null}
      <Row>
        <Button label="Check card" variant="secondary" small onPress={checkCard} disabled={busy || sdState === 'busy'} style={{ flex: 1 }} />
        <Button label="Test read/write" variant="secondary" small onPress={testCard} disabled={busy || sdState === 'busy'} style={{ flex: 1 }} />
      </Row>
      <Button
        label={sdState === 'busy' ? 'Working…' : sdState === 'unreadable' ? 'Format card (FAT)' : 'Erase SD card (delete all)'} variant="danger" small onPress={eraseCard} disabled={busy || sdState === 'busy'} />
    </Card>
  );
}
