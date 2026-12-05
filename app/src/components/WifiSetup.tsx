// Setup tab: move the robot to another Wi-Fi.
// - Pick a network from the robot's own scan (2.4 GHz networks it can actually hear).
// - Password: type it, or read it from the phone's "Share Wi-Fi" QR code
//   (from a screenshot, or by scanning another phone's screen with the camera).
// Android doesn't let apps read the phone's saved Wi-Fi list or passwords, so the share QR is
// the way to get a password "from the phone".
import { CameraView, scanFromURLAsync, useCameraPermissions } from 'expo-camera';
import * as ImagePicker from 'expo-image-picker';
import { useState } from 'react';
import { Alert, Pressable, Text, View } from 'react-native';
import { useRobot } from '../lib/robot';
import { parseWifiQr, type WifiQr } from '../lib/wifiqr';
import { Button, Card, Field, Muted, Row, colors } from './ui';

interface Network {
  ssid: string;
  rssi: number;
  secure: boolean;
}

function bars(rssi: number) {
  const n = rssi >= -55 ? 4 : rssi >= -67 ? 3 : rssi >= -75 ? 2 : 1;
  return '▂▄▆█'.slice(0, n).padEnd(4, ' ');
}

export function WifiSetup() {
  const robot = useRobot();
  const connected = robot.conn === 'connected';
  const [networks, setNetworks] = useState<Network[] | null>(null);
  const [scanning, setScanning] = useState(false);
  const [ssid, setSsid] = useState('');
  const [pass, setPass] = useState('');
  const [showPass, setShowPass] = useState(false);
  const [typeName, setTypeName] = useState(false);
  const [cameraOpen, setCameraOpen] = useState(false);
  const [permission, requestPermission] = useCameraPermissions();
  const [note, setNote] = useState('');

  const scan = async () => {
    setScanning(true);
    setNote('');
    try {
      const r = await robot.request({ type: 'scan_wifi' }, 20000);
      setNetworks(r.networks ?? []);
      if (!r.networks?.length) setNote('The robot found no networks. Move it closer to the router and scan again.');
    } catch (e: any) {
      Alert.alert('Scan failed', /unknown message type/.test(e?.message ?? '') ? 'Update the robot firmware (comms-0.6.3 or newer) to scan from the app.' : (e?.message ?? String(e)));
    } finally {
      setScanning(false);
    }
  };

  const pick = (name: string) => {
    setSsid(name);
    setTypeName(false);
    setNote('');
  };

  const applyQr = (q: WifiQr) => {
    setSsid(q.ssid);
    setPass(q.password);
    setTypeName(!networks?.some((n) => n.ssid === q.ssid));
    const heard = networks ? networks.some((n) => n.ssid === q.ssid) : undefined;
    setNote(
      `Got "${q.ssid}" and its password from the QR code.` +
        (heard === false ? ' The robot did not hear this network in its last scan: it may be 5 GHz only (the robot needs 2.4 GHz) or too far away.' : ''),
    );
  };

  const fromScreenshot = async () => {
    try {
      const r = await ImagePicker.launchImageLibraryAsync({ mediaTypes: ['images'], quality: 1 });
      if (r.canceled || !r.assets?.[0]) return;
      const codes = await scanFromURLAsync(r.assets[0].uri, ['qr']);
      const q = codes.map((c) => parseWifiQr(c.data)).find((x) => x);
      if (!q)
        return Alert.alert(
          'No Wi-Fi QR code found',
          codes.length ? 'That QR code is not a Wi-Fi code.' : 'No QR code found in that picture. Crop the screenshot so the QR code fills most of it, then try again.',
        );
      applyQr(q);
    } catch (e: any) {
      Alert.alert('Could not read the picture', e?.message ?? String(e));
    }
  };

  const openCamera = async () => {
    if (!permission?.granted) {
      const p = await requestPermission();
      if (!p.granted) return Alert.alert('Camera not allowed', 'Allow the camera in the phone settings to scan a QR code.');
    }
    setCameraOpen(true);
  };

  const send = () => {
    const name = ssid.trim();
    if (!name) return Alert.alert('Pick a network first');
    if (pass.length > 0 && pass.length < 8) return Alert.alert('Password too short', 'Wi-Fi passwords are 8-63 characters (empty for an open network).');
    const net = networks?.find((n) => n.ssid === name);
    if (net?.secure && !pass) return Alert.alert('Password needed', `"${name}" has a password.`);
    Alert.alert(
      'Move robot to this Wi-Fi?',
      `The robot saves "${name}" and restarts. It shows the setup QR for 60 s, then joins "${name}". Read its new IP on the display, put your phone on the same Wi-Fi and enter the IP on the Robot tab.\n\nIf the password is wrong, the robot stays on its setup hotspot MechaKin-001.`,
      [
        { text: 'Cancel', style: 'cancel' },
        {
          text: 'Send',
          onPress: async () => {
            try {
              await robot.request({ type: 'set_wifi', ssid: name, pass });
              setPass('');
              Alert.alert('Sent', 'The robot is restarting on the new Wi-Fi.');
            } catch (e: any) {
              Alert.alert('Wi-Fi not changed', e?.message ?? String(e));
            }
          },
        },
      ],
    );
  };

  return (
    <Card title="Robot Wi-Fi">
      <Muted>
        {connected
          ? robot.info.wifi
            ? `Robot is on "${robot.info.wifi}".`
            : 'Robot is in setup mode (its own hotspot MechaKin-001, IP 192.168.4.1).'
          : 'Connect to the robot first (or join its hotspot MechaKin-001 and connect to 192.168.4.1).'}{' '}
        After every restart the robot shows its setup QR for 60 s. Holding the S3&apos;s BOOT button for 3 s makes it forget the Wi-Fi.
      </Muted>

      <Text style={{ fontWeight: '700', color: colors.text }}>1. Pick the network</Text>
      <Button label={scanning ? 'Scanning…' : networks ? 'Scan again' : 'Find networks near the robot'} variant="secondary" small onPress={scan} disabled={!connected || scanning} />
      {networks?.map((n) => (
        <Pressable
          key={n.ssid}
          onPress={() => pick(n.ssid)}
          style={{
            flexDirection: 'row',
            alignItems: 'center',
            paddingVertical: 9,
            paddingHorizontal: 10,
            borderRadius: 8,
            borderWidth: 1,
            borderColor: ssid === n.ssid ? colors.primary : colors.border,
            backgroundColor: ssid === n.ssid ? '#EDF2FF' : colors.card,
          }}
        >
          <Text style={{ fontFamily: 'monospace', color: colors.primary, width: 44 }}>{bars(n.rssi)}</Text>
          <Text style={{ flex: 1, color: colors.text, fontWeight: ssid === n.ssid ? '700' : '400' }} numberOfLines={1}>
            {n.ssid}
          </Text>
          <Text style={{ color: colors.muted }}>{n.secure ? '🔒' : 'open'}</Text>
        </Pressable>
      ))}
      {networks ? <Muted>Only 2.4 GHz networks show up: the robot can&apos;t use 5 GHz.</Muted> : null}
      {typeName || (networks && networks.length === 0) ? (
        <Field label="Wi-Fi name (2.4 GHz)" value={ssid} onChangeText={setSsid} autoCapitalize="none" autoCorrect={false} />
      ) : (
        <Pressable onPress={() => setTypeName(true)}>
          <Text style={{ color: colors.primary }}>{ssid ? `Selected: ${ssid}  ·  type a different name` : 'Hidden network? Type its name'}</Text>
        </Pressable>
      )}

      <Text style={{ fontWeight: '700', color: colors.text }}>2. Password</Text>
      <Row>
        <View style={{ flex: 1 }}>
          <Field label="Password" value={pass} onChangeText={setPass} secureTextEntry={!showPass} autoCapitalize="none" autoCorrect={false} />
        </View>
        <Button small variant="secondary" label={showPass ? 'Hide' : 'Show'} onPress={() => setShowPass((v) => !v)} />
      </Row>
      <Muted>
        Or take it from your phone: Settings → Wi-Fi → tap the network (or ⚙) → Share. A QR code with the password appears. Screenshot it and use “From screenshot”,
        or show it on another phone and use “Scan with camera”.
      </Muted>
      <Row>
        <Button small variant="secondary" label="From screenshot" onPress={fromScreenshot} style={{ flex: 1 }} />
        <Button small variant="secondary" label={cameraOpen ? 'Close camera' : 'Scan with camera'} onPress={() => (cameraOpen ? setCameraOpen(false) : openCamera())} style={{ flex: 1 }} />
      </Row>
      {cameraOpen ? (
        <View style={{ height: 280, borderRadius: 12, overflow: 'hidden' }}>
          <CameraView
            style={{ flex: 1 }}
            facing="back"
            barcodeScannerSettings={{ barcodeTypes: ['qr'] }}
            onBarcodeScanned={(r) => {
              const q = parseWifiQr(r.data);
              if (!q) return;
              setCameraOpen(false);
              applyQr(q);
            }}
          />
        </View>
      ) : null}
      {note ? <Text style={{ color: colors.primary }}>{note}</Text> : null}

      <Button label={ssid ? `Send "${ssid}" to robot` : 'Send to robot'} onPress={send} disabled={!connected || !ssid.trim()} />
    </Card>
  );
}
