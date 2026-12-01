// Robot tab: speaker test (sounds + volume) and microSD card (check, test, erase).
// Needs robot firmware comms-0.6 or newer. Protocol: kb/docs/app-robot-protocol.md
import Slider from '@react-native-community/slider';
import { useEffect, useState } from 'react';
import { Alert, Text, View } from 'react-native';
import { useRobot } from '../lib/robot';
import { Button, Card, Chip, Muted, Row, colors, styles } from './ui';

const SOUNDS = ['beep', 'chirp', 'happy', 'sad', 'alert', 'scale', 'tone'];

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
}

const SD_STATE_TEXT: Record<string, string> = {
  ok: 'Card ready',
  none: 'Not checked yet',
  unreadable: 'Card not readable: not inserted, a loose wire, or not FAT32',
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
  const [volume, setVolume] = useState(status?.volume ?? 40);
  const [sd, setSd] = useState<SdInfo | null>(null);
  const [testResult, setTestResult] = useState('');
  const [busy, setBusy] = useState(false);

  // Follow the robot's saved volume (e.g. after reconnecting).
  useEffect(() => {
    if (status?.volume !== undefined) setVolume(status.volume);
  }, [status?.volume]);


  if (!connected) return null;
  if (status && status.volume === undefined) {
    return (
      <Card title="Sound & SD card">
        <Muted>This robot's firmware ({robot.info.fw ?? '?'}) has no sound or SD support yet. Flash comms-0.6.0 or newer.</Muted>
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

  const eraseCard = () => {
    const sdState = sd?.state ?? status?.sd;
    const what =
      sdState === 'ok'
        ? `This deletes ALL ${sd?.count ?? ''} items on the SD card (files and folders), including anything from before MechaKin.`
        : 'The card can\'t be read, so it will be FORMATTED (FAT32). Anything on it is lost. If no card answers, nothing happens.';
    Alert.alert('Erase SD card?', `${what}\n\nThis can't be undone. The robot's own flash (skills, modes) is not touched.`, [
      { text: 'Cancel', style: 'cancel' },
      {
        text: 'Erase everything',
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
          onValueChange={setVolume}
          onSlidingComplete={(v) => run('Volume', () => robot.request({ type: 'play_sound', sound: 'beep', volume: Math.round(v) }))}
          minimumTrackTintColor={colors.primary}
        />
        <Text style={{ width: 40, textAlign: 'right', color: colors.text }}>{Math.round(volume)}%</Text>
      </Row>
      <Row style={{ justifyContent: 'flex-start', flexWrap: 'wrap' }}>
        {SOUNDS.map((s) => (
          <Chip key={s} label={s} onPress={() => run('Sound', () => robot.request({ type: 'play_sound', sound: s }))} />
        ))}
      </Row>
      <Muted>
        No sound? Check the amp: VIN → 5V, GND, BCLK → GPIO5, LRC → GPIO6, DIN → GPIO7, and the speaker on the amp's + and − terminals.
      </Muted>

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
      {sdState === 'unreadable' ? (
        <Muted>Push the card in fully, check CS → GPIO13, SCK → GPIO15, MOSI → GPIO4, MISO → GPIO14, and power from PCA9685 channel 15 (servo adapter on). A brand-new or exFAT card needs formatting: use Erase.</Muted>
      ) : null}
      {testResult ? <Text style={{ color: testResult.startsWith('✓') ? colors.good : colors.danger }}>{testResult}</Text> : null}
      <Row>
        <Button label="Check card" variant="secondary" small onPress={checkCard} disabled={busy || sdState === 'busy'} style={{ flex: 1 }} />
        <Button label="Test read/write" variant="secondary" small onPress={testCard} disabled={busy || sdState === 'busy'} style={{ flex: 1 }} />
      </Row>
      <Button label={sdState === 'busy' ? 'Erasing…' : 'Erase SD card (delete all)'} variant="danger" small onPress={eraseCard} disabled={busy || sdState === 'busy'} />
    </Card>
  );
}
