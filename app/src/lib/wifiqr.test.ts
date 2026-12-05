import { test } from 'node:test';
import assert from 'node:assert/strict';
import { parseWifiQr } from './wifiqr.ts';

test('reads a plain Android share code', () => {
  assert.deepEqual(parseWifiQr('WIFI:T:WPA;S:Dreamsvision Thekkilakadan;P:secret123;H:false;;'), {
    ssid: 'Dreamsvision Thekkilakadan',
    password: 'secret123',
    security: 'WPA',
    hidden: false,
  });
});

test('handles escaped characters and any field order', () => {
  const r = parseWifiQr(String.raw`WIFI:S:My\;Net\:5;P:pa\;ss\\word\,x;T:SAE;H:true;;`);
  assert.deepEqual(r, { ssid: 'My;Net:5', password: 'pa;ss\\word,x', security: 'SAE', hidden: true });
});

test('open network and quoted name', () => {
  assert.deepEqual(parseWifiQr('WIFI:T:nopass;S:"Cafe";;'), { ssid: 'Cafe', password: '', security: 'nopass', hidden: false });
});

test('rejects other QR codes', () => {
  assert.equal(parseWifiQr('https://example.com'), null);
  assert.equal(parseWifiQr('WIFI:T:WPA;P:x;;'), null);
});
