// Android's / iOS's "Share Wi-Fi" QR codes hold the network name and password as
//   WIFI:T:WPA;S:<name>;P:<password>;H:false;;
// Special characters (\ ; , : ") are escaped with a backslash. Order of fields varies.

export interface WifiQr {
  ssid: string;
  password: string;
  security: string; // WPA, WEP, nopass, SAE, ... ('' if not given)
  hidden: boolean;
}

/** Parse a Wi-Fi QR payload. Returns null if the text is not a Wi-Fi QR code. */
export function parseWifiQr(text: string): WifiQr | null {
  const t = text.trim();
  if (!/^WIFI:/i.test(t)) return null;
  const fields: Record<string, string> = {};
  let key = '';
  let value = '';
  let inValue = false;
  let escaped = false;
  for (const ch of t.slice(5)) {
    if (escaped) {
      if (inValue) value += ch;
      else key += ch;
      escaped = false;
    } else if (ch === '\\') {
      escaped = true;
    } else if (!inValue && ch === ':') {
      inValue = true;
    } else if (ch === ';') {
      if (key) fields[key.toUpperCase()] = value;
      key = '';
      value = '';
      inValue = false;
    } else if (inValue) {
      value += ch;
    } else {
      key += ch;
    }
  }
  if (key && inValue) fields[key.toUpperCase()] = value;
  let ssid = fields.S ?? '';
  // Some phones wrap the name in quotes, or send it as hex.
  if (ssid.length > 1 && ssid.startsWith('"') && ssid.endsWith('"')) ssid = ssid.slice(1, -1);
  if (!ssid) return null;
  let password = fields.P ?? '';
  if (password.length > 1 && password.startsWith('"') && password.endsWith('"')) password = password.slice(1, -1);
  return { ssid, password, security: fields.T ?? '', hidden: /^true$/i.test(fields.H ?? '') };
}
