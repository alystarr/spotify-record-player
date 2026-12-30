// Saves your Wi-Fi details and a Spotify sign-in for the StopWatch in record/secrets.h.
// Run it with: node record/set-up.mjs

const PORT = 8888; // if you change this, change the redirect URI in the Spotify dashboard too

import { createHash, randomBytes } from 'node:crypto';
import { spawn } from 'node:child_process';
import { readFileSync, writeFileSync } from 'node:fs';
import { createServer } from 'node:http';
import { createInterface } from 'node:readline';
import { fileURLToPath } from 'node:url';

const REDIRECT_URI = `http://127.0.0.1:${PORT}/callback`;
const SCOPE = 'user-read-playback-state user-modify-playback-state'; // permission to look, and to control playback
const SECRETS_FILE = fileURLToPath(new URL('secrets.h', import.meta.url));

// ---------- Questions ----------

const input = createInterface({ input: process.stdin, output: process.stdout });
const answers = input[Symbol.asyncIterator]();

// Keeps asking until the answer passes the check, which returns what's wrong with it.
async function ask(question, check) {
  while (true) {
    process.stdout.write(question);
    const { value, done } = await answers.next();
    if (done) process.exit(1);
    const problem = check(value);
    if (!problem) return value;
    console.log(problem);
  }
}

function savedClientId() {
  try {
    return readFileSync(SECRETS_FILE, 'utf8').match(/^#define SPOTIFY_CLIENT_ID "([0-9a-f]{32})"$/im)[1];
  } catch {
    return null;
  }
}

const bytes = (text) => Buffer.byteLength(text);

// Finds the Wi-Fi details from last time, still written the way C++ expects them.
function savedWifi() {
  try {
    const file = readFileSync(SECRETS_FILE, 'utf8');
    const find = (name) => file.match(new RegExp(`^#define ${name} (".*")$`, 'm'))[1];
    return { name: find('WIFI_NAME'), password: find('WIFI_PASSWORD') };
  } catch {
    return null;
  }
}

async function askForWifi() {
  console.log('The StopWatch only works with 2.4GHz Wi-Fi. Most home Wi-Fi offers that and 5GHz under one name.\n');
  const name = await ask('Wi-Fi name, exactly as your computer shows it: ', (text) =>
  bytes(text) >= 1 && bytes(text) <= 32 ? '' : 'A Wi-Fi name has 1 to 32 characters.');
  const password = await ask('Wi-Fi password (it shows as you type): ', (text) =>
  !text || (bytes(text) >= 8 && bytes(text) <= 63) ? '' : 'A Wi-Fi password has 8 to 63 characters.');
  return { name: quoted(name), password: quoted(password) };
}

let wifi = savedWifi();
if (wifi) {
  const answer = await ask('Keep the same Wi-Fi as last time? (y/n) ', (text) =>
    /^[yn]$/i.test(text.trim()) ? '' : 'Type y or n.');
  if (answer.trim().toLowerCase() === 'n') wifi = null;
}
wifi ??= await askForWifi();
const clientId = savedClientId() ?? (await ask('Spotify Client ID: ', (text) =>
  /^[0-9a-f]{32}$/i.test(text) ? '' : 'A Client ID is 32 letters and numbers.'));
input.close();

// ---------- Signing in ----------

// PKCE: a one-time code proves the sign-in came from this script, so no secret is needed.
const verifier = randomBytes(48).toString('base64url');
const state = randomBytes(16).toString('hex');
const signInAddress = 'https://accounts.spotify.com/authorize?' + new URLSearchParams({
  client_id: clientId,
  response_type: 'code',
  redirect_uri: REDIRECT_URI,
  scope: SCOPE,
  state,
  code_challenge_method: 'S256',
  code_challenge: createHash('sha256').update(verifier).digest('base64url'),
});

async function finishSignIn(query) {
  if (query.get('error')) throw new Error('Spotify sign-in was cancelled.');
  const response = await fetch('https://accounts.spotify.com/api/token', {
    method: 'POST',
    body: new URLSearchParams({
      client_id: clientId,
      grant_type: 'authorization_code',
      code: query.get('code') ?? '',
      redirect_uri: REDIRECT_URI,
      code_verifier: verifier,
    }),
    signal: AbortSignal.timeout(10_000),
  });
  const data = await response.json().catch(() => ({}));
  if (!response.ok || !data.refresh_token) {
    throw new Error(`Spotify sign-in error: ${data.error ?? response.status}`);
  }
  return data.refresh_token;
}

// ---------- Saving ----------

// Writes text the way C++ expects it, whatever characters it holds.
function quoted(text) {
  const parts = [...Buffer.from(text)].map((byte) =>
    byte < 32 || byte > 126 || '"\\?'.includes(String.fromCharCode(byte))
      ? `\\${byte.toString(8).padStart(3, '0')}`
      : String.fromCharCode(byte));
  return `"${parts.join('')}"`;
}

function saveSecrets(signIn) {
  writeFileSync(SECRETS_FILE, `// Made by set-up.mjs. Keep this private. Git ignores it, so it never reaches GitHub.

#pragma once
#define WIFI_NAME ${wifi.name}
#define WIFI_PASSWORD ${wifi.password}
#define SPOTIFY_CLIENT_ID ${quoted(clientId)}
#define SPOTIFY_SIGN_IN ${quoted(signIn)}
`, { mode: 0o600 });
}

const server = createServer(async (request, response) => {
  const url = new URL(request.url, REDIRECT_URI);
  if (url.pathname !== '/callback' || url.searchParams.get('state') !== state) {
    return response.writeHead(404).end();
  }
  const finish = (words, exitCode) => {
    response.writeHead(200, { 'Content-Type': 'text/html; charset=utf-8', Connection: 'close' });
    response.end(`<p>${words}</p>`, () => process.exit(exitCode));
  };
  try {
    saveSecrets(await finishSignIn(url.searchParams));
    console.log('\nSaved in record/secrets.h. Now upload record/record.ino with the Arduino IDE.');
    finish('Signed in. You can close this page.', 0);
  } catch (error) {
    console.log(`\n${error.message} Run this again to have another go.`);
    finish('Sign-in didn\'t work. Terminal says why.', 1);
  }
});
server.on('error', (error) => {
  console.error(error.code === 'EADDRINUSE'
    ? `Port ${PORT} is already in use. Close whatever is using it, then run this again.`
    : error.message);
  process.exit(1);
});
server.listen(PORT, '127.0.0.1', () => {
  console.log(`\nSign in to Spotify in your browser. If it doesn't open, copy this address into it:\n${signInAddress}`);
  if (process.platform === 'darwin') spawn('open', [signInAddress], { stdio: 'ignore' });
});
